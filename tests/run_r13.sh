#!/bin/bash
# Host-side regression only. No hardware or production settings are touched.
set -euo pipefail
cd /work
mkdir -p verification
export UBSAN_OPTIONS=halt_on_error=1
# This workspace is only mounted read/write for Linux build products.
if [[ ${1:-all} != delivery ]]; then
  bash tests/run_host.sh 2>&1 | tee verification/model-snapshot.log
  python3 tests/plus_runtime_test.py 2>&1 | tee verification/runtime-r13.log
  python3 tests/relock_test.py 2>&1 | tee verification/relock.log
  python3 tests/transport_test.py 2>&1 | tee verification/transport.log
  python3 tests/ota_relay.py 2>&1 | tee verification/ota-relay.log
fi
if [[ ${1:-all} != core ]]; then
  python3 tests/power/run_power_suite.py 2>&1 | tee verification/power-r13.log
  python3 tests/verify_web_update.py 2>&1 | tee verification/r13-window.log
  python3 tests/ota_copy.py 2>&1 | tee verification/ota-copy.log
  python3 tests/ota_host.py 2>&1 | tee verification/ota-r13.log
fi
