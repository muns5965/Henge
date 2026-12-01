#!/bin/sh
# host/frame_capture.h unit test (SHA-256 vectors, triggers, caps, set writing) under ASan/UBSan.
set -e
CC=${CC:-cc}; OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
$CC -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Ihost tests/test_frame_capture.c -o "$OUT/t" || { echo "FAIL build"; exit 1; }
"$OUT/t" "$OUT/fc"
