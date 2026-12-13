#!/bin/bash
# The G7 runner's host CPU line (host/g7_hostcpu.h) against synthetic hwcap words and cpuinfo text (tests/test_g7_hostcpu.c), and a drift check: the guest ID register values the header
# assumes are read back out of core/sysreg.c (ID_AA64PFR0 / ID_AA64ISAR0 / ID_AA64ISAR1) and must be equal. Nothing is run on a device. Usage: [CC=cc] tools/g7-hostcpu-test.sh [build dir]
set -u
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d)}; CC=${CC:-cc}; mkdir -p "$OUT"
val() { sed -n "s/^#define $1[[:space:]]*\(0x[0-9a-fA-F]*\)ull.*/\1ull/p" core/sysreg.c | head -1; }
P=$(val ID_AA64PFR0); I0=$(val ID_AA64ISAR0); I1=$(val ID_AA64ISAR1)
[ -n "$P" ] && [ -n "$I0" ] && [ -n "$I1" ] || { echo "FAILED  the ID register values were not found in core/sysreg.c"; exit 1; }
$CC -std=gnu11 -Wall -Wextra -Werror -O1 -g -DT_PFR0=$P -DT_ISAR0=$I0 -DT_ISAR1=$I1 tests/test_g7_hostcpu.c -o "$OUT/test_g7_hostcpu" 2> "$OUT/build.log" || { echo "FAILED  build test_g7_hostcpu"; head -20 "$OUT/build.log"; exit 1; }
"$OUT/test_g7_hostcpu" | tee "$OUT/run.log" | grep -E "FAIL|G7HOSTCPU|INFO"
grep -q "^G7HOSTCPU OK" "$OUT/run.log"
