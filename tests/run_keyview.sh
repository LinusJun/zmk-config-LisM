#!/bin/bash
set -euo pipefail
cd /work
bash tests/lvgl/r29.sh
gcc -std=c11 -Wall -Wextra -Werror -O2 -Itests/keyview -Isource/src tests/keyview/prefs.c -o verification/prefs && verification/prefs | tee verification/preferences.log
