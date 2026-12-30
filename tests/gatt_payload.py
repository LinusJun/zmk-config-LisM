from pathlib import Path
import subprocess,tempfile,re
root=Path(__file__).resolve().parents[1]
src=(root/'source/src/studio/gatt.c').read_text()
assert 'limit=studio_payload(bt_gatt_get_uatt_mtu(conn))' in src
assert 'ring_buf_get(zmk_rpc_get_tx_buf(),chunk,limit)' in src
code="""#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#define MIN(a,b) ((a)<(b)?(a):(b))
""" + src[src.index('static uint8_t chunk['):src.index('static uint32_t flight_epoch;')] + """
int main(void){
 for(unsigned i=0;i<65536;i++) {
    size_t n=studio_payload(i);
    assert(n>=20 && n<=62);
    assert(n==(i<=23?20:i>=65?62:i-3));
 }
 puts("PASS 65536 ATT MTU values, minimum 20, maximum 62 bytes per indication");
}
"""
with tempfile.TemporaryDirectory() as temp:
 c=Path(temp)/'test.c';c.write_text(code)
 exe=c.with_suffix('')
 subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror',str(c),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
