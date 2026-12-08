#!/bin/bash
# devices/virtio_net.c host test (tests/test_virtio_net.c): config, TX, RX, link state; plain and ASan/UBSan. Linux.
set -u
cd "$(dirname "$0")/.."; OUT=${1:-/tmp/virtio-net-test}; mkdir -p "$OUT"; CC=${CC:-cc}; rc=0
for san in "" "-fsanitize=address,undefined"; do
  $CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -g $san -Icore -Idevices -Ihost tests/test_virtio_net.c -o "$OUT/t" -lpthread || { echo "FAILED build ($san)"; exit 1; }
  "$OUT/t" | tail -1 | grep -q "VIRTIO_NET OK" && echo "OK ($san)" || { echo "FAILED ($san)"; rc=1; }
done; exit $rc
