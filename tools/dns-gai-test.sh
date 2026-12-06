#!/bin/sh
# host/dns_proxy.c portable backend (HV_DNS_GAI) host test: query frame in, reply frame out, against getaddrinfo. Linux, no VM, no network. Usage: tools/dns-gai-test.sh <outdir>
set -e
OUT=${1:-/tmp/dns-gai-test}; mkdir -p "$OUT"; CC=${CC:-cc}
for mode in plain asan; do
  case $mode in plain) F="-O1";; asan) F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer";; esac
  $CC -std=gnu11 -Wall -Wextra -Wno-unused-parameter $F -DHV_DNS_GAI -Icore -Ihost tests/test_dns_gai.c host/dns_proxy.c -o "$OUT/dns_$mode" -lpthread
  echo "== $mode"; "$OUT/dns_$mode"
done
