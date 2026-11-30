#!/bin/bash
# Host test for the Uber exec timeline of tools/gpu-census.py on SYNTHETIC logs (no device files, nothing executed).
# Covers the six outcome classes of the first Uber exec: DEVICE_LOST (same bounded wait / later submit), UNCONFIRMED_AT_END
# (fence unsignalled when the run ends, incl. last-command arrival estimate), HARD_TIMEOUT, DELAYED_OK (+ a later stalled
# Uber draw found through the pending listing), and a run without an Uber build (no ux_ columns).  Needs python3 only.
# Usage: tools/gpu-census-test.sh   (private mktemp -d directory, removed on exit)
set -u
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0; ok() { echo "ok   $1"; }; bad() { echo "FAIL $1"; fail=1; }
mkdir "$T/logs"
python3 -I - "$T/logs" <<'PY'
import sys, os
D = sys.argv[1]
SLOW = "LAGFX [WARN] g7-pipe-slow-vk: vkCreateGraphicsPipelines alone took %d ms (VkResult 0) vs_spirv=7628 B hash=832025a0a2babf46 fs_spirv=255588 B hash=42efc320b0621ead"
def run(rid, cases, drv="turnip Mesa driver", info="Mesa 27.0.0-devel (git-x)", dev="Adreno (TM) 840", ver="0x6863063"):
    cb = ["g7-cboot-start: %d" % rid,
          "g7-gpu-options: gpu_exec=ON (x); jit_mb=256; jit_exact=OFF; build henge=%s lagfx=%s; pipeline_matrix=ON" % ("a" * 40, "b" * 40),
          "g7-run-config: clone=clone-003; usb_mode=0; vk_driver=turnip-a8xx",
          "g7-lagfx-log: g7_lagfx_%d.txt (the GPU log of this run)" % (rid + 1)]
    lg = ["LAGFX [INIT ] pid=1 level=trace build=Nov 29 2026 12:03:56 — /x/g7_lagfx_%d.txt opened" % (rid + 1),
          "LAGFX [WARN] g7-vkdev: id name='%s' type=integrated vendor=0x5143 device=0x1 api=1.4.368 driverVersion=%s driverName='%s' driverInfo='%s' driverID=18" % (dev, ver, drv, info)]
    lg += cases
    open(os.path.join(D, "g7_cboot_%d.txt" % rid), "w").write("\n".join(cb) + "\n")
    open(os.path.join(D, "g7_lagfx_%d.txt" % (rid + 1)), "w").write("\n".join(lg) + "\n")
def strtab(): return ["LAGFX [trace] air_bitcode_reader: STRTAB resolved fn[0] 'VfxXgh' (arena+1, len=6)", "LAGFX [trace] air_bitcode_reader: STRTAB resolved fn[0] 'A2Xghfc' (arena+2, len=7)"]
def built(ref, ms, fetch=1, nb=32): return ["LAGFX [WARN] g7-pipe-built: pipe_ref=%d vtx_inputs=0 pso_attrs=0 vtx_stride=0 vertex_reads_buffer=0 framebuffer_fetch=%d n_bind=%d build_ms=%d async=0" % (ref, fetch, nb, ms),
    "LAGFX [WARN] g7-pipe-slow: build took %d ms (built=1 variant=0) pipe_ref=%d framebuffer_fetch=%d n_bind=%d color_slots=2" % (ms, ref, fetch, nb)]
def draw(pas, d, pso, rt, fmt, first, reason="ok"): return "LAGFX [INFO] g7-draw: new task=2 pass=%d draw=%d pso=%d vs=b3ff20df fs=a08c83bf reason=%s rt0=%s fmt=%d n=1 first=%dms last=%dms" % (pas, d, pso, reason, rt, fmt, first, first)
def pend(kind, ref, tgt, other=12):
    return ["LAGFX [WARN] g7-gpu-pending: exec %s: draws=2 fetch_draws=1 last_pipe_ref=%d target=%s samples=0 listed=2 dropped=0" % ("not finished after the bounded wait (fence NOT signalled)" if kind == "u" else "FAILED (submit or fence wait error)", ref, tgt),
            "LAGFX [WARN] g7-gpu-pending: seq=0 first_draw=1 pass=1 pipe_ref=%d framebuffer_fetch=0 target=%s samples=0" % (other, tgt),
            "LAGFX [WARN] g7-gpu-pending: seq=1 first_draw=2 pass=1 pipe_ref=%d framebuffer_fetch=1 target=%s samples=0" % (ref, tgt)]
