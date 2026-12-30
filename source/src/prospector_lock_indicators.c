/*
 * LisM OPERATOR status-screen extension.
 *
 * Extend the Prospector OPERATOR modifier row with host-controlled Caps Lock
 * and Num Lock indicators. All six labels share one flex container, font, baseline, and separator style.
 * Modifier order comes from the Prospector GACS generic configuration; labels are shortened to fit.
 */

#include <lvgl.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>

#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/events/hid_indicators_changed.h>
#include <zmk/hid_indicators.h>

LV_FONT_DECLARE(FG_Medium_20);

#define HID_INDICATOR_NUM_LOCK 0x01
#define HID_INDICATOR_CAPS_LOCK 0x02

#if defined(CONFIG_SHIELD_LISM_DONGLE) && defined(CONFIG_LISM_BLE_RETURN)
#include "ble_route/palette.h"
#define COLOR_INACTIVE LISM_SUBTLE
#define COLOR_CAPS_ACTIVE LISM_PAINT(0xffbf00,LISM_WHITE)
#define COLOR_NUM_ACTIVE LISM_PAINT(0xb1e5f0,LISM_WHITE)
#define COLOR_SEPARATOR LISM_RULE
#else
#define COLOR_INACTIVE 0x3b527c
#define COLOR_CAPS_ACTIVE 0xffbf00
#define COLOR_NUM_ACTIVE 0xb1e5f0
#define COLOR_SEPARATOR 0x606060
#endif

struct lock_indicator_state {
    uint8_t indicators;
};

static lv_obj_t *caps_label;
static lv_obj_t *num_label;
static struct k_work_delayable deferred_init_work;
static struct k_work display_init_work;

static lv_obj_t *get_operator_modifier_row(lv_obj_t *screen) {
    if (lv_obj_get_child_cnt(screen) < 5) {
        return NULL;
    }

    /* OPERATOR creates its modifier container first. Its children alternate
     * label/separator, giving label indices 0, 2, 4, and 6. */
    lv_obj_t *modifiers = lv_obj_get_child(screen, 0);
    if (lv_obj_get_child_cnt(modifiers) < 7) {
        return NULL;
    }

    lv_obj_set_pos(modifiers, 10, 8);
    lv_obj_set_size(modifiers, lv_obj_get_width(screen) - 20, 24);

#if IS_ENABLED(CONFIG_LISM_XIAO147_TOUCH)
    /*
     * The stock OPERATOR layout assumes a taller 240x280 display. Reflow its
     * five root widgets for the Seeed panel's 320x172 landscape geometry.
     * Keep the same widgets and event subscriptions as the working dongle.
     */
    lv_obj_set_pos(modifiers, 10, 3);
    lv_obj_set_size(modifiers, 300, 24);

    lv_obj_t *wpm = lv_obj_get_child(screen, 1);
    /*
     * Keep the live WPM animation but shorten its vertical bars. This leaves
     * room for the six status labels and the bottom battery/output widgets.
     * The peak indicator is part of the same child range as the bars.
     */
    lv_obj_set_pos(wpm, 10, 28);
    lv_obj_set_size(wpm, 260, 65);
    lv_obj_set_style_transform_pivot_x(wpm, 0, LV_PART_MAIN);
    lv_obj_set_style_transform_scale_x(wpm, 295, LV_PART_MAIN);
    uint32_t wpm_children = lv_obj_get_child_cnt(wpm);
    if (wpm_children >= 3) {
        for (uint32_t i = 0; i < wpm_children - 2; i++) {
            lv_obj_set_height(lv_obj_get_child(wpm, i), 65);
        }
        lv_obj_align(lv_obj_get_child(wpm, wpm_children - 1), LV_ALIGN_BOTTOM_RIGHT,
                     0, 0);
    }

    lv_obj_set_pos(lv_obj_get_child(screen, 2), 10, 98); /* layer dots */
    lv_obj_set_pos(lv_obj_get_child(screen, 3), 10, 110); /* battery placeholder */
    lv_obj_set_pos(lv_obj_get_child(screen, 4), 194, 110); /* USB/BLE output */
#endif

    static const char *const modifier_labels[] = {"GUI", "ALT", "CTL", "SFT"};

    for (int label_index = 0; label_index < 4; label_index++) {
        lv_obj_t *label = lv_obj_get_child(modifiers, label_index * 2);
        lv_label_set_text(label, modifier_labels[label_index]);
        lv_obj_set_style_text_font(label, &FG_Medium_20, LV_PART_MAIN);
    }

    return modifiers;
}

