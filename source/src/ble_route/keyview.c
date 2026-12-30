/* SPDX-License-Identifier: MIT */
#include "keyview.h"
#include <errno.h>
#include <string.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>

/* Keep the R14 Studio snapshot and BLE identities entirely separate. */
/* R16 defaults to live keys. Valid R15 preferences, including an explicit
 * choice of bars or the wide ball, take precedence. No flash write on boot. */
static atomic_t preferences=KV_ENABLED;
/* A separate record lets older firmware continue to restore both layout bits.
 * Default to vivid only until the user explicitly chooses a palette. */
static atomic_t palette=1;
bool lism_view_vivid(void) { return atomic_get(&palette)!=0; }
uint8_t lism_view_flags(void) { return (uint8_t)atomic_get(&preferences); }
static int load_view(const char *name, size_t len, settings_read_cb read, void *arg) {
    if (!strcmp(name,"palette")) {
        uint8_t v;
        if (len!=1 || read(arg,&v,1)!=1 || v>1) v=1;
        atomic_set(&palette,v);
        return 0;
    }
    if (strcmp(name,"v1")) return -ENOENT;
    uint8_t byte = 0;
    if (len!=1 || read(arg,&byte,1)!=1 || (byte & ~KV_MASK)) byte=KV_ENABLED;
    atomic_set(&preferences,byte);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(lism_view,"lism_view",NULL,load_view,NULL,NULL);

/* The caller serializes configuration commands and enforces Studio ownership,
 * unlock, boot/revision freshness and input idle for writes. */
int lism_view_command(unsigned op, uint32_t value, uint32_t expected, uint8_t *out, size_t *n) {
    const bool theme=op==21 || op==22;
    const uint32_t mask=theme?1u:KV_MASK;
    atomic_t *record=theme?&palette:&preferences;
    uint8_t current=atomic_get(record);
    if (op==20 || op==22) {
        if ((value|expected) & ~mask) return -EINVAL;
        if (expected!=current) return -ESTALE;
        if (current!=value) {
            uint8_t next=(uint8_t)value;
            int rc=settings_save_one(theme?"lism_view/palette":"lism_view/v1",&next,sizeof(next));
            if (rc) return rc;
            atomic_set(record,next);
            current=next;
        }
    } else if ((op!=19 && op!=21) || value || expected) return -EINVAL;
    out[0]=1; out[1]=mask; out[2]=current; out[3]=0; *n=4;
    return 0;
}
