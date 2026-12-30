#!/bin/sh
set -eu
cd /work
gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined tests/model_test.c source/src/studio/model.c -o verification/model_test
./verification/model_test
gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -Isource/src/studio source/tests/studio_snapshot_test.c source/src/studio/snapshot.c -o verification/snapshot_test
./verification/snapshot_test

gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined tests/axis_test.c -o verification/axis_test
./verification/axis_test
