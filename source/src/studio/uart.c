/* SPDX-License-Identifier: MIT */
#include "config.h"
#include "transport.h"
#include <zephyr/kernel.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/devicetree.h>
BUILD_ASSERT(CONFIG_USB_MAX_NUM_TRANSFERS >= 2 * DT_NUM_INST_STATUS_OKAY(zephyr_cdc_acm_uart),
             "USB needs one OUT and one startup IN transfer per CDC port");
#include <zmk/studio/rpc.h>
#include <zmk/studio/core.h>
#include <zmk/events/usb_conn_state_changed.h>
BUILD_ASSERT(IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN));
static const struct device *const uart_dev=DEVICE_DT_GET(DT_CHOSEN(zmk_studio_rpc_uart));
static volatile bool selected,opened;
static bool priority;
/* Only the third CDC (Studio) is involved. 230400 + DTR is an explicit
 * routing request, never itself authorization. Do not change HID output. */
bool lism_usb_requested(void) {
    uint32_t rate=0,dtr=0;
    return device_is_ready(uart_dev) && zmk_usb_is_hid_ready() &&
        !uart_line_ctrl_get(uart_dev,UART_LINE_CTRL_DTR,&dtr) && dtr &&
        !uart_line_ctrl_get(uart_dev,UART_LINE_CTRL_BAUD_RATE,&rate) && rate==230400;
}
bool lism_usb_live(void) {
    return selected && opened && lism_usb_requested();
}
static struct k_work_delayable monitor;
static bool refresh_line(void) {
    uint32_t dtr=0;
    if(uart_line_ctrl_get(uart_dev,UART_LINE_CTRL_DTR,&dtr))dtr=0;
    unsigned key=irq_lock();
    bool now=selected && dtr && zmk_usb_is_hid_ready();
    if(now!=opened){opened=now;lism_rpc_session_reset();}
    irq_unlock(key);return now;
}
static void monitor_line(struct k_work *work) {
    ARG_UNUSED(work);bool was=opened;
    if(!refresh_line() && was)zmk_studio_core_lock();
    bool want=lism_usb_requested();
    if(priority!=want) {
        priority=want;
        lism_usb_refresh_transport();
    }
    if(zmk_usb_is_hid_ready())k_work_reschedule(&monitor,K_MSEC(50));
}
static int usb_event(const zmk_event_t *event) {
    ARG_UNUSED(event);
    k_work_reschedule(&monitor,K_NO_WAIT);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(studio_usb_line,usb_event);
ZMK_SUBSCRIPTION(studio_usb_line,zmk_usb_conn_state_changed);
static int start(void) {
    selected=true;opened=false;lism_rpc_session_reset();
    uart_irq_rx_enable(uart_dev);k_work_reschedule(&monitor,K_NO_WAIT);return 0;
}
static int stop(void) {
    selected=opened=false;uart_irq_rx_disable(uart_dev);uart_irq_tx_disable(uart_dev);
    k_work_reschedule(&monitor,K_NO_WAIT);lism_rpc_session_reset();return 0;
}
static void tx(struct ring_buf *buf,size_t added,bool done,void *data) {
    ARG_UNUSED(buf);ARG_UNUSED(added);ARG_UNUSED(done);ARG_UNUSED(data);
    if(opened)uart_irq_tx_enable(uart_dev);
}
ZMK_RPC_TRANSPORT(uart,ZMK_TRANSPORT_USB,start,stop,NULL,tx);
static void serial_cb(const struct device *dev,void *arg) {
    ARG_UNUSED(dev);ARG_UNUSED(arg);
    if(!uart_irq_update(uart_dev))return;
    if(uart_irq_rx_ready(uart_dev)) {
        uint8_t bytes[64];int n;
        while((n=uart_fifo_read(uart_dev,bytes,sizeof(bytes)))>0) {
            /* Check DTR before accepting a frame, including a fast reopen. */
            /* Capture the epoch under the same IRQ guard as the selection
             * check. Never label USB bytes with a subsequent GATT epoch. */
            unsigned key=irq_lock();
            bool live=refresh_line();
            uint32_t epoch=lism_studio_transport_epoch();
            irq_unlock(key);
            if(!live)continue;
            if(lism_rpc_receive(bytes,n,epoch))lism_rpc_reset_if_epoch(epoch);
        }
    }
    if(uart_irq_tx_ready(uart_dev)) {
        if(!refresh_line()){uart_irq_tx_disable(uart_dev);return;}
        struct ring_buf *ring=zmk_rpc_get_tx_buf();unsigned key=irq_lock();
        if(!selected || !opened){irq_unlock(key);return;}
        uint8_t *bytes;uint32_t n=ring_buf_get_claim(ring,&bytes,64);
        int sent=n?uart_fifo_fill(uart_dev,bytes,n):0;
        ring_buf_get_finish(ring,MAX(0,sent));
        bool empty=ring_buf_is_empty(ring);irq_unlock(key);
        if(empty)uart_irq_tx_disable(uart_dev);
    }
}
static int init(void) {
    if(!device_is_ready(uart_dev))return -ENODEV;
    k_work_init_delayable(&monitor,monitor_line);
    return uart_irq_callback_user_data_set(uart_dev,serial_cb,NULL);
}
SYS_INIT(init,POST_KERNEL,CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