def gap(prev_ms, nxt, op="0x0043", ch=1): return "LAGFX [INFO] g7-gap: n=1 gap_ms=%d (threshold 20000 ms) prev(ch=%d op=%s n=3 at +%dms) next(src=1 ch=1 op=0x0043 n=4 at +%dms) cmd_seq=9" % (nxt - prev_ms, ch, op, prev_ms, nxt)
def execno(n): return "LAGFX [INFO] compute: 0x43 (arm64) exec #%d ch=1 task=2 live=1 nres=1 nbuf=1 (executing) res[]" % n
LOST = "LAGFX [ERROR] vk: VK_ERROR_DEVICE_LOST seen; no new GPU work is submitted from now on (objects can still be destroyed)"
END = lambda last, now: "LAGFX [INFO] g7-gap-final: gaps=1 (threshold 20000 ms) longest_gap_ms=1 last_gap_ms=1 op09_events=0 swaps=0 last_swap_mapping=0 last_cmd_at=+%dms last_cmd_age_ms=%d now=+%dms" % (last, now - last, now)
WAIT = ["LAGFX [WARN] vk wait: timeout (slow, not failed)", "LAGFX [WARN] g7-gpu-slow: phase=exec_end ms=2005.0 bytes=0 thr=20ms (one call)"]
# 1) DEVICE_LOST inside the same bounded wait (fence wait returns -4)
run(1000, strtab() + [SLOW % 30000] + built(40, 30000) + ["LAGFX [WARN] g7-gpu-slow: phase=exec_end ms=2010.0 bytes=0 thr=20ms (one call)", LOST, "LAGFX [ERROR] vk wait: VkResult -4 (device lost?)",
    "LAGFX [WARN] arm64 exec: fence wait failed (device lost?); resources leaked"] + pend("f", 40, "960x24") + [execno(4), gap(15000, 47500), draw(4, 2, 40, "960x24", 44, 32000), END(15000, 90000)])
# 2) fence not signalled, DEVICE_LOST at a later submit (0.3 s after the hang)
run(2000, strtab() + [SLOW % 22000] + built(40, 22000) + WAIT + pend("u", 40, "960x24") + [execno(4), gap(14000, 38300), "LAGFX [INFO] diag cmd #34 t=+38300ms src=compute ch=1 rp=0x1 op=0x0043 n=5 len=72 arg8=0 (barrier bytes 0) stamp=0x1",
    LOST, draw(4, 2, 40, "960x24", 44, 23000), END(40000, 90000)])
# 3) fence not signalled, run ends right after the hang (clone-004 shape: arrival = last command of the run)
run(3000, strtab() + [SLOW % 20000] + built(86, 20000) + ["LAGFX [WARN] vk wait: timeout (slow, not failed)"] + pend("u", 86, "1920x1080", 14) + [draw(4255, 2, 86, "1920x1080", 97, 136000), END(158000, 180200)])
# 4) hard timeout, no DEVICE_LOST
run(4000, strtab() + [SLOW % 30000] + built(51, 30000) + WAIT + pend("u", 51, "1920x48") + [draw(12, 1, 51, "1920x48", 44, 31000), "LAGFX [ERROR] cq: GPU FAULT (hard timeout) slot 1", END(30000, 100000)])
# 5) first Uber exec completes (exec_end < bound); a LATER Uber draw (other target) stalls and the device is lost 2.5 s later
run(5000, strtab() + [SLOW % 25000] + built(27, 25000) + ["LAGFX [WARN] g7-gpu-slow: phase=exec_end ms=133.0 bytes=0 thr=20ms (one call)", execno(6), draw(5, 2, 27, "242x8", 44, 25100),
    "LAGFX [INFO] g7-gpu: t=+55s mmio_reads=1"] + WAIT + pend("u", 27, "1920x48", 27) + ["LAGFX [INFO] diag cmd #50 t=+57800ms src=compute ch=1 rp=0x1 op=0x0043 n=7 len=72 arg8=0 (barrier bytes 0) stamp=0x1", LOST,
    draw(10, 1, 27, "1920x48", 44, 46000), END(60000, 90000)])
