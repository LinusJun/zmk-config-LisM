"""Check both firmware-generated RGB565 traces and render a native-size comparison."""
from pathlib import Path
import sys
import numpy as np
from PIL import Image
wd=Path(__file__).resolve().parents[2]
ref=Path(sys.argv[1]) if len(sys.argv)>1 else wd.parent/'lism-ble-studio-r20-contrast'
def decode(root,role):
    packets=np.fromfile(root/'verification'/(role+'-screen.frames'),dtype='<u2').reshape(-1,67202)
    assert len(packets)==48 and np.array_equal(packets[37,2:],packets[38,2:])
    return packets[:,:2],packets[:,2:].reshape(-1,240,280)
def rgb(frame):
    return np.stack([((frame>>11)*255+15)//31,(((frame>>5)&63)*255+31)//63,((frame&31)*255+15)//31],axis=-1).astype('uint8')
for role in ('work','home'):
    t0,a=decode(ref,role)
    t1,b=decode(wd,role)
    assert np.array_equal(t0,t1)
    classic=np.fromfile(wd/'verification'/(role+'-classic.frames'),dtype='<u2').reshape(-1,67202)
    assert np.array_equal(classic[:,:2],t0)
    c=classic[:,2:].reshape(-1,240,280)
    assert np.array_equal(a,c), (role,'classic mismatch',np.count_nonzero(a!=c))
    print('PASS',role,'48 native frames, R25 classic identical to R20, timing unchanged')
    # Only the keyboard's dark resting caps and currently pressed keys should
    # carry fill. Check each tile, all layers, in the native 16-bit pixels.
    palette=[0xff9b9b,0xffd93d,0x6bcf7f,0x4d96ff,0xb19cd9,0xff6b9d,0xff9f43,0x87ceeb]
    def c565(rgb):
        return (rgb>>8&0xf800)|(rgb>>5&0x07e0)|(rgb>>3&0x1f)
    face=c565(0x212b38)
    for row in range(3):
        for col in range(10):
            x=(6 if col<5 else 145)+(col%5)*26
            assert b[0,35+26*row+4,x+5]==face
    for col in (0,1,2,4,5,6,7,10,11):
        x=(6 if col<6 else 143)+col%6*22
        assert b[0,117,x+5]==face
    for index,color in enumerate(palette):
        frame=b[-9+index]
        assert frame[40,37]==c565(color),(index,hex(frame[40,37]))
        assert (frame[141:147]==c565(color)).sum()>=120
    assert np.all((a!=b).reshape(48,-1).sum(axis=1)>12000)
    print('PASS',role,'Scanner, 39 uniform resting caps, 8 pastel press fills and layer bars')
    for start,end in [(6,31),(35,136),(141,147),(151,170),(173,235)]:
        assert (b[:,start:end]!=a[:,start:end]).any()
    for y,z in [(32,35),(60,61),(86,87),(112,113),(136,141),(147,151),(170,173),(235,240)]:
        assert not b[:,y:z].any(),(role,y,z)
    for start in [35,61,87]:
        assert not b[:,start:start+25,135:145].any()
        assert all(b[0,start+10,x] for x in (6,134,145,273))
    assert not b[:,113:136,137:143].any()
    # A conservative software-only check, not a measurement of the bezel.
    y,x=np.where(b.any(axis=0))
    d=np.hypot(np.maximum(0,abs(x-139.5)-100),np.maximum(0,abs(y-119.5)-80))
    assert d.max()<=40

    sheet=np.full((492,572,3),[34,38,45],dtype=np.uint8)
    for y,i in ((0,0),(252,32)):
        sheet[y:y+240,:280]=rgb(c[i])
        sheet[y:y+240,292:]=rgb(b[i])
    Image.fromarray(sheet).save(wd/'verification'/f'{role}-r20-r25.png')
    pair=np.full((240,572,3),[34,38,45],dtype=np.uint8)
    pair[:,:280]=rgb(c[11]);pair[:,292:]=rgb(b[11])
    Image.fromarray(pair).save(wd/'verification'/f'{role}-palette.png')
