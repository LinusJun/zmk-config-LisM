"""Replay actual R26, R27, R28, R29 and R30 update code on a memory-backed external flash.
The board control, timer and NVMC are simulated. The mbedTLS sources, signed
applications, verifier, transfer state machine and authorization handoff are real.
Run in the pinned build container with /deps:ro and /ota:ro from dist/update/ota.
"""
import subprocess,sys,json,struct,re,os
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'source/tools'))
from source_util import function
prior='--from-r26' in sys.argv
r27='--from-r27' in sys.argv
r28='--from-r28' in sys.argv
r29='--from-r29' in sys.argv
assert sum((prior,r27,r28,r29))<=1
# The OTA verifier and flash writer are byte-identical to R27, R28 and R29.
if r27 or r28 or r29:
 import hashlib
 for name in ('self_update.c','issuer.h','ota.h'):
  assert hashlib.sha256((root/'source/src/ota'/name).read_bytes()).hexdigest()=={'self_update.c': 'b4c729f4567be871ae7eaf6d56cea07527d2ae1108882d5e495c9b17898b51d7', 'issuer.h': 'f3c2472e32a2630a4a563dcfabd956bd39ea1f6326655878160518d5d8b366d8', 'ota.h': '3242f28a988787d9fa899c0efd4e79d92a17f9b7e63230ab832721474a3eda81'}[name]
src=root/('tests/fixtures/r26-ota' if prior else 'source/src/ota')
s=(src/'self_update.c').read_text()
v=root/'verification'
lib=Path('/deps/modules/crypto/mbedtls')
p256=lib/'3rdparty/p256-m/p256-m'
code=r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <assert.h>
#include <stdbool.h>
#include "mbedtls/sha256.h"
#include "p256-m.h"
#include "issuer.h"
#define APP_START 0x27000u
#define APP_MAX 0xbd000u
#define STAGING_OFFSET 0
#define PAGE 4096u
#define EXT_SECTOR 4096u
#define MIN(a,b) ((a)<(b)?(a):(b))
#define OTA_PREFIX 10
#define OTA_REPLY 16
#define OTA_MAX 266
#define APPLY_DELAY_MS 1500
#define K_MSEC(x) (x)
static int OTA_ROLE, LISM_WEB_RELEASE, apply_work;
static uint8_t build8[8], digest[32];
#define LISM_WEB_BUILD build8
static uint8_t file[APP_MAX+128],stage[APP_MAX];
#if PRIOR
static uint32_t page_buf[PAGE/4];
#else
static uint32_t packet_buf[64],*page_buf;
static bool deny_page,deny_sched;
static void *page_alloc(size_t n){assert(n==PAGE);return deny_page?NULL:malloc(n);}
#define malloc(n) page_alloc(n)
#endif
static mbedtls_sha256_context hash_ctx;
static void *ext=NULL;
static uint32_t written,stage_size,stage_crc,erased_upto,nonce;
static int committed;
static bool checked;
static int64_t expires,now;
static bool ok=true,power=true;
static unsigned scheduled,erases;
static struct {uint32_t DEVICEID[2];} ficr={{123,321}};
#define NRF_FICR (&ficr)
static int zfu_self_supported(void){return ok?0:-ENOTSUP;}
static int lism_ota_installing(void){return committed;}
static int powered(void){return power;}
static int wired(void){return 0;}
static int zmk_battery_state_of_charge(void){return 75;}
static uint32_t sys_rand32_get(void){static uint32_t x=3;x+=2;return x;}
static int64_t k_uptime_get(void){return now;}
static size_t hex2bin(uint8_t *x,int n,uint8_t *d,int size){assert(n==16&&size==8);memcpy(d,x,8);return 8;}
static uint32_t sys_get_le32(const uint8_t *p){uint32_t x;memcpy(&x,p,4);return x;}
static void sys_put_le32(uint32_t x,uint8_t *p){memcpy(p,&x,4);}
static void atomic_set(int *p,int x){*p=x;}
static void atomic_clear(int *p){*p=0;}
static int k_work_reschedule(int *w,int ms){assert(w==&apply_work && ms==1500);
#if !PRIOR
 if(deny_sched)return -EIO;
#endif
 scheduled++;return 1;}
