#!/bin/sh
# Host test of the completion-poll rate limit (devices/poll_limit.h): plain and ThreadSanitizer builds.
set -e
OUT=${1:-/tmp/poll-limit-test}; mkdir -p "$OUT"; cd "$(dirname "$0")/.."
cc -Wall -O1 tests/test_poll_limit.c -lpthread -o "$OUT/plain" && "$OUT/plain"
cc -Wall -O1 -fsanitize=thread tests/test_poll_limit.c -lpthread -o "$OUT/tsan" && "$OUT/tsan"
