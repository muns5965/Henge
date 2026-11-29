#!/bin/bash
# usbmuxd's send path (device.c send_packet -> usb.c usb_send_ex -> tx_callback) against a mock libusb: registration failure, completion failures, ZLP failure, sequence numbers, buffer ownership.
# Usage: [CC=cc] tools/usbmuxd-send-test.sh <build dir>      Built twice: plain, and with ASan+UBSan (+LSan: a leak or a double free fails the run).
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}; CC=${CC:-gcc}; mkdir -p "$OUT"
TP=third_party
INC="-I$TP/usbmuxd -I$TP/usbmuxd/src -I$TP/libusb-1.0 -I$TP/libimobiledevice-glue/include -I$TP/libplist/include -I$TP/libusbmuxd/include -Icore"
W="-std=gnu11 -D_GNU_SOURCE -g -O1 -w -DHAVE_CONFIG_H -I$TP/restore_config -DPACKAGE_NAME=\"usbmuxd\" -DPACKAGE_VERSION=\"1.1.1-henge\""
rc=0
for mode in plain asan; do
  F=""; [ $mode = asan ] && F="-fsanitize=address,undefined -fno-sanitize=alignment -fno-omit-frame-pointer"
  $CC $W $INC $F tests/test_usbmuxd_send.c tests/usbmuxd_tu_dev.c tests/usbmuxd_tu_usb.c tests/usbmuxd_stubs.c $TP/libimobiledevice-glue/src/collection.c $TP/libimobiledevice-glue/src/thread.c -lpthread -o "$OUT/test_usbmuxd_send_$mode" 2> "$OUT/um_$mode.log" || { echo "FAILED build ($mode)"; head -30 "$OUT/um_$mode.log"; rc=1; continue; }
  echo "=== usbmuxd send ($mode)"
  ASAN_OPTIONS=detect_leaks=1 "$OUT/test_usbmuxd_send_$mode" 2>&1 | grep -vE "^$" | cut -c1-240 || true
  [ ${PIPESTATUS[0]} = 0 ] || { echo "FAILED ($mode)"; rc=1; }
done
exit $rc
