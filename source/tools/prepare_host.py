from pathlib import Path
from source_util import replace,function

def generate(app,out,root,right):
    s=(app/'src/hog.c').read_text()
    a=s.index('K_MSGQ_DEFINE(zmk_hog_keyboard_msgq,');b=s.index('static int zmk_hog_init(void)',a)
    s=s[:a]+'#include "ble_route/hog_queue.inc"\n\n'+s[b:]
    s=replace(s,'K_THREAD_STACK_DEFINE(hog_q_stack, CONFIG_ZMK_BLE_THREAD_STACK_SIZE);','')
    s=replace(s,'struct k_work_q hog_work_q;','')
    s=replace(s,function(s,'zmk_hog_init'),'static int zmk_hog_init(void) { return 0; }')
    (out/'hog.c').write_text(s)
    s=(app/'src/endpoints.c').read_text()
    s='#include "ble_route/host.h"\n'+s
    s=replace(s,'    zmk_hid_mouse_clear();\n#endif // IS_ENABLED(CONFIG_ZMK_POINTING)',
        '    zmk_hid_mouse_clear();\n    zmk_endpoint_send_mouse_report();\n#endif // IS_ENABLED(CONFIG_ZMK_POINTING)')
    for kind in ['keyboard','consumer','mouse']:
        s=replace(s,f'zmk_hog_send_{kind}_report(&{kind}_report->body)',
            f'zmk_hog_send_{kind}_report_to_profile(&{kind}_report->body,current_instance.ble.profile_index)')
    if right:
        s='#include "ble_route/mode.h"\n'+s
        for signature in ['int zmk_endpoint_send_report(uint16_t usage_page) {','int zmk_endpoint_send_mouse_report() {']:
            s=replace(s,signature,signature+'\n    if(!lism_ble_direct() || !lism_ble_running())return 0;')
    s='#include <studio/game_hold.h>\n'+s
    s=replace(s,'void zmk_endpoint_clear_reports(void) {','void zmk_endpoint_clear_reports(void) {\n    lism_game_reset(false);')
    (out/'endpoints.c').write_text(s)
    if not right:
        s=(app/'src/usb_hid.c').read_text()
        s='#include "ble_route/usb.h"\n'+s
        s=replace(s,'static K_SEM_DEFINE(hid_sem, 1, 1);','static void usb_snapshot_kick(void);')
        s=replace(s,'static void in_ready_cb(const struct device *dev) { k_sem_give(&hid_sem); }',
            'static void in_ready_cb(const struct device *dev) { ARG_UNUSED(dev);usb_snapshot_kick(); }')
        for name in ['set_proto_cb','zmk_usb_hid_set_protocol']:
            old=function(s,name)
            s=replace(s,old,replace(old,'hid_protocol = protocol;','hid_protocol = protocol;lism_usb_protocol_changed();'))
        s=replace(s,function(s,'zmk_usb_hid_send_report'),'#include "ble_route/usb_queue.inc"')
        s=replace(s,'zmk_usb_hid_send_report(report, len);','zmk_usb_hid_send_report(report, len, 0);')
        for kind,index in [('consumer',1),('mouse',2)]:
            name='zmk_usb_hid_send_'+kind+'_report';old=function(s,name)
            s=replace(s,old,replace(old,'sizeof(*report));',f'sizeof(*report), {index});'))
        s=replace(s,'    usb_hid_init(hid_dev);','    usb_hid_init(hid_dev);\n    k_work_queue_start(&usb_report_q,usb_report_stack,K_THREAD_STACK_SIZEOF(usb_report_stack),5,NULL);\n    usb_queue_ready=true;usb_snapshot_kick();')
        (out/'usb_hid.c').write_text(s)
        s='#include "ble_route/usb.h"\n'+(app/'src/usb.c').read_text()
        s=replace(s,'    usb_status = status;','    lism_usb_transport_status(status,status==USB_DC_CONFIGURED?params:NULL);\n    usb_status = status;')
        (out/'usb.c').write_text(s)
        s=(app.parents[1]/'zephyr/drivers/usb/device/usb_dc_nrfx.c').read_text()
        old=function(s,'usb_dc_ep_write')
        new=replace(old,'\tk_mutex_lock(&ctx->drv_lock, K_FOREVER);','''\tk_mutex_lock(&ctx->drv_lock, K_FOREVER);
    if(!lism_usb_dma_current(data)){k_mutex_unlock(&ctx->drv_lock);return -ESTALE;}''')
        new=replace(new,'\tep_ctx->write_in_progress = true;','\t/* DMA is claimed only after session/copy validation. */')
        new=replace(new,'NRF_USBD_COMMON_TRANSFER_IN(transfer, data, data_len, 0);','''const uint8_t *dma_data=lism_usb_prepare_dma(data,data_len,lism_usb_driver_dma,sizeof(lism_usb_driver_dma));
    if(!dma_data){k_mutex_unlock(&ctx->drv_lock);return -ESTALE;}
    ep_ctx->write_in_progress=true;
    NRF_USBD_COMMON_TRANSFER_IN(transfer, dma_data, data_len, 0);''')
        declarations='extern bool lism_usb_dma_current(const uint8_t *data);\nextern const uint8_t *lism_usb_prepare_dma(const uint8_t*,size_t,uint8_t*,size_t);\nstatic uint8_t lism_usb_driver_dma[64] __aligned(4);\n'
        (out/'usb_nrfx.c').write_text(replace(s,old,declarations+new))
