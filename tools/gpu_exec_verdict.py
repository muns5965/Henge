#!/usr/bin/env python3 -I
"""GPU execution verdicts from a lagfx log (stdlib only, read-only, nothing is executed).

Generalised classification rule for the census (reviewer request): the line
"g7-gpu-pending: exec not finished after the bounded wait" alone is NOT a final failure.
Each such episode (and each "exec FAILED" episode) gets one verdict from what the log shows AFTER it:

  DELAYED_OK       지연 성공   no fault line follows, and a later g7-gpu-run/g7-gpu-sync sample shows the queue drained
                               (submit_pending=0, cq_pending=0, submit_failed unchanged, submits not decreasing).
                               INFERRED FROM COUNTERS; the log has no per-seq completion record, see LINK below.
  UNCONFIRMED      완료 미확인 the run ended with the fence unsigned: no later drained sample and no fault line.
  HARD_TIMEOUT     hard timeout   a "cq: GPU FAULT (hard timeout)" line at/after the episode (and no DEVICE_LOST evidence first).
  DEVICE_LOST      DEVICE_LOST    VK_ERROR_DEVICE_LOST seen / vkQueueSubmit failed / device lost, submit refused / exec FAILED at/after.
  FAILED_OTHER     other submit or fence-wait error: "exec FAILED" without any DEVICE_LOST evidence anywhere before it.

Run level (run_verdict): NORMAL_OK 정상 성공 / OUTPUT_ERROR 출력 오류 (execs completed, every gpu-image read-back below 1 % non-black) /
the worst episode verdict / NO_GPU_EXEC (no submit).

LINK (seq <-> fence): the library log prints `g7-gpu-pending: seq=N first_draw= pass= pipe_ref=` ONLY when an exec failed or hung, and no
line ever says "this exec finished later". So an episode can be tied to pipe_refs (and to the Uber pipe_ref when the caller passes it)
but NOT to a later completion record. The result carries link="none: no completion record in the log" to make that explicit.

Core metric (not "pipeline built"): exec_completion = (submits - submit_pending) / (submits + submit_failed) from the LAST g7-gpu-run line.
"""
import re
import sys

KV = re.compile(r"(\w+)=(-?\d+(?:\.\d+)?)")


def kvs(line):
    return {k: float(v) if "." in v else int(v) for k, v in KV.findall(line)}


FAULT_LOST = ("VK_ERROR_DEVICE_LOST seen", "exec: vkQueueSubmit failed", "exec: device lost, submit refused")
HARD = "cq: GPU FAULT (hard timeout)"


def parse(lines):
    """-> dict(runs=[(i,kv)], syncs=[(i,kv)], episodes=[...], lost=[i], hard=[i], images=[pct])"""
    runs, syncs, eps, lost, hard, images = [], [], [], [], [], []
    cur = None
    for i, ln in enumerate(lines):
        if "g7-gpu-pending: seq=" in ln:
            m = re.search(r"pipe_ref=(\d+) framebuffer_fetch=(\d)", ln)
            if cur is not None and m:
                cur["refs"].append((int(m.group(1)), int(m.group(2))))
            continue
        cur = None
        if "g7-gpu-pending: exec not finished after the bounded wait" in ln:
            cur = dict(line=i, kind="unfinished", refs=[]); eps.append(cur)
        elif "g7-gpu-pending: exec FAILED" in ln:
            cur = dict(line=i, kind="failed", refs=[]); eps.append(cur)
        elif "g7-gpu-run: execs=" in ln:
            runs.append((i, kvs(ln)))
        elif "g7-gpu-sync: cq_ok=" in ln:
            syncs.append((i, kvs(ln)))
        elif HARD in ln:
            hard.append(i)
        elif any(p in ln for p in FAULT_LOST):
            lost.append(i)
        elif "g7-gpu-image:" in ln:
            m = re.search(r"nonblack=\d+ \(([\d.]+)%\)", ln)
            if m:
                images.append(float(m.group(1)))
    return dict(runs=runs, syncs=syncs, episodes=eps, lost=lost, hard=hard, images=images)


def _before(samples, line):
    prev = None
    for i, kv in samples:
        if i >= line:
            break
        prev = kv
    return prev


def episode_verdict(ep, P):
    L = ep["line"]
    lost_after = [x for x in P["lost"] if x >= L]
    hard_after = [x for x in P["hard"] if x >= L]
    failed_after = [e for e in P["episodes"] if e["line"] > L and e["kind"] == "failed"]
    if ep["kind"] == "failed":
        # a failed exec after DEVICE_LOST evidence is a DEVICE_LOST casualty; with no evidence at all it is another submit/fence error
        if [x for x in P["lost"] if x <= L + 5] or lost_after:
            return "DEVICE_LOST"
        return "FAILED_OTHER"
    if hard_after and (not lost_after or hard_after[0] < lost_after[0]):
        return "HARD_TIMEOUT"
    if lost_after or failed_after:
        return "DEVICE_LOST"
    if hard_after:
        return "HARD_TIMEOUT"
    run0 = _before(P["runs"], L)
    for i, kv in P["runs"]:
        if i <= L:
            continue
        cand = [((abs(j - i), -j), kv2) for j, kv2 in P["syncs"] if j > L]   # the g7-gpu-sync sample printed next to this run sample
        sy = min(cand, key=lambda t: t[0])[1] if cand else None
        drained = kv.get("submit_pending", 1) == 0 and (sy is None or sy.get("cq_pending", 1) == 0)
        steady = run0 is None or (kv.get("submit_failed", 0) == run0.get("submit_failed", 0) and kv.get("submits", 0) >= run0.get("submits", 0))
        if drained and steady:
            return "DELAYED_OK"
    return "UNCONFIRMED"


