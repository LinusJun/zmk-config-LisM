/* Host stand-ins for scheduling, peripherals, and storage. */
#include "config.h"
#include "storage.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BUILD_ASSERT(x,...) _Static_assert(x,"ABI")
#define IS_ENABLED(x) (x)
#define CONFIG_COMMON_LIBC_MALLOC 1
#define CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE -1
#define K_MUTEX_DEFINE(x) static int x
#define K_SEM_DEFINE(x,a,b) static int x
#define K_THREAD_STACK_DEFINE(x,a) static char x[a]
#define K_THREAD_STACK_SIZEOF(x) sizeof(x)
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define ZMK_KEYMAP_LAYERS_LEN 8
#define ZMK_KEYMAP_LEN 58
#define K_NO_WAIT 0
#define K_FOREVER -1
#define K_MSEC(n) (n)
#define K_SECONDS(n) ((n)*1000)
#define LOG_ERR(...)
#define LOG_INF(...)
#define ARG_UNUSED(x) (void)(x)
#define ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED 1
#define OTA_PREFIX 6
#define OTA_MAX 272
#define OTA_ROLE TEST_ROLE
#define OTA_BEGIN 2
#define OTA_APPLY 5
#define OTA_REPLY 8
#define STRUCT_SECTION_FOREACH(type,p) for(struct type *p=NULL;p;p++)
struct zmk_behavior_local_id_map {int local_id;};
struct zmk_behavior_binding {const char *behavior_dev;uint32_t param1,param2;};
struct combo_cfg {
    int32_t key_positions[4]; int16_t key_position_len,require_prior_idle_ms;
    int32_t timeout_ms;uint32_t layer_mask;struct zmk_behavior_binding behavior;bool slow_release;
};
#include FIXTURE
static struct combo_cfg combos[32];
static int combo_lookup[58],keymap_layer_orders[8];
static char zmk_keymap_layer_names[8][24];
static struct zmk_behavior_binding zmk_keymap[8][58];
static void initialize_combo(int i){assert(i<32);}
struct behavior_hold_tap_config {
    int tapping_term_ms,quick_tap_ms,require_prior_idle_ms,flavor;
    bool retro_tap,hold_while_undecided,hold_while_undecided_linger,hold_trigger_on_release;
};
static struct behavior_hold_tap_config ht[2]={{220,-1,125,1},{200,300,-1,2}};
static struct behavior_hold_tap_config *studio_holdtap(unsigned i){return &ht[i];}
struct k_work {int delay;};
struct k_work_q {int unused;};
static struct k_work edit_timer,store_work,boot_apply_work;
static bool boot_reserved,relock_pending,unlocked=true,idle=true,timeout_save,deny_alloc,disconnect_on_alloc;
static uint32_t boot_generation;
static unsigned nonce=30,irq,live,peak,allocs;
static int64_t now;
static int schedule_rc=1,submit_rc=1,storage_rc=0,read_rc=-ENOENT;
static struct lism_model flash;
static uint32_t flash_size=sizeof(flash);
static int validate(struct lism_model *m);
static void store_worker(struct k_work *w);
static unsigned lism_studio_role(void){return TEST_ROLE;}
static void request_relock(void){relock_pending=true;}
static void zmk_studio_core_lock(void){unlocked=false;}
static int zmk_studio_core_get_lock_state(void){return unlocked;}
static bool quiescent(void){return idle;}
static bool lism_ota_installing(void){return false;}
#define lism_ota_local(...) -ENOTSUP
#define lism_ota_rpc(...) -ENOTSUP
#define lism_diag(...) (void)0
#define lism_plus_control(...) -ENOTSUP
#define zmk_behavior_find_behavior_name_from_local_id(...) "mock"
#define k_work_queue_start(...) (void)0
#define k_work_delayable_from_work(x) (x)
static unsigned irq_lock(void){return irq++;}
static void irq_unlock(unsigned k){assert(irq==k+1);irq--;}
static int k_mutex_lock(int *m,int t){assert(!irq && !*m);*m=1;return 0;}
static void k_mutex_unlock(int *m){assert(!irq && *m==1);*m=0;}
static int k_work_reschedule_for_queue(struct k_work_q *q,struct k_work *w,int delay){
    assert(!irq && delay>0);w->delay=delay;return schedule_rc;
}
static int k_work_submit_to_queue(struct k_work_q *q,struct k_work *w){assert(w==&store_work && !irq);return submit_rc;}
static void k_sem_give(int *s){*s=1;}
static void k_sem_reset(int *s){*s=0;}
static int k_sem_take(int *s,int t){
    assert(!irq && !*s && t==6000);
    if(timeout_save)return -EAGAIN;
    store_worker(&store_work);assert(*s);*s=0;return 0;
}
static uint32_t sys_rand32_get(void){return ++nonce;}
static void sys_put_le32(uint32_t n,void *p){memcpy(p,&n,4);}
static int64_t k_uptime_get(void){return now;}
static void lism_plus_changed(struct lism_extra *p,bool boot);
void lism_pointer_reset(void){}
static void *test_alloc(size_t n);
static void test_free(void *p);
static void *host_alloc(size_t n){return malloc(n);}
static void host_free(void *p){free(p);}
#define malloc(n) test_alloc(n)
#define free(p) test_free(p)
/* The game-specific suite separately covers control validation, key edges and persistence. */
#define lism_game_control(...) -ENOTSUP
#define motion_command(...) -ENOTSUP
static struct { struct {uint32_t id;} tap; } motion;
#define lism_game_forget_taps() ((void)0)

#define lism_options_command(...) -ENOTSUP
int lism_stream_consent(bool enable){return -ENOTSUP;}
bool lism_stream_allowed(void){return false;}

static bool visual_active;
bool lism_stream_session_busy(void){return visual_active;}
