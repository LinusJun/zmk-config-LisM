"""Fail-closed adaptation of the pinned Studio dispatcher/transports."""
from pathlib import Path
from source_util import replace, function

def prepare(app,out):
    inc='#include <studio/config.h>\n#include <studio/transport.h>\n'
    t=inc+(app/'src/studio/rpc.c').read_text()
    t=replace(t,'static enum studio_framing_state rpc_framing_state;',
        'static enum studio_framing_state rpc_framing_state;\nstatic uint32_t decode_epoch;\nstruct studio_tx_context {void *transport_data;uint32_t epoch;int64_t deadline;};')
    t=replace(t,function(t,'rpc_read_cb'),r'''
static bool rpc_read_cb(pb_istream_t *stream,uint8_t *buf,size_t count) {
    size_t copied=0;
    while(copied<count) {
        uint8_t byte;unsigned key=irq_lock();
        if(decode_epoch!=lism_studio_transport_epoch()){irq_unlock(key);stream->bytes_left=0;return false;}
        uint32_t got=ring_buf_get(&rpc_rx_buf,&byte,1);irq_unlock(key);
        if(!got){k_sem_take(&rpc_rx_sem,K_FOREVER);continue;}
        if(studio_framing_process_byte(&rpc_framing_state,byte))buf[copied++]=byte;
        if(rpc_framing_state==FRAMING_STATE_EOF){stream->bytes_left=0;return false;}
    }
    return true;
}''')
    t=replace(t,'void *user_data = stream->state;', 'struct studio_tx_context *context=stream->state;\n    void *user_data=context->transport_data;')
    t=replace(t,'        uint32_t write_idx = 0;',r'''
        if(k_uptime_get()>context->deadline)return false;
        uint32_t write_idx = 0;
        unsigned irq_key=irq_lock();
        if(context->epoch!=lism_studio_transport_epoch()){irq_unlock(irq_key);return false;}''')
    t=replace(t,'        if (claim_len == 0) {\n            continue;\n        }',
        '        if (claim_len == 0) {\n            irq_unlock(irq_key);k_sleep(K_MSEC(1));continue;\n        }')
    t=replace(t,'        ring_buf_put_finish(&rpc_tx_buf, write_idx);',
        '        ring_buf_put_finish(&rpc_tx_buf, write_idx);\n        irq_unlock(irq_key);')
    t=replace(t,'    pb_ostream_t stream = pb_ostream_for_tx_buf(user_data);',
        '    struct studio_tx_context context={user_data,response_epoch,k_uptime_get()+6000};\n    pb_ostream_t stream = pb_ostream_for_tx_buf(&context);')
    t=replace(t,'static int send_response(const zmk_studio_Response *resp) {',
        'static int send_response(const zmk_studio_Response *resp,uint32_t response_epoch) {')
    t=replace(t,'    if (!selected_transport) {\n        goto exit;',
        '    if (!selected_transport || response_epoch!=lism_studio_transport_epoch()) {\n        goto exit;')
    t=t.replace('    ring_buf_put(&rpc_tx_buf, &framing_byte, 1);',
        '    { unsigned key=irq_lock();\n      bool ok=response_epoch==lism_studio_transport_epoch() && ring_buf_put(&rpc_tx_buf,&framing_byte,1)==1;\n      irq_unlock(key);if(!ok){lism_rpc_reset_if_epoch(response_epoch);k_mutex_unlock(&rpc_transport_mutex);return -EIO;} }')
    t=replace(t,'        return -EINVAL;\n    }\n\n    framing_byte = FRAMING_EOF;',
        '        lism_rpc_reset_if_epoch(response_epoch);k_mutex_unlock(&rpc_transport_mutex);return -EIO;\n    }\n\n    framing_byte = FRAMING_EOF;')
    # No input/event thread may wait for serial/BLE output to drain.
    marker='static void rpc_main(void) {'
    t=replace(t,marker,r'''
struct studio_notification_item { zmk_studio_Response response;uint32_t epoch,stream;bool visual; };
extern bool lism_stream_current(uint32_t);
K_MSGQ_DEFINE(studio_notifications,sizeof(struct studio_notification_item),4,4);
int lism_queue_visual(const zmk_studio_Notification *n,uint32_t epoch,uint32_t generation) {
    struct studio_notification_item item={.epoch=epoch,.stream=generation,.visual=true};
    item.response.which_type=zmk_studio_Response_notification_tag;
    item.response.type.notification=*n;
    unsigned key=irq_lock();
    int rc=epoch==lism_studio_transport_epoch() && lism_stream_current(generation)
             ? k_msgq_put(&studio_notifications,&item,K_NO_WAIT) : -ESTALE;
    irq_unlock(key);
    return rc;
}
static void studio_notifications_main(void) {
    struct studio_notification_item item;
    for(;;)if(!k_msgq_get(&studio_notifications,&item,K_FOREVER)
           && (!item.visual || lism_stream_current(item.stream)))send_response(&item.response,item.epoch);
}
K_THREAD_DEFINE(studio_notification_thread,2048,studio_notifications_main,NULL,NULL,NULL,12,0,0);
static void rpc_main(void) {''')
    t=replace(t,'        pb_istream_t stream = pb_istream_for_rx_ring_buf();',
        '        decode_epoch=lism_studio_transport_epoch();\n        pb_istream_t stream = pb_istream_for_rx_ring_buf();')
    t=replace(t,'        if (status) {\n            zmk_studio_Response resp = handle_request(&req);',
        '        if (status && decode_epoch==lism_studio_transport_epoch()) {\n            lism_studio_request_epoch(decode_epoch);\n            zmk_studio_Response resp = handle_request(&req);')
    t=replace(t,'            int err = send_response(&resp);','            int err = send_response(&resp,decode_epoch);')
    t=replace(t,'        send_response(&resp);\n        return ZMK_EV_EVENT_BUBBLE;',
        '        struct studio_notification_item item={.response=resp,.epoch=lism_studio_transport_epoch()};\n        k_msgq_put(&studio_notifications,&item,K_NO_WAIT);\n        return ZMK_EV_EVENT_BUBBLE;')
    t=replace(t,'static int zmk_rpc_init(void) {',r'''
K_SEM_DEFINE(studio_refresh,0,1);
static void studio_refresh_main(void) {
    for(;;){k_sem_take(&studio_refresh,K_FOREVER);refresh_selected_transport();}
}
K_THREAD_DEFINE(studio_refresh_thread,1536,studio_refresh_main,NULL,NULL,NULL,12,0,0);
static int zmk_rpc_init(void) {''')
    t=replace(t,'    if (ep_changed) {\n        refresh_selected_transport();',
        '    if (ep_changed) {\n        lism_rpc_session_reset();\n        k_sem_give(&studio_refresh);')
    t+=r'''
int lism_rpc_receive(const void *data,size_t length,uint32_t expected_epoch) {
    unsigned key=irq_lock();
    if(expected_epoch!=lism_studio_transport_epoch()){irq_unlock(key);return -ESTALE;}
    if(ring_buf_space_get(&rpc_rx_buf)<length){irq_unlock(key);return -ENOBUFS;}
    ring_buf_put(&rpc_rx_buf,data,length);irq_unlock(key);zmk_rpc_rx_notify();return 0;
}
void lism_rpc_session_reset(void) {
    unsigned key=irq_lock();lism_studio_transport_changed();
    ring_buf_reset(&rpc_rx_buf);ring_buf_reset(&rpc_tx_buf);
    k_msgq_purge(&studio_notifications);k_sem_give(&rpc_rx_sem);irq_unlock(key);
}
bool lism_rpc_reset_if_epoch(uint32_t expected_epoch) {
    unsigned key=irq_lock();
    bool current=expected_epoch==lism_studio_transport_epoch();
    if(current)lism_rpc_session_reset();
    irq_unlock(key);return current;
}
'''
    t=replace(t,'    enum zmk_transport transport = zmk_endpoint_get_selected().transport;',r'''
    enum zmk_transport transport = zmk_endpoint_get_selected().transport;
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    if(lism_usb_requested())transport=ZMK_TRANSPORT_USB;
#endif''')
    t=replace(t,'K_SEM_DEFINE(studio_refresh,0,1);',r'''K_SEM_DEFINE(studio_refresh,0,1);
#if defined(CONFIG_SHIELD_LISM_DONGLE)
void lism_usb_refresh_transport(void) { k_sem_give(&studio_refresh); }
#endif''')
    t=replace(t,'if (sub_handler->security == ZMK_STUDIO_RPC_HANDLER_SECURED &&',r'''if (sub_handler->security == ZMK_STUDIO_RPC_HANDLER_SECURED &&
#if defined(CONFIG_SHIELD_LISM_DONGLE)
                !lism_studio_usb_granted() &&
#endif''')
    (out/'studio_rpc.c').write_text(t)
    # Keymap mutations must use the unified model, not independent NVS writes.
    t=inc+(app/'src/studio/keymap_subsystem.c').read_text()
    for name in ('set_layer_binding','save_changes','discard_changes','set_layer_props',
                 'move_layer','add_layer','remove_layer','restore_layer','set_active_physical_layout'):
        old=function(t,name)
        signature=old[:old.index('{')]
        t=replace(t,old,signature+'{ return ZMK_RPC_SIMPLE_ERR(GENERIC); }')
    t=replace(t,function(t,'check_unsaved_changes'),r'''
zmk_studio_Response check_unsaved_changes(const zmk_studio_Request *req) {
    ARG_UNUSED(req);struct lism_studio_status state;lism_studio_get_status(&state);
    return KEYMAP_RESPONSE(check_unsaved_changes,(state.flags&2)!=0);
}''')
    (out/'studio_keymap_subsystem.c').write_text(t)
    t=inc+(app/'src/studio/core_subsystem.c').read_text()
    t=replace(t,function(t,'reset_settings'),r'''
zmk_studio_Response reset_settings(const zmk_studio_Request *req) {
    ARG_UNUSED(req);return CORE_RESPONSE(reset_settings,false);
}''')
    t=replace(t,'    return CORE_RESPONSE(get_lock_state, resp);',r'''
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    if(lism_studio_usb_granted())resp=ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED;
#endif
    return CORE_RESPONSE(get_lock_state, resp);''')
    t=replace(t,'    if (!lock_ev) {',r'''
#if defined(CONFIG_SHIELD_LISM_DONGLE)
    if(lism_studio_usb_granted())return -ENOTSUP;
#endif
    if (!lock_ev) {''')
    (out/'studio_core_subsystem.c').write_text(t)
