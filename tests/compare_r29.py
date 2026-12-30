"""Compare frozen ELF/config/DT against the R29 build. Uses heap_elf dependencies."""
from heap_elf import Heap,ELFFile
from pathlib import Path
import hashlib,sys,json
root=Path(__file__).resolve().parents[1]
old=Path(sys.argv[1])
def sha(b):return hashlib.sha256(b).hexdigest()
def inventory(base):
    return {f.relative_to(base).as_posix():sha(f.read_bytes()) for f in (base/'source').rglob('*')
            if f.is_file() and not set(f.parts)&{'.git','__pycache__'}}
a,b=inventory(old),inventory(root)
changed=sorted(k for k in a.keys()|b.keys() if a.get(k)!=b.get(k))
assert changed==sorted(['source/config/ble-home.conf','source/config/ble-work.conf','source/studio_release.txt',
 'source/tools/keyview_gridnik.py','source/tools/prepare_palette.py','source/tools/keyview_splash.py',
 'source/src/prospector_lock_indicators.c']+['source/src/ble_route/'+s for s in ('keyview_gridnik.inc','keyview_draw.inc','keyview_fx.inc','palette.h','keyview_splash.inc')]),changed
assert (old/'build_local.py').read_bytes()==(root/'build_local.py').read_bytes()
def sizes(h):
    with h.elf.open('rb') as f:
        result={}
        for k in ELFFile(f).get_section_by_name('.symtab').iter_symbols():
            result[k.name]=max(k['st_size'],result.get(k.name,0))
        return result
def cfg(base,role):
    return dict(line.split('=',1) for line in (base/'artifacts'/(role+'.config')).read_text().splitlines() if line.startswith('CONFIG_'))
def init(arm,role):
    p=0x20041000
    arm.m.mem_write(p,b'\xed'*11424)
    arm.call('lism_model_init',p,role)
    data=bytes(arm.m.mem_read(p,11424))
    assert data[:4]==b'LSMC' and data[9912:9916]==bytes([1,1,role==1,role==1])
    return sha(data)
heap=json.loads((root/'verification/heap-elf.json').read_text())
release=json.loads((root/'verification/keymap-and-provenance.json').read_text())
prior=json.loads((old/'verification/keymap-and-provenance.json').read_text())
assert prior['source_sha256'].startswith('c84fb6ef05e24ce5')
out=dict(prior=prior['source_sha256'],current=release['source_sha256'],changed_source=changed,hardware_tested=False,roles={})
for n,role in enumerate(('home','work','right','left','joystick','circlepad'),1):
    dt=(root/'artifacts'/(role+'.dts')).read_bytes()
    assert dt==(old/'artifacts'/(role+'.dts')).read_bytes()
    before,after=cfg(old,role),cfg(root,role)
    diff={k:[before.get(k),after.get(k)] for k in before.keys()|after.keys() if before.get(k)!=after.get(k)}
    assert diff==({'CONFIG_ZMK_DISPLAY_DEDICATED_THREAD_PRIORITY':['5','6']} if n<=2 else {}),diff
    assert after['CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE']=='-1'
    o,h=Heap(old,role),Heap(root,role)
    l,t=sizes(o),sizes(h)
    assert l['page_buf']==4 and t['page_buf']==4 and t['packet_buf']==256
    keys=['page_buf','packet_buf']
    record={'dts_identical_sha256':sha(dt),'kconfig_diff':diff}
    if n<=3:
        assert not l.get('saved') and not t.get('saved') and l['undo']==t['undo']==4
        assert l['active']==t['active']==11424
        assert l['zmk_keymap']==t['zmk_keymap']==7424
        assert l['host_queue']==t['host_queue']==3072
        for k in ('lism_studio_pointer_event','zmk_keymap_position_state_changed','lism_game_binding','lism_studio_event_enter'):
            assert l[k]==t[k]>0
        assert init(o,n)==init(h,n)
        record['model_init_identical_sha256']=init(h,n)
        def export(arm):
            p=0x20041000
            for part in ('keymap','combo','holdtap'):
                arm.call('lism_studio_'+part+'_export',p)
            return bytes(arm.m.mem_read(p,11424))
        a,b=export(o),export(h)
        assert a==b==(root/'verification/r29'/(role+'-model.bin')).read_bytes()
        record['model_export_identical_sha256']=sha(a)
        keys+=['saved','active','undo','zmk_keymap','host_queue']
    if n<=2:
        assert after['CONFIG_LOG_MODE_DEFERRED']==after['CONFIG_LOG_MODE_OVERFLOW']=='y'
        assert after.get('CONFIG_LOG_BLOCK_IN_THREAD')!='y'
        assert l['usb_packets']==24*64 and t['usb_packets']==24*64
        assert l['usb_submit']==t['usb_submit']==64
        assert l['lvgl_heap_mem']==t['lvgl_heap_mem']==40000 and l['buf0']==t['buf0']==20160 and l['kfx']==t['kfx']==36
        keys+=['usb_packets','usb_latest','usb_submit','lvgl_heap_mem','buf0','buf32','kv','kfx']
    stack={k:v for k,v in l.items() if 'stack' in k and v>=512}
    assert stack and stack=={k:v for k,v in t.items() if 'stack' in k and v>=512}
    record.update(stack_symbols_unchanged=len(stack),size_pairs={k:[l.get(k,0),t.get(k,0)] for k in keys})
    prev,cur=heap['r29'][role]['static_free'],heap['r30'][role]['static_free']
    assert prev==0x20040000-o.sy['_end'] and cur==0x20040000-h.sy['_end']
    assert cur>=prev if n<=2 else cur==prev
    record.update(before_free=prev,after_free=cur,gain=cur-prev)
    out['roles'][role]=record
    print('PASS',role,prev,'->',cur,'bytes free. Identical DTS, verified config, allocator and',len(stack),'stack symbols')
(root/'verification/ram-compare.json').write_text(json.dumps(out,indent=2)+'\n')
