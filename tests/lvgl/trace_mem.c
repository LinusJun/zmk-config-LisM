#include <execinfo.h>
#include <stdio.h>
#include <stdlib.h>
#include <lvgl.h>
static void fail(size_t n,const char *which){
    lv_mem_monitor_t m;lv_mem_monitor(&m);
    fprintf(stderr,"DENIED %s %zu free %u largest %u frag %u max %u total %u\n",which,n,(unsigned)m.free_size,(unsigned)m.free_biggest_size,m.frag_pct,(unsigned)m.max_used,(unsigned)m.total_size);
    void *trace[60];
    int k=backtrace(trace,60);
    backtrace_symbols_fd(trace,k,2);
    exit(78);
}
extern void *__real_lv_malloc_core(size_t);
extern void *__real_lv_realloc_core(void *,size_t);
#include <assert.h>
#include <string.h>
extern void __real_lv_free_core(void *);
struct entry { void *ptr; size_t size; };
static struct entry entries[2048];
static size_t count,peak_count,peak[2048],total,maximum;
static void remove_entry(void *p){
    if(!p)return;
    for(size_t i=count;i--;)if(entries[i].ptr==p){
        total-=entries[i].size;
        memmove(entries+i,entries+i+1,(count-i-1)*sizeof(*entries));
        count--;return;
    }
    assert(0 && "unknown LVGL allocation");
}
static void add_entry(void *p,size_t n){
    if(!p)return;
    assert(count<2048);
    entries[count++]=(struct entry){p,n};
    total+=n;
    if(total<=maximum)return;
    maximum=total;peak_count=count;
    for(size_t i=0;i<count;i++)peak[i]=entries[i].size;
}
void *__wrap_lv_malloc_core(size_t n){
    void *a=__real_lv_malloc_core(n);
    if(!a && n)fail(n,"malloc");
    add_entry(a,n);return a;
}
void *__wrap_lv_realloc_core(void *p,size_t n){
    remove_entry(p);
    void *a=__real_lv_realloc_core(p,n);
    if(!a && n)fail(n,"realloc");
    add_entry(a,n);return a;
}
void __wrap_lv_free_core(void *p){remove_entry(p);__real_lv_free_core(p);}
void trace_peak(const char *path){
    FILE *f=fopen(path,"w");assert(f && peak_count>0);
    for(size_t i=0;i<peak_count;i++)fprintf(f,"%zu\n",peak[i]);
    fclose(f);
}