# 6) no Uber build at all (Qualcomm stock style): no ux_ values
run(6000, ["LAGFX [WARN] g7-gpu-pipe: resolved=3 built=3 build_failed=0"], drv="Qualcomm Technologies Inc. Adreno Vulkan Driver", info="", dev="Adreno (TM) 840", ver="0x8034a013")
PY
python3 -I tools/gpu-census.py --out-tsv "$T/runs.tsv" --out-timeline "$T/tl.tsv" --summary-md "$T/S.md" "$T/logs" 2>"$T/err" || { cat "$T/err"; bad "census ran"; }
python3 -I - "$T/tl.tsv" "$T/runs.tsv" "$T/S.md" <<'PY' || fail=1
import csv, sys
tl = {r["run_id"]: r for r in csv.DictReader(open(sys.argv[1]), delimiter="\t")}
runs = {r["run_id"]: r for r in csv.DictReader(open(sys.argv[2]), delimiter="\t")}
md = open(sys.argv[3]).read()
bad = 0
def chk(name, got, want):
    global bad
    if got == want: print("ok   " + name)
    else: print("FAIL %s: got %r want %r" % (name, got, want)); bad = 1
chk("six synthetic runs, five with an Uber build in the timeline", sorted(tl), ["1000", "2000", "3000", "4000", "5000"])
chk("run without Uber build has empty ux_class", runs["6000"]["ux_class"], "")
r = tl["1000"]
chk("1 class DEVICE_LOST", r["ux_class"], "DEVICE_LOST"); chk("1 kind same_exec_wait", r["ux_lost_kind"], "same_exec_wait")
chk("1 n_bind/color_slots/pipe", (r["ux_n_bind"], r["ux_color_slots"], r["ux_pipe_ref"]), ("32", "2", "40"))
chk("1 first draw", r["ux_first_draw"], "pass4.d2 pso40 960x24 fmt44"); chk("1 earlier draws before first", r["ux_earlier_draws_before_first"], "1")
chk("1 exec arrival (gap prev)", r["ux_exec_arrival_s"], "15.0"); chk("1 lost est = arrival+build+wait", r["ux_lost_est_s"], "47.0")
r = tl["2000"]
chk("2 class DEVICE_LOST later_submit", (r["ux_class"], r["ux_lost_kind"]), ("DEVICE_LOST", "later_submit"))
chk("2 hang at arrival+build+wait", r["ux_hang_est_s"], "38.0"); chk("2 hang->lost", r["ux_hang_to_lost_s"], "0.3..0.3")
chk("2 stalled draw by pending listing", r["ux_stall_draw"].endswith("[pending-listing]"), True)
chk("2 pending listing", r["ux_stall_pending"], "draws=2 fetch=1 target=960x24 pipes=12;40F")
r = tl["3000"]
chk("3 class UNCONFIRMED_AT_END", (r["ux_class"], r["ux_first_exec_class"]), ("UNCONFIRMED_AT_END", "UNCONFIRMED_AT_END"))
chk("3 arrival from last command (L)", r["ux_exec_arrival_s"], "158.0L"); chk("3 hang assumed 2000 ms wait (*)", r["ux_hang_est_s"], "180.0L*")
chk("3 observed after hang", r["ux_obs_after_hang_s"], "0.2")
r = tl["4000"]
chk("4 class HARD_TIMEOUT", r["ux_class"], "HARD_TIMEOUT")
r = tl["5000"]
chk("5 first exec DELAYED_OK, run DEVICE_LOST", (r["ux_first_exec_class"], r["ux_class"]), ("DELAYED_OK", "DEVICE_LOST"))
chk("5 stalled draw is the later 1920x48 draw", r["ux_stall_draw"].startswith("pass10.d1 pso27 1920x48 fmt44"), True)
chk("5 Uber draws before the stall", r["ux_uber_draws_before_stall"], "242x8/fmt44@pass5")
chk("5 hang->lost lower..upper", r["ux_hang_to_lost_s"], "0.0..2.8")
chk("S5 table present in the markdown", "### S5. Uber exec timeline" in md, True)
sys.exit(bad)
PY
python3 -I tools/gpu-census-test.py || fail=1
echo "gpu-census-test: $( [ $fail = 0 ] && echo PASS || echo FAIL )"; exit $fail
