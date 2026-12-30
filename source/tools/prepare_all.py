from pathlib import Path
import sys
from prepare_ble import generate
from prepare_disconnect import prepare as disconnect
from prepare_host import generate as host
app,out,root=map(Path,sys.argv[1:4]);role=sys.argv[4]
generate(app,out,root,role)
if role in ('dongle','right'):
    disconnect(app,out);host(app,out,root,role=='right')
    # Stable five host profiles even when Work has only two split slots.
    h=(app/'include/zmk/ble.h').read_text().replace('#define ZMK_BLE_PROFILE_COUNT (CONFIG_BT_MAX_PAIRED - CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS)','#define ZMK_BLE_PROFILE_COUNT 5')
    (out/'include/zmk').mkdir(parents=True,exist_ok=True);(out/'include/zmk/ble.h').write_text(h)
