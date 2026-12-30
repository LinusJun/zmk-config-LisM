#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Emit LVGL 9 A8 glyphs for the 25 and 21 px keys. Run once, never on the MCU.
Usage: python keyview_font.py /deps/modules/lib/gui/lvgl [--output file]
Needs Pillow, numpy, scipy. The generated .inc is committed alongside the OFL.
"""
import argparse
import hashlib
from pathlib import Path
import numpy as np
from PIL import ImageFont
from scipy.special import ndtr

HERE = Path(__file__).resolve().parents[1] / 'src/ble_route'
SAMPLES = 32
LINE = 15
FONTS = {
    'semibold': ('demos/multilang/assets/fonts/Montserrat-SemiBold.ttf',
                 'f09b4b7b95ea38fc3b405b762b0073bb83030954eccdcb9bda6d3cfbb063779f'),
    'medium': ('scripts/built_in_font/Montserrat-Medium.ttf',
               '421f26b23e2be6b98373d32acd3cb2897b154d4bf0a77d26534ce476e4cbed53')
}


def weights(count, length, offset, scale, softness):
    # Area coverage with a narrow optical low-pass, integrated over each
    # output pixel. Do not use LCD stripe order or blend against a fixed color.
    edges = np.arange(count+1)[:,None]
    centers = (np.arange(length)+0.5)*scale + offset
    return np.diff(ndtr((edges-centers)/softness),axis=0)*scale


def glyph(face, ch, cols, cap, softness):
    mask, (_, dy) = face.getmask2(ch, mode='L', anchor='ls')
    if not mask.getbbox():
        return (4,0,0,0,0), b''
    x0,y0,x1,y1 = mask.getbbox()
    m = np.asarray(mask,dtype=float).reshape(mask.size[::-1])[y0:y1,x0:x1] / 255
    # Single letters are centered on the key. Use proportional advances for
    # abbreviations, limited to 16 px total including inter-letter space.
    width_limit = (0, 14.0, 7.1, 4.32, 3.5)[cols]
    width = min((x1-x0)/SAMPLES, width_limit)
    adv = 15 if cols == 1 else min(16//cols, max(3,round(width+1)))
    left = (adv-width)/2
    top = (LINE+cap)//2 + (dy+y0)/SAMPLES
    top = min(max(.35, top), LINE-.35-(y1-y0)/SAMPLES)
    wx = weights(adv,x1-x0,left,width/(x1-x0),softness)
    wy = weights(LINE,y1-y0,top,1/SAMPLES,softness)
    coverage = np.clip(wy @ m @ wx.T,0,1)
    pixels = np.rint(255*coverage**.87).astype(np.uint8)
    pixels[pixels<5] = 0
    y,x = np.nonzero(pixels)
    a,b,c,d = x.min(),y.min(),x.max()+1,y.max()+1
    assert adv*cols <= 16 and 0 <= b < d <= LINE and pixels.max() > 85, (ch,cols)
    return (adv, c-a, d-b, a, LINE-d), pixels[b:d,a:c].tobytes()


# Tiny symbols use the same alpha and color pipeline as letters. Coordinates
# are in the 15px field (LVGL adds symmetric padding for each key size).
SYMBOLS = ('Del','Ent','Sp','Bk','Esc','Tab','Sft','Ctl','Gui','Alt','Cap',
           'Lt','Rt','Dn','Up','Hm','End','PU','PD','ML','MM','MR') + tuple(f'F{i}' for i in range(1,25))


# Bottom-left marks. Each digit is alpha, 0..f. Pixel-fit the counters,
# arrowheads and diagonal stems instead of shrinking the full-size glyphs.
# The very small Control, Shift and Option are filled rather than outlined.
# The Command glyph needs all four counters to remain recognizable.
MODS = (
    ('00900','0dfd0','db0bd'),     # Control
    ('00f00','0fff0','cfffc','0afa0'), # Shift
    ('ff0f','0f90','04ff'),        # Option
    ('0f0f0','f0f0f','0f9f0','f0f0f','0f0f0'), # Command
)
DIGITS = (
    ('bfb','f0f','f0f','f0f','bfb'),
    ('5f0','ef0','0f0','0f0','fff'),
    ('ffb','00f','bff','f00','fff'),
    ('ffb','00f','0eb','00f','ffb'),
    ('f0f','f0f','fff','00f','00f'),
    ('fff','f00','ffb','00f','ffb'),
    ('bff','f00','ffb','f0f','bfb'),
    ('fff','00f','06c','0f0','0f0'),
)
BADGES = MODS + DIGITS
# Standalone layer keys use a double bottom edge to evoke stacked layers.
def layer_plate(digit):
    rows = ['0bfffffffb0', 'b000000000b']
    rows += ['f000'+row+'000f' for row in DIGITS[digit]]
    rows += ['b000000000b','0bfffffffb0','00000000000','00bfffffb00']
    return rows
PLATES = tuple(layer_plate(i) for i in range(8))


def badge_mask(rows):
    w,h=len(rows[0]),len(rows)
    assert all(len(row)==w for row in rows)
    return (w,w,h,0,0),bytes(int(i,16)*17 for i in ''.join(rows))


def symbol(root, name):
    u = (np.arange(LINE*SAMPLES)+.5)/SAMPLES
    x,y = np.meshgrid(u,u)
    canvas = np.zeros_like(x)

    def line(*points, stroke=1.4):
        for (x0,y0),(x1,y1) in zip(points,points[1:]):
            dx,dy=x1-x0,y1-y0
            t=np.clip(((x-x0)*dx+(y-y0)*dy)/(dx*dx+dy*dy),0,1)
            canvas[(x-x0-t*dx)**2+(y-y0-t*dy)**2 <= (stroke/2)**2] = 1.

    if name in ('Bk','Del'):
        # Outward-pointing delete and backspace, including the interior cross.
        line((.9,7.5),(4.5,3),(13.2,3),(13.9,3.7),(13.9,11.3),
             (13.2,12),(4.5,12),(.9,7.5),stroke=1.25)
        line((7,5.75),(10.5,9.25),stroke=1.25)
        line((7,9.25),(10.5,5.75),stroke=1.25)
        if name=='Del':
            canvas=canvas[:,::-1]
    elif name=='Ent':
        line((13,3.5),(13,8.5),(2,8.5),stroke=1.65)
        line((5.6,5),(2,8.5),(5.6,12),stroke=1.65)
    elif name=='Sp':
        line((1.5,6),(1.5,10),(13.5,10),(13.5,6),stroke=1.7)
    elif name=='Esc':
        theta=np.deg2rad(np.arange(-88,183,6))
        line(*zip(7.5+5.25*np.cos(theta),7.5+5.25*np.sin(theta)),stroke=1.3)
        line((1.8,5.5),(1.8,1.8),(5.5,1.8))
        line((1.8,1.8),(7.1,7.1))
    elif name=='Tab':
        line((1.7,7.5),(10,7.5))
        line((6.5,4),(10,7.5),(6.5,11))
        line((13,3.5),(13,11.5))
    elif name=='Sft':
        line((7.5,2.3),(1.6,8),(5,8),(5,12.5),(10,12.5),
             (10,8),(13.4,8),(7.5,2.3),stroke=1.3)
    elif name=='Ctl':
        line((2.5,9.7),(7.5,4.7),(12.5,9.7),stroke=1.65)
    elif name=='Alt':
        line((1.7,3.6),(5,3.6),(9.9,11.4),(13.3,11.4),stroke=1.55)
        line((9.8,3.6),(13.3,3.6),stroke=1.55)
    elif name=='Gui':
        # Command: four continuous round loops and the central square.
        for sx in (-1,1):
            for sy in (-1,1):
                cx,cy=7.5+sx*4.05,7.5+sy*4.05
                disk=np.hypot(x-cx,y-cy)
                canvas[(abs(disk-1.85)<=.67)&(((x-cx)*sx>=0)|((y-cy)*sy>=0))]=1.
                line((cx,cy-1.85*sy),(7.5,cy-1.85*sy),stroke=1.34)
                line((cx-1.85*sx,cy),(cx-1.85*sx,7.5),stroke=1.34)
    elif name=='Cap':
        line((7.5,1.5),(1.8,7.5),(5,7.5),(5,10),(10,10),
             (10,7.5),(13.2,7.5),(7.5,1.5),stroke=1.28)
        line((5,12.8),(10,12.8))
    elif name in ('Lt','Rt','Dn','Up','Hm','End','PU','PD'):
        angles={'Lt':180,'Rt':0,'Dn':90,'Up':-90,'Hm':-135,'End':45,'PU':-90,'PD':90}
        r=np.deg2rad(angles[name])
        def rot(u,v):
            return (7.5+np.cos(r)*u-np.sin(r)*v,7.5+np.sin(r)*u+np.cos(r)*v)
        bar=name in ('PU','PD')
        end=2.6 if bar else (5.7 if name in ('Hm','End') else 5)
        line(rot(-end-2 if bar else -end,0),rot(end,0),stroke=1.55)
        line(rot(end-3.4,-3.5),rot(end,0),rot(end-3.4,3.5),stroke=1.55)
        if bar:
            line(rot(5.8,-4.3),rot(5.8,4.3))
    elif name in ('ML','MM','MR'):
        # Unified round mouse outline. The selected button is solid and the
        # wheel is isolated from the shell to survive inverse/highlight mode.
        radius = np.hypot(np.maximum(abs(x-7.5)-.7,0),
                          np.maximum(abs(y-7.5)-1.9,0))
        shell = radius <= 5.15
        canvas[shell & (radius > 3.95)] = 1.
        if name=='MM':
            line((7.5,3.35),(7.5,6.0),stroke=2.6)
            line((2.5,8.55),(12.5,8.55),stroke=1.05)
        else:
            canvas[shell & (y<7.75) & ((x<6.85) if name=='ML' else (x>8.15))]=1.
            line((2.5,7.35),(12.5,7.35),stroke=1.05)
    else:
        # Set F and its digits from a single face and shared baseline.
        assert name.startswith('F') and name[1:].isdigit()
        cap = 7.5
        face = ImageFont.truetype(root/FONTS['semibold'][0],round(cap*SAMPLES/.7))
        # Restore a full pixel of air between F and the number. The TTF's
        # default side bearings leave only 0.46 px between F and 1 at 8px.
        masks=[]
        for part in ('F', name[1:]):
            m,(_,dy)=face.getmask2(part,mode='L',anchor='ls')
            x0,y0,x1,y1=m.getbbox()
            masks.append((np.asarray(m,dtype=float).reshape(m.size[::-1])[y0:y1,x0:x1]/255,dy+y0))
        gap=round(1.2*SAMPLES)
        width=sum(m.shape[1] for m,_ in masks)
        scale=min(1,(14*SAMPLES-gap)/width)
        start=(len(u)-gap-round(width*scale))//2
        for m,top in masks:
            w=round(m.shape[1]*scale)
            py=round((LINE+cap)*.5*SAMPLES)+top
            canvas[py:py+len(m),start:start+w]=m[:,np.arange(w)*m.shape[1]//w]
            start+=w+gap

    scale=1 if name.startswith('F') else (.98 if name.startswith('M') else .9)
    if name in ('Sp','Ent','Esc','Bk','Del'):
        from scipy.ndimage import maximum_filter
        canvas=maximum_filter(canvas,size=9)
        scale=.72 if name in ('Del','Bk','Esc') else .77
    # Align the center of each primary mark independently of its lower-left hint.
    yy,xx=np.nonzero(canvas)
    def kernel(index):
        midpoint=(index.min()+index.max()+1)/(2*SAMPLES)
        return weights(LINE,len(u),LINE/2-scale*midpoint,scale/SAMPLES,.17)
    alpha=np.clip(kernel(yy) @ canvas @ kernel(xx).T,0,1)
    data=np.rint(255*alpha**.87).astype(np.uint8)
    data[data<5]=0
    yy,xx=np.nonzero(data)
    a,b,c,d=xx.min(),yy.min(),xx.max()+1,yy.max()+1
    return (LINE,c-a,d-b,a,LINE-d),data[b:d,a:c].tobytes()


def emit(root, cols, cap, weight, softness):
    path, expected = FONTS[weight]
    path = root/path
    assert hashlib.sha256(path.read_bytes()).hexdigest()==expected
    face = ImageFont.truetype(path,round(cap*SAMPLES/.7))
    name = f'kv_legend_{cols}'
    data = bytearray()
    metrics = ['    {0},']
    # Four-character labels can only be SF10, SF11, SF12.
    first,last = (48,83) if cols==4 else (32,126)
    if not cols:
        first,last = 65,64+len(SYMBOLS)
        name = 'kv_symbols'
    badge=cols==-1
    plate=cols==-2
    if badge:
        name='kv_modicons'
        first,last=65,64+len(BADGES)
    if plate:
        first,last=48,55
        name="kv_layericons"
    for code in range(first,last+1):
        if badge:
            metrics_bits=badge_mask(BADGES[code-first])
        elif plate:
            metrics_bits=badge_mask(PLATES[code-first])
        elif not cols:
            metrics_bits=symbol(root,SYMBOLS[code-first])
        else:
            metrics_bits=glyph(face, chr(code),cols,cap,softness)
        (adv,w,h,x,y),bits=metrics_bits
        metrics.append(f'    {{.bitmap_index={len(data)}, .adv_w={adv*16}, .box_w={w}, .box_h={h}, .ofs_x={x}, .ofs_y={y}}}, /* U+{code:04X} */')
        data.extend(bits)
    table = '\n'.join('    '+','.join(map(str,data[i:i+20]))+',' for i in range(0,len(data),20))
    descriptors = '\n'.join(metrics)
    return f"""
