"""Encode the native display buffer trace, no resizing, overlays or interpolation."""
import struct
from pathlib import Path
import numpy as np
from PIL import Image
v=Path(__file__).resolve().parents[2]/'verification'
for role in ('work','home'):
    frames=[];times=[]
    raw=(v/(role+'-screen.frames')).read_bytes()
    step=4+2*280*240
    assert len(raw)%step==0
    for start in range(0,len(raw),step):
        ms=struct.unpack_from('<I',raw,start)[0]
        buf=np.frombuffer(raw,dtype='<u2',count=280*240,offset=start+4).reshape(240,280)
        rgb=np.stack([((buf>>11)*255+15)//31,((((buf>>5)&63)*255)+31)//63,((buf&31)*255+15)//31],axis=-1)
        if frames and np.array_equal(rgb,frames[-1]):
            # GIF encoders combine adjacent equal frames. Preserve their duration.
            times[-1]+=ms
        else:
            times.append(ms)
            frames.append(rgb.astype(np.uint8))
    # One palette per receiver avoids flicker for pixels that don't change.
    palette=Image.fromarray(np.concatenate(frames,axis=0)).quantize(colors=256,dither=Image.Dither.NONE)
    movie=[Image.fromarray(x).quantize(palette=palette,dither=Image.Dither.NONE) for x in frames]
    out=v/f'LisM-R25-{role.title()}-280x240.gif'
    movie[0].save(out,save_all=True,append_images=movie[1:],duration=times,loop=0,disposal=1,optimize=False)
    with Image.open(out) as check:
        assert check.size==(280,240) and check.n_frames==len(frames) and check.info["loop"]==0
        for i in range(len(frames)):
            check.seek(i)
            assert check.info['duration']==times[i]
            assert np.array_equal(np.asarray(check.convert('RGB')),np.asarray(movie[i].convert('RGB')))
    for i in [0,9,11,15,21,25,29,31,33,35]:
        Image.fromarray(frames[i]).save(v/f'{role}-panel-{i}.png')
    assert len(frames)==47
    layerframes=frames[-9:-1]
    assert len({tuple(panel[42,32]) for panel in layerframes})==8
    if role=='work':
        # Native 280x240 renderings, layers 0 to 7, left to right.
        sheet=np.full((4*240+3*10,2*280+10,3),22,dtype=np.uint8)
        for i,panel in enumerate(layerframes):
            x,y=(i%2)*290,(i//2)*250
            sheet[y:y+240,x:x+280]=panel
        Image.fromarray(sheet).save(v/'R25-8-layers.png')
    print('PASS native GIF replay',out.name,len(frames),'frames',sum(times),'ms',out.stat().st_size,'bytes')
