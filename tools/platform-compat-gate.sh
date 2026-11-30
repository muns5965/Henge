#!/bin/sh
# Informational gate: a common-engine file (one that macOS / iOS / Linux builds also compile) that differs from
# a base ref must be named, as a backticked path, in docs/research/platform-compat-audit.md. Fails (exit 1) if a
# file on the HIGH-RISK list changed without such a line; other changed common files are only listed.
# Usage: tools/platform-compat-gate.sh [base-ref]      (default origin/main)
# Env:   PLATFORM_COMPAT_DOC        audit document (default docs/research/platform-compat-audit.md)
#        PLATFORM_COMPAT_COMMON     space separated pathspecs that count as common engine
#        PLATFORM_COMPAT_HIGH_RISK  space separated paths/prefixes (a trailing / means a directory) that need an audit line
# Needs a base ref that exists locally; in a shallow checkout without it, prints a notice and exits 0.
set -u
BASE=${1:-origin/main}
DOC=${PLATFORM_COMPAT_DOC:-docs/research/platform-compat-audit.md}
COMMON=${PLATFORM_COMPAT_COMMON:-"core devices host/vm.c host/vm.h host/disk.c host/disk.h host/jit_region.c host/enter.S host/usb_host.c host/usb_host.h host/libusb_shim.c host/install.c host/install.h host/main.c host/platform.h third_party ios/Henge Makefile"}
HIGH=${PLATFORM_COMPAT_HIGH_RISK:-"core/ devices/xhci.c devices/virtio.c devices/virtio_input.c devices/virtio_blk.c devices/virtio_usb.c devices/pvg_lite.c devices/pvg_metal.m devices/vmapple.c devices/bdif.c devices/gicv3.c host/vm.c host/disk.c host/jit_region.c host/enter.S host/usb_host.c host/libusb_shim.c host/install.c host/main.c third_party/ ios/Henge/"}
if ! git rev-parse --verify -q "$BASE^{commit}" >/dev/null; then
  if [ "${PLATFORM_COMPAT_REQUIRE_BASE:-0}" = 1 ]; then echo "platform-compat-gate: FAIL base '$BASE' not available and PLATFORM_COMPAT_REQUIRE_BASE=1 (CI must fetch it)"; exit 1; fi
  echo "platform-compat-gate: base '$BASE' not available (shallow checkout?): skipped (set PLATFORM_COMPAT_REQUIRE_BASE=1 to make this a failure)"; exit 0
fi
[ -f "$DOC" ] || { echo "platform-compat-gate: $DOC missing"; exit 1; }
# shellcheck disable=SC2086
changed=$(git diff --name-only "$BASE" HEAD -- $COMMON)
[ -n "$changed" ] || { echo "platform-compat-gate: no common-engine file differs from $BASE"; exit 0; }
fail=0
for f in $changed; do
  risky=0
  for h in $HIGH; do
    case "$h" in
      */) case "$f" in "$h"*) risky=1 ;; esac ;;
      *) [ "$f" = "$h" ] && risky=1 ;;
    esac
  done
  st=NOT-DOCUMENTED
  d=$f
  grep -qF "\`$f\`" "$DOC" && st=documented
  while [ $st = NOT-DOCUMENTED ] && [ "${d%/*}" != "$d" ]; do   # a documented directory (`dir/`) covers the files below it
    d=${d%/*}
    grep -qF "\`$d/\`" "$DOC" && st=documented
  done
  if [ $risky = 1 ]; then
    echo "high-risk  $st  $f"
    [ $st = documented ] || fail=1
  else
    echo "common     $st  $f"
  fi
done
if [ $fail = 1 ]; then
  echo "platform-compat-gate: FAIL: a high-risk common-engine file changed without a line in $DOC"
  exit 1
fi
echo "platform-compat-gate: ok ($(echo "$changed" | wc -l) common-engine files differ from $BASE, all high-risk ones documented)"
