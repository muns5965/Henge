#!/bin/sh
# host/dns_proxy.c lifecycle (hv_dns_proxy_start / hv_dns_proxy_stop), portable backend, with a controllable getaddrinfo. Linux, no VM, no network. Also runs mutants that MUST fail.
# Usage: tools/dns-lifecycle-test.sh <outdir>
set -e
OUT=${1:-/tmp/dns-lifecycle-test}; mkdir -p "$OUT"; CC=${CC:-cc}
build() { # build <dns_proxy.c> <exe> <flags>
  $CC -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter $3 -DHV_DNS_GAI -Icore -Ihost tests/test_dns_lifecycle.c "$1" -o "$2" -lpthread
}
for mode in plain asan tsan; do
  case $mode in plain) F="-O1";; asan) F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer";; tsan) F="-O1 -g -fsanitize=thread";; esac
  build host/dns_proxy.c "$OUT/dnslc_$mode" "$F"
  echo "== $mode"; "$OUT/dnslc_$mode"
done
mutant() { # mutant <name> <sed expr>
  sed "$2" host/dns_proxy.c > "$OUT/mut_$1.c"
  if cmp -s host/dns_proxy.c "$OUT/mut_$1.c"; then echo "FAILED  mutant $1 changed nothing"; exit 1; fi
  build "$OUT/mut_$1.c" "$OUT/mut_$1" "-O1"
  if "$OUT/mut_$1" >/dev/null 2>&1; then echo "FAILED  mutant $1 was NOT detected"; exit 1; fi
  echo "mutant $1 detected"
}
mutant noreplygate 's|    if (atomic_load(&stopping)) return;   /\* the VM is stopping.*||'
mutant notakegate 's|if (atomic_load(&stopping) \|\| atomic_load(&inflight) >= MAX_INFLIGHT)|if (atomic_load(\&inflight) >= MAX_INFLIGHT)|'
mutant nowait 's|while (atomic_load(&inflight) && pthread_cond_timedwait|while (0 \&\& pthread_cond_timedwait|'
mutant noreset 's|    atomic_store(&answered, 0);||'
echo "DNS_LIFECYCLE_ALL OK"
