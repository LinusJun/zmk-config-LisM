"""Compile generated production ring/epoch logic; inject resets at irq entry."""
from pathlib import Path
import sys,subprocess
r=Path(__file__).resolve().parents[1];sys.path.insert(0,str(r/'source/tools'))
from source_util import function
s=(r/'workspace/plus-build-home/modules/zmk-config-LisM/ble-generated/studio_rpc.c').read_text()
pre=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stddef.h>
#define K_FOREVER -1
#define FRAMING_STATE_EOF 2
typedef struct {size_t bytes_left;} pb_istream_t;
struct ring_buf {uint8_t b[1024];size_t n;};
static struct ring_buf rpc_rx_buf,rpc_tx_buf;
static uint32_t epoch=1,decode_epoch=1;
static unsigned depth;
static bool reset_at_lock;
static int rpc_rx_sem,studio_notifications,purges;
static int rpc_framing_state;
static unsigned irq_lock(void){if(!depth&&reset_at_lock){reset_at_lock=false;epoch++;rpc_rx_buf.n=1;rpc_rx_buf.b[0]=99;}return depth++;}
static void irq_unlock(unsigned k){assert(depth==k+1);depth=k;}
static uint32_t lism_studio_transport_epoch(void){return epoch;}
static void lism_studio_transport_changed(void){epoch++;}
static void ring_buf_reset(struct ring_buf*r){assert(depth);r->n=0;}
static size_t ring_buf_space_get(struct ring_buf*r){return sizeof(r->b)-r->n;}
static size_t ring_buf_put(struct ring_buf*r,const void*p,size_t n){assert(depth&&n<=ring_buf_space_get(r));memcpy(r->b+r->n,p,n);r->n+=n;return n;}
static size_t ring_buf_get(struct ring_buf*r,void*p,size_t n){assert(depth);if(n>r->n)n=r->n;memcpy(p,r->b,n);memmove(r->b,r->b+n,r->n-n);r->n-=n;return n;}
static void k_msgq_purge(int*q){(void)q;assert(depth);purges++;}
static void k_sem_give(int*s){(*s)++;}
static void k_sem_take(int*s,int t){(void)s;(void)t;assert(!"unexpected wait");}
static void zmk_rpc_rx_notify(void){k_sem_give(&rpc_rx_sem);}
static bool studio_framing_process_byte(int*s,uint8_t b){(void)s;(void)b;return true;}
'''
funcs='\n'.join(function(s,n) for n in ['lism_rpc_receive','lism_rpc_session_reset','lism_rpc_reset_if_epoch','rpc_read_cb'])
main=r'''
int main(void){
 uint8_t byte=7,out=0;pb_istream_t stream={1024};
 assert(!lism_rpc_receive(&byte,1,epoch));assert(rpc_rx_buf.n==1);
 decode_epoch=epoch;reset_at_lock=true;
 assert(!rpc_read_cb(&stream,&out,1));assert(rpc_rx_buf.n==1&&rpc_rx_buf.b[0]==99);
 uint32_t old=epoch;reset_at_lock=true;
 assert(lism_rpc_receive(&byte,1,old)==-ESTALE);assert(rpc_rx_buf.n==1&&rpc_rx_buf.b[0]==99);
 assert(!lism_rpc_reset_if_epoch(old));assert(rpc_rx_buf.n==1&&!purges);
 decode_epoch=epoch;stream.bytes_left=1024;assert(rpc_read_cb(&stream,&out,1)&&out==99);
 assert(lism_rpc_reset_if_epoch(epoch));assert(!rpc_rx_buf.n&&purges==1);
 uint8_t full[1024]={0};assert(!lism_rpc_receive(full,sizeof(full),epoch));assert(lism_rpc_receive(&byte,1,epoch)==-ENOBUFS&&rpc_rx_buf.n==1024);
 assert(!depth);puts("PASS generated transport: reset at RX lock, stale producer/reset, intact new session, full-ring refusal");
}
'''
p=r/'verification/transport_test.c';p.write_text(pre+funcs+main);out=r/'verification/transport_test'
subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p),'-o',str(out)],check=True)
subprocess.run([str(out)],check=True)
