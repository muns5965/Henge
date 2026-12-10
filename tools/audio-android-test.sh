#!/bin/sh
# Host test of host/audio_android.c (AAudio backend for virtio-snd) against a fake AAudio: plain and AddressSanitizer builds.
set -e
OUT=${1:-/tmp/audio-android-test}; mkdir -p "$OUT"; cd "$(dirname "$0")/.."
cc -std=gnu11 -Wall -Wextra -Ihost -Idevices -Icore tests/test_audio_android.c -o "$OUT/plain" && "$OUT/plain"
cc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined -Ihost -Idevices -Icore tests/test_audio_android.c -o "$OUT/asan" && "$OUT/asan"
