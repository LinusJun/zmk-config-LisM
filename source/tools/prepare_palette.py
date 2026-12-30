"""Install the selectable OPERATOR colors in the pinned local display copy."""
import re
from source_util import replace

def install(folder, root):
    palette = root/'src/ble_route/palette.h'
    colors = {
        'MOD_ACTIVE':'0xffdf39','MOD_INACTIVE':'0x737e90',
        'MOD_CAPS_WORD':'0xff9237','MOD_SEPARATOR':'0x323b48',
        'WPM_BAR_ACTIVE':'0xa6b8cf','WPM_BAR_INACTIVE':'0x20252b',
        'WPM_TEXT':'LISM_WHITE','LAYER_TEXT':'LISM_WHITE',
        'LAYER_DOT_ACTIVE':'LISM_WHITE','LAYER_DOT_INACTIVE':'0x353e4a',
        'USB_ACTIVE_BG':'0x26303b','USB_INACTIVE_BG':'0x545f70',
        'BLE_ACTIVE_BG':'0x26303b','BLE_INACTIVE_BG':'0x545f70',
        'OUTPUT_ACTIVE_TEXT':'LISM_WHITE','SLOT_ACTIVE_BG':'0x273547',
        'SLOT_INACTIVE_BG':'0x141a22','SLOT_TEXT':'0x929eaf',
    }
    h = folder/'display_colors.h'
    text = '#include "'+str(palette)+'"\n'+h.read_text()
    for name,rgb in colors.items():
        text,n=re.subn(r'(#define\s+DISPLAY_COLOR_'+name+r'\s+)(0x[0-9a-fA-F]+)',
                       lambda m:m[1]+'LISM_PAINT('+m[2]+','+rgb+')',text)
        if n!=1:raise ValueError('Unknown OPERATOR color '+name)
    h.write_text(text)
    def extend(name, extra, *edits):
        path=folder/(name+'.c')
        text=path.read_text()
        for before,after in edits:
            text=replace(text,before,after)
        path.write_text(text+'\n'+extra+'\n')
    extend('modifier_indicator', '''
void lism_modifiers_recolor(void) {
    modifier_indicator_update_cb(modifier_indicator_get_state(NULL));
    struct zmk_widget_modifier_indicator *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        /* Includes the two separators of the deferred CAP/NUM extension. */
        for (int i=1;i<lv_obj_get_child_count(widget->obj);i+=2)
            lv_obj_set_style_bg_color(lv_obj_get_child(widget->obj,i),
                                      lv_color_hex(DISPLAY_COLOR_MOD_SEPARATOR),0);
    }
}''')
    extend('layer_display', '''
void lism_layers_recolor(void) {
    layer_display_update_cb(layer_display_get_state(NULL));
}''', ('lv_color_hex(DISPLAY_COLOR_LAYER_DOT_ACTIVE)',
            'lv_color_hex(lism_vivid?lism_scanner_layer(i):DISPLAY_COLOR_LAYER_DOT_ACTIVE)'))
    extend('wpm_meter', '''
void lism_wpm_recolor(void) {
    struct zmk_widget_wpm_meter *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets,widget,node) {
        for(int i=0;i<WPM_BAR_COUNT;i++)
            lv_obj_set_style_bg_color(widget->bars[i],lv_color_hex(i<prev_active_bars?
                DISPLAY_COLOR_WPM_BAR_ACTIVE:DISPLAY_COLOR_WPM_BAR_INACTIVE),0);
        lv_obj_set_style_bg_color(widget->peak_indicator,lv_color_hex(LISM_PAINT(0x505050,LISM_WHITE)),0);
        lv_obj_set_style_text_color(widget->wpm_label,lv_color_hex(DISPLAY_COLOR_WPM_TEXT),0);
        lv_obj_set_style_text_color(widget->layer_label,lv_color_hex(lism_vivid?lism_scanner_layer(zmk_keymap_highest_layer_active()):DISPLAY_COLOR_LAYER_TEXT),0);
    }
}''',('lv_label_set_text(widget->layer_label, display_name);',
        '''lv_label_set_text(widget->layer_label, display_name);
        if(lism_vivid)lv_obj_set_style_text_color(widget->layer_label,lv_color_hex(lism_scanner_layer(state.index)),0);'''),
        ('lv_color_hex(0x505050)','lv_color_hex(LISM_PAINT(0x505050,LISM_WHITE))'))
    extend('output', '''
void lism_output_recolor(void) {
    output_cache_valid=false;
}''',
        ('static void set_slot_active(lv_obj_t *slot, bool active) {','''static void set_slot_active(lv_obj_t *slot, bool active, unsigned index) {
    lv_obj_t *label=lv_obj_get_child(slot,0);
    if (label) lv_obj_set_style_text_color(label,lv_color_hex(active?lism_slot_ink(index):
        LISM_PAINT(0x000000,DISPLAY_COLOR_SLOT_TEXT)),0);'''
        ),
        ('set_slot_active(widget->slots[i],false);','set_slot_active(widget->slots[i],false,i);'),
        ('set_slot_active(widget->slots[i], (i == active_profile_index));',
         'set_slot_active(widget->slots[i], (i == active_profile_index),i);'),
        ('lv_color_hex(DISPLAY_COLOR_SLOT_ACTIVE_BG)','lv_color_hex(LISM_PAINT(0x243849,DISPLAY_COLOR_SLOT_ACTIVE_BG))'),
        ('            set_ble_btn_state(widget->ble_btn,true);','''            set_ble_btn_state(widget->ble_btn,true);
            set_slot_active(widget->slots[remote.profile],true,remote.profile);'''))

    # The receiver reports whether the selected BLE slot is available, paired
    # or online. Standalone mode keeps a green BLE label and slot outline.
    from source_util import function
    f=folder/'output.c'
    s=f.read_text()
    old=function(s,'set_usb_btn_state')
    new=replace(old,'lv_color_hex(DISPLAY_COLOR_OUTPUT_ACTIVE_TEXT)',
                'lv_color_hex(LISM_PAINT(DISPLAY_COLOR_OUTPUT_ACTIVE_TEXT,LISM_USB_ACTIVE_INK))')
    s=replace(s,old,new)
    old=function(s,'set_ble_btn_state')
    new=replace(old,'lv_color_hex(DISPLAY_COLOR_OUTPUT_ACTIVE_TEXT)',
                'lv_color_hex(lism_vivid?lism_ble_ink:DISPLAY_COLOR_OUTPUT_ACTIVE_TEXT)')
    s=replace(s,old,new)
    s=replace(s,'lv_obj_set_style_bg_color(widget->ble_btn,lv_color_hex(LISM_STATUS_GREEN),0);',
        '''lv_obj_set_style_bg_color(widget->ble_btn,lv_color_hex(LISM_STATUS_GREEN),0);
            if(lism_vivid){
                lv_obj_set_style_text_color(lv_obj_get_child(widget->ble_btn,0),lv_color_black(),0);
            }''')
    s=replace(s,'lv_obj_set_style_bg_color(widget->slots[remote.profile],lv_color_hex(LISM_STATUS_GREEN),0);',
        '''lv_obj_set_style_border_color(widget->slots[remote.profile],lv_color_hex(LISM_STATUS_GREEN),0);
            lv_obj_set_style_border_width(widget->slots[remote.profile],1,0);''')
    f.write_text(s)
