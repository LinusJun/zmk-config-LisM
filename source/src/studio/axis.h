/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <limits.h>
/* Input is a signed pair packed by zip_xyz. Keep the fractional part in
 * the numerator's units. Never share it across axes or configurations. */
struct lism_axis {
    int32_t residue;
    uint16_t n,d;
};
struct lism_pointer_state {struct lism_axis x,y;};
static inline int16_t lism_axis_step(struct lism_axis *a,int16_t v,uint16_t n,uint16_t d){
    if(n!=a->n || d!=a->d){a->n=n;a->d=d;a->residue=0;}
    if(!d || !n)return v;
    int32_t total=(int32_t)v*n+a->residue;
    int32_t scaled=total/d;
    if(scaled>INT16_MAX){a->residue=0;return INT16_MAX;}
    if(scaled<INT16_MIN){a->residue=0;return INT16_MIN;}
    a->residue=total-scaled*d;
    return (int16_t)scaled;
}
static inline int32_t lism_scale_frame(struct lism_pointer_state *p,int32_t frame,
                                       uint16_t xn,uint16_t xd,uint16_t yn,uint16_t yd){
    uint32_t packed=(uint32_t)frame;
    int16_t x=lism_axis_step(&p->x,(int16_t)(packed>>16),xn,xd);
    int16_t y=lism_axis_step(&p->y,(int16_t)packed,yn,yd);
    return (int32_t)(((uint32_t)(uint16_t)x<<16)|(uint16_t)y);
}
