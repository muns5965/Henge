#!/usr/bin/env python3
"""GPU execution completion rate, derived from a lagfx log (task #40). Reads only; changes nothing.

Definition (all from counters lagfx already prints, the LAST cumulative line of the log is used):
  draw_rate    = draws / (draws + draws_skipped)            g7-gpu-run: draws = recorded into a Vulkan command buffer, draws_skipped = refused
                 (no target / no pipeline / unbound buffer / unsupported primitive ...). A draw of an exec that is thrown away
                 while a pipeline compiles and is later re-run is counted skipped once and executed later, so the rate is a
                 lower bound for the first attempt, not a count of lost draws.
  submit_rate  = submits / (submits + submit_failed)        g7-gpu-run
  cq_rate      = cq_ok / (cq_ok + cq_failed_pre + cq_fault_rejected)   g7-gpu-sync: GPU command queues completed vs refused before submit
  blit_rate    = done / seen                                g7-gpu-blit
  decode_rate  = exec_decoded / exec_received               g7-gpu: executions the decoder understood
  "recorded" is not "rendered correctly": a recorded draw can still render nothing useful. 1.0 does not mean the picture is right.
A rate whose denominator is 0 prints n/a. Output: one line `g7-exec-rate: ...` (and the top refusal reasons).
Usage: g7-gpu-exec-rate.py <lagfx log> [more logs]   (exit 0 even when a log has no counters: that prints n/a)"""
import re, sys

def last_fields(text, key):
    out = None
    for m in re.finditer(r'(?m)^.*?\b' + re.escape(key) + r':\s*(.*)$', text):
        out = m.group(1)
    if out is None:
        return {}
    return {k: int(v) for k, v in re.findall(r'\b([a-z_0-9]+)=(\d+)', out)}

def rate(num, den):
    return (num, den, None if den <= 0 else num / den)

def fmt(name, r):
    n, d, x = r
    return "%s=%s(%d/%d)" % (name, "n/a" if x is None else "%.1f%%" % (100 * x), n, d)

REASONS = ["no_target", "no_pipeline", "no_vertex_buf", "no_index_buf", "prim_unsupported", "no_vulkan", "bad_rec", "no_pass", "pipeline_unresolved", "obj_unsupported", "extra_attach_ignored"]

def analyse(text):
    run = last_fields(text, "g7-gpu-run")
    sync = last_fields(text, "g7-gpu-sync")
    gpu = last_fields(text, "g7-gpu")
    blit = {}
    for m in re.finditer(r'g7-gpu-blit:\s*seen=(\d+) done=(\d+)', text):
        blit = {"seen": int(m.group(1)), "done": int(m.group(2))}
    d, s = run.get("draws", 0), run.get("draws_skipped", 0)
    res = {
        "draw": rate(d, d + s),
        "submit": rate(run.get("submits", 0), run.get("submits", 0) + run.get("submit_failed", 0)),
        "cq": rate(sync.get("cq_ok", 0), sync.get("cq_ok", 0) + sync.get("cq_failed_pre", 0) + sync.get("cq_fault_rejected", 0)),
        "blit": rate(blit.get("done", 0), blit.get("seen", 0)),
        "decode": rate(gpu.get("exec_decoded", 0), gpu.get("exec_received", 0)),
    }
    reasons = sorted(((run.get(k, 0), k) for k in REASONS if run.get(k, 0)), reverse=True)
    return res, reasons, bool(run)

def line(res):
    return "g7-exec-rate: " + " ".join(fmt(k, res[k]) for k in ("draw", "submit", "cq", "blit", "decode"))

def main(argv):
    if len(argv) < 2:
        print(__doc__); return 2
    for p in argv[1:]:
        with open(p, errors="replace") as f:
            res, reasons, have = analyse(f.read())
        print("%s%s" % (p, "" if have else "  (no g7-gpu-run line: GPU execution was not on, or the log is cut)"))
        print(line(res))
        if reasons:
            print("  refusals by reason: " + " ".join("%s=%d" % (k, n) for n, k in reasons[:6]))
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv))
