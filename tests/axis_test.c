/* Exercise exactly the scaling implementation included by config.c. */
#include "../source/src/studio/axis.h"
#include <assert.h>
#include <stdio.h>
static int32_t pack(int x,int y){return (int32_t)(((uint32_t)(uint16_t)x<<16)|(uint16_t)y);}
static int x(int32_t p){return (int16_t)((uint32_t)p>>16);}
static int y(int32_t p){return (int16_t)p;}
int main(void){
    struct lism_pointer_state p={0};
    for(int sign=-1;sign<=1;sign+=2){
        int X=0,Y=0;
        for(int i=0;i<100;i++){
            int32_t r=lism_scale_frame(&p,pack(sign,sign),1,1,183,100);
            X+=x(r);Y+=y(r);
        }
        assert(X==100*sign && Y==183*sign);
    }
    for(int i=-32768;i<32768;i++){
        int32_t in=pack(i,-i-1);
        assert(in==lism_scale_frame(&p,in,1,1,1,1));
    }
    assert(lism_scale_frame(&p,pack(32767,-32768),1000,1,1000,1)==pack(32767,-32768));
    assert(lism_scale_frame(&p,pack(-32768,32767),1000,1,1000,1)==pack(-32768,32767));
    assert(lism_scale_frame(&p,pack(1,1),1,2,1,3)==0);
    assert(lism_scale_frame(&p,pack(1,1),1,2,1,3)==pack(1,0));
    assert(lism_scale_frame(&p,pack(0,1),1,2,1,3)==pack(0,1));
    assert(lism_scale_frame(&p,pack(0,1),1,2,183,100)==pack(0,1));
    assert(lism_scale_frame(&p,pack(0,-1),1,2,183,100)==pack(0,-1));
    assert(lism_scale_frame(&p,pack(-1,0),1,2,1,1)==0);
    assert(lism_scale_frame(&p,pack(1,0),1,3,1,1)==0);
    assert(p.x.residue==1 && p.y.residue==0);
    puts("PASS X/Y: 65536 signed neutral frames, +100/+183 and -100/-183, fraction, sign, ratio reset, saturation");
}
