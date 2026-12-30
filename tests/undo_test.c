/* SPDX-License-Identifier: MIT */
#include "../source/src/studio/undo.h"
#include <assert.h>
#include <stdio.h>

static struct lism_model base,active,next,recovered;
static struct undo_batch *head;
static unsigned check(void) {
    uint8_t seen[UNDO_COUNT]={0};unsigned n=0;
    for(const struct undo_batch *p=head;p;p=p->next){
        for(unsigned i=0;i<p->count;i++){
            unsigned j=p->piece[i].index;
            assert(j<UNDO_COUNT && !seen[j]);seen[j]=1;n++;
        }
    }
    assert(!undo_read(head,&active,0,&recovered,sizeof(recovered)));
    assert(!memcmp(&recovered,&base,sizeof(base)));
    assert(!!head==!!memcmp(&base,&active,sizeof(active)));
    return n;
}
static void apply(void) {
    struct undo_batch *p;bool clean;
    assert(!undo_prepare(head,&active,&next,&p,&clean));
    assert(clean==!memcmp(&next,&base,sizeof(base)));
    if(clean){assert(!p);undo_free(head);head=NULL;}
    if(p){p->next=head;head=p;}
    active=next;
}
int main(void){
    unsigned N=sizeof(base);uint8_t *b=(uint8_t *)&base,*q=(uint8_t *)&next;
    for(unsigned i=0;i<N;i++)b[i]=(uint8_t)(i*33+7);
    active=next=base;assert(!check());
    for(unsigned i=0;i<UNDO_COUNT;i++){
        q[i*UNDO_BLOCK+i%UNDO_BLOCK]^=0x80;
        apply();assert(check()==i+1);
    }
    uint8_t tmp[257];
    for(unsigned i=0;i<=N;i++){
        unsigned len=(N-i)>256?256:N-i;
        memset(tmp,0x56,sizeof(tmp));
        assert(!undo_read(head,&active,i,tmp,len));
        assert(tmp[len]==0x56 && !memcmp(tmp,b+i,len));
    }
    assert(undo_read(head,&active,SIZE_MAX,tmp,1)==-EINVAL);
    assert(undo_read(head,&active,N-1,tmp,SIZE_MAX)==-EINVAL);
    next=base;apply();assert(!check());
    for(unsigned i=0;i<N;i++)q[i]^=255;
    apply();assert(check()==UNDO_COUNT && head && !head->next);
    uint32_t rng=42;
    for(unsigned j=0;j<4096;j++){
        rng=rng*1664525u+1013904223u;
        q[rng%N]^=1;
        if((j%211)==0)next=base;
        apply();check();
    }
    next=base;apply();assert(!check());
    puts("PASS undo: 119 single-block transactions, every 256-byte offset, full model, 4096 mutations, bounds and exact rollback");
}
