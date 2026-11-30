#!/bin/bash
# Run every tools/*-test.sh (plus) in a PRIVATE temp dir to find flaky host tests.
# Usage: tools/host-test-all.sh [-j N] [-t SECONDS] [-n ROUNDS] [-x "name1 name2"]
#   -j N   run N copies of the whole list at the same time (default 1; use 2 to find shared-path collisions)
#   -n R   repeat R rounds back to back (default 1)
#   -t S   per-test timeout (default 300)
# Each test gets $WORK/<round>-<copy>/<name> as its build dir argument and TMPDIR=$WORK/<round>-<copy>/tmp-<name>.
# Prints one line per test (PASS/FAIL/TIMEOUT, seconds) and a final count; the exit code is 1 when anything failed.
set -u
cd "$(dirname "$0")/.."
J=1; N=1; TO=300; SKIP=""
while getopts "j:n:t:x:" o; do case $o in j) J=$OPTARG;; n) N=$OPTARG;; t) TO=$OPTARG;; x) SKIP=$OPTARG;; *) exit 2;; esac; done
WORK=$(mktemp -d "${TMPDIR:-/tmp}/host-test-all.XXXXXX"); echo "work dir: $WORK"
runcopy() {  # $1 round $2 copy
  local d="$WORK/$1-$2"; mkdir -p "$d"; local n t0 rc
  for t in tools/*-test.sh; do
    n=$(basename "$t"); case " $SKIP " in *" $n "*) continue;; esac
    mkdir -p "$d/tmp-$n"; t0=$(date +%s)
    TMPDIR="$d/tmp-$n" timeout "$TO" bash "$t" "$d/$n" > "$d/$n.log" 2>&1 < /dev/null; rc=$?
    if [ $rc = 0 ]; then s=PASS; elif [ $rc = 124 ]; then s=TIMEOUT; else s="FAIL($rc)"; fi
    echo "$s round=$1 copy=$2 $n $(( $(date +%s) - t0 ))s"
    rm -rf "$d/$n" "$d/tmp-$n"   # build outputs only; the .log stays for the failures
  done
}
for r in $(seq 1 "$N"); do
  for c in $(seq 1 "$J"); do runcopy "$r" "$c" & done; wait
done | tee "$WORK/summary.txt"
echo "logs: $WORK/*/<test>.log"
grep -c '^PASS' "$WORK/summary.txt" | sed 's/^/pass=/'; grep -v '^PASS' "$WORK/summary.txt" | grep -E '^(FAIL|TIMEOUT)' | sed 's/^/NOT-OK /'
! grep -qE '^(FAIL|TIMEOUT)' "$WORK/summary.txt"
