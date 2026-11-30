#!/usr/bin/env python3 -I
"""Boot-phase timeline + JIT / RAM / swap summary per run from existing g7_cboot_<ms>.txt logs (stdlib only, read-only).

  python3 -I tools/g7-boot-timeline.py [--census docs/research/gpu-census-runs.tsv] [--md out.md] [--tsv out.tsv] <dir-or-cboot-files>...

Per run (one row per distinct cboot name; the larger copy wins):
  first_mmio_s     end of the first `g7-gpu: t=+Ns` window with mmio_reads>0 (resolution = the 5..10 s sampling window; an UPPER bound)
  first_exec_s     first window with exec43_45>0 (guest started GPU execution)
  first_dsubmit_s  first window with display_submits>0
  first_swap_s     first `g7-pvg-swap: t=+Nms` / `g7-gap-swap at=+Nms` (ms precision), else the first window of g7-pvg-ops with swaps>0
  uber_first_s     first Uber-pair draw (census column uber_draw_first_ms; time base = draw-diag start ~ machine creation, INFERRED)
  jit:             last g7-jit line: flushes, dropped_blocks, req_region/table/emitfail, dup_mb, first_s vs retrans_s, flushes@10s/@60s
  mem:             over all g7-mem lines: peak rss, max swap, min available, swapfree min, and whether g7-diag pswpin/PSI were ever filled
Uncontrolled factors (printed with the table): device/GPU/driver, clone, JIT size, write-back mode, GPU on/off, build, thermal state, run length.
"""
import csv
import os
import re
import sys

KV = re.compile(r"(\w+)=(-?\d+(?:\.\d+)?)")


def kv(line):
    return {k: float(v) if "." in v else int(v) for k, v in KV.findall(line)}


def parse(path):
    r = dict(file=os.path.basename(path), start_ms=None, end_s=0, first_mmio_s=None, first_exec_s=None, first_dsubmit_s=None, first_swap_s=None,
             jit=None, jit10=None, jit60=None, rss_peak=0, swap_max=0, avail_min=None, swapfree_min=None, diag_filled=False, vk="", dev="", henge="", jit_mb="", clone="",
             uptime_stop="")
    swap_win = None
    for ln in open(path, errors="replace"):
        if ln.startswith("g7-cboot-start:"):
            r["start_ms"] = int(ln.split()[1])
        elif ln.startswith("g7-gpu-options:"):
            m = re.search(r"henge=([0-9a-f]{9})", ln); r["henge"] = m.group(1) if m else ""
            m = re.search(r"jit_mb=(\d+)", ln); r["jit_mb"] = m.group(1) if m else ""
        elif ln.startswith("g7-run-config:"):
            m = re.search(r"clone=([^;\s]+)", ln); r["clone"] = m.group(1) if m else ""
            m = re.search(r"vk_driver=([^;\s]+)", ln); r["vk"] = m.group(1) if m else ""
        elif ln.startswith("g7-turnip: dev0 name="):
            m = re.search(r"name='([^']*)'", ln); r["dev"] = m.group(1) if m else ""
        elif ln.startswith("g7-gpu: t=+"):
            t = int(re.match(r"g7-gpu: t=\+(\d+)s", ln).group(1)); d = kv(ln); r["end_s"] = max(r["end_s"], t)
            if r["first_mmio_s"] is None and d.get("mmio_reads", 0) > 0: r["first_mmio_s"] = t
            if r["first_exec_s"] is None and d.get("exec43_45", 0) > 0: r["first_exec_s"] = t
            if r["first_dsubmit_s"] is None and d.get("display_submits", 0) > 0: r["first_dsubmit_s"] = t
        elif ln.startswith("g7-pvg-swap: t=+") and r["first_swap_s"] is None:
            r["first_swap_s"] = int(re.match(r"g7-pvg-swap: t=\+(\d+)ms", ln).group(1)) / 1000.0
        elif ln.startswith("g7-gap-swap:") and r["first_swap_s"] is None:
            m = re.search(r"at=\+(\d+)ms", ln)
            if m: r["first_swap_s"] = int(m.group(1)) / 1000.0
        elif ln.startswith("g7-pvg-ops: t=+") and swap_win is None:
            m = re.match(r"g7-pvg-ops: t=\+(\d+)s.*? swaps=(\d+)", ln)
            if m and int(m.group(2)) > 0: swap_win = int(m.group(1))
        elif ln.startswith("g7-jit: t="):
            m = re.match(r"g7-jit: t=(\d+)s", ln); t = int(m.group(1)); d = kv(ln); r["jit"] = d
            if t == 10: r["jit10"] = d
            if t == 60: r["jit60"] = d
        elif ln.startswith("g7-mem: t="):
            d = kv(ln)
            r["rss_peak"] = max(r["rss_peak"], d.get("peak", 0)); r["swap_max"] = max(r["swap_max"], d.get("swap", 0))
            if "available" in d: r["avail_min"] = d["available"] if r["avail_min"] is None else min(r["avail_min"], d["available"])
            if "swapfree" in d: r["swapfree_min"] = d["swapfree"] if r["swapfree_min"] is None else min(r["swapfree_min"], d["swapfree"])
        elif ln.startswith("g7-diag: t=") and "pswpin=?" not in ln:
            r["diag_filled"] = True
    if r["first_swap_s"] is None and swap_win is not None:
        r["first_swap_s"] = float(swap_win)
    return r


