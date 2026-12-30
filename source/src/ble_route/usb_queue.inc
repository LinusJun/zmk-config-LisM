/* Immutable USB reports. Driver-level busy serialization owns DMA; application
 * completion callbacks are only wakeups, never transferable send permits. */
#include <studio/game_hold.h>
#define USB_QUEUE_DEPTH 64
/* This queue only carries the three typed HID IN reports below. The endpoint
 * and DMA staging areas retain their full size. Keep all 64 slots, but copy
 * only a report-sized record during the interrupt-protected handoff. */
union usb_payload {
    struct zmk_hid_keyboard_report keyboard;
    struct zmk_hid_consumer_report consumer;
    struct zmk_hid_mouse_report mouse;
#if IS_ENABLED(CONFIG_ZMK_USB_BOOT)
    zmk_hid_boot_report_t boot;
#endif
};
_Static_assert(sizeof(union usb_payload) <= 64, "USB IN endpoint size");
struct usb_snapshot {uint8_t data[sizeof(union usb_payload)],len,kind,prefix;uint32_t id,generation;};
static struct usb_snapshot usb_packets[USB_QUEUE_DEPTH],usb_latest[3];
static struct k_spinlock usb_queue_lock;
static unsigned usb_head,usb_count;
static uint32_t usb_generation=1,usb_packet_id,usb_transfer_generation;
static bool usb_configured,usb_suspended,usb_queue_ready;
static struct k_work_q usb_report_q;
K_THREAD_STACK_DEFINE(usb_report_stack,1536);
static uint8_t usb_submit[64] __aligned(4);
static void usb_snapshot_send(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(usb_report_work,usb_snapshot_send);
static void usb_snapshot_kick(void){if(usb_queue_ready)k_work_reschedule_for_queue(&usb_report_q,&usb_report_work,K_NO_WAIT);}
static void usb_new_generation(void){if(!++usb_generation)++usb_generation;}
static void usb_invalidate_locked(void){usb_new_generation();usb_head=usb_count=0;memset(usb_latest,0,sizeof(usb_latest));}
void lism_usb_protocol_changed(void){k_spinlock_key_t k=k_spin_lock(&usb_queue_lock);usb_invalidate_locked();k_spin_unlock(&usb_queue_lock,k);}
void lism_usb_transport_status(enum usb_dc_status_code status,const uint8_t *config){
    k_spinlock_key_t k=k_spin_lock(&usb_queue_lock);
    switch(status){
    case USB_DC_RESET:case USB_DC_DISCONNECTED:case USB_DC_ERROR:case USB_DC_UNKNOWN:
        usb_invalidate_locked();usb_configured=usb_suspended=false;break;
    case USB_DC_CONFIGURED:
        if(config && !*config){usb_invalidate_locked();usb_configured=usb_suspended=false;break;}
        usb_configured=true;usb_suspended=false;break;
    case USB_DC_SUSPEND:usb_suspended=true;break;
    case USB_DC_RESUME:usb_suspended=false;break;
    default:break;
    }
    k_spin_unlock(&usb_queue_lock,k);usb_snapshot_kick();
}
/* Called with the nRF driver's mutex held. Never touch active DMA storage
 * until that driver has verified write_in_progress == false. */
bool lism_usb_dma_current(const uint8_t *data){
    if(data!=usb_submit)return true;
    k_spinlock_key_t k=k_spin_lock(&usb_queue_lock);
    bool valid=usb_configured && usb_transfer_generation==usb_generation;
    k_spin_unlock(&usb_queue_lock,k);return valid;
}
const uint8_t *lism_usb_prepare_dma(const uint8_t *data,size_t len,uint8_t *dma,size_t capacity){
    if(data!=usb_submit)return data;
    k_spinlock_key_t k=k_spin_lock(&usb_queue_lock);
    bool valid=usb_configured && usb_transfer_generation==usb_generation && len<=capacity;
    if(valid)memcpy(dma,data,len);
    k_spin_unlock(&usb_queue_lock,k);return valid?dma:NULL;
}
static void usb_append(struct usb_snapshot item){
    item.id=++usb_packet_id;item.generation=usb_generation;
    usb_packets[(usb_head+usb_count++)%USB_QUEUE_DEPTH]=item;
}
static void usb_recover_locked(void){
    /* Collapse obsolete suspend/backpressure history into all-up followed by
     * latest absolute state. Any already accepted DMA precedes these neutrals. */
    usb_new_generation();usb_head=usb_count=0;
    for(unsigned kind=0;kind<3;kind++)if(usb_latest[kind].len){
        struct usb_snapshot neutral=usb_latest[kind];
        memset(neutral.data+neutral.prefix,0,neutral.len-neutral.prefix);usb_append(neutral);
    }
    for(unsigned kind=0;kind<3;kind++)if(usb_latest[kind].len)usb_append(usb_latest[kind]);
}
static int zmk_usb_hid_send_report(const uint8_t *report,size_t len,unsigned kind){
    if(!report || !len || len>sizeof(union usb_payload) || kind>=3 ||
       (kind==2 && len!=sizeof(struct zmk_hid_mouse_report)))return -EINVAL;
    struct usb_snapshot item={.len=len,.kind=kind,.prefix=1};memcpy(item.data,report,len);
#if IS_ENABLED(CONFIG_ZMK_USB_BOOT)
    if(kind==0 && hid_protocol==HID_PROTOCOL_BOOT)item.prefix=0;
#endif
    k_spinlock_key_t k=k_spin_lock(&usb_queue_lock);
    if(!usb_configured){k_spin_unlock(&usb_queue_lock,k);return -ENODEV;}
    if(kind==0 && len==sizeof(struct zmk_hid_keyboard_report)){
        struct zmk_hid_keyboard_report copy=*zmk_hid_get_keyboard_report();
        lism_game_overlay(copy.body.keys,sizeof(copy.body.keys));
        memcpy(item.data,&copy,sizeof(copy));
    }
    usb_latest[kind]=item;
    if(kind==2){
        struct zmk_hid_mouse_report m;memcpy(&m,report,sizeof(m));
        m.body.d_x=m.body.d_y=m.body.d_scroll_x=m.body.d_scroll_y=0;
        memcpy(usb_latest[kind].data,&m,sizeof(m));
    }
    if(usb_count==USB_QUEUE_DEPTH)usb_recover_locked();else usb_append(item);
    k_spin_unlock(&usb_queue_lock,k);usb_snapshot_kick();return 0;
}
static void usb_snapshot_send(struct k_work *work){
    ARG_UNUSED(work);struct usb_snapshot item;
    k_spinlock_key_t k=k_spin_lock(&usb_queue_lock);
    if(!usb_configured || !usb_count){k_spin_unlock(&usb_queue_lock,k);return;}
    bool suspended=usb_suspended;
    item=usb_packets[usb_head];
    if(!suspended){memcpy(usb_submit,item.data,item.len);usb_transfer_generation=item.generation;}
    k_spin_unlock(&usb_queue_lock,k);
    if(suspended){usb_wakeup_request();k_work_reschedule_for_queue(&usb_report_q,&usb_report_work,K_MSEC(4));return;}
    /* Returns -EAGAIN while the endpoint still owns a transfer. No app-level
     * semaphore can be lost on reset or double-granted by a late callback. */
    int rc=hid_int_ep_write(hid_dev,usb_submit,item.len,NULL);
    k=k_spin_lock(&usb_queue_lock);
    if(!rc && usb_count && usb_packets[usb_head].id==item.id && item.generation==usb_generation){usb_head=(usb_head+1)%USB_QUEUE_DEPTH;usb_count--;}
    bool pending=usb_count && usb_configured;k_spin_unlock(&usb_queue_lock,k);
    if(pending)k_work_reschedule_for_queue(&usb_report_q,&usb_report_work,K_MSEC(1));
}