static int flash_erase(void *dev,uint32_t off,size_t n){
 assert(off%PAGE==0 && n==PAGE && off+n<=APP_MAX);erases++;memset(stage+off,255,n);return 0;
}
static int flash_read(void *dev,uint32_t off,void *buf,size_t n){
 assert(off+n<=APP_MAX);memcpy(buf,stage+off,n);return 0;
}
static int flash_write(void *dev,uint32_t off,const void *buf,size_t n){
 assert(off+n<=APP_MAX && off+n<=erased_upto && off==written);
 for(unsigned i=0;i<n;i++)assert(stage[off+i]==255);
 memcpy(stage+off,buf,n);return 0;
}
static uint32_t crc32_ieee_update(uint32_t x,const uint8_t *p,uint32_t n){
 return ~crc_update(~x,p,n);
}
"""
code=code.replace('static uint32_t crc32_ieee_update',function(s,'crc_update').replace('__ramfunc ','')+'\nstatic uint32_t crc32_ieee_update')
code+=re.search(r'enum ota_op [^;]+;', (src/'ota.h').read_text())[0]+'\n'
for f in ([] if prior else ['acquire_page','release_page'])+['stage_begin','stage_data','stage_check','authorize_header','process']:
    code+=function(s,f)+'\n'
code+=r"""
static uint8_t q[266],out[16];
static int request(int op,uint32_t off,const void *bytes,int n){
 q[0]=OTA_ROLE;q[1]=op;sys_put_le32(off,q+6);
 if(n)memcpy(q+10,bytes,n);
 return process(q,n+10,out);
}
static void trial(char *path,int role){
 FILE *fp=fopen(path,"rb");assert(fp);
 size_t total=fread(file,1,sizeof(file),fp);assert(total>=4224&&feof(fp));fclose(fp);
 OTA_ROLE=role;assert(file[8]==role);LISM_WEB_RELEASE=file[9];memcpy(build8,file+56,8);
 committed=scheduled=erases=0;power=true;ok=true;
 assert(!request(OTA_ID,0,NULL,0)&&!memcmp(out,build8,8));
 assert(!request(OTA_PROBE,0,NULL,0)&&out[0]==role&&out[3]==3);
 sys_put_le32(nonce+1,q+2);assert(request(OTA_BEGIN,0,file,128)==-ESTALE);
 sys_put_le32(nonce,q+2);
 assert(request(OTA_APPLY,0,NULL,0)==-EPERM);
 power=false;assert(request(OTA_BEGIN,0,file,128)==-EAGAIN);power=true;
 ok=false;assert(request(OTA_BEGIN,0,file,128)==-ENOTSUP);ok=true;
 file[8]^=1;assert(request(OTA_BEGIN,0,file,128)==-EPROTONOSUPPORT);file[8]^=1;
 file[64]^=1;assert(request(OTA_BEGIN,0,file,128)==-EACCES);file[64]^=1;
 LISM_WEB_RELEASE++;assert(request(OTA_BEGIN,0,file,128)==-EPERM);LISM_WEB_RELEASE--;
 assert(!request(OTA_BEGIN,0,file,128));
 assert(request(OTA_DATA,0xfffffffc,file+128,256)<0);
 assert(request(OTA_DATA,256,file+384,256)<0);
 assert(!erases);assert(!request(OTA_DATA,0,file+128,256));
 assert(!request(OTA_DATA,0,file+128,256)&&erases==1);
 file[128]^=1;assert(request(OTA_DATA,0,file+128,256)==-EBADMSG);file[128]^=1;
 assert(request(OTA_CHECK,0,NULL,0)<0&&request(OTA_APPLY,0,NULL,0)<0);
 now+=120001;assert(request(OTA_DATA,256,file+384,256)==-ESTALE);
 assert(!request(OTA_PROBE,0,NULL,0));sys_put_le32(nonce,q+2);
 assert(!request(OTA_BEGIN,0,file,128));assert(!request(OTA_ABORT,0,NULL,0));
 assert(request(OTA_DATA,0,file+128,256)==-ESTALE);
 assert(file[9]==30);
#if PRIOR
 static const uint8_t prior_id[8]={0xfe,0xaf,0xcf,0x8c,0x66,0x80,0xab,0xf3};
 LISM_WEB_RELEASE=26;memcpy(build8,prior_id,8);
#elif FROM27
 static const uint8_t prior_id[8]={0x17,0x99,0x3a,0x66,0xbf,0x95,0xef,0x5b};
 LISM_WEB_RELEASE=27;memcpy(build8,prior_id,8);
#elif FROM28
 static const uint8_t prior_id[8]={0x42,0x70,0x7b,0x29,0xa4,0x9e,0x07,0x8b};
 LISM_WEB_RELEASE=28;memcpy(build8,prior_id,8);
#elif FROM29
 static const uint8_t prior_id[8]={0xc8,0x4f,0xb6,0xef,0x05,0xe2,0x4c,0xe5};
 LISM_WEB_RELEASE=29;memcpy(build8,prior_id,8);
#endif
 assert(!request(OTA_PROBE,0,NULL,0));sys_put_le32(nonce,q+2);
 assert(!request(OTA_BEGIN,0,file,128));
 for(unsigned i=0;i<total-128;i+=256){
   assert(!request(OTA_DATA,i,file+128+i,256));
   assert(sys_get_le32(out)==i+256);
 }
 assert(written==total-128 && !memcmp(stage,file+128,written));
 stage[400]^=1;assert(request(OTA_CHECK,0,NULL,0)==-EBADMSG);
 assert(request(OTA_APPLY,0,NULL,0)<0&&!scheduled);stage[400]^=1;
#if !PRIOR
 assert(!page_buf);deny_page=true;
 assert(request(OTA_CHECK,0,NULL,0)==-ENOMEM && !page_buf && !committed);
 deny_page=false;
#endif
 assert(!request(OTA_CHECK,0,NULL,0));
 power=false;assert(request(OTA_APPLY,0,NULL,0)<0&&!scheduled);power=true;
#if !PRIOR
 assert(!page_buf);deny_page=true;
 assert(request(OTA_APPLY,0,NULL,0)==-ENOMEM && !page_buf && !committed);
 deny_page=false;deny_sched=true;
 assert(request(OTA_APPLY,0,NULL,0)==-EIO && !page_buf && !committed);
 deny_sched=false;
#endif
 assert(!request(OTA_APPLY,0,NULL,0)&&scheduled==1);
 assert(request(OTA_PROBE,0,NULL,0)<0&&request(OTA_APPLY,0,NULL,0)<0&&scheduled==1);
#if !PRIOR
 assert(page_buf && !stage_check());
 now+=120001;assert(request(OTA_ABORT,0,NULL,0)==-EBUSY && page_buf && !stage_check());
 release_page(); /* reset boundary */
#endif
 printf("PASS signed R%d -> R30 role %d %u bytes, full transfer + refusal cases\n",PRIOR?26:(FROM27?27:(FROM28?28:(FROM29?29:30))),role,written);
}
int main(int argc,char **argv){assert(argc==7);for(int i=1;i<=6;i++)trial(argv[i],i);}
"""
name='r26-to-r30-host' if prior else 'r27-to-r30-host' if r27 else 'r28-to-r30-host' if r28 else 'r29-to-r30-host' if r29 else 'r30-ota-host'
(v/(name+'.c')).write_text(code)
binary=v/name
subprocess.run(['cc','-DFROM29='+str(int(r29)),'-DFROM28='+str(int(r28)),'-DFROM27='+str(int(r27)),'-DPRIOR='+str(int(prior)),'-O2','-DMBEDTLS_PSA_P256M_DRIVER_ENABLED','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize=undefined,address','-fno-pie','-no-pie',
    '-I'+str(src),'-I'+str(lib/'include'),'-I'+str(lib/'library'),'-I'+str(p256), str(v/(name+'.c')),
    str(p256/'p256-m.c'),str(lib/'library/sha256.c'),str(lib/'library/platform_util.c'),'-o',str(binary)],check=True)
if '--compile-only' not in sys.argv:
    roles=['home','work','right','left','joystick','circlepad']
    paths=[]
    for role in roles:
        meta=json.loads((root/'artifacts'/(role+'-build.json')).read_text())
        name=role+'-r'+(root/'source/studio_release.txt').read_text().strip()+'-'+meta['source_sha256'][:16]+'.lismota'
        paths.append(str(Path('/ota')/name))
    subprocess.run([str(binary),*paths],check=True)
