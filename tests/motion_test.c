#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "motion.h"

static int32_t xy(int x,int y){return (int32_t)((uint32_t)(uint16_t)x<<16|(uint16_t)y);}
static int X(int32_t v){return (int16_t)((uint32_t)v>>16);}
static int Y(int32_t v){return (int16_t)v;}
static uint8_t data[256];
static size_t n;
static int ctl(int op,unsigned token,unsigned ms){
    return motion_poll(op,op==25?motion.word:0,token,ms,1,data,&n);
}
int main(void) {
    assert(!motion_valid(181)&&!motion_valid((uint16_t)-181)&&!motion_valid(0x1000000)&&!motion_valid(50<<16));
    for(unsigned l=0;l<4;l++){
        const int strength=(int[]){0,40,60,80}[l];
        assert(motion_valid(strength<<16));motion_apply(strength<<16);
        assert(motion_frame(xy(10,100),0,1)==xy(10-strength/10,100));
        assert(motion_frame(xy(10,-10),200,1)==xy(10,-10));
        assert(motion_frame(xy(-30,0),400,1)==xy(-30,0));
        int sum=0;for(int i=0;i<100;i++)sum+=X(motion_frame(xy(-1,8),600+i*5,1));
        assert(sum==strength-100);
        for(int i=0;i<3000;i++)assert(Y(motion_frame(xy(1024,INT16_MIN),1200,1))==INT16_MIN);
    }
    motion_apply(90);assert(motion_frame(xy(-9,11),0,1)==xy(-11,-9));
    motion_apply((uint16_t)-90);assert(motion_frame(xy(6,17),0,1)==xy(17,-6));
    motion_apply(180);assert(motion_frame(xy(7,8),0,1)==xy(-7,-8));
    for(int a=-180;a<=180;a++){
        motion_apply((uint16_t)a);
        int x=0,y=0;for(int i=0;i<1000;i++){
            int32_t p=motion_frame(xy(1,0),i,1);x+=X(p);y+=Y(p);
        }
        assert(abs(x*x+y*y-1000000)<3000);
        motion_frame(xy(INT16_MIN,INT16_MAX),2000,1);
    }
    motion_apply(0);
    assert(ctl(25,0,1)==-EINVAL);
    assert(!ctl(25,42,2)&&n==8&&data[4]==42);
    assert(ctl(25,2,3)==-EBUSY&&ctl(26,2,4)==-ESTALE);
    assert(motion_frame(xy(-9,11),8,1)==xy(-9,11));motion_frame(xy(4,14),10,1);
    assert(!ctl(26,42,120)&&n==13&&data[1]==1&&data[8]==251&&data[9]==255&&data[10]==25);
    assert(!ctl(25,42,130));
    for(int i=0;i<80;i++)motion_frame(xy(i,-1),130+i*14,1);
    assert(!ctl(26,42,1300)&&n==248&&data[1]==48&&data[2]==32);
    for(int i=0;i<48;i++)motion_frame(xy(i+80,-1),1300+i*14,1);
    assert(!ctl(26,42,2000)&&data[8]==48&&data[8+47*5]==95);
    assert(!ctl(26,42,2010)&&n==168&&data[8]==96&&data[8+31*5]==127);
    for(int i=0;i<81;i++)motion_frame(xy(0,5),2110+i*14,1);
    assert(ctl(26,42,3400)==-EOVERFLOW&&!motion.tap.id);
    assert(!ctl(25,43,3600));motion_frame(xy(14,2),3700,2);assert(!motion.tap.id);
    assert(!ctl(25,44,UINT32_MAX-10));assert(!ctl(26,44,15));assert(ctl(26,44,3015)==-ESTALE);
    assert(!ctl(25,45,4000));assert(!ctl(27,45,4040)&&!motion.tap.id);
    puts("PASS motion all strengths, ±180 degrees, fractional carry, overflow, stale sessions, ring wrap, 3s expiry");
}
