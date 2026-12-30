"""Compare actual R10 and R11 application images, link maps and device settings.
Run from the Mac build tree. The stock fixtures also drive transaction_test.py.
"""
from pathlib import Path
import hashlib, json, re, struct
root=Path(__file__).resolve().parents[1]
project=root.parent
baseline=project/'delivery/LisM_Studio_R10_Source_20261221'
old=baseline/'lism-ble-studio-candidate'
oldbuild=project/'lism-ble-studio-candidate'
v=root/'verification'
fixture=v/'fixtures'
fixture.mkdir(exist_ok=True)
def sha(b):return hashlib.sha256(b).hexdigest()
def inventory(path):
    return {f.relative_to(path).as_posix():sha(f.read_bytes()) for f in path.rglob('*')
            if f.is_file() and '__pycache__' not in f.parts and '.git' not in f.parts}
a,b=inventory(old/'source'),inventory(root/'source')
changed=sorted(k for k in a.keys()|b.keys() if a.get(k)!=b.get(k))
assert changed==['src/studio/config.c','studio_release.txt','tools/prepare_studio.py'],changed
assert (old/'build_local.py').read_bytes()==(root/'build_local.py').read_bytes()
orig=json.loads((baseline/'verification.json').read_text())
new=json.loads((v/'r11-elf.json').read_text())
proof={'source_changes':changed,'static_only':True,'hardware_tested':False,
       'r10':orig['source_sha256'],'r11':json.loads((v/'keymap-and-provenance.json').read_text())['source_sha256'],
       'config_dts_identical':{},'ram':{},'display':{},'stock_tables':{}}

def linker(path,role):return (path/f'workspace/plus-build-{role}/zephyr/zmk.map').read_text()
def section(text,name):
    m=re.search(r'^\s*\.'+re.escape(name)+r'\s+(0x\w+)\s+(0x\w+) [^\n]+',text,re.M)
    assert m,name
    return tuple(int(g,16) for g in m.groups())
def stock(path,role,maptext):
    meta=json.loads(((old if path==oldbuild else root)/f'artifacts/{role}-build.json').read_text())
    raw=(path/'artifacts'/meta['file']).read_bytes()
    assert sha(raw)==meta['sha256'] and len(raw)%512==0
    data=bytearray([255])*(1<<20)
    for off in range(0,len(raw),512):
        dest,n=struct.unpack_from('<II',raw,off+12)
        assert n==256 and dest+n<=len(data)
        data[dest:dest+n]=raw[off+32:off+32+n]
    def string(addr):
        end=data.index(0,addr)
        assert 0<end-addr<32
        return json.dumps(data[addr:end].decode())
    def binding(off):
        ptr,p1,p2=struct.unpack_from('<3I',data,off+4)
        return '{'+string(ptr)+',%u,%u}'%(p1,p2)
    x,n=section(maptext,'rodata.studio_stock_names')
    assert n==32
    names=[string(t) for t in struct.unpack_from('<8I',data,x)]
    x,n=section(maptext,'rodata.zmk_stock_keymap')
    assert n==464*16
    keymap=['{'+','.join(binding(x+(i*58+j)*16) for j in range(58))+'}' for i in range(8)]
    x,n=section(maptext,'rodata.studio_combo_defaults')
    assert n==23*48
    combos=[]
    for off in range(x,x+n,48):
        keys=struct.unpack_from('<4i',data,off)
        length,idle,timeout,layers=struct.unpack_from('<hhiI',data,off+16)
        assert 2<=length<=4
        combos.append('{{%s},%d,%d,%d,%d,%s,%d}'%(','.join(map(str,keys)),length,idle,timeout,layers,binding(off+28),data[off+44]))
    return ('static const char *studio_stock_names[8]={'+','.join(names)+'};\n'
        'static const struct zmk_behavior_binding zmk_stock_keymap[8][58]={\n'+',\n'.join(keymap)+'};\n'
        'static const struct combo_cfg studio_combo_defaults[23]={\n'+',\n'.join(combos)+'};\n')
