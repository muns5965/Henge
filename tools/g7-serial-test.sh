#!/bin/sh
# host/g7_serial.h (guest serial console -> "g7-serial:" lines with the run clock): plain-C test, Linux, any compiler.
CC=${CC:-cc}; OUT=${1:-/tmp/g7serial}; mkdir -p "$OUT" || exit 1
$CC -std=gnu11 -O1 -g -Wall -Wextra -Icore -Ihost tests/test_g7_serial.c -o "$OUT/test_g7_serial" || { echo "build FAILED"; exit 1; }
"$OUT/test_g7_serial"
