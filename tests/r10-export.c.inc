/* Historical R10 factory combo reference for regression tests. */
void lism_studio_combo_export(struct lism_model *m) {
    for(unsigned i=0;i<ARRAY_SIZE(combos);i++) {
        const struct combo_cfg *c=&combos[i];struct lism_model_combo *o=&m->combos[i];
        if(!c->key_position_len)continue;
        o->count=c->key_position_len;o->enabled=1;o->slow_release=c->slow_release?1:2;
        o->timeout_ms=c->timeout_ms;o->prior_idle_ms=c->require_prior_idle_ms;o->layers=c->layer_mask;
        for(unsigned p=0;p<o->count;p++)o->positions[p]=c->key_positions[p];
        lism_studio_model_binding(m,&o->binding,&c->behavior);
    }
}
