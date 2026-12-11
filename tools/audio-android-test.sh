#!/bin/sh
# Host tests of the guest's sound path: host/audio_android.c (AAudio backend for virtio-snd) against a fake AAudio, and hv_virtio_snd_poll with a backend that is
# down (ring drained by the clock). Plain and AddressSanitizer builds.
set -e
OUT=${1:-/tmp/audio-android-test}; mkdir -p "$OUT"; cd "$(dirname "$0")/.."
cc -std=gnu11 -Wall -Wextra -Ihost -Idevices -Icore tests/test_audio_android.c -o "$OUT/plain" && "$OUT/plain"
cc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined -Ihost -Idevices -Icore tests/test_audio_android.c -o "$OUT/asan" && "$OUT/asan"
cc -std=gnu11 -Wall -Wextra -Ihost -Idevices -Icore tests/test_virtio_snd_down.c -o "$OUT/down" && "$OUT/down"
cc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined -Ihost -Idevices -Icore tests/test_virtio_snd_down.c -o "$OUT/down-asan" && "$OUT/down-asan"
