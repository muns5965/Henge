#!/bin/bash
# master item #42: hv_cow_open_fds must refuse a writable BASE descriptor (host/disk_cow.c) - tests/test_cow_base_ro.c. Host (Linux) only.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT"
${CC:-gcc} -D_GNU_SOURCE -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result -Icore -Ihost -Idevices tests/test_cow_base_ro.c host/disk_cow.c -lpthread -o "$OUT/t"
"$OUT/t" | tail -1
