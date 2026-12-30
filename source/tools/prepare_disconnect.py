"""Source-scoped cleanup in pinned combo/hold-tap, only on actual link loss."""
from pathlib import Path
import sys
from source_util import replace
from source_util import function
def prepare(app,dest):
    app=Path(app);dest=Path(dest);dest.mkdir(parents=True,exist_ok=True)
    t='#include <lism_disconnect.h>\n#include <string.h>\n'+(app/'src/combo.c').read_text()
    # The pinned source mixes ARM32 LONG_MAX with an LLONG_MAX sentinel.
    # Once an empty queue schedules the 32-bit sentinel as a real deadline,
    # k_work_schedule() does not replace that pending task for the next key.
    # Use one 64-bit sentinel and never add it to an event timestamp.
    old=function(t,'first_candidate_timeout')
    fixed=old.replace('LONG_MAX','INT64_MAX')
    fixed=replace(fixed,'    return pressed_keys[0].data.timestamp + first_timeout;',
        '    if (first_timeout == INT64_MAX) return INT64_MAX;\n    return pressed_keys[0].data.timestamp + first_timeout;')
    t=replace(t,old,fixed)
    old=function(t,'update_timeout_task')
    t=replace(t,old,replace(old,'first_timeout == LLONG_MAX','first_timeout == INT64_MAX'))
    old=function(t,'position_state_up')
    t=replace(t,old,old.replace('{','''{
    /* A synthetic source release must not flush an unrelated half's pending
     * combo or turn its first key into an ordinary keypress. */
    if(lism_source_releasing(data->source))
        return release_combo_key(data->position,data->timestamp)?ZMK_EV_EVENT_HANDLED:ZMK_EV_EVENT_BUBBLE;''',1))
    # Preserve 64-bit position timestamps through behavior invocation too.
    # Otherwise the modifier-order guard breaks after ~24.9 days uptime.
    for name in ['press_combo_behavior','release_combo_behavior']:
        old=function(t,name)
        t=replace(t,old,replace(old,'int32_t timestamp','int64_t timestamp'))
    old=function(t,'press_combo_behavior')
    t=replace(t,old,replace(old,'    last_combo_timestamp = timestamp;',r'''
    /* Successful combos bypass physical position listeners. Resolve an
     * already-held external modifier before the explicit Tab keycode. */
    if (!strcmp(combo->behavior.behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(kp))) &&
        (combo->behavior.param1 & 0x00ffffffu) == 0x0007002bu &&
        !(combo->behavior.param1 & 0xdd000000u)) {
        lism_holdtap_before_tab_combo(combo->key_positions, combo->key_position_len, timestamp);
    }
    last_combo_timestamp = timestamp;'''))
    t+=r'''
void lism_combo_discard_source(uint8_t source) {
#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
    unsigned count=0;bool changed=false;
    for(unsigned i=0;i<pressed_keys_count;i++) {
        if(pressed_keys[i].data.source==source){changed=true;continue;}
        pressed_keys[count++]=pressed_keys[i];
    }
    if(!changed)return;
    pressed_keys_count=count;
    memset(candidates,0,sizeof(candidates));fully_pressed_combo=INT16_MAX;
    if(count) {
        setup_candidates_for_first_keypress(pressed_keys[0].data.position,pressed_keys[0].data.timestamp);
        for(unsigned i=1;i<count;i++)filter_candidates(pressed_keys[i].data.position);
        for(unsigned i=0;i<ARRAY_SIZE(combos);i++)
            if(sys_bitfield_test_bit((mem_addr_t)&candidates,i) && candidate_is_completely_pressed(&combos[i]))
                fully_pressed_combo=i;
    }
    update_timeout_task();
#else
    (void)source;
#endif
}
'''
    (dest/'combo.c').write_text(t)
    t='#include <lism_disconnect.h>\n#include <string.h>\n'+(app/'src/behaviors/behavior_hold_tap.c').read_text()
    sig='    // If these events were queued, the timer event may be queued too late or not at all.'
    old=function(t,'on_hold_tap_binding_released')
    branch=r'''
    if(lism_source_releasing(event.source)) {
        int cancelled=k_work_cancel_delayable(&hold_tap->work);
        /* A cable/radio loss is not a deliberate short tap. Release only a
         * binding actually pressed; never decide an undecided tap as Delete,
         * Escape, Enter or a letter while cleaning up the disconnected half. */
        if(hold_tap->status==STATUS_HOLD_TIMER || hold_tap->status==STATUS_HOLD_INTERRUPT)
            release_hold_binding(hold_tap);
        else if(hold_tap->status==STATUS_TAP)release_tap_binding(hold_tap);
        else if(hold_tap->config->hold_while_undecided)release_hold_binding(hold_tap);
        if(hold_tap->status==STATUS_TAP && hold_tap->config->hold_while_undecided &&
           hold_tap->config->hold_while_undecided_linger)release_hold_binding(hold_tap);
        if(undecided_hold_tap==hold_tap)undecided_hold_tap=NULL;
        if(cancelled==-EINPROGRESS)hold_tap->work_is_cancelled=true;
        else clear_hold_tap(hold_tap);
        release_captured_events();return ZMK_BEHAVIOR_OPAQUE;
    }
'''
    t=replace(t,old,replace(old,sig,branch+'\n'+sig))
    old=function(t,'position_state_changed_listener')
    anchor='    update_hold_status_for_retro_tap(ev->position);'
    t=replace(t,old,replace(old,anchor,'    if(lism_source_releasing(ev->source))return ZMK_EV_EVENT_BUBBLE;\n'+anchor))
    old=function(t,'keycode_state_changed_listener')
    t=replace(t,old,old.replace('{','{\n    if(lism_disconnect_in_progress())return ZMK_EV_EVENT_BUBBLE;',1))
    t+=r'''
void lism_holdtap_before_tab_combo(const int32_t *positions, size_t count, int64_t timestamp) {
#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
    if(lism_disconnect_in_progress() || !count)return;
    /* A decision can replay another captured modifier. Resolve at most the
     * configured held-key capacity, never recurse or invent a new keydown. */
    for(unsigned n=0;n<ZMK_BHV_HOLD_TAP_MAX_HELD;n++) {
        struct active_hold_tap *h=undecided_hold_tap;
        if(!h || h->status!=STATUS_UNDECIDED || h->timestamp>timestamp)return;
        if(strcmp(h->config->hold_behavior_dev,DEVICE_DT_NAME(DT_NODELABEL(kp))))return;
        uint32_t usage=h->param_hold&0x00ffffffu;
        if(usage<0x000700e0u || usage>0x000700e7u)return;
        if(h->config->flavor!=FLAVOR_BALANCED && h->config->flavor!=FLAVOR_HOLD_PREFERRED)return;
        for(size_t i=0;i<count;i++)if(positions[i]==h->position)return;
        if(h->position_of_first_other_key_pressed<0)
            h->position_of_first_other_key_pressed=positions[0];
        decide_hold_tap(h,h->config->flavor==FLAVOR_BALANCED?HT_OTHER_KEY_UP:HT_OTHER_KEY_DOWN);
        if(undecided_hold_tap==h)return;
    }
#else
    (void)positions;(void)count;(void)timestamp;
#endif
}

void lism_holdtap_discard_source(uint8_t source) {
#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
    /* Preserve separator slots used by the pinned replay algorithm; remove
     * only captured physical position events belonging to this source. */
    for(unsigned i=0;i<ZMK_BHV_HOLD_TAP_MAX_CAPTURED_EVENTS;i++) {
        if(captured_events[i].tag!=ET_POS_CHANGED || captured_events[i].data.position.data.source!=source)continue;
        memmove(&captured_events[i],&captured_events[i+1],
            (ZMK_BHV_HOLD_TAP_MAX_CAPTURED_EVENTS-i-1)*sizeof(captured_events[0]));
        captured_events[ZMK_BHV_HOLD_TAP_MAX_CAPTURED_EVENTS-1]=(struct captured_event){0};i--;
    }
#else
    (void)source;
#endif
}
'''
    (dest/'behavior_hold_tap.c').write_text(t)
if __name__=='__main__':prepare(*sys.argv[1:])
