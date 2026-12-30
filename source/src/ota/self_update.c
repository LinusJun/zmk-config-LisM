/* SPDX-License-Identifier: MIT
 * Adapted from 4mplelab/zmk-feature-web-firmware-updater
 * 84ca8ea473e5477d2889f42d2d20ba3fb3d8f9aa, see LICENSE.
 * Transport, authenticated descriptor and final vector commit are LisM additions. */
// Update this half without the bootloader.
//
// The new image (the raw bytes of the code partition, as in the .uf2) is received into the
// external QSPI flash, checked (size, CRC-32, vector table), then a function running from RAM with
// interrupts off copies it over the code partition and resets. The Adafruit nRF52 bootloader keeps
// its settings (bank_0 valid, bank_0_crc 0) and only checks that the app's first words are not
// empty, so it starts the new image.
//
// Safety, in the RAM function:
//   1. read the whole staged image the way the copy will and check its CRC: on a mismatch, reset
//      with nothing erased (the running firmware stays);
//   2. erase the app's first page first, then copy pages 1..N-1: a power cut from here leaves the
//      first page empty and the bootloader stays in DFU mode (recoverable over USB);
//   3. check the CRC of what is now in flash, then write the first page last; a mismatch leaves it
//      empty (DFU mode), never a broken image that starts.
// QSPI waits are bounded. The settings partition and bootloader are never written.

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>

#include <nrf.h>

#include "ota.h"
#include <stdlib.h>
#include "issuer.h"
#include <zephyr/random/random.h>
#include <zephyr/sys/sys_io.h>
#include <zmk/battery.h>
#include <mbedtls/sha256.h>
#include "p256-m.h"
static uint8_t digest[32];
static mbedtls_sha256_context hash_ctx;

LOG_MODULE_REGISTER(lism_ota, CONFIG_ZMK_LOG_LEVEL);

// Only where the keyboard's config says: a partition of the external flash set aside for this (anything
// else there, a file system or a display's pictures, stays untouched).
#if !DT_HAS_CHOSEN(zmk_web_firmware_updater_staging)
#error "zmk-feature-web-firmware-updater: self-update needs chosen zmk,web-firmware-updater-staging (a partition of the external QSPI flash, see the README)"
#endif
#define STAGING_PART DT_CHOSEN(zmk_web_firmware_updater_staging)
#define STAGING_NODE DT_MTD_FROM_FIXED_PARTITION(STAGING_PART)
BUILD_ASSERT(DT_NODE_HAS_COMPAT(STAGING_NODE, nordic_qspi_nor),
             "zmk-feature-web-firmware-updater: the staging partition must be on a nordic,qspi-nor flash");

#define APP_START FIXED_PARTITION_OFFSET(code_partition)
#define APP_MAX FIXED_PARTITION_SIZE(code_partition)
#define STAGING_OFFSET DT_REG_ADDR(STAGING_PART)
#define STAGING_SIZE DT_REG_SIZE(STAGING_PART)
#define PAGE 4096u
#define EXT_SECTOR 4096u
#define DFU_MAGIC_SKIP 0x6d // Adafruit nRF52 bootloader: start the app without the double-reset wait
#define APPLY_DELAY_MS 1500  // let the reply leave first

BUILD_ASSERT(STAGING_OFFSET % EXT_SECTOR == 0, "the staging partition must start on a 4 KB sector");
BUILD_ASSERT(STAGING_SIZE >= APP_MAX, "the staging partition must hold the whole code partition");

static const struct device *const ext = DEVICE_DT_GET(STAGING_NODE);

static uint32_t stage_size;
static uint32_t stage_crc;
static uint32_t erased_upto;
static uint32_t written;

/* DATA needs one aligned packet, including duplicate comparison. The whole
 * erase page exists only for CHECK and from accepted APPLY through reset.
 * ota_lock serializes callers. The installer runs with committed pinned and
 * never frees, waits for memory, or invokes flash-resident code during copy. */
BUILD_ASSERT((OTA_MAX - OTA_PREFIX) % 4 == 0);
BUILD_ASSERT(IS_ENABLED(CONFIG_COMMON_LIBC_MALLOC) && CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE < 0);
static uint32_t packet_buf[(OTA_MAX - OTA_PREFIX) / 4];
static uint32_t *page_buf;
static int acquire_page(void) {
    if (page_buf) return -EBUSY;
    page_buf = malloc(PAGE);
    if (!page_buf) return -ENOMEM;
    if (((uintptr_t)page_buf & 3u) != 0) {
        free(page_buf);
        page_buf = NULL;
        return -EFAULT;
    }
    return 0;
}
static void release_page(void) {
    free(page_buf);
    page_buf = NULL;
}

