"""Compile actual R27 transaction code and generated ZMK exporters with host stubs.
Run in the pinned build container after build_local.py. Fixtures are decoded from UF2.
A simulated single-core scheduler controls the storage completion and timer.
"""
from pathlib import Path
import subprocess,sys,os,tempfile
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'source/tools'))
from source_util import function as extract
def function(s,n):
    # Do not confuse a multiline call in usb_begin with the actual definition.
    if n=='lism_studio_request_current':s=s[s.index('bool lism_studio_request_current(void)'):]
    return extract(s,n)
src=root/'source/src/studio'
cfg=(src/'config.c').read_text()
v=root/'verification'
here=root/'tests'
def parts(c,names): return '\n'.join(function(c,n) for n in names.split())+'\n'
# Defaults reference uses R10's exporter, which reads the boot engine slots.
legacy=(here/'r10-export.c.inc').read_text()
def build(role,idx,d):
    gen=root/f'workspace/plus-build-{role}/modules/zmk-config-LisM/ble-generated'
    keymap=(gen/'studio_keymap.c').read_text()
    combo=(gen/'combo.c').read_text()
    holdtap=(gen/'behavior_hold_tap.c').read_text()
    pre=(here/'transaction_port.h').read_text()
    test=(here/'transactions.c').read_text()
    units=[pre,'#include "undo.h"',cfg[cfg.index('static struct lism_model active;'):cfg.index('unsigned lism_studio_role(void)')],
        parts(cfg,'lism_studio_request_current lism_studio_request_epoch lism_studio_model_binding lism_studio_native_binding'),
        parts(keymap,'lism_studio_keymap_export lism_studio_keymap_apply'),
        parts(combo,'lism_studio_combo_export lism_studio_combo_apply'),
        parts(legacy,'lism_studio_combo_export').replace('lism_studio_combo_export','old_combo_export'),
        parts(holdtap,'lism_studio_holdtap_export lism_studio_holdtap_apply'),
        parts(cfg,'factory_image edit_end edit_reap edit_timeout lism_update_permit authorized apply store_worker boot_apply lism_studio_model_start lism_studio_get_status lism_studio_command'),test]
    c=d/(role+'.c')
    c.write_text('\n'.join(units))
    exe=d/role
    subprocess.run(['cc','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-Werror=implicit-function-declaration',
        f'-DTEST_ROLE={idx}',f'-DFIXTURE="{role}.h"','-I'+str(v/'fixtures'),'-I'+str(src),str(c),str(src/'model.c'),'-o',str(exe)],check=True)
    for mode in ('empty','deferred','existing','r25','legacy','corrupt','iofault','badrole'):
        subprocess.run([str(exe),mode],check=True)
    print('PASS',role,'8 boot paths, R10 defaults, 464 bindings, 23 combos, stale token, timeout, relock, blocked save, OOM & reuse',flush=True)
os.environ.update(ASAN_OPTIONS='detect_leaks=1',UBSAN_OPTIONS='halt_on_error=1')
with tempfile.TemporaryDirectory() as temp:
    for i,role in enumerate(['home','work','right'],1):build(role,i,Path(temp))