/* {name}, {cap}px capitals, {weight}, filter sigma {softness}. */
static const uint8_t {name}_data[] = {{
{table}
}};
static const lv_font_fmt_txt_glyph_dsc_t {name}_metrics[] = {{
{descriptors}
}};
static const lv_font_fmt_txt_cmap_t {name}_map = {{
    .range_start={first}, .range_length={last-first+1}, .glyph_id_start=1,
    .type=LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
}};
static const lv_font_fmt_txt_dsc_t {name}_dsc = {{
    .glyph_bitmap={name}_data, .glyph_dsc={name}_metrics, .cmaps=&{name}_map,
    .cmap_num=1, .bpp=8, .bitmap_format=LV_FONT_FMT_TXT_PLAIN
}};
static const lv_font_t {name} = {{
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt, .get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height={7 if badge else 11 if plate else LINE}, .base_line=0, .subpx=LV_FONT_SUBPX_NONE, .dsc=&{name}_dsc
}};
"""


if __name__ == '__main__':
    args = argparse.ArgumentParser()
    args.add_argument('lvgl',type=Path)
    args.add_argument('--output',type=Path,default=HERE/'keyview_font.inc')
    args.add_argument('--cap',type=int,choices=(7,8,9,10),default=9)
    args.add_argument('--weight',choices=FONTS,default='semibold')
    args.add_argument('--softness',type=float,default=.23)
    opts = args.parse_args()
    text = """/* SPDX-License-Identifier: OFL-1.1
 * LisM Key Legends. Generated by tools/keyview_font.py from Montserrat.
 * Copyright 2011 The Montserrat Project Authors. See Montserrat-OFL.txt.
 * Read-only coverage masks. LVGL blends the same masks in both key states. */
"""
    text += emit(opts.lvgl,1,opts.cap,opts.weight,opts.softness)
    for cols,cap in [(2,8),(3,7.5),(4,7)]:
        text += emit(opts.lvgl,cols,cap,'medium',.16)
    text += emit(opts.lvgl,0,7,'semibold',.17)
    text += emit(opts.lvgl,-1,5,'semibold',.10)
    text += emit(opts.lvgl,-2,5,'semibold',.10)
    text += 'static const struct { char name[4], text[2]; } kv_symbols_lookup[] = {\n'
    for i,name in enumerate(SYMBOLS):
        text += '    {"%s","\\x%02x"},\n'%(name,65+i)
    text += '};\n'
    opts.output.write_text(text)