for role in ['home','work','right','left','joystick','circlepad','reset']:
    proof['config_dts_identical'][role]={}
    for ext in ('config','dts'):
        f=f'artifacts/{role}.{ext}'
        data=(root/f).read_bytes()
        assert (old/f).read_bytes()==data,f
        proof['config_dts_identical'][role][ext]=sha(data)
    if role not in ['home','work','right']:continue
    cfg=(root/f'artifacts/{role}.config').read_text().splitlines()
    dts=(root/f'artifacts/{role}.dts').read_text()
    assert 'CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=-1' in cfg
    assert 'CONFIG_COMMON_LIBC_MALLOC=y' in cfg and 'CONFIG_USERSPACE=y' not in cfg
    assert re.findall(r'tapping-term-ms = < (\w+) >;',dts)==['0xdc','0xc8']
    assert 'flavor = "balanced";' in dts and 'flavor = "tap-preferred";' in dts
    assert 'quick-tap-ms = < 0x12c >;' in dts and 'require-prior-idle-ms = < 0x7d >;' in dts
    left,right=linker(oldbuild,role),linker(root,role)
    for m,expected in [(left,orig['ram'][role]),(right,new[role])]:
        end=int(re.search(r'(0x\w+)\s+_image_ram_end = \.',m)[1],16)
        assert end-0x20000000==expected['ram_used']
        assert 0x20040000-end==expected['ram_free']
    for label in ['work_image','defaults']:
        assert section(left,'bss.'+label)[1]==10592 and '.bss.'+label+'\n' not in right and '.bss.'+label+' ' not in right
    for label in ['active','saved']:
        assert re.search(r'\.bss\.'+label+r'\s+0x\w+\s+0x2960 [^\n]+config.c.obj',right)
    assert new[role]['ram_free']-orig['ram'][role]['ram_free']==21120
    log=(root/f'workspace/{role}-build.log').read_text()
    r=proof['ram'][role]={'old_static_free':orig['ram'][role]['ram_free'],'new_static_free':new[role]['ram_free'],
        'static_used':new[role]['ram_used'],'flash_used':int(re.search(r'FLASH:\s+(\d+) B',log)[1]),
        'scratch_per_model':10592,'max_simultaneous_scratch':21184}
    stock10,stock11=stock(oldbuild,role,left),stock(root,role,right)
    assert stock10==stock11
    (fixture/f'{role}.h').write_text(stock11)
    proof['stock_tables'][role]=sha(stock11.encode())
    if role in ('home','work'):
        display={'LV_Z_VDB_SIZE':20,'LV_Z_MEM_POOL_SIZE':40000,'LV_DEF_REFR_PERIOD':33,
                 'ZMK_DISPLAY_TICK_PERIOD_MS':10,'LV_COLOR_DEPTH':16,'LV_Z_FLUSH_THREAD':'y'}
        for k,value in display.items():assert f'CONFIG_{k}={value}' in cfg
        for m in [left,right]:
            assert section(m,'bss.buf0')[1]==26880 and section(m,'bss.lvgl_heap_mem')[1]==40000
        results=(v/'display-compare.log').read_text()
        assert f'PASS {role} RGB565 framebuffer traces are byte-identical' in results
        runs=re.findall(r'^PASS '+role+r' 20% buf=26880 full=5 states=373 .+$',results,re.M)
        assert len(runs)==2 and runs[0]==runs[1]
        display['simulation']=runs[0]
        # Compare unlinked object bytes, including the real SPI transport.
        # This complements (and is distinct from) the synchronous host replay.
        build=Path(f'workspace/plus-build-{role}')
        def objects(path):
            return {p.relative_to(path/build).as_posix():sha(p.read_bytes())
                    for p in (path/build).rglob('*.obj')
                    if any(x in p.relative_to(path/build).as_posix() for x in
                         ('/lvgl/','/display/','display.c.obj','prospector','/mipi_dbi/','/drivers/spi/'))}
        o=objects(root)
        assert o==objects(oldbuild)
        for name in ['display_st7789v','spi_nrfx_spim','mipi_dbi_spi','wpm_meter','lvgl','output','ble_route/display']:
            assert any(k.endswith('/'+name+'.c.obj') for k in o),name
        display['identical_object_count']=len(o)
        display['object_index_sha256']=sha(json.dumps(o,sort_keys=True).encode())
        (v/f'{role}-display-objects.json').write_text(json.dumps(o,indent=2,sort_keys=True)+'\n')
        proof['display'][role]=display
    print('PASS',role,r)
(v/'ram-comparison.json').write_text(json.dumps(proof,indent=2)+'\n')
print('PASS all 7 .config/.dts identical, both LVGL buffers unchanged, stock tables decoded from both UF2 sets match')
