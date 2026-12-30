"""Extend the pinned standard Studio envelope with the existing custom wire API."""
from pathlib import Path
import shutil
from source_util import replace
def prepare(upstream,out):
    if out.exists():shutil.rmtree(out)
    shutil.copytree(upstream,out,ignore=shutil.ignore_patterns('.git'))
    p=out/'proto/zmk/studio.proto';t=p.read_text()
    t=replace(t,'zmk.keymap.Request keymap = 5;','zmk.keymap.Request keymap = 5;\n        CustomRequest custom = 100;')
    t=replace(t,'zmk.keymap.Response keymap = 5;','zmk.keymap.Response keymap = 5;\n        CustomResponse custom = 100;')
    t=replace(t,'zmk.keymap.Notification keymap = 5;', 'zmk.keymap.Notification keymap = 5;\n        CustomNotice custom = 100;')
    t+='''
message CustomNotice { oneof notification_type { CustomCall custom_notification = 1; } }
message CustomEmpty {}
message CustomInfo { uint32 index=1; string identifier=2; }
message CustomList { repeated CustomInfo subsystems=1; }
message CustomCall { uint32 subsystem_index=1; bytes payload=2; }
message CustomRequest { oneof request_type { CustomEmpty list_custom_subsystems=1; CustomCall call=2; } }
message CustomResponse { oneof response_type { CustomList list_custom_subsystems=1; CustomCall call=2; } }
'''
    # Several nanopb modules may be configured. Resolve imports against
    # the messages module, independently of the caller's APPEND_PATH.
    for pf in p.parent.glob('*.proto'):
        src=t if pf==p else pf.read_text()
        for stem in ['meta','core','keymap','behaviors']:
            src=src.replace('import "'+stem+'.proto";','import "proto/zmk/'+stem+'.proto";')
        pf.write_text(src)
    (out/'proto/zmk/studio.options.in').write_text('''zmk.studio.CustomInfo.identifier max_size:32
zmk.studio.CustomList.subsystems max_count:2
zmk.studio.CustomCall.payload max_size:288
''')