BUILD_ASSERT(APP_START == 0x27000 && APP_START + APP_MAX == 0xe4000);
BUILD_ASSERT(LISM_WEB_RELEASE <= 255 && sizeof(LISM_WEB_BUILD)==17);
static int zfu_self_supported(void) {
    if (sys_read16(0x300cu) != 0x0123 || NRF_FICR->CODEPAGESIZE != PAGE ||
        NRF_FICR->CODESIZE != 256) return -ENOTSUP;
    if (!device_is_ready(ext)) {
        return -ENODEV;
    }
    // bootloader_settings_t of the Adafruit nRF52 bootloader: bank_0 (16 bits), bank_0_crc (16 bits).
    uint32_t settings = *(volatile uint32_t *)0xff000u;
    if ((settings & 0xFFFF) != 0x0001 || (settings >> 16) != 0) {
        LOG_WRN("Self-update off: bootloader settings %08x (needs a valid bank 0 without CRC)", settings);
        return -ENOTSUP;
    }
    return 0;
}

static int stage_begin(uint32_t size, uint32_t crc, const uint8_t *data, size_t len) {
    int err = zfu_self_supported();
    if (err) {
        return err;
    }
    // The address the image was built for, when given: it must be where it is copied to.
    if (len >= 4 && sys_get_le32(data) != APP_START) {
        return -EFAULT;
    }
    if (size < PAGE || size > APP_MAX || (size % 4)) {
        return -EFBIG;
    }
    stage_size = size;
    stage_crc = crc;
    erased_upto = 0;
    written = 0;
    return 0;
}

static int stage_data(uint32_t off, const uint8_t *data, size_t len) {
    if (stage_size == 0 || len == 0 || len > sizeof(packet_buf) || off > stage_size || len > stage_size - off || (off | len) % 4) {
        return -EINVAL;
    }
    if (off + len <= written) {
        /* Accept an exact retransmission only, without wearing the flash. */
        int rc = flash_read(ext, STAGING_OFFSET + off, packet_buf, len);
        return rc ? rc : (memcmp(packet_buf, data, len) ? -EBADMSG : 0);
    }
    if (off != written) {
        return -EINVAL;
    }
    while (erased_upto < off + len) {
        int err = flash_erase(ext, STAGING_OFFSET + erased_upto, EXT_SECTOR);
        if (err) {
            return err;
        }
        erased_upto += EXT_SECTOR;
    }
    memcpy(packet_buf, data, len);
    int err = flash_write(ext, STAGING_OFFSET + off, packet_buf, len);
    if (err) {
        return err;
    }
    written += len;
    return 0;
}

static int stage_check(void) {
    if (!page_buf || stage_size == 0 || written != stage_size) {
        return -EINVAL;
    }
    uint8_t actual[32];
    mbedtls_sha256_init(&hash_ctx);
    if (mbedtls_sha256_starts(&hash_ctx, 0)) return -EIO;
    uint32_t crc = 0;
    for (uint32_t off = 0; off < stage_size; off += PAGE) {
        uint32_t n = MIN(PAGE, stage_size - off);
        int err = flash_read(ext, STAGING_OFFSET + off, page_buf, n);
        if (err) {
            return err;
        }
        if (off == 0) {
            uint32_t sp = page_buf[0], reset = page_buf[1];
            if ((sp & 7u) || sp <= 0x20000000u || sp > 0x20040000u || !(reset & 1u) || reset < APP_START ||
                reset >= APP_START + stage_size) {
                return -ENOEXEC;
            }
        }
        if (mbedtls_sha256_update(&hash_ctx, (const uint8_t *)page_buf, n)) return -EIO;
        crc = crc32_ieee_update(crc, (const uint8_t *)page_buf, n);
    }
    if (mbedtls_sha256_finish(&hash_ctx, actual)) return -EIO;
    mbedtls_sha256_free(&hash_ctx);
    return crc == stage_crc && !memcmp(actual, digest, sizeof(digest)) ? 0 : -EBADMSG;
}

// ---- RAM only below: no calls into flash, interrupts off. ----

static __ramfunc void nvmc_wait(void) {
    while (NRF_NVMC->READY == 0) {
    }
}

static __ramfunc void page_erase(uint32_t addr) {
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
    __DSB();
    NRF_NVMC->ERASEPAGE = addr;
    nvmc_wait();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    __DSB();
}

