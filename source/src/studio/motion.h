/* SPDX-License-Identifier: MIT
 * The existing model and NVS keymap bytes are deliberately unchanged.
 * One packed pair is processed by the owner (Home, Work or direct Right).
 * Called with the same single-core irq lock as lism_scale_frame. */
#pragma once
#include "straighten.h"
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>

#define MOTION_CAP 80
#define MOTION_BURST 48
#define MOTION_SLICE_MS 12
#define MOTION_LEASE_MS 3000
struct motion_sample { int16_t x,y; uint8_t dt; } __attribute__((packed));
_Static_assert(sizeof(struct motion_sample)==5,"motion wire size");
struct motion_capture {
    struct motion_sample q[MOTION_CAP];
    uint32_t id,epoch,heartbeat,started,last;
    uint8_t first,count;
    bool overflow;
};
struct motion_state {
    struct straighten_state curve;
    int32_t rx,ry;
    int16_t cosine,sine;
    uint32_t word;
    struct motion_capture tap;
};
static struct motion_state motion;
static const uint16_t motion_sin_q14[91]={0,286,572,857,1143,1428,1713,1997,2280,2563,2845,3126,3406,3686,3964,4240,4516,4790,5063,5334,5604,5872,6138,6402,6664,6924,7182,7438,7692,7943,8192,8438,8682,8923,9162,9397,9630,9860,10087,10311,10531,10749,10963,11174,11381,11585,11786,11982,12176,12365,12551,12733,12911,13085,13255,13421,13583,13741,13894,14044,14189,14330,14466,14598,14726,14849,14968,15082,15191,15296,15396,15491,15582,15668,15749,15826,15897,15964,16026,16083,16135,16182,16225,16262,16294,16322,16344,16362,16374,16382,16384};
static inline int motion_sin(int a) {
    int mag=a<0?-a:a;
    int n=motion_sin_q14[mag<=90?mag:180-mag];
    return a<0?-n:n;
}
static inline bool motion_valid(uint32_t value){
    int a=(int16_t)value;unsigned level=value>>16;
    return a>=-180 && a<=180 && (level==0 || level==40 || level==60 || level==80);
}
static inline void motion_clear(void){
    motion.rx=motion.ry=0;
    motion.curve=(struct straighten_state){0};
    motion.tap.id=0;
}
static inline void motion_apply(uint32_t value){
    const int angle=(int16_t)value, mag=angle<0?-angle:angle;
    motion_clear();
    motion.cosine=motion_sin(90-mag);
    motion.sine=motion_sin(angle);
    motion.word=value;
}
static inline int16_t motion_integer(int32_t n,int32_t *rem){
    int v=n/16384;
    if(v>INT16_MAX || v<INT16_MIN){*rem=0;return v>0?INT16_MAX:INT16_MIN;}
    *rem=n-v*16384;
    return (int16_t)v;
}
static inline bool motion_current(struct motion_capture *t,uint32_t ms,uint32_t epoch){
    if(!t->id)return false;
    if(epoch!=t->epoch || ms-t->heartbeat>=MOTION_LEASE_MS || ms-t->started>=120000){
        t->id=0;return false;
    }
    return true;
}
/* Sampling taps the post-gain pair before rotation/straightening. Ordinary HID
 * reports never wait for the client. Coalesce for the read-only preview only. */
static inline void motion_sample_pair(struct motion_capture *t,uint32_t ms,int x,int y){
    if((!x && !y) || t->overflow)return;
    unsigned delta=ms-t->last;
    if(t->count && delta<MOTION_SLICE_MS){
        struct motion_sample *last=&t->q[(t->first+t->count-1)%MOTION_CAP];
        int xx=last->x+x, yy=last->y+y;
        if(xx>=INT16_MIN && xx<=INT16_MAX && yy>=INT16_MIN && yy<=INT16_MAX){
            last->x=xx;last->y=yy;return;
        }
    }
    if(t->count==MOTION_CAP){t->overflow=true;return;}
    t->q[(t->first+t->count)%MOTION_CAP]=(struct motion_sample){x,y,delta>255?255:delta};
    t->count++;t->last=ms;
}
/* Both axes are inverted together by zip_xy_transform downstream, so the
 * clockwise rotation commutes with this final inversion. No trig at runtime. */
static inline int32_t motion_frame(int32_t frame,int64_t now,uint32_t epoch){
    int x=(int16_t)((uint32_t)frame>>16),y=(int16_t)frame;
    if(motion_current(&motion.tap,(uint32_t)now,epoch))
        motion_sample_pair(&motion.tap,(uint32_t)now,x,y);
    if(!motion.word)return frame;
    if(now-motion.curve.last_ms>=200)motion.rx=motion.ry=0;
    if((int16_t)motion.word){
        int32_t a=x*motion.cosine-y*motion.sine+motion.rx;
        int32_t b=x*motion.sine+y*motion.cosine+motion.ry;
        x=motion_integer(a,&motion.rx);y=motion_integer(b,&motion.ry);
    }
    if(motion.word>>16){
        const struct straighten_params params={motion.word>>16,33,58,40,200};
        /* X and Y arrive in one packet. Include current Y before estimating slope. */
        straighten_y(&params,&motion.curve,y,now);
        x=straighten_x(&params,&motion.curve,x,now);
    }else motion.curve.last_ms=now;
    return (int32_t)(((uint32_t)(uint16_t)x<<16)|(uint16_t)y);
}
/* 25=start phase, 26=poll, 27=stop. Nonzero token and epoch bind a run.
 * Header is 8 bytes followed by at most 240 bytes of little-endian records. */
static int motion_poll(unsigned op,uint32_t value,uint32_t token,uint32_t ms,uint32_t epoch,
                       uint8_t *out,size_t *length){
    struct motion_capture *t=&motion.tap;
    if(!token || (op!=25 && value) || op<25 || op>27)return -EINVAL;
    bool live=motion_current(t,ms,epoch);
    if(op==25){
        if(value!=motion.word)return -ESTALE;
        if(live && t->id!=token)return -EBUSY;
        t->first=t->count=0;t->overflow=false;t->id=token;
        t->started=t->heartbeat=t->last=ms;t->epoch=epoch;
    }else if(!live || token!=t->id)return -ESTALE;
    unsigned count=0;
    if(op==27)t->id=0;
    if(op==26){
        if(t->overflow){t->id=0;return -EOVERFLOW;}
        t->heartbeat=ms;
        count=t->count>MOTION_BURST?MOTION_BURST:t->count;
        unsigned part=count;
        if(t->first+part>MOTION_CAP)part=MOTION_CAP-t->first;
        memcpy(out+8,&t->q[t->first],part*5);
        if(count>part)memcpy(out+8+part*5,t->q,(count-part)*5);
        t->first=(t->first+count)%MOTION_CAP;t->count-=count;
    }
    out[0]=1;out[1]=count;out[2]=op==26?t->count:0;out[3]=0;
    memcpy(out+4,&token,4);*length=8+5*count;
    return 0;
}
