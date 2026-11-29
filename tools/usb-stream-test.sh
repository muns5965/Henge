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
for vq in 0 1; do
for mode in ${MODES:-plain asan}; do
  F="-O1"; [ $mode = asan ] && F="-O1 -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
  VQ=""; SCS="stream stall_heavy single"; EXTRA=""; tag="$mode"
  if [ $vq = 1 ]; then VQ="-DVIRTQ"; EXTRA="$SRC/devices/virtio.c"; SCS="stream stall_heavy single exact_buf small_buf big_buf many_refused seq_check short_session dup_head ring_order ring_reset"; tag="${mode}_vq"; fi
  $CC $W $F -DHAS_LOST $VQ $EXTRA "$SRC/devices/virtio_usb.c" "$SRC/host/usb_host.c" "$SRC/host/libusb_shim.c" tests/test_usb_stream.c -lpthread -o "$OUT/test_usb_stream_$tag" 2> "$OUT/us_$tag.log" || { echo "FAILED build ($tag)"; head -30 "$OUT/us_$tag.log"; rc=1; continue; }
  echo "=== usb stream ($tag: $([ $vq = 1 ] && echo 'real virtq rings' || echo 'fake ring guest'))"
  for sc in $SCS; do
    mb=${HV_STREAM_MB:-64}; [ $sc = stall_heavy ] && mb=${HV_STREAM_MB_STALL:-24}; [ $sc = single ] && mb=${HV_STREAM_MB_SINGLE:-64}
    HV_STREAM_MB=$mb ASAN_OPTIONS=detect_leaks=0 timeout 900 "$OUT/test_usb_stream_$tag" $sc > "$OUT/us_${tag}_$sc.out" 2> "$OUT/us_${tag}_$sc.err"; r=$?
    grep -E "^(FAIL|PASS|note)" "$OUT/us_${tag}_$sc.out" | cut -c1-260
    if [ $r = 124 ]; then echo "HUNG scenario $sc ($tag)"; rc=1
    elif [ $r != 0 ]; then echo "SCENARIO $sc FAILED ($tag, exit $r)"; rc=1; fi
  done
done
done
exit $rc
