/* SPDX-License-Identifier: MIT */
#include "model.h"
#include <errno.h>
#include <string.h>

static bool terminated(const char *text, size_t cap) { return memchr(text,0,cap)!=NULL; }
static bool binding_valid(const struct lism_model *m,const struct lism_model_binding *b) {
    return b->name<m->names_count && b->reserved==0;
}
/* Shared immutable defaults for boot, migration and the timings RPC. The
 * wire ABI is unchanged. All bytes after this prefix are zero by default. */
static const struct stock_params {
    uint8_t modules[4];
    uint16_t pointer_numerator,pointer_denominator,scroll_divisor;
    uint8_t snap_enabled,swap_xy;
    uint32_t reserved3[4];
    struct lism_extra extra;
    uint16_t pointer_y_numerator,pointer_y_denominator;
} stock_params = {
    .modules={1,1,0,0}, .pointer_numerator=1,.pointer_denominator=1,
    .scroll_divisor=16,.snap_enabled=1,.pointer_y_numerator=1,.pointer_y_denominator=1,
    .extra={.idle_seconds=300,.sleep_minutes=120,.led_percent=100,
            .led_color=7,.brightness=90,.dim_percent=15,
            .slots={{.interval=30},{.interval=30},{.interval=30},{.interval=30},
                    {.interval=200},{.interval=200},{.interval=200},{.interval=200}}}
};
#define PARAM_START offsetof(struct lism_model,modules)
#define CHECK_FIELD(x) _Static_assert(offsetof(struct lism_model,x)==PARAM_START+offsetof(struct stock_params,x),#x)
CHECK_FIELD(modules);CHECK_FIELD(pointer_numerator);CHECK_FIELD(pointer_denominator);
CHECK_FIELD(scroll_divisor);CHECK_FIELD(snap_enabled);CHECK_FIELD(swap_xy);
CHECK_FIELD(reserved3);CHECK_FIELD(extra);CHECK_FIELD(pointer_y_numerator);CHECK_FIELD(pointer_y_denominator);
#undef CHECK_FIELD
_Static_assert(PARAM_START+sizeof(stock_params)==LISM_R25_BYTES,"stock suffix ABI");
_Static_assert(PARAM_START==offsetof(struct lism_model,holdtap)+2*sizeof(struct lism_model_holdtap),"holdtap ABI");

