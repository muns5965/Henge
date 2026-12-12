#!/bin/bash
# Host test of the guest network: real libslirp with Henge's SlirpConfig (tests/test_slirp_net.c): DHCP lease, DNS via host/dns_proxy.c, TCP through the NAT to a
# loopback listener. Linux, loopback only, no internet. Includes a config-drift check against host/net_slirp.c and mutation runs that MUST fail.
# Usage: [CC=cc] [SLIRP_PREFIX=<dir with include/slirp and lib/>] [SLIRP_PATCHED=1 [SLIRP_UNPATCHED_PREFIX=<stock prefix>]] tools/slirp-net-test.sh <outdir>
set -u
OUT=${1:-/tmp/slirp-net-test}; mkdir -p "$OUT"; CC=${CC:-cc}
INC=""; LIBS=""
if [ -n "${SLIRP_PREFIX:-}" ]; then
  INC="-I$SLIRP_PREFIX/include/slirp"; LIBS="-L$SLIRP_PREFIX/lib -L$SLIRP_PREFIX/lib/x86_64-linux-gnu -Wl,-rpath,$SLIRP_PREFIX/lib/x86_64-linux-gnu -lslirp"
elif pkg-config --exists slirp 2>/dev/null; then INC=$(pkg-config --cflags slirp); LIBS=$(pkg-config --libs slirp)
else echo "SKIPPED  libslirp headers/library not found (pkg-config slirp, or set SLIRP_PREFIX): test NOT run"; exit 2; fi
# drift check: the config literals the test mirrors must still be in host/net_slirp.c
for pat in 'cfg.version = 6' 'cfg.in_enabled = true' '"10.0.2.0", &cfg.vnetwork' '"255.255.255.0", &cfg.vnetmask' '"10.0.2.2", &cfg.vhost' '"10.0.2.15", &cfg.vdhcp_start' '"10.0.2.3", &cfg.vnameserver' 'cfg.vhostname = "hengevm"' 'cfg.if_mtu = 1500'; do
  grep -qF "$pat" host/net_slirp.c || { echo "FAILED  config drift: '$pat' not in host/net_slirp.c; update tests/test_slirp_net.c"; exit 1; }
done
grep -qE 'cfg\.(restricted|in6_enabled|disable_dhcp)' host/net_slirp.c && { echo "FAILED  net_slirp.c now sets restricted/in6/loopback/dhcp: mirror it in the test"; exit 1; }
echo "config drift check: OK"
$CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -g -O1 -DHV_DNS_GAI $INC -Icore -Ihost tests/test_slirp_net.c host/dns_proxy.c -o "$OUT/test_slirp_net" $LIBS -lpthread || { echo "FAILED  build"; exit 1; }
echo "== baseline"; "$OUT/test_slirp_net" || { echo "FAILED  baseline"; exit 1; }
# RST accounting: what libslirp answers when the guest keeps sending on a connection that no longer exists (one RST per segment, whether or not the guest ever saw the first one)
$CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -g -O1 -DHV_DNS_GAI $INC -Icore -Ihost tests/test_slirp_rst.c host/dns_proxy.c -o "$OUT/test_slirp_rst" $LIBS -lpthread || { echo "FAILED  build (rst)"; exit 1; }
echo "== rst reproduction"; "$OUT/test_slirp_rst" || { echo "FAILED  rst reproduction"; exit 1; }
# RST study (docs/research/rst-mechanism-analysis.md): which scripted situations give sustained RST traffic, with which flags (scripted guest policies, no device data)
$CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -g -O1 -DHV_DNS_GAI $INC -Icore -Ihost tests/test_slirp_rst_loop.c host/dns_proxy.c -o "$OUT/test_slirp_rst_loop" $LIBS -lpthread || { echo "FAILED  build (rst loop)"; exit 1; }
echo "== rst loop reproduction"; "$OUT/test_slirp_rst_loop" > "$OUT/rst_loop.log" 2>&1 || { echo "FAILED  rst loop reproduction, see $OUT/rst_loop.log"; grep -E '^FAIL' "$OUT/rst_loop.log"; exit 1; }
tail -1 "$OUT/rst_loop.log"
# SLIRP_PATCHED=1: the library under test carries tools/patches/libslirp-4.9.1-no-reset-for-reset.patch (an incoming RST is never answered); the rst loop test then expects that. Unset/0: stock libslirp expectations.
# Mutation (patched mode): SLIRP_UNPATCHED_PREFIX=<prefix of a library WITHOUT the patch> makes the same binary run against it; that run MUST fail.
if [ "${SLIRP_PATCHED:-0}" = 1 ]; then
  grep -q 'mode: PATCHED' "$OUT/rst_loop.log" || { echo "FAILED  patched mode was not active in the rst loop test"; exit 1; }
  if [ -n "${SLIRP_UNPATCHED_PREFIX:-}" ]; then
    echo "== mutation: patch missing (stock library, patched expectations; must FAIL)"
    if LD_LIBRARY_PATH="$SLIRP_UNPATCHED_PREFIX/lib/x86_64-linux-gnu" "$OUT/test_slirp_rst_loop" > "$OUT/rst_loop_unpatched_lib.log" 2>&1; then echo "FAILED  patch-missing mutation was NOT detected"; exit 1
    else echo "OK  patch-missing mutation detected: $(grep -c '^FAIL' "$OUT/rst_loop_unpatched_lib.log") failing checks"; fi
  else echo "SKIPPED  patch-missing mutation (set SLIRP_UNPATCHED_PREFIX)"; fi
