"""Bounded retry of an entire ST7789 write after an explicit SPI error.

Restart the address window and RAMWR, not just the unfinished pixel payload.
The caller retains buffer ownership; this wrapper never signals LVGL itself.
"""
from pathlib import Path
from source_util import function

def prepare(path):
    p=Path(path);s=p.read_text();old=function(s,'st7789v_write')
    assert 'st7789v_set_mem_area' in old and 'mipi_dbi_write_display' in old
    once=old.replace('static int st7789v_write(', 'static int st7789v_write_once(',1)
    wrapper=r'''
static int st7789v_write(const struct device *dev, const uint16_t x,
                        const uint16_t y, const struct display_buffer_descriptor *desc,
                        const void *buf)
{
    int ret=st7789v_write_once(dev,x,y,desc,buf);
    if(ret>=0 || ret==-EINVAL || ret==-ENOTSUP)return ret;
    /* Exactly one retry. Every attempt restarts the complete address window. */
    int first=ret;
    ret=st7789v_write_once(dev,x,y,desc,buf);
    LOG_WRN("ST7789 write retry: first=%d final=%d area=%u,%u %ux%u",
            first,ret,x,y,desc->width,desc->height);
    return ret;
}
'''
    s=s.replace(old,once+'\n'+wrapper)
    p.write_text(s)
