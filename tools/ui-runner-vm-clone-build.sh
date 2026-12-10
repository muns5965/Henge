#!/bin/bash
# CLONE BOOT: builds the verified-clone VM runner (host/ui_runner_vm_clone.c) against the REAL engine, the same way
# tools/ui-runner-vm-build.sh builds host/ui_runner_vm.c -- same engine/device objects, same host/runner_vm_core.c, host/frame_shm.c,
# host/display_buf.c. Then the static safety check (tools/check-runner-vm-clone-safe.sh), this binary's own counterpart of
# tools/check-runner-vm-safe.sh. Linux arm64 / Android arm64 only (the engine's assembly is arm64).
# EXPECT_ARCH defaults to AArch64 (the ELF machine the static check requires).
# Usage: CC=<compiler> [NM=<nm>] [READELF=<readelf>] [EXTRA_LIBS=...] [PF_THREADLIB="" on Android: bionic has no libpthread] tools/ui-runner-vm-clone-build.sh <engine dir> [<output dir>]
set -u
cd "$(dirname "$0")/.."
E=${1:?engine build dir (after tools/engine-build.sh and tools/devices-build.sh)}; OUT=${2:-$E}; CC=${CC:?CC}
mkdir -p "$OUT/uirvmc"
eobjs=""; for o in classify operands translate dispatch mmu memop exception sysreg machine jit_region disk enter; do eobjs="$eobjs $E/$o.o"; done
dobjs="$(ls $E/dev_*.o)"
vobjs="$E/vm_vm.o $E/vm_stubs_portable.o $E/vm_usb_host.o"
for o in $eobjs $vobjs; do [ -f "$o" ] || { echo "FAILED  missing $o (run the engine and devices builds first)"; exit 1; }; done
CF="-std=gnu11 -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter -Icore -Ihost -Idevices ${EXTRA_CFLAGS:-}"
srcs="host/ui_runner_vm_clone.c host/runner_vm_core.c host/frame_shm.c host/display_buf.c host/input_inject.c host/touch_input.c"
# AAUDIO=1 (only the lagfx clone build sets it): the guest's sound through AAudio (host/audio_android.c, linked with -laaudio, off at run time unless HV_AAUDIO=1). The default binaries stay without it.
AALIBS=""; if [ "${AAUDIO:-}" = 1 ]; then srcs="$srcs host/audio_android.c"; CF="$CF -DHV_AAUDIO_LINKED"; AALIBS="-laaudio"; fi
objs=""
# GUEST-NETWORK BUILD (NET_PREFIX=<prefix of tools/android-slirp-deps-build.sh>): the same runner compiled with -DHV_GUEST_NET, host/net_slirp.c + host/dns_proxy.c (HV_DNS_GAI) + libslirp linked,
# and the portable stand-ins WITHOUT their network stubs. Without NET_PREFIX nothing here changes. Never used for the default binaries.
NETLIBS=""
if [ -n "${NET_PREFIX:-}" ]; then
  [ -f "$NET_PREFIX/lib/libslirp.a" ] || { echo "FAILED  no libslirp.a in $NET_PREFIX/lib"; exit 1; }
  CF="$CF -DHV_GUEST_NET"
  NETINC="-I$NET_PREFIX/include/slirp -I$NET_PREFIX/include/glib-2.0 -I$NET_PREFIX/lib/glib-2.0/include"
  for f in host/net_slirp.c host/dns_proxy.c host/stubs_portable.c; do
    o="$OUT/uirvmc/net_$(basename "$f" .c).o"
    case $f in host/dns_proxy.c) X="-DHV_DNS_GAI";; host/stubs_portable.c) X="-DHV_STUBS_REAL_NET";; *) X="";; esac
    [ "$f" = host/net_slirp.c ] && X="-DHV_NET_NO_FWD"
    $CC $CF $NETINC $X -c "$f" -o "$o" 2> "$o.log" || { echo "FAILED  $f"; head -30 "$o.log"; exit 1; }
    objs="$objs $o"
  done
  vobjs="$E/vm_vm.o $E/vm_usb_host.o"   # vm_stubs_portable.o is replaced by net_stubs_portable.o above
  NETLIBS="-L$NET_PREFIX/lib -lslirp -lglib-2.0 -lpcre2-8 -lintl"
  [ -f "$NET_PREFIX/lib/libintl.a" ] || NETLIBS="-L$NET_PREFIX/lib -lslirp -lglib-2.0 -lpcre2-8"
fi
for f in $srcs; do
  o="$OUT/uirvmc/$(basename "$f" .c).o"
  $CC $CF -c "$f" -o "$o" 2> "$o.log" || { echo "FAILED  $f"; head -30 "$o.log"; exit 1; }
  objs="$objs $o"
done
if $CC $CF $objs $vobjs $eobjs $dobjs ${EXTRA_LDFLAGS:-} ${EXTRA_LIBS:-} $NETLIBS $AALIBS -lm ${PF_THREADLIB--lpthread} -o "$OUT/ui_runner_vm_clone" 2> "$OUT/uirvmc/link.log"; then
  echo "linked  $OUT/ui_runner_vm_clone"
else
  echo "FAILED  link ui_runner_vm_clone"; grep -o "undefined reference to .*" "$OUT/uirvmc/link.log" | sort -u | head -30; head -30 "$OUT/uirvmc/link.log" | cut -c1-200; exit 1
fi
file "$OUT/ui_runner_vm_clone" 2>/dev/null || true
EXPECT_ARCH=${EXPECT_ARCH-AArch64} ${CLONE_SAFE_CHECK:-tools/check-runner-vm-clone-safe.sh} "$OUT/ui_runner_vm_clone"   # CLONE_SAFE_CHECK: only tools/lagfx-clone-build.sh sets it (the lagfx copy of the check, which also allows libvulkan.so)
