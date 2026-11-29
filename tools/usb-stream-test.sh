#!/bin/bash
# Bulk streaming through the virtual USB data path (devices/virtio_usb.c + host/libusb_shim.c) against a fake guest: byte-exact in-order delivery on two OUT endpoints and one IN
# endpoint at once, random guest stalls. HV_STREAM_MB = bytes per stream in MiB (default 64 here; 6144 reproduces a Cryptex-sized transfer, takes several minutes).
# Usage: [CC=cc] [MODES="plain asan"] tools/usb-stream-test.sh <build dir> [source dir]
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; SRC=${2:-.}; CC=${CC:-gcc}
mkdir -p "$OUT"
W="-std=gnu11 -D_GNU_SOURCE -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Wno-unused-function -Wno-missing-field-initializers -I$SRC/core -I$SRC/host -I$SRC/devices -Ithird_party -Ithird_party/libusb-1.0"
rc=0
for mode in ${MODES:-plain asan}; do
  F="-O1"; [ $mode = asan ] && F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
  $CC $W $F -DHAS_LOST "$SRC/devices/virtio_usb.c" "$SRC/host/usb_host.c" "$SRC/host/libusb_shim.c" tests/test_usb_stream.c -lpthread -o "$OUT/test_usb_stream_$mode" 2> "$OUT/us_$mode.log" || { echo "FAILED build ($mode)"; head -30 "$OUT/us_$mode.log"; rc=1; continue; }
  echo "=== usb stream ($mode)"
  for sc in stream stall_heavy; do
    mb=${HV_STREAM_MB:-64}; [ $sc = stall_heavy ] && mb=${HV_STREAM_MB_STALL:-24}
    HV_STREAM_MB=$mb ASAN_OPTIONS=detect_leaks=0 timeout 900 "$OUT/test_usb_stream_$mode" $sc > "$OUT/us_${mode}_$sc.out" 2> "$OUT/us_${mode}_$sc.err"; r=$?
    grep -E "^(FAIL|PASS|note)" "$OUT/us_${mode}_$sc.out" | cut -c1-260
    if [ $r = 124 ]; then echo "HUNG scenario $sc ($mode)"; rc=1
    elif [ $r != 0 ]; then echo "SCENARIO $sc FAILED ($mode, exit $r)"; rc=1; fi
  done
done
exit $rc
