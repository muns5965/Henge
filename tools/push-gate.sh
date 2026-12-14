#!/bin/sh
# Push only when the required checks pass (a failing check BLOCKS the push; nothing is pushed on the side).
# Usage: tools/push-gate.sh <remote-ref>   e.g. tools/push-gate.sh research/capture-window
set -e
REF=${1:?remote ref}
CC=${CC:-clang} tools/check-no-test-flags.sh /tmp/flagcheck | tail -1 | grep -q '^OK' || { echo "BLOCKED: check-no-test-flags"; exit 1; }
sh tools/check-g7exec-launcher-source.sh | tail -1 | grep -q '^OK' || { echo "BLOCKED: launcher source rules"; exit 1; }
tools/g7-serial-test.sh | tail -1 | grep -q 'all passed' || { echo "BLOCKED: g7-serial test"; exit 1; }
git diff --quiet && git diff --cached --quiet || { echo "BLOCKED: uncommitted changes"; exit 1; }
git push origin "HEAD:$REF"
