#!/bin/bash
# C1-2: the STATIC half of the VM runner's safety contract (the dynamic half is tools/c1vm-test.sh: strace over real runs).
# It is a check against FORBIDDEN symbols and strings, an allow-list of shared LIBRARIES, and rules on the SOURCE. It is not an allow-list of imported functions: a function that is
# not on the forbidden list passes. Checks a BUILT host/ui_runner_vm and the sources.
# The runner links the virtual machine, so the symbol check of tools/check-runner-safe.sh (no hv_vm_* at all) cannot apply. What can still be required:
#   binary  1. no network or process-start import (socket, connect, ..., fork, exec*, system, popen, dlopen)
#           2. nothing of the restore stack, TSS, libirecovery, libusb, install, curl, TLS, user-mode network (slirp) or the connection policy in the symbol tables
#           3. none of the test-only fake machine (tests/vm_fake.c) and no option string that would loosen the settings
#           4. shared libraries: only the C library, the math library and the thread / loader libraries (allow-list); with EXPECT_ARCH set (AArch64) the ELF machine type
#   source  5. the four settings are assigned in ONE place (hv_runner_make_config, host/runner_vm_core.c), as 1 / 1 / 0 / 0, and nowhere in host/ui_runner_vm.c
#           6. the settings are checked (hv_runner_config_ok) before the machine is created, there is one hv_vm_create call, and its argument is the checked structure
#           7. the options the program accepts are exactly the allowed list; it sets no environment variable (it only removes HV_* ones)
# What this cannot show: that the engine does not reach the network or write a file by some other path. That is what the strace run is for.
# Usage: [NM=nm] [READELF=readelf] [EXPECT_ARCH=AArch64] tools/check-runner-vm-safe.sh <ui_runner_vm binary>
cd "$(dirname "$0")/.." || exit 1
B=${1:?runner binary}
[ -f "$B" ] || { echo "FAIL no such file: $B"; exit 1; }
fail=0
NM=${NM:-nm}; READELF=${READELF:-readelf}
bad() { echo "FAIL $*"; fail=1; }
SYMS=$($NM -D "$B" 2>/dev/null; $NM "$B" 2>/dev/null)
[ -n "$SYMS" ] || { echo "FAIL no symbols could be read from $B with $NM"; exit 1; }