static __ramfunc void page_write(uint32_t addr) {
    volatile uint32_t *dst = (volatile uint32_t *)addr;
    volatile uint32_t *src = page_buf;
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
    __DSB();
    // Publish the initial stack pointer only after verifying all other vector-page words.
    for (uint32_t i = (addr == APP_START); i < PAGE / 4; i++) {
        uint32_t w = src[i];
        if (w != 0xFFFFFFFFu) {
            dst[i] = w;
            nvmc_wait();
        }
    }
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    __DSB();
}

// Wait for the QSPI READY event; false after about 1 s.
static __ramfunc bool qspi_wait(void) {
    for (uint32_t n = 0; n < 16000000u; n++) {
        if (NRF_QSPI->EVENTS_READY) {
            return true;
        }
    }
    return false;
}

static __ramfunc bool ext_read(uint32_t off) {
    NRF_QSPI->READ.SRC = STAGING_OFFSET + off;
    NRF_QSPI->READ.DST = (uint32_t)page_buf;
    NRF_QSPI->READ.CNT = PAGE;
    NRF_QSPI->EVENTS_READY = 0;
    NRF_QSPI->TASKS_READSTART = 1;
    return qspi_wait();
}

static __ramfunc void reset_now(uint8_t gpregret) {
    NRF_POWER->GPREGRET = gpregret;
    __DSB();
    SCB->AIRCR = (0x5FAu << SCB_AIRCR_VECTKEY_Pos) | SCB_AIRCR_SYSRESETREQ_Msk;
    __DSB();
    for (;;) {
    }
}

static __ramfunc void feed_wdt(void) {
    if (NRF_WDT->RUNSTATUS) {
        for (int i = 0; i < 8; i++) {
            if (NRF_WDT->RREN & (1u << i)) {
                NRF_WDT->RR[i] = WDT_RR_RR_Reload;
            }
        }
    }
}

