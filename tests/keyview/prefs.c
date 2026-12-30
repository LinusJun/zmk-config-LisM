/* Pinned Zephyr settings API at the flash boundary; execute the production handler. */
#include <assert.h>
#include <stdio.h>
#include "ble_route/keyview.c"
static uint8_t flash,out[4],stored_palette;
static int writes,fault;
static size_t size;
static int settings_save_one(const char *path,const void *data,size_t n){
    assert((!strcmp(path,"lism_view/v1")||!strcmp(path,"lism_view/palette"))&&n==1);
    if(fault)return -EIO;
    writes++;if(!strcmp(path,"lism_view/v1"))flash=*(const uint8_t*)data;else stored_palette=*(const uint8_t*)data;return 0;
}
static int read_mock(void *arg,void *dst,size_t n){
    assert(n==1);if(fault)return -EIO;
    *(uint8_t*)dst=*(uint8_t*)arg;return 1;
}
static int cmd(unsigned op,uint32_t v,uint32_t prev){
    size=0;int ret=lism_view_command(op,v,prev,out,&size);
    if(ret)assert(size==0);
    else if(op==21||op==22)assert(size==4 && out[0]==1 && out[1]==1 && out[2]==lism_view_vivid() && !out[3]);
    else assert(size==4 && out[0]==1 && out[1]==3 && out[2]==lism_view_flags() && out[3]==0);
    return ret;
}
int main(void){
    assert(lism_view_flags()==KV_ENABLED && !cmd(19,0,0) && out[2]==1 && !writes);
    assert(!cmd(20,0,1) && !flash);
    atomic_set(&preferences,KV_ENABLED);
    assert(!handler("v1",1,read_mock,&flash) && !lism_view_flags());
    assert(!cmd(20,3,0) && flash==3);
    atomic_set(&preferences,KV_ENABLED);
    assert(!handler("v1",1,read_mock,&flash) && lism_view_flags()==3);
    puts("PASS live by default, no boot writes, saved bars and wide-ball preference on restart");
    for(unsigned a=0;a<=3;a++)for(unsigned b=0;b<=3;b++){
        flash=a;assert(!handler("v1",1,read_mock,&flash));
        int before=writes;
        assert(!cmd(20,b,a)&&flash==b&&writes==before+(b!=a));
        assert(!cmd(20,b,b)&&writes==before+(b!=a));
        atomic_set(&preferences,0);assert(!handler("v1",1,read_mock,&flash)&&lism_view_flags()==b);
        assert(cmd(20,a,b^1)==-ESTALE);
        fault=1;assert(cmd(20,b^1,b)==-EIO&&lism_view_flags()==b&&flash==b);fault=0;
    }
    for(unsigned n=4;n<=255;n++){
        flash=n;
        assert(!handler("v1",1,read_mock,&flash)&&lism_view_flags()==KV_ENABLED);
        assert(cmd(20,n,0)==-EINVAL && cmd(20,0,n)==-EINVAL);
    }
    assert(cmd(20,0x100,0)==-EINVAL&&cmd(20,0,0x80000000)==-EINVAL);
    assert(handler("v2",1,read_mock,&flash)==-ENOENT);
    assert(!handler("v1",0,read_mock,&flash)&&lism_view_flags()==KV_ENABLED);
    fault=1;assert(!handler("v1",1,read_mock,&flash)&&lism_view_flags()==KV_ENABLED);
    fault=0;
    assert(!cmd(21,0,0)&&out[2]==1);
    for(unsigned v=0;v<=3;v++){
        flash=v;assert(!handler("v1",1,read_mock,&flash));
        for(unsigned k=0;k<2;k++){
            stored_palette=k;int prior=writes;
            assert(!handler("palette",1,read_mock,&stored_palette));
            assert(!cmd(21,0,0)&&out[2]==k&&writes==prior);
            assert(!cmd(22,k,k)&&writes==prior);
            assert(!cmd(22,!k,k)&&writes==prior+1&&stored_palette==!k);
            assert(cmd(22,k,k)==-ESTALE && cmd(22,2,!k)==-EINVAL);
            assert(cmd(21,0,1)==-EINVAL&&cmd(21,1,0)==-EINVAL);
            fault=1;assert(cmd(22,k,!k)==-EIO && lism_view_vivid()==!k);fault=0;
            atomic_set(&palette,k);
            assert(!handler("palette",1,read_mock,&stored_palette)&&lism_view_vivid()==!k);
            assert(!cmd(19,0,0)&&out[2]==v&&flash==v);
            assert(!cmd(20,v^1,v)&&lism_view_vivid()==!k);
            assert(!cmd(20,v,v^1)&&lism_view_vivid()==!k);
        }
    }
    for(unsigned i=2;i<=255;i++){
        stored_palette=i;
        assert(!handler("palette",1,read_mock,&stored_palette)&&lism_view_vivid());
        assert(cmd(22,i,0)==-EINVAL && cmd(22,0,i)==-EINVAL);
    }
    assert(!handler("palette",0,read_mock,&stored_palette)&&lism_view_vivid());
    fault=1;assert(!handler("palette",1,read_mock,&stored_palette)&&lism_view_vivid());fault=0;
    puts("PASS palette default, all views, two themes, restore, no rewrite, stale, fault and corrupted record");
    puts("PASS independent preferences: 16 transitions, reboot, no repeated flash write, stale, failed write, corrupted/unknown keys");
}