fi
rc=0
for m in mask dns net host; do
  echo "== mutation: $m (must FAIL)"
  if G7NET_MUTATE=$m "$OUT/test_slirp_net" > "$OUT/mut_$m.log" 2>&1; then echo "FAILED  mutation '$m' was NOT detected"; rc=1; else echo "OK  mutation '$m' detected: $(grep -c '^FAIL' "$OUT/mut_$m.log") failing checks"; fi
done
[ $rc = 0 ] && echo "OK  all mutations detected"

# ---- part 1b: the status words and the frame classifier (host/net_status.h), no libslirp needed ----
$CC -std=gnu11 -Wall -Wextra -Ihost tests/test_net_status.c -o "$OUT/test_net_status" || { echo "FAILED  build of tests/test_net_status.c"; exit 1; }
echo "== net status classifier"; "$OUT/test_net_status" > "$OUT/net_status.log" 2>&1 || { echo "FAILED  net status test, see $OUT/net_status.log"; tail -5 "$OUT/net_status.log"; exit 1; }
tail -1 "$OUT/net_status.log"

# ---- part 2: the REAL host/net_slirp.c (hv_net_attach, net thread, DNS hook, share route) driven by tests/test_slirp_attach.c ----
# Needs an unprivileged user+mount+net namespace (private resolv.conf -> a fake resolver on 127.0.0.1:53, privileged ports, loopback only; nothing leaves the box).
# With libslirp < 4.9 headers tests/slirp_compat47.h lets net_slirp.c compile unchanged (see that file for what that does and does not prove).
SHIM=""; echo '#include <libslirp.h>
#if SLIRP_CHECK_VERSION(4,9,0)
#error NEW
#endif' | $CC -x c -E $INC - >/dev/null 2>&1 && SHIM="-include tests/slirp_compat47.h"
if ! unshare -rmn true 2>/dev/null; then echo "SKIPPED  part 2 (real hv_net_attach): unshare -rmn not permitted here; NOT run"; exit $([ $rc = 0 ] && echo 2 || echo $rc); fi
RES="$OUT/resolv.conf"; echo "nameserver 127.0.0.1" > "$RES"
build_att() {  # build_att <net_slirp.c> <exe>
  $CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -g -O1 -DHV_DNS_GAI $INC $SHIM -Icore -Ihost -Idevices tests/test_slirp_attach.c "$1" host/dns_proxy.c -Wl,--wrap=pthread_create -o "$2" $LIBS -lpthread
}
run_att() { G7ATT_NS=1 timeout 120 unshare -rmn sh -c "mount --bind '$RES' /etc/resolv.conf && exec '$1'"; }
build_att host/net_slirp.c "$OUT/test_slirp_attach" || { echo "FAILED  build of the attach test"; exit 1; }
echo "== attach baseline (real hv_net_attach)"; run_att "$OUT/test_slirp_attach" > "$OUT/att_base.log" 2>&1; arc=$?; tail -3 "$OUT/att_base.log"
[ $arc = 0 ] || { echo "FAILED  attach baseline (rc $arc), see $OUT/att_base.log"; exit 1; }
# the guest-network runner build (-DHV_NET_NO_FWD): 10.0.2.2 must not reach the host's loopback (cfg.disable_host_loopback); DHCP, DNS and the share route must still work
grep -B5 'cfg.disable_host_loopback = true' host/net_slirp.c | grep -q '^#ifdef HV_NET_NO_FWD' || { echo "FAILED  disable_host_loopback must be set ONLY under #ifdef HV_NET_NO_FWD"; exit 1; }
$CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -g -O1 -DHV_DNS_GAI -DHV_NET_NO_FWD -DG7ATT_NOLOOP $INC $SHIM -Icore -Ihost -Idevices tests/test_slirp_attach.c host/net_slirp.c host/dns_proxy.c -Wl,--wrap=pthread_create -o "$OUT/test_slirp_attach_nofwd" $LIBS -lpthread || { echo "FAILED  build of the NO_FWD attach test"; exit 1; }
echo "== attach NO_FWD build (host loopback unreachable from the guest)"; run_att "$OUT/test_slirp_attach_nofwd" > "$OUT/att_nofwd.log" 2>&1; nrc=$?; grep -E "NO_FWD|RESULT" "$OUT/att_nofwd.log"
[ $nrc = 0 ] || { echo "FAILED  NO_FWD attach (rc $nrc), see $OUT/att_nofwd.log"; exit 1; }
sed 's/cfg.disable_host_loopback = true;//' host/net_slirp.c > "$OUT/net_slirp_loopmut.c"
$CC -std=gnu11 -D_GNU_SOURCE -w -g -O1 -DHV_DNS_GAI -DHV_NET_NO_FWD -DG7ATT_NOLOOP $INC $SHIM -Icore -Ihost -Idevices tests/test_slirp_attach.c "$OUT/net_slirp_loopmut.c" host/dns_proxy.c -Wl,--wrap=pthread_create -o "$OUT/att_loopmut" $LIBS -lpthread
echo "== NO_FWD mutation: loopback guard removed (must FAIL)"
if run_att "$OUT/att_loopmut" > "$OUT/att_loopmut.log" 2>&1; then echo "FAILED  loopback-guard mutation was NOT detected"; rc=1; else echo "OK  loopback-guard mutation detected: $(grep -c '^FAIL' "$OUT/att_loopmut.log") failing checks"; fi
# mutations of a COPY of net_slirp.c (the original is never edited): each must make the attach test fail
mutate() {  # name sed-expr
  sed "$2" host/net_slirp.c > "$OUT/net_slirp_$1.c"
  cmp -s host/net_slirp.c "$OUT/net_slirp_$1.c" && { echo "FAILED  mutation '$1' changed nothing (pattern drifted)"; rc=1; return; }
  build_att "$OUT/net_slirp_$1.c" "$OUT/att_$1" || { echo "FAILED  mutation '$1' does not build"; rc=1; return; }
  echo "== attach mutation: $1 (must FAIL)"
  if run_att "$OUT/att_$1" > "$OUT/att_mut_$1.log" 2>&1; then echo "FAILED  attach mutation '$1' was NOT detected"; rc=1; else echo "OK  attach mutation '$1' detected: $(grep -c '^FAIL' "$OUT/att_mut_$1.log") failing checks"; fi
}
mutate lease 's/"10.0.2.15", &cfg.vdhcp_start/"10.0.2.16", \&cfg.vdhcp_start/'
mutate dnsaddr 's/"10.0.2.3", &cfg.vnameserver/"10.0.2.4", \&cfg.vnameserver/'
mutate gateway 's/"10.0.2.2", &cfg.vhost/"10.0.2.9", \&cfg.vhost/'
mutate noproxy 's/if (hv_dns_proxy_take(frame, len, dns_send)) return;//'
mutate backpressure 's/if (!hv_virtio_net_receive(net, f.data, f.len)) { HVNS_ADD(g_status.rx_nobuf); return; }/(void)hv_virtio_net_receive(net, f.data, f.len);/'
mutate shareport 's/slirp_add_unix(slirp, share_socket, &addr, 80)/slirp_add_unix(slirp, share_socket, \&addr, 81)/'
mutate failstatus 's/hv_net_status_set(HV_NET_ATTACH_FAILED, reason);//'
mutate okstatus 's/hv_net_status_set(HV_NET_ATTACH_OK, "");//'
mutate rxclassify 's/hv_net_status_frame(&g_status, 1, buf, (uint32_t)len);//'
mutate threadcheck 's/if (perr != 0) {/if (0) {/'
mutate nowake 's/else hv_machine_wake(machine);/;/'
mutate detach_noop 's/    atomic_store(&net_detached, 1);\n//;s/^int hv_net_detach(void) {/int hv_net_detach(void) { return 0;/'
mutate detach_nogate 's/    if (atomic_load(&net_detached)) return;$//'
mutate detach_nostop 's/    atomic_store(&net_stop, 1);//'
[ $rc = 0 ] && echo "OK  attach mutations all detected"
exit $rc
