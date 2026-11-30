#!/bin/bash
# tools/g7-gpu-exec-rate.py (GPU execution completion rate, from a real lagfx log excerpt) and tools/g7-mem-table.py (memory over time, from synthetic g7-mem lines). Reads text only. Usage: tools/g7-log-tools-test.sh
set -u
cd "$(dirname "$0")/.."
fail=0
chk() { if [ "$2" != "$3" ]; then echo "FAIL $1: got [$2] want [$3]"; fail=1; fi; }
R=$(python3 -I tools/g7-gpu-exec-rate.py tests/fixtures/lagfx-exec-rate-s26.txt | sed -n 2p)
chk exec-rate-fixture "$R" "g7-exec-rate: draw=11.4%(46/402) submit=4.0%(4/99) cq=71.0%(233/328) blit=0.0%(0/5) decode=3.6%(4/111)"
T=$(mktemp -d)
printf 'LAGFX [INFO] g7-gpu-run: execs=0 passes=0 draws=0 draws_skipped=0 submits=0 submit_failed=0\n' > "$T/zero.txt"
chk exec-rate-zero "$(python3 -I tools/g7-gpu-exec-rate.py "$T/zero.txt" | sed -n 2p)" "g7-exec-rate: draw=n/a(0/0) submit=n/a(0/0) cq=n/a(0/0) blit=n/a(0/0) decode=n/a(0/0)"
printf 'nothing here\n' > "$T/none.txt"
chk exec-rate-nolines "$(python3 -I tools/g7-gpu-exec-rate.py "$T/none.txt" | sed -n 1p | grep -c 'no g7-gpu-run line')" "1"
# memory table: ramp to 2000, a 1500 MiB spike (peak 3500) between two samples, anon + swap grows 150 (swap) after the ramp
{
  echo "ui_runner_vm_clone config: ram_mb=2048 cpus=2 jit_mb=256"
  echo "g7-mem: t=0s rss=100MiB peak=100MiB anon=60MiB file=1MiB shmem=1MiB swap=0MiB available=3000MiB"
  echo "g7-mem: t=10s rss=2000MiB peak=2000MiB anon=1500MiB file=1MiB shmem=500MiB swap=0MiB available=1500MiB"
  echo "g7-mem: t=20s rss=2050MiB peak=3500MiB anon=1550MiB file=1MiB shmem=500MiB swap=0MiB available=1400MiB"
  echo "g7-mem: t=30s rss=2000MiB peak=3500MiB anon=1500MiB file=1MiB shmem=500MiB swap=150MiB available=1400MiB"
  echo "g7-jit: t=30s jit_mb=256 used_mb=77 flushes=3(+1)"
} > "$T/vm.txt"
printf 'LAGFX [WARN] g7-pipe-slow-vk: vkCreateGraphicsPipelines alone took 21000 ms (VkResult 0)\n' > "$T/lag.txt"
M=$(python3 -I tools/g7-mem-table.py --lagfx "$T/lag.txt" "$T/vm.txt")
chk mem-header "$(echo "$M" | sed -n 1p | sed 's|^[^:]*: ||')" "samples=4 ram_mb=2048 jit_mb=256"
chk mem-summary "$(echo "$M" | tail -1)" "  ramp_to_90pct=10s plateau_anon_swap_growth=+150MiB peak=3500MiB spike=1450MiB spike_at=20 slow_pipe=21000ms"
chk mem-lastrow "$(echo "$M" | tail -2 | head -1)" "  t=  30s rss=2000 anon=1500 shmem=500 swap=150 avail=1400 | jit_used=77 flushes=3"
rm -rf "$T"
[ $fail = 0 ] && echo "G7LOGTOOLS OK"
exit $fail