def collect(paths):
    best = {}
    for p in paths:
        if os.path.isdir(p):
            for n in os.listdir(p):
                if "g7_cboot_" in n and n.endswith(".txt"): best_add(best, os.path.join(p, n))
        else:
            best_add(best, p)
    return [best[k] for k in sorted(best)]


def best_add(best, p):
    key = re.sub(r"^[0-9a-f]{8}-", "", os.path.basename(p))
    if key not in best or os.path.getsize(p) > os.path.getsize(best[key]): best[key] = p


def fmt(x, nd=1):
    return "" if x is None else (("%.*f" % (nd, x)) if isinstance(x, float) else str(x))


COLS = ["run_id", "henge", "vk", "dev", "clone", "jit_mb", "end_s", "first_mmio_s", "first_exec_s", "first_dsubmit_s", "first_swap_s", "uber_first_s",
        "flushes@10s", "flushes@60s", "flushes_end", "dropped_blocks", "req_region", "req_table", "req_emitfail", "emit_fail", "dup_mb", "first_s", "retrans_s",
        "rss_peak_mib", "swap_max_mib", "avail_min_mib", "swapfree_min_mib", "psi_swapin_filled"]


def row(r, uber):
    j = r["jit"] or {}
    rid = re.search(r"g7_cboot_(\d+)", r["file"]).group(1)
    return [rid, r["henge"], r["vk"], r["dev"], r["clone"], r["jit_mb"], r["end_s"], r["first_mmio_s"], r["first_exec_s"], r["first_dsubmit_s"], r["first_swap_s"],
            uber.get(rid), (r["jit10"] or {}).get("flushes"), (r["jit60"] or {}).get("flushes"), j.get("flushes"), j.get("dropped_blocks"), j.get("req_region"),
            j.get("req_table"), j.get("req_emitfail"), j.get("emit_fail"), j.get("dup_mb"), j.get("first_s"), j.get("retrans_s"), r["rss_peak"] or None,
            r["swap_max"], r["avail_min"], r["swapfree_min"], "yes" if r["diag_filled"] else "no (all ?)"]


def main(argv):
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("paths", nargs="+"); ap.add_argument("--census"); ap.add_argument("--tsv"); ap.add_argument("--md")
    a = ap.parse_args(argv)
    uber = {}
    if a.census:
        for c in csv.DictReader(open(a.census), delimiter="\t"):
            if c.get("uber_draw_first_ms", "").isdigit(): uber[c["run_id"]] = int(c["uber_draw_first_ms"]) / 1000.0
    rows = [row(parse(p), uber) for p in collect(a.paths)]
    out = ["\t".join(COLS)] + ["\t".join(fmt(x) for x in r) for r in rows]
    if a.tsv: open(a.tsv, "w").write("\n".join(out) + "\n")
    else: print("\n".join(out))
    if a.md:
        with open(a.md, "w") as f:
            f.write("| " + " | ".join(COLS) + " |\n|" + "---|" * len(COLS) + "\n")
            for r in rows: f.write("| " + " | ".join(fmt(x) for x in r) + " |\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
