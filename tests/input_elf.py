"""Linked CPU-path comparison. No elapsed time or radio/USB simulation."""
from pathlib import Path
import sys,struct,re,json
from heap_elf import Heap, ELFFile
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_LR,UC_ARM_REG_PC
root=Path(__file__).resolve().parents[1]
prior=Path(sys.argv[1])
def trace(base,role):
    arm=Heap(base,role)
    m=arm.m;s=arm.sy
    with arm.elf.open('rb') as f:
        sym=ELFFile(f).get_section_by_name('.symtab')
        active,=[x['st_value'] for x in sym.get_symbol_by_name('active') if x['st_size']==11424]
        # Right has a second, independent static flag called ready in mode.c.
        sizes={};unit='';flags=[]
        for k in sym.iter_symbols():
            sizes[k.name]=k['st_size']
            if k['st_info']['type']=='STT_FILE':unit=k.name
            if k.name=='ready' and unit=='config.c':flags.append(k['st_value'])
        ready,=flags
    gen=(arm.elf.parent/'include/generated/zephyr/devicetree_generated.h').read_text()
    node=re.search(r'#define DT_N_NODELABEL_trackball_split_input_right (\w+)',gen)[1]
    dev=s['__device_dts_ord_'+re.search(r'#define '+node+r'_ORD (\d+)',gen)[1]]
    count=0
    # Skip timer reads, the activity timer kick, and the wheel-mode query.
    # No patching of the original ELF, HID reports or events. USB submission
    # work queue stays unstarted to isolate report enqueue from scheduling.
    subs={s[k]&~1:k for k in ['lism_plus_activity','sys_clock_tick_get','sys_clock_tick_get_32','lism_wheel_mode']}
    if role=='right':subs[s['lism_ble_direct']&~1]='lism_ble_direct'
    forbidden={s[k]&~1 for k in ('malloc','free','k_sleep','sys_heap_aligned_alloc','k_busy_wait','k_sem_take','k_mutex_lock') if k in s}
    def hook(cpu,addr,n,ctx):
        nonlocal count
        assert addr not in forbidden,hex(addr)
        if addr in subs:
            cpu.reg_write(UC_ARM_REG_R0,int(subs[addr]=='lism_ble_direct'))
            if subs[addr]=='sys_clock_tick_get':cpu.reg_write(UC_ARM_REG_R1,0)
            cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
        else:count+=1
    m.hook_add(UC_HOOK_CODE,hook)
    res={}
    def snap(label,func,*args):
        nonlocal count
        count=0
        try:ret=arm.call(func,*args)
        except Exception:
            print(role,func,hex(m.reg_read(UC_ARM_REG_PC)),flush=True)
            raise
        res[label]=count
        return ret
    addr=0x20044000
    m.mem_write(ready,b'\x01')
    for down in [1,0]:
        m.mem_write(addr,struct.pack('<I4xB3xIB7xQ',s['zmk_event_zmk_position_state_changed'],1,8,down,100))
        snap('key_down' if down else 'key_up','lism_studio_event_enter',addr,0)
        assert m.mem_read(s['positions']+8,1)[0]==down
        snap('key_exit','lism_studio_event_exit')
    # lism_model offsets: modules 9912, X 9916, Y 10588. Verify the signed
    # transformation on genuinely dispatched frames rather than a bypass.
    m.mem_write(active+9912,struct.pack('<4B2H',1,1,0,0,100,100))
    m.mem_write(active+10588,struct.pack('<2H',183,100))
    for i in range(2):
        m.mem_write(addr,struct.pack('<IBBHhh',dev,1,2,2,100,-77))
        assert snap('pointer_'+('first' if not i else 'steady'),'lism_studio_pointer_event',addr)==1
        assert struct.unpack('<hh',m.mem_read(addr+8,4))==(183,-77)
    if role!='right':
        m.mem_write(s['usb_configured'],b'\x01')
        assert m.mem_read(s['usb_queue_ready'],1)[0]==0
        for kind,n in [(0,9),(1,13),(2,10)]:
            payload=bytes(range(1,n+1))
            if not kind:m.mem_write(s['keyboard_report'],payload)
            m.mem_write(addr,payload)
            assert not snap(['usb_key','usb_consumer','usb_mouse'][kind],'zmk_usb_hid_send_report',addr,n,kind)
            assert struct.unpack('<I',m.mem_read(s['usb_count'],4))[0]==kind+1
            slot=s['usb_packets']+kind*(sizes['usb_packets']//64)
            assert m.mem_read(slot,n)==payload
    return res
data={'method':'Unicorn Cortex-M4 executed instruction counts in selected linked functions. No wall-clock measurements. Stubbed activity, uptime, wheel-mode and standalone route query. USB submission worker not started.','hardware_tested':False}
for role in ('home','work','right'):
    old=trace(prior,role);new=trace(root,role)
    print(role,old,new,flush=True)
    data[role]={'r'+(folder/'source/studio_release.txt').read_text().strip():values for folder,values in ((prior,old),(root,new))}
    for k in old:
        assert new[k]<=old[k],(role,k,old[k],new[k])
(root/'verification/input-elf.json').write_text(json.dumps(data,indent=2)+'\n')
