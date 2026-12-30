"""Bounded runtime access to the pinned, already-patched LisM input engines."""
from pathlib import Path
import sys
from source_util import replace, function

def generate(app, out, root):
    include = '#include <studio/engine.h>\nint zmk_event_manager_handle_from(zmk_event_t *,uint8_t);\n'
    t=(app/'src/keymap.c').read_text()
    t='#include <studio/game_hold.h>\n'+include+t
    anchor='    return zmk_behavior_invoke_binding(binding, event, pressed);'
    t=replace(t,anchor,'    if(lism_game_binding(binding,&event,pressed))return ZMK_BEHAVIOR_OPAQUE;\n'+anchor)
    t += r'''
static const char *studio_stock_names[]={ZMK_KEYMAP_LAYERS_FOREACH_SEP(LAYER_NAME,(,))};
void lism_studio_keymap_export(struct lism_model *m) {
    BUILD_ASSERT(ZMK_KEYMAP_LAYERS_LEN==LISM_MODEL_LAYERS && ZMK_KEYMAP_LEN==LISM_MODEL_KEYS);
    for(unsigned l=0;l<LISM_MODEL_LAYERS;l++) {
        strncpy(m->layers[l],studio_stock_names[l],sizeof(m->layers[l])-1);
        for(unsigned p=0;p<LISM_MODEL_KEYS;p++)
            lism_studio_model_binding(m,&m->bindings[l][p],&zmk_stock_keymap[l][p]);
    }
}
void lism_studio_keymap_apply(const struct lism_model *m) {
    for(unsigned l=0;l<LISM_MODEL_LAYERS;l++) {
        memcpy(zmk_keymap_layer_names[l],m->layers[l],MIN(sizeof(zmk_keymap_layer_names[l]),sizeof(m->layers[l])));
        zmk_keymap_layer_names[l][sizeof(zmk_keymap_layer_names[l])-1]=0;
        for(unsigned p=0;p<LISM_MODEL_KEYS;p++)zmk_keymap[l][p]=lism_studio_native_binding(m,&m->bindings[l][p]);
        keymap_layer_orders[l]=l;
    }
}
'''
    (out/'studio_keymap.c').write_text(t)

    t=include+(out/'combo.c').read_text()
    t=replace(t,'#define MAX_COMBO_KEYS sizeof(union {DT_INST_FOREACH_CHILD(0, COMBOS_KEYS_BYTE_ARRAY)})',
        '#define MAX_COMBO_KEYS LISM_MODEL_COMBO_KEYS')
    t=replace(t,'static const struct combo_cfg combos[] = {','static const struct combo_cfg studio_combo_defaults[] = {')
    t=replace(t,'#define COMBO_CHILDREN_COUNT (0 DT_INST_FOREACH_CHILD(0, COMBO_ONE))',
        '#define COMBO_CHILDREN_COUNT LISM_MODEL_COMBOS\nstatic struct combo_cfg combos[LISM_MODEL_COMBOS];')
    t=replace(t,'static int combo_init(void) {','static int combo_init(void) {\n    memcpy(combos,studio_combo_defaults,sizeof(studio_combo_defaults));')
    t+=r'''
void lism_studio_combo_export(struct lism_model *m) {
    /* Later factory reads must not see the reordered, edited engine slots. */
    BUILD_ASSERT(ARRAY_SIZE(studio_combo_defaults)<=LISM_MODEL_COMBOS);
    for(unsigned i=0;i<ARRAY_SIZE(studio_combo_defaults);i++) {
        const struct combo_cfg *c=&studio_combo_defaults[i];struct lism_model_combo *o=&m->combos[i];
        if(!c->key_position_len)continue;
        o->count=c->key_position_len;o->enabled=1;o->slow_release=c->slow_release?1:2;
        o->timeout_ms=c->timeout_ms;o->prior_idle_ms=c->require_prior_idle_ms;o->layers=c->layer_mask;
        for(unsigned p=0;p<o->count;p++)o->positions[p]=c->key_positions[p];
        lism_studio_model_binding(m,&o->binding,&c->behavior);
    }
}
bool lism_studio_combo_idle(void) {
    return !pressed_keys_count && !active_combo_count && !k_work_busy_get(&timeout_task.work);
}
void lism_studio_combo_apply(const struct lism_model *m) {
    memset(combos,0,sizeof(combos));memset(combo_lookup,0,sizeof(combo_lookup));
    unsigned next=0;
    /* Candidate lookup relies on shortest first. Stable editor IDs remain in
     * the model; engine slots may be reordered only at a quiescent boundary. */
    for(unsigned count=2;count<=LISM_MODEL_COMBO_KEYS;count++)for(unsigned i=0;i<LISM_MODEL_COMBOS;i++) {
        const struct lism_model_combo *c=&m->combos[i];
        if(!c->enabled || c->count!=count)continue;
        struct combo_cfg *o=&combos[next];o->key_position_len=c->count;
        o->timeout_ms=c->timeout_ms;o->require_prior_idle_ms=c->prior_idle_ms;
        o->layer_mask=c->layers;o->slow_release=c->slow_release==1;
        o->behavior=lism_studio_native_binding(m,&c->binding);
        for(unsigned p=0;p<c->count;p++)o->key_positions[p]=c->positions[p];
        initialize_combo(next++);
    }
}
'''
    (out/'combo.c').write_text(t)

    t=include+(out/'behavior_hold_tap.c').read_text()
    t=replace(t,'static const struct behavior_hold_tap_config behavior_hold_tap_config_##n',
        'static struct behavior_hold_tap_config behavior_hold_tap_config_##n')
    t+=r'''
static struct behavior_hold_tap_config *studio_holdtap(unsigned i) {
    return (struct behavior_hold_tap_config *)(i?DEVICE_DT_GET(DT_NODELABEL(lt)):DEVICE_DT_GET(DT_NODELABEL(mt)))->config;
}
void lism_studio_holdtap_export(struct lism_model *m) {
    for(unsigned i=0;i<2;i++) {
        const struct behavior_hold_tap_config *c=studio_holdtap(i);
        m->holdtap[i]=(struct lism_model_holdtap){c->tapping_term_ms,c->quick_tap_ms,c->require_prior_idle_ms,c->flavor,
            c->retro_tap|(c->hold_while_undecided<<1)|(c->hold_while_undecided_linger<<2)|(c->hold_trigger_on_release<<3)};
    }
}
bool lism_studio_holdtap_idle(void) {
    if(undecided_hold_tap)return false;
    for(unsigned i=0;i<ARRAY_SIZE(active_hold_taps);i++)
        if(active_hold_taps[i].position!=ZMK_BHV_HOLD_TAP_POSITION_NOT_USED || k_work_busy_get(&active_hold_taps[i].work.work))return false;
    for(unsigned i=0;i<ARRAY_SIZE(captured_events);i++)if(captured_events[i].tag!=ET_NONE)return false;
    return true;
}
void lism_studio_holdtap_apply(const struct lism_model *m) {
    for(unsigned i=0;i<2;i++) {
        struct behavior_hold_tap_config *c=studio_holdtap(i);const struct lism_model_holdtap *h=&m->holdtap[i];
        c->tapping_term_ms=h->term;c->quick_tap_ms=h->quick;c->require_prior_idle_ms=h->prior;c->flavor=h->flavor;
        c->retro_tap=h->flags&1;c->hold_while_undecided=h->flags&2;
        c->hold_while_undecided_linger=h->flags&4;c->hold_trigger_on_release=h->flags&8;
    }
}
'''
    (out/'behavior_hold_tap.c').write_text(t)

    t=include+((out/'event_manager.c').read_text() if (out/'event_manager.c').exists() else (app/'src/event_manager.c').read_text())
    t=replace(t,'int zmk_event_manager_handle_from(zmk_event_t *event, uint8_t start_index) {',
        'static int studio_event_handle_impl(zmk_event_t *event, uint8_t start_index) {')
    marker='int zmk_event_manager_raise(zmk_event_t *event)'
    assert marker in t
    t=t.replace(marker,r'''
int zmk_event_manager_handle_from(zmk_event_t *event,uint8_t start_index) {
    lism_studio_event_enter(event,start_index);
    int rc=lism_studio_position_allowed(event)?studio_event_handle_impl(event,start_index):0;
    lism_studio_event_exit();return rc;
}
'''+marker,1)
    (out/'event_manager.c').write_text(t)

    t=include+(app/'src/main.c').read_text()
    t=replace(t,'    settings_load();','    settings_load();\n    lism_studio_model_start();')
    (out/'studio_main.c').write_text(t)

    t=include+(app/'src/behavior_queue.c').read_text()
    t+=r'''
bool lism_studio_behavior_queue_idle(void) {
    return !k_msgq_num_used_get(&zmk_behavior_queue_msgq) && !k_work_busy_get(&queue_work.work);
}
'''
    (out/'studio_behavior_queue.c').write_text(t)

    p=out/'input_listener.c'
    t='#include <studio/config.h>\n'+(p.read_text() if p.exists() else (app/'src/pointing/input_listener.c').read_text())
    old=function(t,'input_handler')
    t=replace(t,old,old.replace('{','{\n    if(!lism_studio_pointer_event(evt))return;',1))
    t='#include <studio/radio.h>\n'+t
    t=replace(t,'mask & BIT(0) && zmk_keymap_layer_active(layer)',
        'mask & BIT(0) && (evt->dev==DEVICE_DT_GET(DT_NODELABEL(trackball_split_input_right)) ? lism_wheel_override(layer) : zmk_keymap_layer_active(layer))')
    t=replace(t,'    int ret = filter_with_input_config(config, data, evt);',
        """    int ret = filter_with_input_config(config, data, evt);
    if(ret==0 && evt->dev==DEVICE_DT_GET(DT_NODELABEL(trackball_split_input_right)) &&
       evt->type==INPUT_EV_REL && evt->code==INPUT_REL_HWHEEL && lism_wheel_reverse())
        evt->value=evt->value==INT32_MIN?INT32_MAX:-evt->value;""")
    p.write_text(t)
    from prepare_studio_rpc import prepare
    prepare(app,out)

if __name__=='__main__':generate(*map(Path,sys.argv[1:4]))
