"""Replay native LVGL peak requests using the linked Zephyr display pool.

Capture from the 64-bit Linux harness. Recreate the largest live set, in
allocation order, in a fresh ARM pool, then free it in reverse. This is not a
time-ordered heap history or an estimate of physical peak memory usage.
"""
from heap_elf import Heap,ELFFile
from pathlib import Path
import json
root=Path(__file__).resolve().parents[1]
result={'method':__doc__,'hardware_tested':False,'cases':{}}
for role in ('home','work'):
    arm=Heap(root,role)
    arm.lo=arm.sy['lvgl_heap_mem']
    arm.desc=arm.sy['lvgl_heap']
    with arm.elf.open('rb') as f:
        arm.sz=ELFFile(f).get_section_by_name('.symtab').get_symbol_by_name('lvgl_heap_mem')[0]['st_size']
    assert arm.sz==40000
    arm.hi=arm.lo+arm.sz
    for sample in sorted((root/'verification/r29').glob(role+'-*.peak')):
        sizes=list(map(int,sample.read_text().split()))
        assert len(sizes)>100
        arm.call('sys_heap_init',arm.desc,arm.lo,arm.sz)
        available=arm.largest()
        allocations=[]
        for n in sizes:
            p=arm.call('sys_heap_alloc',arm.desc,n)
            assert p and arm.lo<=p<arm.hi and p+n<=arm.hi
            assert not any(a<p+n and a+b>p for a,b in allocations)
            allocations.append((p,n))
            arm.m.mem_write(p,bytes([n%251])*n)
        remaining=arm.largest()
        for p,n in reversed(allocations):
            assert arm.m.mem_read(p,n)==bytes([n%251])*n
            arm.call('sys_heap_free',arm.desc,p)
        assert arm.largest()==available
        result['cases'][sample.stem]=dict(pool_size=arm.sz,live_requests=len(sizes),payload=sum(sizes),largest_additional_aligned_block=remaining,fully_recovered=True)
        print(sample.stem,'PASS',len(sizes),sum(sizes),remaining,flush=True)
assert len(result['cases'])==16
(root/'verification/display-pool.json').write_text(json.dumps(result,indent=2)+'\n')