RANK = ["NORMAL_OK", "DELAYED_OK", "UNCONFIRMED", "FAILED_OTHER", "HARD_TIMEOUT", "DEVICE_LOST"]


def classify(lines, uber_ref=None):
    P = parse(lines)
    out = dict(link="none: no completion record in the log (seq lines exist only for failed/hung execs)", episodes=[])
    last = P["runs"][-1][1] if P["runs"] else None
    if last:
        sub, sf, sp = last.get("submits", 0), last.get("submit_failed", 0), last.get("submit_pending", 0)
        att = sub + sf
        out.update(execs=last.get("execs", 0), submits=sub, submit_failed=sf, submit_pending=sp, attempted=att, completed=max(sub - sp, 0),
                   exec_completion_pct=round(100.0 * max(sub - sp, 0) / att, 2) if att else None)
        first_fault = min([e["line"] for e in P["episodes"]] + P["lost"] + P["hard"], default=None)
        b = _before(P["runs"], first_fault) if first_fault is not None else last
        out["completed_before_first_fault"] = (b.get("submits", 0) - b.get("submit_pending", 0)) if b else 0
    verd = []
    for ep in P["episodes"]:
        v = episode_verdict(ep, P)
        verd.append(v)
        out["episodes"].append(dict(line=ep["line"], kind=ep["kind"], verdict=v, pipe_refs=[r for r, _ in ep["refs"]],
                                    fetch_refs=[r for r, f in ep["refs"] if f], uber=bool(uber_ref is not None and any(r == uber_ref for r, _ in ep["refs"]))))
    out["episode_counts"] = {k: verd.count(k) for k in RANK if verd.count(k)}
    if not last or last.get("submits", 0) == 0:
        rv = "NO_GPU_EXEC"
    elif verd:
        rv = max(verd, key=RANK.index)
    elif last.get("submit_pending", 0) > 0:   # fence unsigned at the last sample but no "not finished" episode line (older log)
        rv = "UNCONFIRMED"
    elif last.get("submit_failed", 0) > 0 and not (P["lost"] or P["hard"]):
        rv = "FAILED_OTHER"
    elif P["images"] and max(P["images"]) < 1.0 and last.get("submits", 0) - last.get("submit_pending", 0) > 0:
        rv = "OUTPUT_ERROR"
    elif P["lost"] or P["hard"]:
        rv = "DEVICE_LOST" if P["lost"] else "HARD_TIMEOUT"
    else:
        rv = "NORMAL_OK"
    out["run_verdict"] = rv
    out["image_reads"] = len(P["images"])
    out["image_max_nonblack_pct"] = max(P["images"]) if P["images"] else None
    # Uber-specific: the episodes that name the Uber pipe_ref
    ub = [e["verdict"] for e in out["episodes"] if e["uber"]]
    out["uber_verdict"] = max(ub, key=RANK.index) if ub else ("NOT_IN_ANY_EPISODE" if uber_ref is not None else "n/a")
    return out


# core-20 mapping (docs/research/report-format-and-master-list.md section C): which verdict field feeds which item
CORE20 = [("1", "UberShader", "uber_verdict (episode that names the Uber pipe_ref)"),
          ("3", "Framebuffer Fetch", "episodes[].fetch_refs (hung exec drew with a fetch pipeline)"),
          ("13", "PVG 검은 화면", "run_verdict=OUTPUT_ERROR (execs complete, read-back black)"),
          ("16", "Lock·Fence·Writeback", "episode_counts UNCONFIRMED/DELAYED_OK/HARD_TIMEOUT"),
          ("19", "실행 안정성", "exec_completion_pct, completed_before_first_fault, run_verdict")]


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--uber-ref", type=int, default=None)
    ap.add_argument("--census", help="docs/research/gpu-census-runs.tsv: uber_pipe_ref per lagfx log name (overrides --uber-ref)")
    a = ap.parse_args(argv)
    refs = {}
    if a.census:
        import csv
        for r in csv.DictReader(open(a.census), delimiter="\t"):
            if r.get("lagfx_file") and r.get("uber_pipe_ref", "").isdigit():
                refs[r["lagfx_file"]] = int(r["uber_pipe_ref"])
    print("log\trun_verdict\texec_completion_pct\tcompleted/attempted\tcompleted_before_first_fault\tepisodes\tuber_verdict\timage_max_nonblack_pct")
    for p in a.logs:
        nm = p.rsplit("/", 1)[-1]
        nm = re.sub(r"^[0-9a-f]{8}-", "", nm)   # uploads carry an 8-hex prefix
        with open(p, errors="replace") as f:
            r = classify(f.read().splitlines(), refs.get(nm, a.uber_ref))
        print("\t".join(str(x) for x in (p.rsplit("/", 1)[-1], r["run_verdict"], r.get("exec_completion_pct"), "%s/%s" % (r.get("completed"), r.get("attempted")),
                                         r.get("completed_before_first_fault"), r["episode_counts"], r["uber_verdict"], r["image_max_nonblack_pct"])))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