int lism_model_stock_read(unsigned role,const struct lism_model_holdtap holdtap[2],
                          size_t offset,void *out,size_t n) {
    const size_t first=offsetof(struct lism_model,holdtap);
    if(!out || !holdtap || offset<first || offset>sizeof(struct lism_model) ||
       n>sizeof(struct lism_model)-offset)return -EINVAL;
    uint8_t *dst=out;
    if(offset<PARAM_START){
        size_t take=PARAM_START-offset;
        if(take>n)take=n;
        memcpy(dst,(const uint8_t *)holdtap+(offset-first),take);
        offset+=take;dst+=take;n-=take;
    }
    if(n && offset<LISM_R25_BYTES){
        size_t take=LISM_R25_BYTES-offset;
        if(take>n)take=n;
        memcpy(dst,(const uint8_t *)&stock_params+(offset-PARAM_START),take);
        if(role==1)for(size_t i=PARAM_START+2;i<PARAM_START+4;i++)
            if(i>=offset && i-offset<take)dst[i-offset]=1;
        dst+=take;n-=take;
    }
    if(n)memset(dst,0,n);
    return 0;
}
int lism_model_upgrade(struct lism_model *m,size_t n) {
    if(n==sizeof(*m) && m->schema==LISM_MODEL_SCHEMA && m->bytes==n && m->magic==LISM_MODEL_MAGIC)return 0;
    if(n==LISM_R25_BYTES && m->magic==LISM_MODEL_MAGIC && m->bytes==n && m->schema==2) {
        memset(m->macro_tail,0,sizeof(m->macro_tail));
        m->schema=LISM_MODEL_SCHEMA;m->bytes=sizeof(*m);return 0;
    }
    if(n!=LISM_R7_BYTES || m->magic!=LISM_MODEL_MAGIC || m->bytes!=n || m->schema!=1)return -EPROTONOSUPPORT;
    m->pointer_y_numerator=m->pointer_numerator;m->pointer_y_denominator=m->pointer_denominator;
    memset(m->macro_tail,0,sizeof(m->macro_tail));m->extra=stock_params.extra;m->schema=LISM_MODEL_SCHEMA;m->bytes=sizeof(*m);return 0;
}
static bool valid_extra(const struct lism_model *m) {
    const struct lism_extra *x=&m->extra;
    if((x->cpi && (x->cpi<608 || x->cpi>4826 || x->cpi%38)) ||
       x->idle_seconds<10 || x->idle_seconds>3600 || x->sleep_minutes>1440 ||
       (x->sleep_minutes && x->sleep_minutes*60u<=x->idle_seconds) ||
       x->dim_seconds>3600 || x->led_mode>2 || x->led_percent>100 ||
       !x->led_color || x->led_color>7 || x->brightness<5 || x->brightness>100 ||
       x->dim_percent>100 || x->page>1 || x->startup_profile>6 || x->reserved)return false;
    for(unsigned i=0;i<5;i++)if(!terminated(x->aliases[i],16) || x->profile_layers[i]>8)return false;
    if(x->reserved_tail[0] || x->reserved_tail[1] || x->reserved_tail[2])return false;
    for(unsigned i=0;i<8;i++) {
        const struct lism_sequence *q=&x->slots[i];
        if(!terminated(q->name,16) || q->reserved || q->count>(i<4?64:4) ||
           q->interval<(i<4?10:80) || q->interval>1000)return false;
        uint32_t held=0;
        for(unsigned j=0;j<q->count;j++){
            uint32_t k=lism_step(m,i,j),kind=k&0xc00000,usage=k&65535;
            if(i<4 && k>=1 && k<=2000)continue;
            k&=~0xc00000u;
            if(((k>>16)&255)!=7 || usage<4 || usage>0xa4 || (i>=4 && kind))return false;
            if(kind==0x800000 && !held)held=k;
            else if(kind==0x400000 && held==k)held=0;
            else if(kind || (held && (held&65535)==usage))return false;
        }
        if(held)return false;
    }
    return true;
}
void lism_model_init(struct lism_model *m,unsigned role) {
    memset(m,0,sizeof(*m));m->magic=LISM_MODEL_MAGIC;m->schema=LISM_MODEL_SCHEMA;m->bytes=sizeof(*m);
    memcpy((uint8_t *)m+PARAM_START,&stock_params,sizeof(stock_params));
    m->modules[2]=m->modules[3]=role==1;
}
int lism_model_add_name(struct lism_model *m,const char *name) {
    if(!name || !*name || strlen(name)>=sizeof(m->names[0]))return -EINVAL;
    for(unsigned i=0;i<m->names_count;i++)if(!strcmp(m->names[i],name))return i;
    if(m->names_count>=LISM_MODEL_NAMES)return -ENOSPC;
    unsigned i=m->names_count++;strcpy(m->names[i],name);return i;
}
int lism_model_validate(const struct lism_model *m,unsigned role) {
    if(m->magic!=LISM_MODEL_MAGIC || m->schema!=LISM_MODEL_SCHEMA || m->bytes!=sizeof(*m))return -EPROTONOSUPPORT;
    if(!valid_extra(m))return -EINVAL;
    if(!m->names_count || m->names_count>LISM_MODEL_NAMES || m->reserved || m->swap_xy>1)return -EINVAL;
    for(unsigned i=0;i<4;i++)if(m->reserved3[i] || m->modules[i]>1)return -EINVAL;
    if(role!=1 && (m->modules[2] || m->modules[3]))return -ENOTSUP;
    for(unsigned i=0;i<m->names_count;i++) {
        if(!terminated(m->names[i],32) || !m->names[i][0])return -EINVAL;
        for(unsigned j=0;j<i;j++)if(!strcmp(m->names[i],m->names[j]))return -EINVAL;
    }
    for(unsigned l=0;l<LISM_MODEL_LAYERS;l++) {
        if(!terminated(m->layers[l],24))return -EINVAL;
        for(unsigned p=0;p<LISM_MODEL_KEYS;p++)if(!binding_valid(m,&m->bindings[l][p]))return -EINVAL;
    }
    for(unsigned i=0;i<LISM_MODEL_COMBOS;i++) {
        const struct lism_model_combo *c=&m->combos[i];
        if(c->enabled>1 || c->count>LISM_MODEL_COMBO_KEYS || c->slow_release>2 || c->reserved ||
           (c->layers&~255u) || !terminated(c->name,32) || (c->enabled && c->count<2))return -EINVAL;
        if(!c->count)continue;
        if(!binding_valid(m,&c->binding) || c->timeout_ms<5 || c->timeout_ms>2000 ||
           c->prior_idle_ms < -1 || c->prior_idle_ms>2000)return -EINVAL;
        for(unsigned j=0;j<c->count;j++) {
            if(c->positions[j]>=LISM_MODEL_KEYS)return -EINVAL;
            for(unsigned k=0;k<j;k++)if(c->positions[k]==c->positions[j])return -EINVAL;
        }
        for(unsigned j=0;j<i && c->enabled;j++) {
            const struct lism_model_combo *b=&m->combos[j];
            if(!b->enabled || b->count!=c->count || (b->layers && c->layers && !(b->layers&c->layers)))continue;
            unsigned matches=0;
            for(unsigned k=0;k<c->count;k++)for(unsigned n=0;n<b->count;n++)matches+=c->positions[k]==b->positions[n];
            if(matches==c->count)return -EEXIST;
        }
    }
    for(unsigned i=0;i<2;i++) {
        const struct lism_model_holdtap *h=&m->holdtap[i];
        if(h->term<50 || h->term>2000 || h->quick < -1 || h->quick>2000 ||
           h->prior < -1 || h->prior>2000 || h->flavor<0 || h->flavor>3 || (h->flags&~15u))return -EINVAL;
    }
    if(!m->pointer_y_numerator || m->pointer_y_numerator>1000 || !m->pointer_y_denominator || m->pointer_y_denominator>1000)return -EINVAL;
    if(!m->pointer_numerator || m->pointer_numerator>1000 || !m->pointer_denominator ||
       m->pointer_denominator>1000 || !m->scroll_divisor || m->scroll_divisor>1000 || m->snap_enabled>1)return -EINVAL;
    return 0;
}