# 1
x=$(echo "$SYMS" | grep -E ' [UuTtWwVv] (socket|connect|bind|listen|accept|accept4|send|sendto|sendmsg|recv|recvfrom|recvmsg|getaddrinfo|gethostbyname|gethostbyname2|getnameinfo|dlopen|execv|execve|execvp|execl|execlp|fork|vfork|system|popen|posix_spawn|socketpair)(@.*)?$')
[ -z "$x" ] || { bad "network / process-start symbols:"; echo "$x"; }
# 2
# (restore_ only at the start of a name: enter.S has a local label Lrestore_host that is not the restore stack)
# [2026-11-21] "libusb" here means host/libusb_shim.c specifically: the libusb-1.0 stand-in that libirecovery/
# usbmuxd/idevicerestore link against for a REAL restore, and that stays unlinked from this binary either way.
# It does NOT mean host/usb_host.c's hv_usb_probe_start() (a separate, non-destructive USB enumeration thread --
# reset, GET_DESCRIPTOR, GET_STATUS, GET_CONFIGURATION, and conditionally DFU GET_STATE/GET_STATUS only; never
# SET_CONFIGURATION, DNLOAD, ABORT or CLRSTATUS, per that file's own comments) is deliberately linked into every
# vmrun_g0..g6 binary and, since D1/D2 (host/vm.h's usb_probe_on_normal_boot), into this one too -- its symbols
# (hv_usb_probe_start, hv_usb_control, probe, ...) do not match any pattern below, by design, so this check
# passes either way and says nothing about whether that probe is present.
x=$(echo "$SYMS" | grep -Ei -e ' [A-Za-z] [A-Za-z_0-9]*(tss_|irecv|idevice|libusb|hv_install|hv_g0|hv_g1|curl_|mbedtls|slirp|hv_net_guard|hv_dnload|hv_urlasset)' -e ' [A-Za-z] (hv_)?restore_')
[ -z "$x" ] || { bad "restore / TSS / libusb-passthrough / network code in the symbol table:"; echo "$x" | head; }
# 3
if strings "$B" | grep -q 'HV-TEST-FAKE-MACHINE'; then bad "the test-only fake machine is in this binary"; fi
if strings "$B" | grep -Eq -- '--(installer|net|ipsw|ecid|seed|readonly|no-readonly|write|rw|dfu)\b'; then bad "the binary names an option that would loosen the settings"; fi
# 4
if command -v "$READELF" >/dev/null 2>&1; then
  need=$($READELF -d "$B" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
  for l in $need; do
    # liblog.so is Android only: host/jit_region.c logs errors to logcat (the engine's own use; logd is a local socket of the system, not a network)
    case $l in
      libc.so|libc.so.6|libm.so|libm.so.6|libpthread.so.0|libdl.so|libdl.so.2|ld-linux-aarch64.so.1|ld-linux-x86-64.so.2|liblog.so) ;;
      *) bad "unexpected shared library: $l";;
    esac
  done
  if [ -n "${EXPECT_ARCH:-}" ]; then
    m=$($READELF -h "$B" 2>/dev/null | sed -n 's/^ *Machine: *//p')
    case "$m" in *"$EXPECT_ARCH"*) ;; *) bad "ELF machine is '$m', expected $EXPECT_ARCH";; esac
  fi
else echo "note: no readelf; shared libraries not checked"; fi

# 5
C=host/runner_vm_core.c; R=host/ui_runner_vm.c
for f in $C $R; do [ -f "$f" ] || { echo "FAIL missing source $f"; exit 1; }; done
asg='(->|\.)(readonly_storage|no_net|installer|ecid|seed|jit_rx|jit_rw)[[:space:]]*=[^=]'
n=$(grep -cE "$asg" $R); [ "$n" = 0 ] || bad "$R assigns a safety field ($n line(s))"
for want in 'c->readonly_storage = 1;' 'c->no_net = 1;' 'c->installer = 0;' 'c->ecid = 0; c->seed = 0;'; do
  n=$(grep -cF "$want" $C); [ "$n" = 1 ] || bad "$C: '$want' must appear exactly once (found $n)"
done
# The ONE other assignment allowed is the guest-network variant's switch, pinned to this exact line, exactly once, and only inside #ifdef HV_GUEST_NET
# (the network runner builds are checked by tools/check-runner-vm-*-net-safe.sh). This build must not contain or call it.
NETL='void hv_runner_allow_guest_net(HvVmConfig *c) { c->no_net = 0; }'
n=$(grep -cF "$NETL" $C); [ "$n" = 1 ] || bad "$C: the guest-network switch line must appear exactly once (found $n)"
ln=$(grep -nF "$NETL" $C | head -1 | cut -d: -f1)
if [ -n "$ln" ]; then
  [ "$(sed -n "$((ln-1))p" $C)" = '#ifdef HV_GUEST_NET' ] && [ "$(sed -n "$((ln+1))p" $C)" = '#endif' ] || bad "$C: the guest-network switch must sit alone inside #ifdef HV_GUEST_NET ... #endif"
