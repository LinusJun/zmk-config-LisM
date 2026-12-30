"""Decode the RGB565 framebuffer of the host display. No image assets."""
from pathlib import Path
from PIL import Image
import struct
dir=Path(__file__).resolve().parents[2]/'verification'
for path in dir.glob('*.rgb565'):
 buf=path.read_bytes()
 assert len(buf)==280*240*2
 image=Image.new('RGB',(280,240))
 image.putdata([(((px>>11)&31)*255//31,((px>>5)&63)*255//63,(px&31)*255//31) for (px,) in struct.iter_unpack('<H',buf)])
 out=image.crop((4,33,276,138))
 out.resize((816,315),Image.Resampling.NEAREST).save(path.with_suffix('.png'))
