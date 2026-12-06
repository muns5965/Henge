#!/bin/bash
# The independent performance files of the clone runner (host/g7_perf.h: g7_perf.csv + g7_perf_summary.json) on this machine: the fixed CSV header, empty/null for unavailable fields, interval columns,
# actual vs PREDICTED write-back saving, atomic rewrite against a concurrent reader, SIGKILL of the writer at random moments (valid JSON, whole CSV rows), an older file with another header moved aside.
# Also a source check that the runner only reads counters here (the file writing is in host/g7_perf.h, not in host/ui_runner_vm_clone.c). Nothing runs on a device.
# Usage: [CC=cc] tools/g7-perf-test.sh [build dir]
set -u
cd "$(dirname "$0")/.."
OUT=${1:-$(mktemp -d)}; CC=${CC:-cc}; mkdir -p "$OUT"
fail=0
for san in "" "-fsanitize=address,undefined"; do
  tag=$(echo "$san" | tr -c 'a-z' '_')
  $CC -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter $san tests/test_g7_perf.c -o "$OUT/test_g7_perf$tag" 2> "$OUT/build$tag.log" || { echo "FAILED  build test_g7_perf ($san)"; head -20 "$OUT/build$tag.log"; exit 1; }
  "$OUT/test_g7_perf$tag" > "$OUT/run$tag.log" 2>&1; rc=$?
  echo "passes ($san): $(grep -c '^PASS' "$OUT/run$tag.log")  failures: $(grep -c '^FAIL' "$OUT/run$tag.log")"
  grep -E "^FAIL|ERROR" "$OUT/run$tag.log" | head
  [ $rc -eq 0 ] && grep -q "^G7PERF OK" "$OUT/run$tag.log" || { echo "FAILED  run ($san)"; tail -20 "$OUT/run$tag.log"; fail=1; }
done
# the runner side must compile against the real engine headers (syntax only; the runner itself is arm64-linked elsewhere)
$CC -std=gnu11 -fsyntax-only -Wall -Wextra -Werror -Wno-unused-parameter -Icore -Ihost -Idevices host/ui_runner_vm_clone.c 2> "$OUT/runner-syntax.log" || { echo "FAILED  host/ui_runner_vm_clone.c does not compile"; head -20 "$OUT/runner-syntax.log"; fail=1; }
# the machine-written files must parse with an independent JSON parser too (python3 -I: no import from the current directory)
if command -v python3 >/dev/null 2>&1; then
  D=$(mktemp -d)
  cat > "$OUT/mkjson.c" <<'EOC'
#include "g7_perf.h"
int main(int c, char **v) { G7Perf p; if (g7perf_open(&p, v[1], 0, 1)) return 1; G7PerfSample s; g7perf_clear(&s); g7perf_set(&s, G7PF_mem_rss_kb, 123); g7perf_tick(&p, 10, &s, 1, "requested-quit"); g7perf_close(&p); return 0; }
EOC
  $CC -std=gnu11 -Wall -Ihost -o "$OUT/mkjson" "$OUT/mkjson.c" || { echo "FAILED build mkjson"; fail=1; }
  "$OUT/mkjson" "$D" && python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1]+"/g7_perf_summary.json")); assert d["final"] is True and d["fields"]["mem_rss_kb"]["value"]==123 and d["fields"]["vcpu_wfi_ns"]["value"] is None; print("PASS python json.load: final=true, rss 123, unavailable field is None")' "$D" || { echo "FAILED python json check"; fail=1; }
  rm -rf "$D"
else echo "note: no python3, the independent JSON parse was skipped"; fi
# static: the runner file itself writes nothing (tools/check-runner-vm-clone-safe.sh forbids rename/O_CREAT there); it only calls g7perf_*
if grep -nE 'rename|O_CREAT|fopen' host/g7_perf_runner.h | grep -v '^[^:]*:[0-9]*:[[:space:]]*/[*]' | grep -v '^[^:]*:[0-9]*:.*\*/' | grep -q .; then echo "FAILED  host/g7_perf_runner.h must only read counters"; fail=1; fi
[ $fail = 0 ] && echo "G7 PERF TEST OK"
exit $fail