fi
n=$(grep -c 'hv_runner_allow_guest_net' $R); [ "$n" = 0 ] || bad "$R names the guest-network switch (this build has no network)"
if echo "$SYMS" | grep -q 'hv_runner_allow_guest_net'; then bad "the guest-network switch is in this binary"; fi
# whole-line match (leading blanks ignored): a line that merely CONTAINS an allowed assignment is not allowed
okl=$(printf '%s\n' 'c->readonly_storage = 1;' 'c->no_net = 1;' 'c->installer = 0;' 'c->ecid = 0; c->seed = 0;' "$NETL")
extra=$(grep -E "$asg" $C | sed 's/^[[:space:]]*//' | grep -vxF -f <(printf '%s\n' "$okl"))
[ -z "$extra" ] || { bad "$C assigns a safety field somewhere else:"; echo "$extra"; }
n=$(grep -c 'memset(c, 0, sizeof \*c);' $C); [ "$n" = 1 ] || bad "$C: the structure must be zeroed first, once (found $n)"
# 6
n=$(grep -c 'hv_vm_create(' $R); [ "$n" = 1 ] || bad "$R: exactly one hv_vm_create call expected (found $n)"
grep -q 'hv_vm_create(&cfg, ' $R || bad "$R: hv_vm_create must be given &cfg"
n=$(grep -cE '^[[:space:]]*HvVmConfig ' $R); [ "$n" = 1 ] || bad "$R: exactly one HvVmConfig variable expected (found $n)"
l1=$(grep -n 'hv_runner_make_config(&cfg' $R | head -1 | cut -d: -f1); l2=$(grep -n 'hv_runner_config_ok(&cfg' $R | head -1 | cut -d: -f1); l3=$(grep -n 'hv_vm_create(&cfg' $R | head -1 | cut -d: -f1)
{ [ -n "$l1" ] && [ -n "$l2" ] && [ -n "$l3" ] && [ "$l1" -lt "$l2" ] && [ "$l2" -lt "$l3" ]; } || bad "$R: make_config, then config_ok, then hv_vm_create is the order required (lines '$l1' '$l2' '$l3')"
grep -q 'hv_runner_scrub_env' $R || bad "$R: the HV_* scrub is missing"
grep -q 'scrubbed < 0' $R || bad "$R: a failed scrub (result < 0) must stop the run"
n=$(grep -cE '(^|[^a-z_])unsetenv[[:space:]]*\(' $R); [ "$n" = 0 ] || bad "$R calls unsetenv itself (the scrub is in $C)"
l5=$(grep -n 'scrubbed < 0' $R | head -1 | cut -d: -f1); { [ -n "$l5" ] && [ "$l5" -lt "$l3" ]; } || bad "$R: the scrub result must be checked before hv_vm_create"
l4=$(grep -n 'hv_runner_scrub_env(' $R | head -1 | cut -d: -f1); { [ -n "$l4" ] && [ "$l4" -lt "$l3" ]; } || bad "$R: the scrub must come before hv_vm_create"
grep -q 'bd->vusb' $R || bad "$R: the check that the machine has no USB device port is missing"
# 7
opts=$(grep -o '"--[a-z-]*"' $R | sort -u | tr -d '"' | tr '\n' ' ')
[ "$opts" = "--aux --cpus --disk --jit-mb --ram-mb --rom --seconds --shm --stop-wait-ms " ] || bad "$R: the accepted options are '$opts'"
if grep -nE '(^|[^a-z_])(setenv|putenv)[[:space:]]*\(' $R $C | grep -v '^[^:]*:[0-9]*:[[:space:]]*/[*]' > /dev/null; then bad "$R / $C set an environment variable"; fi
if grep -nE '\b(system|popen|fork|exec[a-z]*|socket|connect|dlopen)[[:space:]]*\(' $R $C | grep -v '^[^:]*:[0-9]*:[[:space:]]*/[*]' | grep -v '^[^:]*:[0-9]*:.*\*/' > /dev/null; then bad "$R / $C call a process-start or network function"; fi

[ $fail = 0 ] && echo "OK  VM runner (static): no network or process-start imports, no restore / TSS / libusb-passthrough / slirp code (the separate, non-destructive host/usb_host.c enumeration probe this binary may start is not covered by that -- see check 2's comment above), safety fields set once in hv_runner_make_config and checked before hv_vm_create, accepted options as listed, no fake machine"
exit $fail
