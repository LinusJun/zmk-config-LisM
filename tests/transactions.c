/* Run against the unmodified transaction functions extracted at build time. */
static struct lism_model stock,altered,received;
static uint8_t response[256];
static size_t response_size;
static void lism_plus_changed(struct lism_extra *p,bool boot){assert(p==&active.extra);}
static int validate(struct lism_model *m){
    int rc=lism_model_validate(m,TEST_ROLE);
    if(rc)return rc;
    /* Device lookup returns stable strings instead of pointing into a draft. */
    static char names[LISM_MODEL_NAMES][32];
    for(unsigned i=0;i<m->names_count;i++){
        memcpy(names[i],m->names[i],32);resolved_names[i]=names[i];
    }
    return 0;
}
static void *test_alloc(size_t n){
    assert(config_lock && !irq && n==sizeof(active));
    if(deny_alloc)return NULL;
    if(disconnect_on_alloc)epoch++;
    /* Home is the smallest arena. Allow simulated allocator overhead too. */
    assert((live+1)*(n+32)<=15624 && live<1);
    live++;allocs++;if(peak<live)peak=live;
    void *p=host_alloc(n);assert(p);return p;
}
static void test_free(void *p){
    assert(p && live && config_lock && !irq);live--;host_free(p);
}
int lism_studio_storage_read(void *p,size_t n,struct lism_snapshot_info *i){
    assert(p==&saved && n==sizeof(active));if(read_rc)return read_rc;
    i->length=flash_size;i->generation=16;memcpy(p,&flash,flash_size);return 0;
}
int lism_studio_storage_save(const void *p,size_t n,struct lism_snapshot_info *i){
    assert(p==&active && n==sizeof(active) && saving && !editing && !irq && !config_lock);
    /* Even an error can occur after the underlying page has committed. */
    memcpy(&flash,p,n);i->generation=status.snapshot_generation+1;return storage_rc;
}
static int cmd(unsigned op){
    return lism_studio_command(op,status.boot_id,status.active_revision,0,edit_token,
                               NULL,0,response,&response_size);
}
static unsigned flags(void){
    struct lism_studio_status s;lism_studio_get_status(&s);return s.flags;
}
static void check_read(unsigned op,const struct lism_model *expected){
    for(size_t i=0;i<sizeof(received);i+=256){
        assert(!lism_studio_command(op,status.boot_id,status.active_revision,i,0,NULL,0,response,&response_size));
        assert(response_size==MIN(256,sizeof(received)-i));
        memcpy((uint8_t *)&received+i,response,response_size);
    }
    assert(!memcmp(&received,expected,sizeof(received)));
}
static void patch(const struct lism_model *m){
    assert(!cmd(2) && editing && response_size==4 && live==1);
    for(size_t i=0;i<sizeof(*m);i+=256){
        size_t n=MIN(256,sizeof(*m)-i);
        assert(!lism_studio_command(3,status.boot_id,status.active_revision,i,edit_token,
                                    (const uint8_t *)m+i,n,response,&response_size));
    }
}
static void boot_images(void){
    memcpy(combos,studio_combo_defaults,sizeof(studio_combo_defaults));
    lism_model_init(&stock,TEST_ROLE);
    lism_studio_keymap_export(&stock);old_combo_export(&stock);lism_studio_holdtap_export(&stock);
    assert(!lism_model_validate(&stock,TEST_ROLE));
    assert(stock.modules[2]==(TEST_ROLE==1) && stock.modules[3]==(TEST_ROLE==1));
    altered=stock;
    altered.modules[0]=0;altered.modules[1]=0;
    if(TEST_ROLE==1)altered.modules[2]=0;
    strcpy(altered.layers[0],"REMAP");
    altered.holdtap[0].term=282;altered.holdtap[1].term=175;
    altered.bindings[0][2]=stock.bindings[0][5];
    altered.combos[0].enabled=0;altered.combos[1].timeout_ms=95;
    altered.pointer_numerator=200;altered.pointer_denominator=100;
    altered.pointer_y_numerator=183;altered.pointer_y_denominator=100;
    altered.extra.cpi=1216;altered.extra.brightness=55;
    assert(!lism_model_validate(&altered,TEST_ROLE));
}
int main(int argc,char **argv){
    assert(argc==2);const char *mode=argv[1];boot_images();
    lism_studio_request_epoch(epoch);deny_alloc=true;
    if(strcmp(mode,"empty")){read_rc=0;flash=altered;}
    if(!strcmp(mode,"r25")){flash.schema=2;flash.bytes=flash_size=LISM_R25_BYTES;}
    if(!strcmp(mode,"legacy")){flash.schema=1;flash.bytes=flash_size=LISM_R7_BYTES;}
    if(!strcmp(mode,"corrupt"))flash.magic=0;
    if(!strcmp(mode,"iofault"))read_rc=-EIO;
    if(!strcmp(mode,"badrole")){
        if(TEST_ROLE==1)read_rc=-EXDEV;else flash.modules[2]=1;
    }
    if(!strcmp(mode,"deferred"))idle=false;
    int rc=lism_studio_model_start();
    assert(!live && !allocs);
    if(!strcmp(mode,"corrupt") || !strcmp(mode,"iofault") || !strcmp(mode,"badrole")){
        assert(rc<0 && !ready && !flags() && cmd(1)==rc);
        assert(!strcmp(lism_update_permit(false),"busy"));return 0;
    }
    assert(!rc);
    if(!idle){
        assert(!ready && cmd(2)==-EAGAIN && boot_apply_work.delay==25);
        idle=true;boot_apply(&boot_apply_work);
    }
    assert(ready && flags()==1 && !allocs);
    deny_alloc=false;
    if(strcmp(mode,"empty")){
        assert(status.snapshot_generation==16);
        if(!strcmp(mode,"legacy")){
            altered.extra=stock.extra;altered.pointer_y_numerator=altered.pointer_numerator;
            altered.pointer_y_denominator=altered.pointer_denominator;
        }
        check_read(1,&altered);check_read(12,&altered);check_read(8,&stock);
        assert(!cmd(7) && flags()==3);check_read(1,&stock);
        assert(!cmd(6) && flags()==1);check_read(1,&altered);assert(!live);return 0;
    }
    check_read(1,&stock);check_read(12,&stock);check_read(8,&stock);
    assert(!strcmp(lism_update_permit(false),"ready"));
    deny_alloc=true;
    visual_active=true;assert(cmd(2)==-EALREADY && cmd(7)==-EALREADY && cmd(8)==-EALREADY && cmd(16)==-EALREADY && !live);
    visual_active=false;
    assert(cmd(2)==-ENOMEM && cmd(7)==-ENOMEM && cmd(8)==-ENOMEM && !live);
    check_read(1,&stock);check_read(12,&stock);
    deny_alloc=false;schedule_rc=-EIO;assert(cmd(2)==-EIO && !live);schedule_rc=1;
    disconnect_on_alloc=true;assert(cmd(2)==-EACCES && !live);disconnect_on_alloc=false;
    lism_studio_request_epoch(epoch);
    patch(&altered);
    assert(cmd(2)==-EBUSY && cmd(6)==-EBUSY && cmd(7)==-EBUSY && cmd(5)==-EBUSY);
    assert(!strcmp(lism_update_permit(false),"busy"));
    assert(lism_studio_command(3,status.boot_id,status.active_revision,sizeof(active),edit_token,
                               &stock,1,response,&response_size)==-EINVAL);
    deny_alloc=true;assert(cmd(8)==-EBUSY && live==1 && !memcmp(editing,&altered,sizeof(altered)));
    deny_alloc=false;
    assert(cmd(8)==-EBUSY);check_read(1,&stock);check_read(12,&stock);
    assert(live==1 && peak==1 && !cmd(4) && live==0 && flags()==3);
    assert(ht[0].tapping_term_ms==282 && !strcmp(zmk_keymap_layer_names[0],"REMAP"));
    assert(combos[0].timeout_ms==95);
    check_read(1,&altered);check_read(8,&stock);check_read(12,&stock);
    assert(!strcmp(lism_update_permit(false),"dirty"));
    submit_rc=-EIO;assert(cmd(5)==-EIO && !saving && flags()==11);submit_rc=1;
    storage_rc=-EIO;assert(cmd(5)==-EIO && flags()==11);
    check_read(12,&stock);check_read(1,&altered);
    timeout_save=true;assert(cmd(5)==-ETIMEDOUT && flags()==7 && saving);
    epoch++;lism_studio_request_epoch(epoch);assert(!cmd(10) && !unlocked);
    unlocked=true;relock_pending=false;
    assert(cmd(2)==-EBUSY && cmd(7)==-EBUSY && cmd(6)==-EBUSY && cmd(5)==-EBUSY);
    check_read(12,&stock);check_read(1,&altered);check_read(8,&stock);
    store_worker(&store_work);assert(flags()==11 && !saving);check_read(12,&stock);
    storage_rc=0;assert(cmd(5)==-ETIMEDOUT && saving);epoch++;
    store_worker(&store_work);lism_studio_request_epoch(epoch);
    assert(flags()==1 && !saving && status.active_revision==status.persisted_revision);
    check_read(12,&altered);check_read(8,&stock);
    timeout_save=false;assert(!cmd(7));check_read(1,&stock);
    assert(!cmd(6));check_read(1,&altered);
    deny_alloc=true;assert(!cmd(6) && !cmd(5));deny_alloc=false;
    patch(&stock);editing->magic=0;assert(cmd(4)==-EPROTONOSUPPORT && !live);
    patch(&stock);idle=false;assert(cmd(4)==-EBUSY && !live);idle=true;
    check_read(1,&altered);
    assert(!cmd(2));uint32_t first=edit_token;
    assert(!cmd(9) && !live && cmd(9)==-ESTALE);assert(!cmd(2) && first!=edit_token);
    assert(lism_studio_command(4,status.boot_id,status.active_revision,0,first,NULL,0,response,&response_size)==-ESTALE);
    now=14999;
    assert(!lism_studio_command(3,status.boot_id,status.active_revision,0,edit_token,&stock,1,response,&response_size));
    now=15001;edit_timeout(&edit_timer);assert(live==1 && edit_timer.delay==14999);
    now=29999;edit_timeout(&edit_timer);assert(live==1 && edit_timer.delay==1);
    now++;edit_timeout(&edit_timer);assert(!live && cmd(4)==-ESTALE);
    assert(!cmd(2));epoch++;assert(cmd(4)==-EACCES);edit_timeout(&edit_timer);assert(!live);
    lism_studio_request_epoch(epoch);assert(!cmd(2) && !cmd(10) && !live && !unlocked);
    assert(cmd(1)==-EACCES);unlocked=true;relock_pending=false;
    for(int i=0;i<512;i++){assert(!cmd(2));assert(cmd(8)==-EBUSY && live==1 && !memcmp(editing,&active,sizeof(active)));assert(!cmd(9) && !live);assert(!cmd(8) && !live);}
    check_read(1,&altered);check_read(12,&altered);check_read(8,&stock);
    assert(!cmd(7) && !cmd(5) && flags()==1);check_read(12,&stock);
    assert(!irq && !live && !editing && !config_lock && peak==1);
    printf("PASS role %d, %u scratch allocations, peak %zu bytes, live 0\n",TEST_ROLE,allocs,peak*sizeof(active));
    return 0;
}