static lv_obj_t *create_lock_label(lv_obj_t *parent, const char *text) {
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &FG_Medium_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_INACTIVE), LV_PART_MAIN);
    return label;
}

static void create_separator(lv_obj_t *parent) {
    lv_obj_t *separator = lv_obj_create(parent);
    lv_obj_set_size(separator, 2, 24);
    lv_obj_set_style_bg_color(separator, lv_color_hex(COLOR_SEPARATOR), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(separator, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(separator, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(separator, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(separator, 0, LV_PART_MAIN);
}

static bool create_lock_indicator_row(void) {
    lv_obj_t *screen = lv_scr_act();
    if (screen == NULL) {
        return false;
    }

    lv_obj_t *modifiers = get_operator_modifier_row(screen);
    if (modifiers == NULL) {
        return false;
    }

    create_separator(modifiers);
    caps_label = create_lock_label(modifiers, "CAP");
    create_separator(modifiers);
    num_label = create_lock_label(modifiers, "NUM");
    return true;
}

static void lock_indicator_update_cb(struct lock_indicator_state state) {
    if (caps_label == NULL || num_label == NULL) {
        if (!create_lock_indicator_row()) {
            k_work_reschedule(&deferred_init_work, K_MSEC(250));
            return;
        }
    }

    const bool caps_active = (state.indicators & HID_INDICATOR_CAPS_LOCK) != 0;
    const bool num_active = (state.indicators & HID_INDICATOR_NUM_LOCK) != 0;

    lv_obj_set_style_text_color(
        caps_label, lv_color_hex(caps_active ? COLOR_CAPS_ACTIVE : COLOR_INACTIVE), LV_PART_MAIN);
    lv_obj_set_style_text_color(
        num_label, lv_color_hex(num_active ? COLOR_NUM_ACTIVE : COLOR_INACTIVE), LV_PART_MAIN);
}

static struct lock_indicator_state lock_indicator_get_state(const zmk_event_t *eh) {
    const struct zmk_hid_indicators_changed *event =
        eh == NULL ? NULL : as_zmk_hid_indicators_changed(eh);

    return (struct lock_indicator_state){
        .indicators =
            event == NULL ? zmk_hid_indicators_get_current_profile() : event->indicators,
    };
}

void lism_locks_recolor(void) {
    if (caps_label && num_label) lock_indicator_update_cb(lock_indicator_get_state(NULL));
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_lism_lock_indicators, struct lock_indicator_state,
                            lock_indicator_update_cb, lock_indicator_get_state)
ZMK_SUBSCRIPTION(widget_lism_lock_indicators, zmk_hid_indicators_changed);

static void display_init_work_handler(struct k_work *work) {
    widget_lism_lock_indicators_init();
}

static void deferred_init_work_handler(struct k_work *work) {
    if (!zmk_display_is_initialized()) {
        k_work_reschedule(&deferred_init_work, K_MSEC(250));
        return;
    }

    k_work_submit_to_queue(zmk_display_work_q(), &display_init_work);
}

static int lism_lock_indicators_init(void) {
    k_work_init(&display_init_work, display_init_work_handler);
    k_work_init_delayable(&deferred_init_work, deferred_init_work_handler);
    k_work_schedule(&deferred_init_work, K_SECONDS(1));
    return 0;
}

SYS_INIT(lism_lock_indicators_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
