"""Reject application UF2 blocks outside the shrunken application region.

This validates file writes, not the physical bootloader's erase algorithm.
"""
import struct
from pathlib import Path

def verify(path, start=0x27000, end=0xe4000):
    data=Path(path).read_bytes()
    if not data or len(data)%512: raise ValueError('Invalid UF2 length')
    blocks=len(data)//512; seen=set(); addresses=set()
    for off in range(0,len(data),512):
        a,b,flags,address,length,number,count,family=struct.unpack_from('<8I',data,off)
        tail=struct.unpack_from('<I',data,off+508)[0]
        if (a,b,tail)!=(0x0a324655,0x9e5d5157,0x0ab16f30): raise ValueError('Invalid UF2 magic')
        if flags!=0x2000 or family!=0xada52840: raise ValueError('Unexpected UF2 family or flags')
        if length!=256 or address%256: raise ValueError('Unexpected payload alignment')
        if not start<=address or address+length>end: raise ValueError(f'Unsafe flash write 0x{address:x}')
        if count!=blocks or number>=blocks or number in seen or address in addresses: raise ValueError('Invalid/duplicate UF2 block')
        seen.add(number); addresses.add(address)
    if min(addresses)!=start: raise ValueError('Missing application entry page')
    return {'blocks':blocks,'min_address':hex(min(addresses)), 'exclusive_end':hex(max(addresses)+256),
            'legacy_settings_written':False,'studio_storage_written':False,'bootloader_erase_verified':False}

if __name__=='__main__':
    import json,sys
    print(json.dumps(verify(sys.argv[1]),indent=2))
