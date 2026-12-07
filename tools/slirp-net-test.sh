#!/bin/bash
# Host test of the guest network: real libslirp with Henge's SlirpConfig (tests/test_slirp_net.c): DHCP lease, DNS via host/dns_proxy.c, TCP through the NAT to a
# loopback listener. Linux, loopback only, no internet. Includes a config-drift check against host/net_slirp.c and mutation runs that MUST fail.
# Usage: [CC=cc] [SLIRP_PREFIX=<dir with include/slirp and lib/>] tools/slirp-net-test.sh <outdir>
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
grep -qE 'cfg\.(restricted|in6_enabled|disable_host_loopback|disable_dhcp)' host/net_slirp.c && { echo "FAILED  net_slirp.c now sets restricted/in6/loopback/dhcp: mirror it in the test"; exit 1; }
echo "config drift check: OK"
$CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -g -O1 -DHV_DNS_GAI $INC -Icore -Ihost tests/test_slirp_net.c host/dns_proxy.c -o "$OUT/test_slirp_net" $LIBS -lpthread || { echo "FAILED  build"; exit 1; }
echo "== baseline"; "$OUT/test_slirp_net" || { echo "FAILED  baseline"; exit 1; }
rc=0
for m in mask dns net host; do
  echo "== mutation: $m (must FAIL)"
  if G7NET_MUTATE=$m "$OUT/test_slirp_net" > "$OUT/mut_$m.log" 2>&1; then echo "FAILED  mutation '$m' was NOT detected"; rc=1; else echo "OK  mutation '$m' detected: $(grep -c '^FAIL' "$OUT/mut_$m.log") failing checks"; fi
done
[ $rc = 0 ] && echo "OK  all mutations detected"
exit $rc
