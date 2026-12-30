#!/bin/bash
set -euo pipefail
mkdir -p verification/r29
python3 -B tests/lvgl/r29.py
cmake -S tests/lvgl -B workspace/display-r29 -G Ninja -DCMAKE_C_FLAGS=-O2
cmake --build workspace/display-r29 -j6 > verification/lvgl-build.log || { tail -30 verification/lvgl-build.log; exit 1; }
for role in home work;do
 for vivid in 1 0;do
  for large in 0 1;do
   for rows in 36 48;do
    ./workspace/display-r29/keyview "$role" "$rows" "$vivid" "$large"
   done
   cmp verification/r29/"$role"-{36,48}-"$vivid"-"$large".raw
  done
 done
done
