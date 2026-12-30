#!/bin/bash
set -euo pipefail
cd /work
mkdir -p verification
if [[ ${1:-all} != delivery ]]; then
  bash tests/run_r25.sh core
  cc -Werror -Wall -std=c11 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined tests/undo_test.c -o verification/undo_test
  ./verification/undo_test | tee verification/undo.log
  python3 tests/transaction_test.py | tee verification/transactions.log
  python3 tests/usb_transport.py | tee verification/usb.log
  python3 tests/usb_snapshots.py | tee verification/hid-snapshots.log
  python3 tests/game_test.py | tee verification/game.log
fi
if [[ ${1:-all} != core ]]; then
  bash tests/run_r25.sh delivery
  python3 tests/ota_host.py --from-r26 | tee verification/from-r26.log
fi
