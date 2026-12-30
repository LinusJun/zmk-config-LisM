#!/bin/bash
set -euo pipefail
cd /work
set -e; cmake -S tests/lvgl -B workspace/lvgl-host -G Ninja >verification/host-configure.log; cmake --build workspace/lvgl-host -j4 >verification/host-compile.log 2>&1 || { tail -26 verification/host-compile.log; exit 1; }; tail -2 verification/host-compile.log; for role in work home; do stdbuf -oL ./workspace/lvgl-host/keyview $role > verification/lvgl-$role.log 2>&1 || { tail -8 verification/lvgl-$role.log; exit 1; }; head -1 verification/lvgl-$role.log; tail -1 verification/lvgl-$role.log; done; gcc -std=c11 -Wall -Wextra -Werror -O2 -Itests/keyview -Isource/src tests/keyview/prefs.c -o verification/prefs && verification/prefs | tee verification/preferences.log
