"""Execute the production RAM copier against simulated NVMC and QSPI.
Only finished flash operations are fault injection boundaries. Physical loss
during an individual erase/write and bootloader behaviour require a board.
"""
from pathlib import Path
import sys,subprocess,re,json
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'source/tools'))
from source_util import function
v=root/'verification'
s=(root/'source/src/ota/self_update.c').read_text()
code=r"""
#include <stdint.h>
#include <setjmp.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define __ramfunc
#define PAGE 4096u
#define MAX 0xbd000u
#define APP_START ((uintptr_t)(&internal[PAGE]))
#define MIN(x,y) ((x)<(y)?(x):(y))
#define DFU_MAGIC_SKIP 0x6d
#define __DSB() ((void)0)
#define NVMC_CONFIG_WEN_Wen 1
#define NVMC_CONFIG_WEN_Ren 0
static struct {int ICACHECNF,CONFIG;} a;
static struct {int ENABLE,EVENTS_READY,TASKS_ACTIVATE;} b;
#define NRF_NVMC (&a)
#define NRF_QSPI (&b)
static uint8_t internal[MAX+2*PAGE] __attribute__((aligned(8)));
static uint8_t staged[MAX];
static uint32_t *page_buf;
static jmp_buf env;
static int fault,op,fail;
static void feed_wdt(void){}
static bool qspi_wait(void){return true;}
static bool ext_read(uint32_t off){
    assert(off+PAGE<=MAX);memcpy(page_buf,staged+off,PAGE);
    if(fault==1&&off==0)page_buf[30]^=1;
    return !(fault==2&&op&&off==PAGE);
}
static void nvmc_wait(void){}
static void reset_now(int mode){longjmp(env,mode?3:2);}
static void checkpoint(void){
    if(++op==fail)longjmp(env,1);
}
static void page_erase(uintptr_t addr){
    assert(addr>=APP_START&&addr+PAGE<=APP_START+MAX);
    memset((void*)addr,255,PAGE);checkpoint();
}
static void page_write(uintptr_t addr){
    assert(addr>=APP_START&&addr+PAGE<=APP_START+MAX);
    unsigned skip=addr==APP_START?4:0;
    memcpy((uint8_t*)addr+skip,((uint8_t*)page_buf)+skip,PAGE-skip);
    if((fault==3&&addr==APP_START+PAGE)||(fault==4&&addr==APP_START))((uint8_t*)addr)[100]^=1;
    checkpoint();
}
"""
code+=function(s,'crc_update')+'\n'+function(s,'copy_and_reset')+r"""
static void run(unsigned n,int scenario,int boundary) {
    fault=scenario;fail=boundary;op=0;
    memset(internal,0x25,sizeof(internal));uint32_t crc=~crc_update(~0u,staged,n);
    int state=setjmp(env);if(!state){copy_and_reset(n,crc);assert(0);}
    for(unsigned i=0;i<PAGE;i++){
        assert(internal[i]==0x25&&internal[PAGE+MAX+i]==0x25);
    }
    if(!scenario&&!boundary){assert(state==3);assert(!memcmp((void*)APP_START,staged,n));}
    else if(scenario==1){assert(state==2 && !op);for(unsigned i=0;i<MAX;i++)assert(internal[PAGE+i]==0x25);}
    else {assert(state!=3);assert(*(uint32_t*)APP_START==UINT32_MAX);}
}
int main(void) {
    page_buf=malloc(PAGE);assert(page_buf&& !((uintptr_t)page_buf&3));
    for(unsigned i=0;i<MAX;i++)staged[i]=(uint8_t)(i*29+i/128);
    const unsigned n=PAGE*3+256;
    run(n,0,0);int steps=op;
    for(int i=1;i<=steps;i++)run(n,0,i);
    for(int i=1;i<=4;i++)run(n,i,0);
    run(PAGE,0,0);run(MAX,0,0);free(page_buf);
    printf("PASS RAM copy: %d completed erase/page boundaries, initial CRC, mid-read, body mismatch, vector mismatch, min/max bounds\n",steps);
}
"""
(v/'ota-copy.c').write_text(code)
subprocess.run(['cc','-std=c11','-fsanitize=address,undefined','-fno-pie','-no-pie','-O2',str(v/'ota-copy.c'),'-o',str(v/'ota-copy')],check=True)
subprocess.run([str(v/'ota-copy')],check=True)
obj='/opt/zephyr-sdk-0.16.9/arm-zephyr-eabi/bin/arm-zephyr-eabi-objdump'
summary={}
for role in ['home','work','right','left','joystick','circlepad']:
    path=root/'workspace'/('plus-build-'+role)/'zephyr'
    listing=subprocess.check_output([obj,'-d','-j','.ramfunc',str(path/'zmk.elf')],text=True)
    assert '<copy_and_reset>' in listing
    assert 'blx' not in listing
    branches=re.findall(r'\sbl(?:\.w)?\s+([a-f0-9]+)\s+<',listing)
    assert branches and all(0x20000000<=int(a,16)<0x20040000 for a in branches)
    symbols=(path/'zmk.map').read_text()
    for name in ['mbedtls_sha256','p256_ecdsa_verify','lism_ota_local']:
        assert re.search(r'\s0x0+[1-9a-f]\w+\s+'+name+r'\n',symbols)
    used=int(re.search(r'RAM:\s+(\d+) B', (root/'workspace'/(role+'-build.log')).read_text())[1])
    config=(root/'artifacts'/(role+'.config')).read_text()
    assert all(x in config for x in ['CONFIG_NORDIC_QSPI_NOR=y','CONFIG_MBEDTLS_PSA_P256M_DRIVER_ENABLED=y','CONFIG_FLASH_LOAD_SIZE=0xbd000','CONFIG_BT_GATT_SERVICE_CHANGED=y'])
    summary[role]={'ram_used':used,'ram_free':262144-used,'ram_calls':len(branches)}
    print('PASS',role,summary[role])
(v/'r12-elf.json').write_text(json.dumps(summary,indent=2)+'\n')
