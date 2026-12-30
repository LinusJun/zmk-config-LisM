/* SPDX-License-Identifier: MIT
 * USB-only application update. Protocol compatible with the information and
 * boot commands of 4mple Lab's zfu1 window. No reset-settings command. */
#include <stdio.h>
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/printk.h>
#include <hal/nrf_power.h>
#include "web_update_gate.h"
#include <ota/ota.h>

#if defined(CONFIG_SHIELD_LISM_DONGLE) && defined(CONFIG_LISM_HOME_JOYSTICKS)
#define UPDATE_ROLE "home"
#elif defined(CONFIG_SHIELD_LISM_DONGLE)
#define UPDATE_ROLE "work"
#elif defined(CONFIG_SHIELD_LISM_R)
#define UPDATE_ROLE "right"
#elif defined(CONFIG_SHIELD_LISM_L)
#define UPDATE_ROLE "left"
#elif defined(CONFIG_SHIELD_LISM_JOYSTICK)
#define UPDATE_ROLE "joystick"
#elif defined(CONFIG_SHIELD_LISM_CIRCLEPAD)
#define UPDATE_ROLE "circlepad"
#else
#error "Unknown LisM target"
#endif
#if defined(CONFIG_LISM_STUDIO)
extern const char *lism_update_permit(bool reserve);
#else
static const char *lism_update_permit(bool reserve) { ARG_UNUSED(reserve); return "ready"; }
#endif

BUILD_ASSERT(CONFIG_FLASH_LOAD_OFFSET == 0x27000);
BUILD_ASSERT(!IS_ENABLED(CONFIG_ZMK_SETTINGS_RESET_ON_START));
BUILD_ASSERT(IS_ENABLED(CONFIG_UART_INTERRUPT_DRIVEN) && IS_ENABLED(CONFIG_UART_LINE_CTRL));
/* Existing XIAO board CDC, separate from the Studio and logging interfaces.
 * Do not enable USB HID on the BLE-only halves or create more endpoints. */
static const struct device *const port = DEVICE_DT_GET(DT_NODELABEL(board_cdc_acm_uart));
static const char identity[] = "LISMFW1|xiao_ble|" UPDATE_ROLE "|" STRINGIFY(LISM_WEB_RELEASE)
                               "|" LISM_WEB_BUILD "|27000|e4000|ble1|END";
static struct update_gate gate;
static struct update_line input;
static char command[32], output[288];
static volatile bool pending;
static size_t sent, total;
static bool accepted;
static void reboot_dfu(struct k_work *work) {
    ARG_UNUSED(work);
    nrf_power_gpregret_set(NRF_POWER, 0, 0x4e);
    sys_reboot(SYS_REBOOT_WARM);
}
K_WORK_DELAYABLE_DEFINE(enter_dfu, reboot_dfu);

static void reply_work(struct k_work *work) {
    ARG_UNUSED(work);
    uint32_t dtr = 0;
    if (uart_line_ctrl_get(port, UART_LINE_CTRL_DTR, &dtr) || !dtr || accepted) {
        gate.challenge = 0; pending = false; return;
    }
    /* Nordic S140 information block, SD_FWID_GET(MBR_SIZE). Check it
     * before any erase, including on XIAOs with an older SoftDevice. */
    unsigned fwid = sys_read16(0x300cu);
    int n;
    if (lism_ota_installing()) { pending=false; return; }
    if (!strcmp(command, "zfu1 info")) {
        gate.issued = k_uptime_get_32();
        gate.challenge = sys_rand32_get();
        if (!gate.challenge) gate.challenge = 1;
        n = snprintf(output,sizeof(output),
            "zfu1 info product=linus-lism;side=" UPDATE_ROLE ";version=" STRINGIFY(LISM_WEB_RELEASE)
            ";compat=1;bootloader=adafruit-nrf52;fwid=%04x;id=%08x%08x;image=%s;state=%s;nonce=%08x\r\n",
            fwid, (unsigned)NRF_FICR->DEVICEID[1],(unsigned)NRF_FICR->DEVICEID[0],identity,
            lism_update_permit(false), (unsigned)gate.challenge);
    } else if (update_consume(&gate,command,k_uptime_get_32()) && fwid == 0x0123) {
        const char *state = lism_update_permit(true);
        if (!strcmp(state,"ready")) {
            accepted = true;
            n = snprintf(output,sizeof(output),"zfu1 ok\r\n");
            k_work_reschedule(&enter_dfu,K_MSEC(400));
        } else n = snprintf(output,sizeof(output),"zfu1 denied %s\r\n",state);
    } else {
        n = snprintf(output,sizeof(output),"zfu1 denied\r\n");
    }
    if (n <= 0 || (size_t)n >= sizeof(output)) { pending=false; return; }
    unsigned k = irq_lock();
    sent=0; total=(size_t)n;
    uart_irq_tx_enable(port);
    irq_unlock(k);
}
K_WORK_DEFINE(respond,reply_work);

static void serial_irq(const struct device *dev, void *user) {
    ARG_UNUSED(user);
    uint8_t bytes[32];
    if (!uart_irq_update(dev)) return;
    if (uart_irq_rx_ready(dev)) {
        int n;
        while ((n=uart_fifo_read(dev,bytes,sizeof(bytes)))>0) {
            for(int i=0;i<n;i++) {
                if (pending) continue;
                if (update_feed(&input,bytes[i],command)) {
                    pending=true;
                    if (k_work_submit(&respond)<0) pending=false;
                }
            }
        }
    }
    if (uart_irq_tx_ready(dev) && total) {
        int n=uart_fifo_fill(dev,(const uint8_t *)output+sent,total-sent);
        if(n>0) sent+=(size_t)n;
        if(sent==total) { uart_irq_tx_disable(dev); total=0; pending=false; }
    }
}
static int init_window(void) {
    if(!device_is_ready(port)) return -ENODEV;
    int rc=uart_irq_callback_user_data_set(port,serial_irq,NULL);
    if(rc) return rc;
    uart_irq_rx_enable(port);
    return 0;
}
SYS_INIT(init_window, APPLICATION, 98);
