/* SPDX-License-Identifier: MIT */
#include "chord.h"
#include <string.h>

static void flush(struct lism_mode_chord *c) {
    for (unsigned n=0;n<2;n++) {
        unsigned i=(c->first+n)%2;
        if (c->down[i] && !c->forwarded[i] && !c->suppress[i]) {
            c->forwarded[i]=true;c->emit(c->context,39+i,true,c->pressed[i]);
        }
    }
    c->paired=false;
}
static void finish(struct lism_mode_chord *c) {
    if (c->down[0] || c->down[1] || c->selector_down) return;
    if(c->armed && !c->selection)return; /* release chord, then select within 5 s */
    uint8_t selection=c->selection;
    c->paired=c->armed=false;c->selection=0;
    c->suppress[0]=c->suppress[1]=false;
    if (selection)c->request(c->context,selection-1);
}
void lism_mode_chord_init(struct lism_mode_chord *c,
    void (*emit)(void *,uint32_t,bool,int64_t),void (*request)(void *,uint8_t),void *context) {
    memset(c,0,sizeof(*c));c->emit=emit;c->request=request;c->context=context;
}
void lism_mode_chord_tick(struct lism_mode_chord *c,int64_t now) {
    if (c->paired && !c->armed && now-c->paired_at>=1200) {
        c->armed=true;c->armed_at=now;c->suppress[0]=c->suppress[1]=true;
    } else if (!c->paired && !c->armed) {
        for(unsigned i=0;i<2;i++)
            if(c->down[i] && !c->forwarded[i] && now-c->pressed[i]>=80) {flush(c);break;}
    }
    if(c->armed && !c->selection && now-c->armed_at>=5000) {
        c->armed=false;c->paired=false;
    }
    finish(c);
}
int64_t lism_mode_chord_deadline(const struct lism_mode_chord *c) {
    if(c->armed && !c->selection)return c->armed_at+5000;
    if(c->paired && !c->armed)return c->paired_at+1200;
    for(unsigned i=0;i<2;i++)
        if(c->down[i] && !c->forwarded[i] && !c->suppress[i])return c->pressed[i]+80;
    return -1;
}
void lism_mode_chord_event(struct lism_mode_chord *c,uint32_t p,bool pressed,int64_t now) {
    lism_mode_chord_tick(c,now);
    if(p>=39 && p<=40) {
        unsigned i=p-39,other=1-i;
        if(c->down[i]==pressed)return;
        if(pressed) {
            /* A real re-press during partial release is not a clean tap. */
            if(!c->down[other])c->first=i;
            c->down[i]=true;c->pressed[i]=now;
            if(c->down[other] && !c->forwarded[other] && !c->suppress[other] &&
               now-c->pressed[other]<80) {c->paired=true;c->paired_at=now;}
            else if(c->forwarded[other])flush(c);
        } else {
            /* Nothing has been forwarded for a clean paired tap. Consume both
             * anchor edges, and connect only after both have been released.
             * A long hold has already armed the old selector in tick(). */
            /* A short paired tap is ordinary typing/Game input. Only an
             * explicit long hold plus a selector can change the route. */
            if(!c->armed && !c->suppress[i])flush(c);
            c->down[i]=false;
            if(c->forwarded[i]) {c->emit(c->context,p,false,now);c->forwarded[i]=false;}
            finish(c);
        }
        return;
    }
    if(p<128) {
        if(pressed)c->other_down[p/8]|=(uint8_t)(1u<<(p%8));
        else c->other_down[p/8]&=(uint8_t)~(1u<<(p%8));
    }
    /* A third key between the two releases is not a standalone connect tap.
     * Do not surprise-switch while typing a larger key combination. */
    /* H/J choose receiver 1/2, K opens a 60-second enrollment window.
     * They are intercepted only inside the existing armed mode selector. */
    int selector=(p>=5 && p<=9)?(int)p-5:(p>=15 && p<=17)?(int)p-10:-1;
    if(selector>=0) {
        uint8_t bit=1u<<selector;
        if(!pressed && (c->selector_down&bit)) {c->selector_down&=~bit;finish(c);return;}
        if(pressed && c->armed) {
            if(!c->selection)c->selection=selector+1;
            c->selector_down|=bit;return;
        }
    }
    if(c->armed && !c->selection) {c->armed=false;c->paired=false;}
    if(!c->armed)flush(c);
    c->emit(c->context,p,pressed,now);
}

void lism_mode_chord_route_event(struct lism_mode_chord *c,uint32_t p,bool pressed,
                               int64_t now,bool allow_begin) {
    /* A delayed timer must not let expired ownership start a new chord in
     * Game or on a newly connected receiver. Refresh before eligibility. */
    lism_mode_chord_tick(c,now);
    uint8_t bit=(p>=39 && p<=40)?(uint8_t)(1u<<(p-39)):0;
    /* An ordinary press must retain its ordinary release if the receiver
     * disappears or the active layer changes while that key is held. */
    if(bit && (c->bypass_anchors&bit)) {
        if(!pressed) {
            c->bypass_anchors&=(uint8_t)~bit;
            c->emit(c->context,p,false,now);
        }
        return;
    }
    bool owned=c->down[0] || c->down[1] || c->paired || c->armed || c->selector_down;
    if(owned || (bit && pressed && allow_begin && !c->bypass_anchors)) {
        lism_mode_chord_event(c,p,pressed,now);
        return;
    }
    if(bit) {
        if(!pressed)return; /* No matching press was accepted by this route. */
        c->bypass_anchors|=bit;
    }
    c->emit(c->context,p,pressed,now);
}