static __ramfunc uint32_t crc_update(uint32_t crc, const volatile uint8_t *p, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

static __ramfunc void copy_and_reset(uint32_t size, uint32_t want_crc) {
    uint32_t pages = (size + PAGE - 1) / PAGE;
    uint32_t crc;

    NRF_NVMC->ICACHECNF = 0; // read back what was written, not a cached line

    // nrfx deactivates and disables the QSPI after each operation: enable and activate it again.
    NRF_QSPI->ENABLE = 1;
    NRF_QSPI->EVENTS_READY = 0;
    NRF_QSPI->TASKS_ACTIVATE = 1;
    if (!qspi_wait()) {
        reset_now(0);
    }

    // 1. Read and check the whole image. Nothing is erased yet.
    crc = 0xFFFFFFFFu;
    for (uint32_t p = 0; p < pages; p++) {
        feed_wdt();
        if (!ext_read(p * PAGE)) {
            reset_now(0);
        }
        crc = crc_update(crc, (const volatile uint8_t *)page_buf, MIN(PAGE, size - p * PAGE));
    }
    if (~crc != want_crc) {
        reset_now(0);
    }

    // 2. Copy, first page erased first.
    page_erase(APP_START);
    for (uint32_t p = 1; p < pages; p++) {
        feed_wdt();
        if (!ext_read(p * PAGE)) {
            reset_now(0);
        }
        page_erase(APP_START + p * PAGE);
        page_write(APP_START + p * PAGE);
    }

    // 3. Check what is in flash now, then write the first page.
    feed_wdt();
    if (!ext_read(0)) {
        reset_now(0);
    }
    crc = crc_update(0xFFFFFFFFu, (const volatile uint8_t *)page_buf, MIN(PAGE, size));
    for (uint32_t p = 1; p < pages; p++) {
        feed_wdt();
        crc = crc_update(crc, (const volatile uint8_t *)(APP_START + p * PAGE), MIN(PAGE, size - p * PAGE));
    }
    if (~crc != want_crc) {
        reset_now(0);
    }
    page_write(APP_START);
    volatile uint32_t *vectors = (volatile uint32_t *)APP_START;
    for (unsigned i = 1; i < PAGE/4; ++i) {
        if (vectors[i] != ((volatile uint32_t *)page_buf)[i]) reset_now(0);
    }
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
    __DSB();
    vectors[0] = page_buf[0];
    nvmc_wait();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    __DSB();
    reset_now(DFU_MAGIC_SKIP);
}

// ---- back in flash ----
static K_MUTEX_DEFINE(ota_lock);
static atomic_t committed;
static uint32_t nonce;
static int64_t expires;
static bool checked;
static bool wired(void) { return (NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk) != 0; }
static bool powered(void) {
    uint8_t b = zmk_battery_state_of_charge();
    return wired() || (b >= 40 && b <= 100);
}
bool lism_ota_installing(void) { return atomic_get(&committed); }

static void install(struct k_work *work) {
    if (!zfu_self_supported() && !stage_check() && powered()) {
        __disable_irq();
        __DSB();
        __ISB();
        copy_and_reset(stage_size, stage_crc);
    }
    /* Drop reservations and reconnect to the unchanged image. */
    NVIC_SystemReset();
}
static K_WORK_DELAYABLE_DEFINE(apply_work,install);

static int authorize_header(const uint8_t *h, const uint8_t build[8]) {
    if (memcmp(h,"LISMOTA1",8) || h[8]!=OTA_ROLE || h[10]!=1 || h[11] ||
        sys_get_le32(h+12)!=APP_START) return -EPROTONOSUPPORT;
    if (h[9]<LISM_WEB_RELEASE || (h[9]==LISM_WEB_RELEASE && memcmp(h+56,build,8)))
        return -EPERM;
    uint8_t sum[32];
    if (mbedtls_sha256(h,64,sum,0) || p256_ecdsa_verify(h+64,issuer,sum,32))
        return -EACCES;
    memcpy(digest,h+24,32);
    return stage_begin(sys_get_le32(h+16),sys_get_le32(h+20),h+12,4);
}

/* Requests are bound to one volatile, authenticated transfer. An interrupted
 * session never resumes an install, even after a power cycle. */
static int process(const uint8_t *in,size_t n,uint8_t *out) {
    if (n<OTA_PREFIX || n>OTA_MAX || in[0]!=OTA_ROLE) return -EINVAL;
    if (lism_ota_installing()) return -EBUSY;
    uint8_t build[8];
    if (hex2bin(LISM_WEB_BUILD,16,build,8)!=8) return -EIO;
    uint32_t off=sys_get_le32(in+6);
    size_t len=n-OTA_PREFIX;
    uint8_t op=in[1];
    if ((len && op!=OTA_BEGIN && op!=OTA_DATA) || (off && op!=OTA_DATA)) return -EINVAL;
    memset(out,0,OTA_REPLY);
    if (op==OTA_ID || op==OTA_PROBE) {
        sys_put_le32(NRF_FICR->DEVICEID[0],out+8);
        sys_put_le32(NRF_FICR->DEVICEID[1],out+12);
        if (op==OTA_ID) { memcpy(out,build,8); return 0; }
        nonce=sys_rand32_get() | 1u;
        stage_size=written=0;
        checked=false;
        expires=k_uptime_get()+120000;
        out[0]=OTA_ROLE;
        out[1]=LISM_WEB_RELEASE;
        out[2]=zmk_battery_state_of_charge();
        out[3]=(!zfu_self_supported()?1:0) | (powered()?2:0) | (wired()?4:0);
        sys_put_le32(nonce,out+4);
        return 0;
    }
    if (!nonce || nonce!=sys_get_le32(in+2) || k_uptime_get()>expires) return -ESTALE;
    if (op==OTA_ABORT) { nonce=stage_size=written=0; checked=false; return 0; }
    if (!powered()) return -EAGAIN;
    int rc;
    switch (op) {
    case OTA_BEGIN:
        if (len!=128) return -EINVAL;
        checked=false; stage_size=written=0;
        rc=authorize_header(in+OTA_PREFIX,build);
        break;
    case OTA_DATA:
        if (checked) return -EBUSY;
        rc=stage_data(off,in+OTA_PREFIX,len);
        break;
    case OTA_CHECK:
        checked=false;
        if (!stage_size || written != stage_size) return -EINVAL;
        rc=acquire_page();
        if (rc) return rc;
        rc=stage_check();
        release_page();
        checked=!rc;
        break;
    case OTA_APPLY:
        if (!checked || !stage_size || written!=stage_size || zfu_self_supported()) return -EPERM;
        /* No flash writes have been authorized yet. Fail before the
         * reservation if there is no contiguous page to pin. */
        rc=acquire_page();
        if (rc) return rc;
        atomic_set(&committed,1);
        rc=k_work_reschedule(&apply_work,K_MSEC(APPLY_DELAY_MS));
        if (rc<0) { release_page(); atomic_clear(&committed); return rc; }
        rc=0;
        break;
    default: return -ENOTSUP;
    }
    if (!rc) {
        expires=k_uptime_get()+120000;
        sys_put_le32(written,out);
        sys_put_le32(nonce,out+4);
        out[8]=op;
        out[9]=OTA_ROLE;
    }
    return rc;
}
int lism_ota_local(const uint8_t *in,size_t n,uint8_t *out) {
    if (k_mutex_lock(&ota_lock,K_NO_WAIT)) return -EBUSY;
    int rc=process(in,n,out);
    k_mutex_unlock(&ota_lock);
    return rc;
}
