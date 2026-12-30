/* SPDX-License-Identifier: MIT */
#pragma once
#include "model.h"
struct lism_studio_status {
    uint32_t boot_id, active_revision, persisted_revision, snapshot_generation;
    uint32_t flags, role, model_size;
};
/* Protocol operations: 0 status, 1 read, 2 begin, 3 patch, 4 apply,
 * 5 save, 6 discard, 7 defaults, 8 read defaults, 9 abort. All mutations
 * carry boot + expected revision and are bound to a live transport epoch. */
int lism_studio_command(unsigned op,uint32_t boot,uint32_t revision,uint32_t offset,uint32_t token,
                        const void *data,size_t length,void *reply,size_t *reply_length);
void lism_studio_get_status(struct lism_studio_status *);
void lism_studio_transport_changed(void);
void lism_studio_release_source(uint8_t);
uint32_t lism_studio_transport_epoch(void);
void lism_studio_request_epoch(uint32_t);
bool lism_studio_request_current(void);
bool lism_studio_module_enabled(unsigned);
void lism_studio_pointer_options(uint16_t *,uint16_t *,uint16_t *,bool *);
void lism_pointer_reset(void);
struct input_event;
bool lism_studio_pointer_event(struct input_event *);

#if defined(CONFIG_SHIELD_LISM_DONGLE)
/* Android CDC is independent of HID selection. No global unlock. */
bool lism_usb_requested(void);
bool lism_usb_live(void);
bool lism_studio_usb_granted(void);
void lism_usb_refresh_transport(void);
#endif
