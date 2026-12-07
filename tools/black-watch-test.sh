#!/bin/bash
# host/black_watch.h (black surface vs stalled frame updates, transient vs lasting, bounded events) on the host. No device, no VM.
set -u
cd "$(dirname "$0")/.."
W=$(mktemp -d "${TMPDIR:-/tmp}/bw.XXXXXX") || exit 1; trap 'rm -rf "$W"' EXIT
${CC:-gcc} -std=gnu11 -Wall -Wextra -Werror -o "$W/t" tests/test_black_watch.c || { echo "FAILED compile"; exit 1; }
"$W/t" | tee "$W/o.log" | grep -E "FAIL|ALL PASS"
grep -q "ALL PASS" "$W/o.log" || { echo "BLACK WATCH TEST FAILED"; exit 1; }
echo "BLACK WATCH TEST OK"
