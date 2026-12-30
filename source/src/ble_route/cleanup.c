/* SPDX-License-Identifier: MIT */
#include "../lism_disconnect.h"
#if defined(CONFIG_LISM_STUDIO)
#include <studio/config.h>
#endif
/* Called only by the serialized key-event worker / local route transition. */
static int releasing=-1;
bool lism_source_releasing(uint8_t source){return releasing==source;}
bool lism_disconnect_in_progress(void){return releasing>=0;}
void lism_ble_release_begin(uint8_t source){
    releasing=source;lism_combo_discard_source(source);lism_holdtap_discard_source(source);
#if defined(CONFIG_LISM_STUDIO)
    lism_studio_release_source(source);
#endif
}
void lism_ble_release_end(void){releasing=-1;}
