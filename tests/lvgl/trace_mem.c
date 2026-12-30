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
void *__wrap_lv_malloc_core(size_t size){void *a=__real_lv_malloc_core(size);if(!a && size)fail(size,"malloc");return a;}
void *__wrap_lv_realloc_core(void *p,size_t size){void *a=__real_lv_realloc_core(p,size);if(!a && size)fail(size,"realloc");return a;}
