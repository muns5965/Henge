#!/bin/bash
# core/idlediag.h (INSTR-001 read-only WFI / PC-histogram / guest-time diagnostics) with a synthetic HvCpu (tests/test_idlediag.c). Any Linux, any CPU; nothing is run on a device. Usage: [CC=cc] tools/idlediag-test.sh [build dir]
set -u
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d)}; CC=${CC:-cc}; mkdir -p "$OUT"
$CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Werror -Wno-unused-parameter -O1 -g -Icore -Ihost -Idevices tests/test_idlediag.c -o "$OUT/test_idlediag" 2> "$OUT/build.log" || { echo "FAILED  build test_idlediag"; head -30 "$OUT/build.log"; exit 1; }
"$OUT/test_idlediag" | tee "$OUT/run.log" | grep -E "FAIL|IDLEDIAG"
grep -q "^IDLEDIAG OK" "$OUT/run.log"
