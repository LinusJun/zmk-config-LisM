"""Compare linked application defaults, overlay hooks and changes in static RAM.""" 
from pathlib import Path
import hashlib, json,re,struct
root=Path(__file__).resolve().parents[1]
oldbuild=old=root.parent/'lism-ble-studio-r12-game'
v=root/'verification'
fixture=v/'fixtures'
fixture.mkdir(exist_ok=True)
def sha(data):return hashlib.sha256(data).hexdigest()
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
proof={}
for role in ('home','work','right'):
 prev=linker(old,role);current=linker(root,role)
 for ext in ('config','dts'):
  f=f'artifacts/{role}.{ext}'
  expected=(old/f).read_bytes()
  if ext=='dts':
   oldkeys=b'&kp 0x700e0 &to 0x0 &kp 0x70020 &trans &kp 0x7002c &kp 0x70009'
   assert expected.count(oldkeys)==1
   expected=expected.replace(oldkeys,oldkeys.replace(b'0x70020',b'0x7001d'))
  assert expected==(root/f).read_bytes(),f
 a=stock(old,role,prev);b=stock(root,role,current)
 assert a==(old/f'verification/fixtures/{role}.h').read_text()
 key=list(re.finditer(r'\{"(\w+)",(\d+),(\d+)\}',a.split('studio_combo_defaults')[0]))[58+32]
 assert key[0]=='{"key_press",458784,0}'
 assert a[:key.start()]+'{"key_press",458781,0}'+a[key.end():]==b
 (fixture/f'{role}.h').write_text(b)
 keymap=re.findall(r'\{"(\w+)",(\d+),(\d+)\}', b.split('studio_combo_defaults')[0])
 assert len(keymap)==464 and keymap[58+32]==('key_press',str(0x7001d),'0')
 assert keymap[58+35]==('key_press',str(0x70009),'0') and keymap[58+14]==('key_press',str(0x7001d),'0')
 for symbol in ('lism_game_binding','lism_game_control','lism_game_overlay','lism_game_reset','lism_game_layer'):
  assert symbol in current,symbol
 def stats(path):
  log=(path/'workspace'/f'{role}-build.log').read_text()
  ram=int(re.search(r'RAM:\s+(\d+) B',log)[1])
  flash=int(re.search(r'FLASH:\s+(\d+) B',log)[1])
  return dict(ram=ram,ram_free=262144-ram,flash=flash,flash_free=0xbd000-flash)
 proof[role]=dict(R12=stats(old),R14=stats(root),unchanged_bindings=463,only_changed_binding="Game P32 3 to Z",same_config=True,compiled_keys=464,compiled_combos=23,fixture_hash=hashlib.sha256(b.encode()).hexdigest())
 assert proof[role]['R14']['ram_free']>28000
 print(role,proof[role]['R14'],'RAM delta',proof[role]['R14']['ram']-proof[role]['R12']['ram'])
(v/'compiled-roles.json').write_text(json.dumps(proof,indent=2)+'\n')
