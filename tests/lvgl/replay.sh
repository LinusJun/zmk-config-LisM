#!/bin/bash
# Run after tests/run_keyview.sh and tests/lvgl/fullscreen.py.
set -e; D=workspace/display-work/boards/shields/prospector_adapter/src; L=/deps/modules/lib/gui/lvgl; gcc -O2 -std=gnu11 -DLV_CONF_INCLUDE_SIMPLE -Itests/lvgl -I$D/layouts/operator -Isource/src -Iverification/fixtures -I$L -I$L/src verification/replay.c $D/fonts/{FG_Medium_20,DINish_Medium_24}.c workspace/lvgl-host/liblvgl.a -lm -o verification/replay; for role in work home; do stdbuf -oL ./verification/replay $role; stdbuf -oL ./verification/replay $role classic; done
