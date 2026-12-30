"""Execute linked Zephyr heap code in Cortex-M4 emulation (no device I/O).

Run with unicorn==2.1.4 and pyelftools==0.32. Only allocator execution is
emulated. The workload sequences below are synthetic; other tasks, radio and
peripheral timing, and existing application heap users are not modelled.
Pass the prior firmware directory as argv[1] to compare the two builds.
"""
from pathlib import Path
import sys, json, struct, hashlib
from elftools.elf.elffile import ELFFile
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_MODE_MCLASS
from unicorn.arm_const import UC_CPU_ARM_CORTEX_M4,UC_ARM_REG_SP,UC_ARM_REG_PC,UC_ARM_REG_LR,UC_ARM_REG_R0

class Heap:
    def __init__(self,base,role):
        self.m=m=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
        m.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
        m.mem_map(0,0x100000)
        m.mem_map(0x20000000,0x50000) # extra 64 KiB for the test stack only
        self.elf=base/'workspace'/('plus-build-'+role)/'zephyr/zmk.elf'
        with self.elf.open('rb') as f:
            e=ELFFile(f)
            for h in e.iter_segments():
                if h['p_type']=='PT_LOAD' and h['p_filesz']:m.mem_write(h['p_vaddr'],h.data())
            sy=e.get_section_by_name('.symtab')
            self.sy={k.name:k['st_value'] for k in sy.iter_symbols()}
        self.desc=self.sy['z_malloc_heap']
        self.lo=(self.sy['_end']+7)&~7
        self.hi=self.sy['__kernel_ram_end']
        assert self.hi==0x20040000 and self.lo<self.hi
        self.sz=self.hi-self.lo
        self.call('sys_heap_init',self.desc,self.lo,self.sz)
        self.live={}
    def call(self,name,*args):
        m=self.m
        m.reg_write(UC_ARM_REG_SP,0x2004fff0)
        for i,k in enumerate(args):m.reg_write(UC_ARM_REG_R0+i,k)
        m.reg_write(UC_ARM_REG_LR,0x10001)
        m.emu_start(self.sy[name],0x10000,count=200000)
        assert m.reg_read(UC_ARM_REG_PC)==0x10000
        return m.reg_read(UC_ARM_REG_R0)
    def alloc(self,n):
        p=self.call('sys_heap_aligned_alloc',self.desc,8,n)
        assert p and self.lo<=p<=self.hi-n and not p%8,(self.elf,n,p)
        for other,len_ in self.live.items():assert other>=p+n or p>=other+len_
        self.live[p]=n
        self.m.mem_write(p,bytes([n%251])*n)
        return p
    def free(self,p):
        n=self.live.pop(p)
        assert self.m.mem_read(p,n)==bytes([n%251])*n
        self.call('sys_heap_free',self.desc,p)
    def largest(self):
        # Allocator probes start from the exact same block map each time.
        desc=bytes(self.m.mem_read(self.desc,12))
        state=bytes(self.m.mem_read(self.lo,self.sz))
        a,b=0,self.sz+1
        while b-a>1:
            mid=(a+b)//2
            p=self.call('sys_heap_aligned_alloc',self.desc,8,mid)
            if p:a=mid
            else:b=mid
            self.m.mem_write(self.lo,state)
            self.m.mem_write(self.desc,desc)
        return a

def run(base,role,r27):
    h=Heap(base,role)
    free=h.hi-h.sy['_end']
    idle=h.largest()
    data=dict(static_free=free,aligned_arena=h.sz,idle_max=idle)
    if role in ('home','work','right'):
        q=h.alloc(11424);data['draft_max_remaining']=h.largest();h.free(q)
    if r27:
        page=h.alloc(4096);data['ota_page_max_remaining']=h.largest();h.free(page)
    if r27 and role in ('home','work','right'):
        q=h.alloc(11424);batch=h.alloc(8+119*97)
        data['one_full_batch_with_draft']=h.largest();h.free(q);h.free(batch)
        # Reuse the edit allocation while retaining the original 96-byte
        # blocks (one new block per transaction). Check every live payload.
        batches=[]
        for j in range(119):
            q=h.alloc(11424)
            batches.append(h.alloc(8+97))
            h.free(q)
        q=h.alloc(11424)
        data['119_batches_with_draft']=h.largest()
        h.free(q)
        for p in reversed(batches):h.free(p)
        assert h.largest()==idle
        # A separate pessimistic scenario, with a fixed 8 KiB bystander
        # allocation. Verify that the real allocator can still pin the
        # largest Studio transaction including the last undo block.
        background=h.alloc(8192)
        batches=[]
        for j in range(119):
            q=h.alloc(11424)
            batches.append(h.alloc(8+97))
            if j==118:data['119_batches_with_draft_and_8192_reserved']=h.largest()
            h.free(q)
        for p in reversed(batches):h.free(p)
        h.free(background)
        assert h.largest()==idle
        for j in range(512):
            draft=h.alloc(11424)
            b=h.alloc(8+97*(1+j%119));h.free(draft)
            q=h.alloc(11424);h.free(q);h.free(b)
            if j%8==0:
                p=h.alloc(4096);h.free(p)
        data['repeated_cycles']=512
    assert not h.live
    data['recovered_max']=h.largest()
    assert data['recovered_max']==idle
    return data

if __name__=='__main__':
    root=Path(__file__).resolve().parents[1]
    result={'method':'Linked Cortex-M4 sys_heap functions, fresh aligned arena, synthetic allocation schedules only','hardware_tested':False}
    for base in ([Path(sys.argv[1])] if len(sys.argv)>1 else [])+[root]:
        release='r'+(base/'source/studio_release.txt').read_text().strip()
        assert release not in result
        result[release]={}
        for role in ['home','work','right','left','joystick','circlepad']:
            result[release][role]=run(base,role,int(release[1:])>=27)
            print(release,role,result[release][role],flush=True)
    (root/'verification/heap-elf.json').write_text(json.dumps(result,indent=2)+'\n')
