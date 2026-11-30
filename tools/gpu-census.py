#!/usr/bin/env python3
"""GPU success-rate census over existing Henge device logs (read-only, stdlib only).

Run:  python3 -I tools/gpu-census.py --out-tsv OUT.tsv [--out-uber UBER.tsv] [--md] DIR [DIR ...]

Inputs are UNTRUSTED data: the script only reads text files named
g7_lagfx_<ms>.txt / g7_cboot_<ms>.txt (optionally prefixed "<8hex>-" as the upload
tooling does) found recursively below each DIR, plus optional export-info.txt
files next to them.  Nothing from the logs is executed or imported.

When the same file name occurs more than once with different sizes the
largest copy is used (later exports are supersets) and the variant count is
reported.  Counters that a given log version does not emit are left empty
(never guessed).  "Uber pair" = the AIR vertex/fragment pair VfxXgh/A2Xghfc
(SPIR-V vs 832025a0.. + fs 42efc320.. in the newest lagfx; older lagfx
versions produced other SPIR-V hashes/sizes for the same AIR pair).
"""
import argparse
import os
import re
import statistics
import sys

UBER_VS_NAME = "VfxXgh"
UBER_FS_NAME = "A2Xghfc"
UBER_VS_SPV = "832025a0a2babf46"
UBER_AIR_VS = "b3ff20df"
UBER_AIR_FS = "a08c83bf"
UBER_FS_MIN_BYTES = 200000  # the Uber fs is 255-354 KB of SPIR-V; everything else is far smaller

RE_NAME = re.compile(r"^(?:[0-9a-f]{8}-)?(g7_(lagfx|cboot)_(\d+)\.txt)$")
RE_KV = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)=(-?\d+)")
RE_STRTAB = re.compile(r"STRTAB resolved fn\[0\] '([^']*)'")


def kvs(line):
    """first occurrence of every key=int on the line"""
    d = {}
    for k, v in RE_KV.findall(line):
        d.setdefault(k, int(v))
    return d


def fnum(x, nd=1):
    return "" if x is None else (f"{x:.{nd}f}" if isinstance(x, float) else str(x))


def stats(vals):
    if not vals:
        return (0, None, None, None)
    return (len(vals), statistics.mean(vals), statistics.median(vals), max(vals))


# ----------------------------------------------------------------------------
def collect(dirs):
    files = {}  # name -> list[(size, path)]
    info = {}   # dir -> export-info dict
    for d in dirs:
        for root, _, names in os.walk(d):
            for n in names:
                p = os.path.join(root, n)
                if n == "export-info.txt":
                    kv = {}
                    try:
                        with open(p, "r", errors="replace") as f:
                            for ln in f:
                                if "=" in ln:
                                    k, v = ln.rstrip("\n").split("=", 1)
                                    kv[k.strip()] = v.strip()
                    except OSError:
                        pass
                    info[root] = kv
                    continue
                m = RE_NAME.match(n)
                if m:
                    files.setdefault(m.group(1), []).append((os.path.getsize(p), p))
    chosen = {}
    for n, lst in files.items():
        lst.sort(reverse=True)
        sizes = sorted({s for s, _ in lst})
        chosen[n] = (lst[0][1], len(lst), sizes)
    return chosen, info


def pair_runs(chosen):
    """Pair lagfx with cboot via the cboot 'g7-lagfx-log:' line; fall back to |id diff|<=2."""
    cb = {n: v for n, v in chosen.items() if "_cboot_" in n}
    lg = {n: v for n, v in chosen.items() if "_lagfx_" in n}
    pairs, used = [], set()
    for n, (p, _, _) in sorted(cb.items()):
        want = None
        try:
            with open(p, "r", errors="replace") as f:
                for i, ln in enumerate(f):
                    if ln.startswith("g7-lagfx-log:"):
                        m = re.search(r"(g7_lagfx_\d+\.txt)", ln)
                        want = m.group(1) if m else None
                        break
                    if i > 80:
                        break
        except OSError:
            pass
        if want not in lg:
            cid = int(n.split("_")[2].split(".")[0])
            want = next((x for x in lg if abs(int(x.split("_")[2].split(".")[0]) - cid) <= 2), None)
        if want:
            used.add(want)
        pairs.append((n, want))
    lone = [x for x in lg if x not in used]
    return pairs, lone


# ----------------------------------------------------------------------------
def parse_cboot(path):
    r = {"cboot_lines": 0}
    frames = []
    with open(path, "r", errors="replace") as f:
        for i, ln in enumerate(f, 1):
            r["cboot_lines"] = i
            if ln.startswith("g7-gpu-options:"):
                r["opts_line"] = i
                m = re.search(r"build henge=([0-9a-f]{7,40}) lagfx=([0-9a-f]{7,40})", ln)
                if m:
                    r["henge_sha"], r["lagfx_sha"] = m.group(1), m.group(2)
                m = re.search(r"gpu_exec=(ON|OFF)", ln)
                r["gpu_exec"] = m.group(1) if m else ""
                m = re.search(r"jit_mb=(\d+)", ln)
                r["jit_mb"] = m.group(1) if m else ""
                m = re.search(r"jit_exact=(ON|OFF)", ln)
                r["jit_exact"] = m.group(1) if m else ""
                for key, col in (("pipe_async", "pipe_async"), ("spv_ssa", "spv_ssa"),
                                 ("raster_order", "raster_order_opt"), ("compute", "compute_opt")):
                    m = re.search(r"(?:^|; )" + key + r"=(ON|OFF)", ln)
                    r[col] = m.group(1) if m else "absent"
                m = re.search(r"LAGFX_SPV_SSA=(\d+)", ln)
                if m:
                    r["spv_ssa"] = "ON(%s)" % m.group(1)
                m = re.search(r"air_capture=(ON|OFF)", ln)
                r["air_capture"] = m.group(1) if m else "absent"
                m = re.search(r"GPU data dump (ON|off)", ln)
                r["gpu_dump"] = m.group(1).upper() if m else "absent"
            elif ln.startswith("g7-run-config:"):
                m = re.search(r"clone=([\w-]+)", ln)
                r["clone"] = m.group(1) if m else ""
                m = re.search(r"vk_driver=([\w-]+)", ln)
                r["vk_driver_opt"] = m.group(1) if m else "absent"
            elif "VERDICT:" in ln and "uptime_s=" in ln:
                m = re.search(r"uptime_s=(\d+)", ln)
                r["uptime_s"] = m.group(1) if m else ""
                m = re.search(r"outcome=([\w-]+)", ln)
                r["outcome"] = m.group(1) if m else ""
                m = re.search(r"stop_kind=([\w-]+)", ln)
                r["stop_kind"] = m.group(1) if m else ""
            elif ln.startswith("g7-frame:"):
                m = re.search(r"class=(\S+) nonblack_pct=(\d+) colors=(\d+)", ln)
                if m:
                    frames.append((i, m.group(1), int(m.group(2)), int(m.group(3))))
            elif ("RESULT: FAILED" in ln or "CANNOT LINK" in ln) and "start_fail" not in r:
                r["start_fail"] = ln.strip()[:140]
            elif ln.startswith("g7-cboot-exit:"):
                r["cboot_exit"] = ln.split(":", 1)[1].strip()
    r["frames"] = frames
    return r


def last_kv_family(store, tag, ln, i):
    store[tag] = (i, kvs(ln))


def parse_lagfx(path):
    r = {"lines": 0}
    last = {}                    # family -> (line, kv)
    pair_prev = ("", "")         # last two STRTAB fn[0] names (vs, fs)
    pair_line = 0
    built = []                   # (line, pipe_ref, build_ms, uber_flag, uber_conf)
    spv_fs = {}                  # fs spirv hash -> (bytes, first line)
    fails = []                   # dicts for lagfx_pipeline_build failed
    results = []                 # pipeline-build-fail: result lines
    slowvk = []                  # g7-pipe-slow-vk with times
    gslow_build, gslow_fail = [], []
    holds_n = holds_ms = 0.0
    hold_fail_n = hold_fail_ms = 0.0
    hold_max = 0.0
    prebuild_caps, prebuild_fb = [], []
    first = {}
    count = {}
    gimg = []
    xlate_ref = []
    uber_draws = []
    pending_refs = []

    def mark(key, i):
        first.setdefault(key, i)
        count[key] = count.get(key, 0) + 1

    pending_fail = None
    uber_slow_pending = None  # (line, vkms, result) awaiting g7-pipe-built

    with open(path, "r", errors="replace") as f:
        for i, ln in enumerate(f, 1):
            r["lines"] = i
            if i == 1 and "build=" in ln:
                m = re.search(r"build=(.*?) —", ln)
                r["lagfx_build_time"] = m.group(1) if m else ""
            # ---- cheap dispatch on substrings ------------------------------
            if "STRTAB resolved fn[0]" in ln:
                m = RE_STRTAB.search(ln)
                if m:
                    pair_prev = (pair_prev[1], m.group(1))
                    pair_line = i
                continue
            if "[trace]" in ln[:14]:
                continue
            if "g7-vkdev: id " in ln and "drv_name" not in r:
                m = re.search(r"name='([^']*)'.*?api=([\d.]+) driverVersion=(0x[0-9a-f]+) driverName='([^']*)' driverInfo='([^']*)'", ln)
                if m:
                    r["dev_name"], r["vk_api"], r["drv_ver"], r["drv_name"], r["drv_info"] = m.groups()
                    r["vkdev_line"] = i
                m = re.search(r"driverID=(\d+)", ln)
                r["drv_id"] = m.group(1) if m else ""
            elif "vk_init: phys device" in ln and "dev_name" not in r:
                m = re.search(r"phys device '([^']*)'.*?api=([\d.]+)", ln)
                if m:
                    r["dev_name"], r["vk_api"] = m.groups()
            elif "g7-gpu-feat:" in ln and "raster_order_enabled" not in r:
                m = re.search(r"raster_order_enabled=(\d)", ln)
                if m:
                    r["raster_order_enabled"] = m.group(1)
                m = re.search(r"local_read_enabled=(\d)", ln)
                if m:
                    r["local_read_enabled"] = m.group(1)
            elif "g7-pipe-built:" in ln:
                m = re.search(r"pipe_ref=(\d+).*?build_ms=(\d+)", ln)
                if m:
                    ref, ms = int(m.group(1)), int(m.group(2))
                    conf = False
                    heur = pair_prev == (UBER_VS_NAME, UBER_FS_NAME)
                    built.append((i, ref, ms, conf, heur))
                    if " async=1" in ln:
                        r["pipe_built_async_seen"] = True
            elif "g7-pipe-slow-vk:" in ln and "alone took" in ln:
                m = re.search(r"alone took (\d+) ms \(VkResult (-?\d+)\) vs_spirv=(\d+) B hash=([0-9a-f]+) fs_spirv=(\d+) B hash=([0-9a-f]+)", ln)
                if m:
                    ms, vr, vsb, vsh, fsb, fsh = m.groups()
                    uber = vsh == UBER_VS_SPV or int(fsb) >= UBER_FS_MIN_BYTES
                    slowvk.append(dict(line=i, ms=int(ms), vkresult=int(vr), vs_hash=vsh, fs_hash=fsh,
                                       fs_bytes=int(fsb), uber=uber))
                    if uber and int(vr) == 0:
                        uber_slow_pending = (i, int(ms), int(vr))
            elif "lagfx_pipeline_build: vkCreateGraphicsPipelines failed" in ln:
                m = re.search(r"failed \((-?\d+)\)", ln)
                pending_fail = dict(line=i, vkresult=int(m.group(1)) if m else None, result_line=None, ms=None)
                fails.append(pending_fail)
            elif "pipeline-build-fail: result=" in ln:
                m = re.search(r"result=(\S+)\((-?\d+)\) vs\[bytes=(\d+) hash=([0-9a-f]+).*?fs\[bytes=(\d+) hash=([0-9a-f]+)", ln)
                if m:
                    res = dict(line=i, name=m.group(1), vkresult=int(m.group(2)), vs_bytes=int(m.group(3)),
                               vs_hash=m.group(4), fs_bytes=int(m.group(5)), fs_hash=m.group(6))
                    mm = re.search(r"air\[vs=([0-9a-f]+) fs=([0-9a-f]+)\]", ln)
                    res["air"] = (mm.group(1), mm.group(2)) if mm else None
                    mm = re.search(r"color_format=(\d+)", ln)
                    res["color_format"] = mm.group(1) if mm else ""
                    res["uber"] = (res["vs_hash"] == UBER_VS_SPV or res["fs_bytes"] >= UBER_FS_MIN_BYTES
                                   or (res["air"] and res["air"][0] == UBER_AIR_VS)
                                   or pair_prev == (UBER_VS_NAME, UBER_FS_NAME))
                    results.append(res)
                    if pending_fail and pending_fail["result_line"] is None:
                        pending_fail["result_line"] = i
                        pending_fail["res"] = res
            elif "g7-gpu-slow: phase=pipe_build" in ln:
                m = re.search(r"ms=([\d.]+)", ln)
                if m:
                    gslow_build.append((i, float(m.group(1)), pair_prev == (UBER_VS_NAME, UBER_FS_NAME)))
            elif "g7-gpu-slow: phase=pipe_fail" in ln:
                m = re.search(r"ms=([\d.]+)", ln)
                if m:
                    gslow_fail.append((i, float(m.group(1))))
                    if pending_fail and pending_fail["ms"] is None:
                        pending_fail["ms"] = float(m.group(1))
            elif "g7-gpu-hold:" in ln:
                m = re.search(r"pipe_build\[n=(\d+) ms=([\d.]+) max=([\d.]+)", ln)
                if m:
                    holds_n += int(m.group(1))
                    holds_ms += float(m.group(2))
                    hold_max = max(hold_max, float(m.group(3)))
                m = re.search(r"pipe_fail\[n=(\d+) ms=([\d.]+)", ln)
                if m:
                    hold_fail_n += int(m.group(1))
                    hold_fail_ms += float(m.group(2))
            elif "not translated (status" in ln and "translate: '" in ln:
                m = re.search(r"translate: '([^']*)' \(bitcode hash ([0-9a-f]+)\) not translated \(status (-?\d+), (.*)\)\s*$", ln)
                if m:
                    nm, hh, st, why = m.groups()
                    isu = nm in (UBER_VS_NAME, UBER_FS_NAME) or hh.startswith((UBER_AIR_VS, UBER_AIR_FS))
                    xlate_ref.append((i, nm, hh[:8], int(st), why[:60], isu))
            elif "shader needs device capabilities that are not enabled" in ln:
                prebuild_caps.append((i, pair_prev == (UBER_VS_NAME, UBER_FS_NAME)))
            elif "framebuffer-fetch pipeline not built" in ln:
                prebuild_fb.append((i, pair_prev == (UBER_VS_NAME, UBER_FS_NAME)))
            elif "g7-spv-stats: fs hash=" in ln:
                m = re.search(r"fs hash=([0-9a-f]+) (\d+) B", ln)
                if m and m.group(1) not in spv_fs:
                    spv_fs[m.group(1)] = (int(m.group(2)), i)
            elif "g7-gpu-image: swap=" in ln:
                m = re.search(r"swap=(\d+) mapping=(\d+) (\d+)x(\d+) .*?nonblack=(\d+) \(([\d.]+)%\).*?brightest=([\d.]+)", ln)
                if m:
                    gimg.append((i, int(m.group(1)), float(m.group(6)), float(m.group(7))))
            elif "VK_ERROR_DEVICE_LOST seen" in ln:
                mark("device_lost_seen", i)
            elif "vk wait: VkResult" in ln:
                mark("vk_wait_failed_line", i)
            elif "vk wait: timeout (slow, not failed)" in ln:
                mark("vk_wait_slow_timeout_line", i)
            elif "exec: fence wait failed" in ln:
                mark("fence_wait_failed", i)
            elif "exec: device lost, submit refused" in ln:
                mark("submit_refused_lost", i)
            elif "exec: vkQueueSubmit failed" in ln:
                mark("queue_submit_failed_line", i)
            elif "cq: GPU FAULT (hard timeout)" in ln:
                mark("cq_hard_timeout_line", i)
            elif "g7-gpu-pending: seq=" in ln:
                m = re.search(r"pipe_ref=(\d+) framebuffer_fetch=(\d)", ln)
                if m:
                    pending_refs.append((i, int(m.group(1)), int(m.group(2))))
            elif "g7-gpu-pending: exec FAILED" in ln:
                mark("exec_failed_pending", i)
            elif "g7-gpu-pending: exec not finished after the bounded wait" in ln:
                # fence not signalled inside the bounded wait. Not final by itself: a later line decides
                # (DEVICE_LOST / hard timeout = failure; nothing until the run ends = completion unconfirmed).
                mark("exec_unfinished_pending", i)
            elif "g7-gpu-pipe: resolved=" in ln:
                last["pipe"] = (i, kvs(ln))
            elif "g7-gpu-run: execs=" in ln:
                last["run"] = (i, kvs(ln))
            elif "g7-gpu-sync: cq_ok=" in ln:
                last["sync"] = (i, kvs(ln))
            elif "g7-gpu-display: op_setpage=" in ln:
                last["display"] = (i, kvs(ln))
            elif "g7-pvg-ops: t=" in ln and ln.lstrip().startswith("LAGFX"):
                m = re.search(r"swaps=(\d+)\(unresolved=(\d+) gpu=(\d+)", ln)
                if m:
                    last["swaps"] = (i, dict(swaps=int(m.group(1)), unresolved=int(m.group(2)), gpu=int(m.group(3))))
            elif "g7-draw: new " in ln and "reason=" in ln:
                m = re.search(r"vs=(?:[A-Za-z0-9_]+/)?([0-9a-f]+) fs=(?:[A-Za-z0-9_]+/)?([0-9a-f]+) reason=(\S+).*?first=(\d+)ms", ln)
                if m and (m.group(1).startswith(UBER_AIR_VS) and m.group(2).startswith(UBER_AIR_FS)):
                    uber_draws.append((i, m.group(3), int(m.group(4))))
            elif "g7-draw-summary:" in ln:
                last["drawsum"] = (i, kvs(ln))
    r.update(dict(last=last, built=built, spv_fs=spv_fs, fails=fails, results=results, slowvk=slowvk,
                  gslow_build=gslow_build, gslow_fail=gslow_fail, hold_n=holds_n, hold_ms=holds_ms,
                  hold_fail_n=hold_fail_n, hold_fail_ms=hold_fail_ms, hold_max=hold_max,
                  prebuild_caps=prebuild_caps, prebuild_fb=prebuild_fb, xlate_ref=xlate_ref, uber_draws=uber_draws, pending_refs=pending_refs, first=first, count=count, gimg=gimg))
    return r


# ----------------------------------------------------------------------------
# Uber exec timeline (ledger 145 follow-up): first Uber build -> the exec that carries the Uber draw -> bounded
# fence wait -> stall -> DEVICE_LOST / hard timeout / end of run.  Everything is read from lines already in the
# log.  Times are lagfx-uptime (the "+Nms" clock of `diag cmd`, `g7-gap`, `g7-gpu: t=+Ns`), derived as
# arrival(gap line) + build_ms + bounded wait; they are estimates, a trailing "~" / "*" marks weaker sources.
RE_T_DIAG = re.compile(r"diag cmd #\d+ t=\+(\d+)ms")
RE_T_GPU = re.compile(r"g7-gpu: t=\+(\d+)s ")
RE_T_SWAP = re.compile(r"(?:g7-gap-swap:.*? at=\+(\d+)ms|g7-pvg-swap: t=\+(\d+)ms|g7-pvg-ops: first op=\S+ ch=\d+ t=\+(\d+)ms)")
RE_GAP = re.compile(r"g7-gap: n=\d+ gap_ms=(\d+) .*?prev\(ch=(\d+) op=(0x[0-9a-f]+) n=(\d+) at \+(\d+)ms\) next\(src=\d+ ch=(\d+) op=(0x[0-9a-f]+) n=(\d+) at \+(\d+)ms\)")
RE_GAPFIN = re.compile(r"g7-gap-final: .*?last_cmd_at=\+(\d+)ms last_cmd_age_ms=(\d+) now=\+(\d+)ms")
RE_EXECNO = re.compile(r"compute: 0x43 \(arm64\) exec #(\d+) ch=(\d+) ")
RE_PEND = re.compile(r"g7-gpu-pending: exec (not finished|FAILED).*?draws=(\d+) fetch_draws=(\d+) last_pipe_ref=(\d+) target=(\d+x\d+)")
RE_PENDSEQ = re.compile(r"g7-gpu-pending: seq=(\d+) first_draw=(\d+) pass=(\d+) pipe_ref=(\d+) framebuffer_fetch=(\d) target=(\d+x\d+)")
RE_DRAWNEW = re.compile(r"g7-draw: new task=(\d+) pass=(\d+) draw=(\d+) pso=(\d+) vs=([0-9a-f]+) fs=([0-9a-f]+) reason=(\S+).*?rt0=(\d+x\d+) fmt=(\d+) n=(\d+) first=(\d+)ms")

UX_CLASSES = ("DELAYED_OK", "UNCONFIRMED_AT_END", "HARD_TIMEOUT", "DEVICE_LOST", "OUTPUT_ERROR", "OK")
UX_WAIT_MS = 2000   # lagfx_a64_res_poll(p, 2000) / lagfx_vk_wait_bounded: the per-exec bounded fence wait (src/protocol/arm64_exec_run.c)


def _bracket(anchors, line, adjacent=40):
    """(t_lo, t_hi) lagfx-uptime ms from the nearest anchors at/below and above `line`; None when absent.
    When the anchor below is within `adjacent` lines (a `diag cmd t=` line printed right before the event) the event is
    taken to happen at that time: t_hi = t_lo."""
    lo = hi = None
    lo_line, lo_coarse = None, False
    for a in anchors:
        l, t = a[0], a[1]
        if l <= line:
            lo, lo_line, lo_coarse = t, l, (len(a) > 2 and a[2])
        else:
            hi = t
            break
    if lo is not None and lo_line is not None and not lo_coarse and line - lo_line <= adjacent:
        hi = lo
    return lo, hi


def parse_uber_exec(path):
    """dict for the FIRST Uber pipeline build of this lagfx log (or {} when none was built). One forward pass."""
    ux = {"pend_all": [], "anchors": [], "draws": []}
    anchors = ux["anchors"]
    pair_prev = ("", "")
    last_run = last_dsum = last_swaps = None
    st = None
    cur_pend = None
    between = 0
    with open(path, "r", errors="replace") as f:
        for i, ln in enumerate(f, 1):
            if "STRTAB resolved fn[0]" in ln:
                m = RE_STRTAB.search(ln)
                if m:
                    pair_prev = (pair_prev[1], m.group(1))
                continue
            if "[trace]" in ln[:14]:
                continue
            if "g7-draw: new" in ln and "vs=b3ff20df" in ln and "fs=a08c83bf" in ln:
                m = RE_DRAWNEW.search(ln)
                if m:
                    ux["draws"].append(dict(line=i, pass_no=int(m.group(2)), draw_idx=int(m.group(3)), pso=int(m.group(4)), reason=m.group(7),
                                            rt0=m.group(8), fmt=int(m.group(9)), n=int(m.group(10)), first_ms=int(m.group(11))))
                continue
            # ---- time anchors ----
            if "diag cmd #" in ln:
                m = RE_T_DIAG.search(ln)
                if m:
                    anchors.append((i, int(m.group(1))))
            elif "g7-gpu: t=+" in ln:
                m = RE_T_GPU.search(ln)
                if m:
                    anchors.append((i, int(m.group(1)) * 1000, True))     # coarse: whole seconds, printed by the 10 s stat tick
            elif "g7-gap-swap:" in ln or "g7-pvg-swap:" in ln or "g7-pvg-ops: first op" in ln:
                m = RE_T_SWAP.search(ln)
                if m:
                    anchors.append((i, int(next(g for g in m.groups() if g))))
            elif "g7-gap: n=" in ln:
                m = RE_GAP.search(ln)
                if m:
                    gn = int(m.group(9))
                    anchors.append((i, gn))
                    if st and "gap" not in ux:
                        ux["gap"] = dict(line=i, gap_ms=int(m.group(1)), prev_ch=int(m.group(2)), prev_op=m.group(3), prev_n=int(m.group(4)), prev_ms=int(m.group(5)),
                                         next_ms=gn, next_n=int(m.group(8)))
            elif "g7-gap-final:" in ln:
                m = RE_GAPFIN.search(ln)
                if m:
                    ux["last_cmd_at_ms"], ux["last_cmd_age_ms"], ux["end_ms"] = (int(m.group(k)) for k in (1, 2, 3))
                    anchors.append((i, int(m.group(3))))
            # ---- the first Uber build ----
            if not st:
                if "g7-gpu-run: execs=" in ln:
                    last_run = kvs(ln)
                elif "g7-draw-summary:" in ln:
                    last_dsum = kvs(ln)
                elif "g7-pvg-ops: t=" in ln:
                    m = re.search(r"swaps=(\d+)\(unresolved=(\d+) gpu=(\d+)", ln)
                    if m:
                        last_swaps = (int(m.group(1)), int(m.group(3)))
                elif "g7-pipe-slow-vk:" in ln and "alone took" in ln:
                    m = re.search(r"alone took (\d+) ms \(VkResult (-?\d+)\) vs_spirv=\d+ B hash=([0-9a-f]+) fs_spirv=(\d+) B", ln)
                    if m and (m.group(3) == UBER_VS_SPV or int(m.group(4)) >= UBER_FS_MIN_BYTES) and int(m.group(2)) == 0:
                        st = i
                        ux.update(build_line=i, build_ms=int(m.group(1)), build_src="slow-vk")
                elif "g7-gpu-slow: phase=pipe_build" in ln and pair_prev == (UBER_VS_NAME, UBER_FS_NAME):
                    m = re.search(r"ms=([\d.]+)", ln)
                    if m and float(m.group(1)) >= 1000:
                        st = i
                        ux.update(build_line=i, build_ms=int(float(m.group(1))), build_src="inferred(gpu-slow)")
                if st:
                    ux["pre_run"], ux["pre_dsum"], ux["pre_swaps"] = last_run or {}, last_dsum or {}, last_swaps
                continue
            # ---- after the build ----
            if "g7-gpu-run: execs=" in ln and "post_run" not in ux:
                ux["post_run"], ux["post_run_line"] = kvs(ln), i      # first stat block after the build = state at the stall
            elif "g7-pvg-ops: t=" in ln and "post_swaps" not in ux:
                m = re.search(r"swaps=(\d+)\(unresolved=(\d+) gpu=(\d+)", ln)
                if m:
                    ux["post_swaps"] = (int(m.group(1)), int(m.group(3)))
            elif "g7-pipe-built:" in ln and "pipe_ref" not in ux and i - st <= 5000:
                m = re.search(r"pipe_ref=(\d+).*?framebuffer_fetch=(\d) n_bind=(\d+) build_ms=(\d+)(?: async=(\d))?", ln)
                if m and abs(int(m.group(4)) - ux["build_ms"]) <= max(50, 0.02 * ux["build_ms"]):
                    ux.update(pipe_ref=int(m.group(1)), fbfetch=int(m.group(2)), n_bind=int(m.group(3)), pipe_built_line=i, async_build=m.group(5) or "")
            elif "g7-pipe-slow: build took" in ln and "color_slots" not in ux and i - st <= 5000:
                m = re.search(r"build took (\d+) ms .*?pipe_ref=(\d+) framebuffer_fetch=(\d) n_bind=(\d+) color_slots=(\d+)", ln)
                if m and abs(int(m.group(1)) - ux["build_ms"]) <= max(50, 0.02 * ux["build_ms"]):
                    ux["color_slots"] = int(m.group(5))
                    for k, v in (("pipe_ref", int(m.group(2))), ("fbfetch", int(m.group(3))), ("n_bind", int(m.group(4)))):
                        ux.setdefault(k, v)
            elif "vk wait: timeout (slow" in ln:
                ux.setdefault("wait_timeout_line", i)
            elif "phase=exec_end" in ln and "exec_end_ms" not in ux:
                m = re.search(r"exec_end ms=([\d.]+)", ln)
                if m:
                    ux["exec_end_ms"], ux["exec_end_line"] = float(m.group(1)), i
            elif "g7-gpu-pending: exec" in ln:
                m = RE_PEND.search(ln)
                if m:
                    cur_pend = dict(line=i, kind="unfinished" if m.group(1) == "not finished" else "failed", draws=int(m.group(2)), fetch_draws=int(m.group(3)),
                                    last_pipe_ref=int(m.group(4)), target=m.group(5), seqs=[])
                    ux["pend_all"].append(cur_pend)
                    ux["n_" + cur_pend["kind"]] = ux.get("n_" + cur_pend["kind"], 0) + 1
                    ux.setdefault(cur_pend["kind"] + "_line", i)
            elif "arm64 exec: not finished after the bounded wait" in ln:
                ux.setdefault("unfinished_line_old", i)
            elif "g7-gpu-pending: seq=" in ln:
                m = RE_PENDSEQ.search(ln)
                if m and cur_pend and i - cur_pend["line"] <= 8:
                    cur_pend["seqs"].append(dict(first_draw=int(m.group(2)), pass_in_exec=int(m.group(3)), pipe_ref=int(m.group(4)), fbfetch=int(m.group(5)), target=m.group(6)))
            elif "VK_ERROR_DEVICE_LOST seen" in ln:
                if "lost_line" not in ux:
                    ux["lost_line"] = i
                    ux["execs_between"] = max(0, between - 1)   # "(executing)" of the stalled exec itself is logged after its wait
            elif "fence wait failed" in ln:
                ux.setdefault("fence_failed_line", i)
            elif "vkQueueSubmit failed (-4)" in ln:
                ux.setdefault("submit_failed_line", i)
            elif "cq: GPU FAULT (hard timeout)" in ln:
                ux.setdefault("hard_line", i)
            elif "(executing)" in ln:
                m = RE_EXECNO.search(ln)
                if m:
                    if "exec_no" not in ux:
                        ux.update(exec_no=int(m.group(1)), exec_ch=int(m.group(2)), exec_no_line=i)
                    if ("unfinished_line" in ux or "unfinished_line_old" in ux) and "lost_line" not in ux:
                        between += 1
    if "build_line" not in ux:
        return {}
    return ux


def ux_flat(ux):
    """scalar TSV columns (ux_*) from parse_uber_exec(): first Uber draw, the draw whose exec stalled, how it ended, times."""
    keys = ("ux_build_line", "ux_build_ms", "ux_build_src", "ux_pipe_ref", "ux_fbfetch", "ux_n_bind", "ux_color_slots",
            "ux_first_draw", "ux_first_draw_line", "ux_first_draw_ms", "ux_earlier_draws_before_first",
            "ux_stall_draw", "ux_stall_draw_line", "ux_stall_pending", "ux_stall_pending_line", "ux_stall_kind", "ux_uber_draws_before_stall", "ux_earlier_draws_in_exec",
            "ux_exec_end_ms", "ux_wait_timeout_line", "ux_lost_line", "ux_lost_kind", "ux_hard_line", "ux_execs_between_hang_and_lost", "ux_n_unfinished", "ux_n_failed",
            "ux_exec_arrival_s", "ux_hang_est_s", "ux_lost_est_s", "ux_lost_t_bracket_s", "ux_hang_to_lost_s", "ux_end_s", "ux_obs_after_hang_s",
            "ux_pre_draws", "ux_pre_execs", "ux_pre_swaps", "ux_stall_draws", "ux_stall_execs", "ux_stall_passes", "ux_stall_swaps", "ux_first_exec_class", "ux_class")
    o = {k: "" for k in keys}
    if not ux:
        return o
    a = ux["anchors"]
    sec = lambda ms: "" if ms is None else f"{ms / 1000.0:.1f}"
    o["ux_build_line"], o["ux_build_ms"], o["ux_build_src"] = ux["build_line"], ux["build_ms"], ux["build_src"]
    for k in ("pipe_ref", "fbfetch", "n_bind", "color_slots", "wait_timeout_line", "lost_line", "hard_line", "n_unfinished", "n_failed", "execs_between"):
        if k in ux:
            o["ux_" + ("execs_between_hang_and_lost" if k == "execs_between" else k)] = ux[k]
    if "exec_end_ms" in ux:
        o["ux_exec_end_ms"] = f"{ux['exec_end_ms']:.0f}"
    pr, ds, sw = ux.get("pre_run", {}), ux.get("pre_dsum", {}), ux.get("pre_swaps")
    o["ux_pre_draws"], o["ux_pre_execs"] = ds.get("draws", pr.get("draws", "")), pr.get("execs", "")
    o["ux_pre_swaps"] = f"{sw[1]}/{sw[0]}" if sw else ""
    po, ps = ux.get("post_run", {}), ux.get("post_swaps")
    o["ux_stall_draws"], o["ux_stall_execs"], o["ux_stall_passes"] = po.get("draws", ""), po.get("execs", ""), po.get("passes", "")
    o["ux_stall_swaps"] = f"{ps[1]}/{ps[0]}" if ps else ""
    draws = sorted(ux["draws"], key=lambda d: (d["pass_no"], d["draw_idx"]))
    okd = [d for d in draws if d["reason"].startswith("ok")]
    fmtd = lambda d: f"pass{d['pass_no']}.d{d['draw_idx']} pso{d['pso']} {d['rt0']} fmt{d['fmt']}"
    first = okd[0] if okd else (draws[0] if draws else None)
    if first:
        o["ux_first_draw"], o["ux_first_draw_line"], o["ux_first_draw_ms"] = fmtd(first), first["line"], first["first_ms"]
        o["ux_earlier_draws_before_first"] = first["draw_idx"] - 1
    # ---- the exec that stalled: the first pending listing (after the build) that contains a framebuffer-fetch pipeline ----
    stall_pend = None
    for pe in ux["pend_all"]:
        if pe["line"] > ux["build_line"] and any(sq["fbfetch"] for sq in pe["seqs"]):
            stall_pend = pe
            break
    if stall_pend is None:
        stall_pend = next((pe for pe in ux["pend_all"] if pe["line"] > ux["build_line"]), None)
    stall = None
    if stall_pend:
        o["ux_stall_pending_line"], o["ux_stall_kind"] = stall_pend["line"], stall_pend["kind"]
        o["ux_stall_pending"] = f"draws={stall_pend['draws']} fetch={stall_pend['fetch_draws']} target={stall_pend['target']} pipes=" + ";".join(f"{sq['pipe_ref']}{'F' if sq['fbfetch'] else ''}" for sq in stall_pend["seqs"])
        fq = [sq for sq in stall_pend["seqs"] if sq["fbfetch"]]
        if fq:
            o["ux_earlier_draws_in_exec"] = fq[0]["first_draw"] - 1
            cand = [d for d in draws if d["pso"] == fq[0]["pipe_ref"] and d["rt0"] == fq[0]["target"]]
            stall = next((d for d in cand if d["reason"].startswith("ok")), cand[0] if cand else None)
    # the exec right after the build finished inside its bounded wait (exec_end < 1.5 s): the first Uber draw's exec completed
    fd = ux.get("exec_end_ms") is not None and ux["exec_end_ms"] < 1500 and 0 < ux.get("exec_end_line", 0) - ux["build_line"] < 2000
    if stall is None and not fd:
        stall = first      # no pending listing (older lagfx) or no matching draw line: attribute to the first Uber draw (flagged below)
        attrib = "first-draw(assumed)"
    else:
        attrib = "pending-listing"
    if stall:
        o["ux_stall_draw"], o["ux_stall_draw_line"] = fmtd(stall) + f" [{attrib}]", stall["line"]
        o["ux_uber_draws_before_stall"] = ";".join(f"{d['rt0']}/fmt{d['fmt']}@pass{d['pass_no']}" for d in okd if d["pass_no"] < stall["pass_no"]) or "none"
    # ---- times ----
    gap = ux.get("gap")
    arrival, asrc = None, ""
    if gap and gap["prev_op"] == "0x0043" and gap["prev_ch"] == 1 and abs(gap["next_ms"] - gap["prev_ms"] - gap["gap_ms"]) <= 2:
        arrival, asrc = gap["prev_ms"], ""
    elif "last_cmd_at_ms" in ux and ux.get("end_ms") is not None and ux["last_cmd_at_ms"] + ux["build_ms"] + UX_WAIT_MS <= ux["end_ms"] + 500 \
            and ux["last_cmd_at_ms"] + ux["build_ms"] + UX_WAIT_MS >= ux["end_ms"] - 1500:
        arrival, asrc = ux["last_cmd_at_ms"], "L"      # last command of the run = the stalled exec
    else:
        lo, _ = _bracket(a, ux["build_line"])
        arrival, asrc = lo, "~"                        # only an anchor at/below the build line: lower bound
    o["ux_exec_arrival_s"] = (sec(arrival) + asrc) if arrival is not None else ""
    lost, hard = ux.get("lost_line"), ux.get("hard_line")
    unf = ux.get("unfinished_line") or ux.get("unfinished_line_old")
    wto = ux.get("wait_timeout_line")
    hang_before_lost = bool(lost and ((unf and unf < lost) or (wto and wto < lost)))
    wait_ms = int(ux["exec_end_ms"]) if ux.get("exec_end_ms", 0) >= 1500 else UX_WAIT_MS
    wsrc = "" if ux.get("exec_end_ms", 0) >= 1500 else "*"
    hang_est = hang_hi = None
    stall_is_first = (stall is None and not fd) or first is None or stall is first
    if (unf or wto) and (not lost or hang_before_lost):
        if arrival is not None and stall_is_first:
            hang_est = hang_hi = arrival + ux["build_ms"] + wait_ms
            o["ux_hang_est_s"] = sec(hang_est) + asrc + wsrc
        else:   # the stall belongs to a later exec than the one after the build: only an anchor bracket is available
            lo, hi = _bracket(a, unf or wto)
            if lo is not None:
                hang_est, hang_hi = lo, (hi if hi is not None else lo)
                o["ux_hang_est_s"] = f"{sec(lo)}..{sec(hi)}(bracket)"
    # ---- how the stall ended ----
    lost_kind = ""
    if lost:
        ff = ux.get("fence_failed_line")
        same_wait = bool(ff and abs(ff - lost) <= 3 and not hang_before_lost)
        lost_kind = "same_exec_wait" if same_wait else "later_submit"
        o["ux_lost_kind"] = lost_kind
        lo, hi = _bracket(a, lost)
        o["ux_lost_t_bracket_s"] = f"{sec(lo)}..{sec(hi)}"
        if same_wait:
            if arrival is not None and asrc != "~" and ux.get("exec_end_ms", 0) >= 1500:
                o["ux_lost_est_s"] = sec(arrival + ux["build_ms"] + int(ux["exec_end_ms"])) + asrc
            o["ux_hang_to_lost_s"] = "0 (inside the same bounded wait)"
        elif hang_est is not None and lo is not None and hang_hi is not None:
            # the hang happened somewhere in [hang_est, hang_hi]: the interval is bounded below by lost_lo - hang_hi and above by lost_hi - hang_est
            o["ux_hang_to_lost_s"] = f"{max(0.0, (lo - hang_hi) / 1000.0):.1f}..{((hi if hi else lo) - hang_est) / 1000.0:.1f}"
    run_cls = ""
    if lost:
        run_cls = "DEVICE_LOST"
    elif hard:
        run_cls = "HARD_TIMEOUT"
    elif unf or wto:
        run_cls = "UNCONFIRMED_AT_END"
    elif ux.get("exec_end_ms") is not None and ux["exec_end_ms"] < 1500:
        run_cls = "DELAYED_OK" if ux["build_ms"] >= 1000 else "OK"
    o["ux_class"] = run_cls
    # class of the exec that carried the FIRST Uber draw: it completed (exec_end < bound) when the stall belongs to a later Uber draw
    fcls = run_cls
    if fd and (stall is not first):
        fcls = "DELAYED_OK" if ux["build_ms"] >= 1000 else "OK"
        if stall is None and (unf or wto or lost):
            o["ux_stall_draw"] = "later exec, Uber draw not identified (no pending listing in this log)"
    o["ux_first_exec_class"] = fcls
    if "end_ms" in ux:
        o["ux_end_s"] = sec(ux["end_ms"])
        if hang_est is not None and not lost:
            o["ux_obs_after_hang_s"] = f"{(ux['end_ms'] - hang_est) / 1000.0:.1f}"
    return o


# ----------------------------------------------------------------------------
def classify_driver(drv_name, drv_ver, drv_info):
    if not drv_name:
        return "unknown"
    if "turnip" in drv_name.lower():
        m = re.search(r"Mesa ([\d.]+)", drv_info or "")
        return "Turnip Mesa " + (m.group(1) if m else "?")
    if "Qualcomm" in drv_name:
        return "Qualcomm stock"
    return drv_name


def summarize(run_id, cb, lg, lg_name, cb_name, lg_variants, cb_variants, exp):
    o = {"run_id": run_id, "lagfx_file": lg_name or "", "cboot_file": cb_name or "",
         "lagfx_variants": lg_variants, "cboot_variants": cb_variants}
    cb = cb or {}
    lg = lg or {}
    for k in ("henge_sha", "lagfx_sha", "gpu_exec", "jit_mb", "jit_exact", "pipe_async", "spv_ssa",
              "raster_order_opt", "compute_opt", "air_capture", "gpu_dump", "clone", "vk_driver_opt",
              "uptime_s", "outcome", "stop_kind", "cboot_exit", "start_fail"):
        o[k] = cb.get(k, "")
    o["henge_sha"] = o["henge_sha"][:9]
    o["lagfx_sha"] = o["lagfx_sha"][:9]
    o["dev_name"] = lg.get("dev_name", "")
    o["vk_api"] = lg.get("vk_api", "")
    o["drv_name"] = lg.get("drv_name", "")
    o["drv_ver"] = lg.get("drv_ver", "")
    o["drv_info"] = (lg.get("drv_info", "") or "")[:60]
    o["driver_class"] = classify_driver(lg.get("drv_name", ""), lg.get("drv_ver", ""), lg.get("drv_info", ""))
    o["raster_order_effective"] = lg.get("raster_order_enabled", "")
    o["lagfx_build_time"] = lg.get("lagfx_build_time", "")
    o["export_device"] = (exp or {}).get("device", "")
    o["lagfx_lines"] = lg.get("lines", "")

    last = lg.get("last", {})
    pipe = last.get("pipe", (None, {}))[1]
    run = last.get("run", (None, {}))[1]
    sync = last.get("sync", (None, {}))[1]
    disp = last.get("display", (None, {}))[1]
    swp = last.get("swaps", (None, {}))[1]
    dsum = last.get("drawsum", (None, {}))[1]

    built = lg.get("built", [])
    fails = lg.get("fails", [])
    results = lg.get("results", [])
    slowvk = lg.get("slowvk", [])

    # ---------------- (a) all pipelines ----------------
    o["pipe_built_lines"] = len(built)
    o["gpupipe_built"] = pipe.get("built", "")
    o["gpupipe_build_failed"] = pipe.get("build_failed", "")
    o["gpupipe_resolved"] = pipe.get("resolved", "")
    o["gpupipe_resolve_failed"] = pipe.get("failed", "")
    o["fail_lines_total"] = len(fails)
    o["fail_with_result_line"] = sum(1 for x in fails if x["result_line"])
    o["fail_unattributed"] = sum(1 for x in fails if not x["result_line"])
    vkr = sorted({x["vkresult"] for x in fails if x["vkresult"] is not None})
    o["fail_vkresults"] = ",".join(map(str, vkr))
    o["prebuild_reject_caps"] = len(lg.get("prebuild_caps", []))
    o["prebuild_reject_fbfetch"] = len(lg.get("prebuild_fb", []))
    ms = [b[2] for b in built]
    n, mean, med, mx = stats(ms)
    o["compile_src"] = "pipe-built.build_ms" if n else ("gpu-hold sum" if lg.get("hold_n") else "none")
    o["compile_n"] = n if n else (int(lg.get("hold_n", 0)) or "")
    if n:
        o["compile_mean_ms"], o["compile_median_ms"], o["compile_max_ms"] = fnum(mean), fnum(med), fnum(mx)
    else:
        hn = lg.get("hold_n", 0)
        o["compile_mean_ms"] = fnum(lg["hold_ms"] / hn) if hn else ""
        o["compile_median_ms"] = ""
        o["compile_max_ms"] = fnum(lg.get("hold_max")) if hn else ""
        o["compile_nonuber_mean_ms"] = o["compile_nonuber_median_ms"] = o["compile_nonuber_max_ms"] = ""
    o["hold_pipe_build_n"] = int(lg.get("hold_n", 0))
    o["hold_pipe_fail_n"] = int(lg.get("hold_fail_n", 0))
    fm = [x[1] for x in lg.get("gslow_fail", [])]
    o["slow_fail_ms_list"] = ",".join(f"{v:.0f}" for v in fm)

    # ---------------- (b) Uber pair ----------------
    uber_fail = [x for x in results if x["uber"]]
    uber_ok_vk = [x for x in slowvk if x["uber"] and x["vkresult"] == 0]
    uber_bad_vk = [x for x in slowvk if x["uber"] and x["vkresult"] != 0]
    # older lagfx has no g7-pipe-slow-vk line: infer a successful Uber build from a slow
    # (>=1 s) pipe_build call whose preceding AIR names are VfxXgh/A2Xghfc (INFERRED, flagged)
    vk_lines = [x["line"] for x in slowvk if x["uber"]]
    uber_inferred = [dict(line=l, ms=int(ms), vkresult=0, vs_hash="", fs_hash="", fs_bytes=0, inferred=True)
                     for (l, ms, isu) in lg.get("gslow_build", [])
                     if isu and ms >= 1000 and not any(0 <= l - v <= 12 for v in vk_lines)]
    o["uber_ok_inferred_events"] = len(uber_inferred)
    uber_ok_vk = uber_ok_vk + uber_inferred
    # match each confirmed Uber ok event (slow-vk line) to the pipe-built line whose
    # build_ms is within 2% (min 50 ms) of the vkCreateGraphicsPipelines time, within 5000 lines (async builds finish later)
    conf_built, used_b = [], set()
    for x in uber_ok_vk:
        if x.get("inferred"):
            continue
        for b in built:
            if b[0] in used_b or not (0 < b[0] - x["line"] <= 5000):
                continue
            if abs(b[2] - x["ms"]) <= max(50, 0.02 * x["ms"]):
                conf_built.append((b[0], b[1], b[2], True, True))
                x["built_ms"] = b[2]
                x["built_line"] = b[0]
                used_b.add(b[0])
                break
    heur_built = [b for b in built if b[4] and b[0] not in used_b]
    o["uber_fail_events"] = len(uber_fail)
    o["uber_ok_events"] = len(uber_ok_vk)  # confirmed (slow-vk) + inferred
    o["uber_ok_pipe_built_matched"] = len(conf_built)
    ub_refs = {b[1] for b in conf_built}
    o["uber_pipe_ref"] = ",".join(str(x) for x in sorted(ub_refs))
    pr = [(l, ref) for (l, ref, fb) in lg.get("pending_refs", []) if ref in ub_refs]
    o["uber_ref_in_failed_exec_pending_first_line"] = pr[0][0] if pr else ""
    o["pending_seq_lines_total"] = len(lg.get("pending_refs", []))
    ub_ms_lines = {b[0] for b in conf_built}
    nonuber = [b[2] for b in built if b[0] not in ub_ms_lines]
    if built:
        n2, m2, md2, x2 = stats(nonuber)
        o["compile_nonuber_n"] = n2
        o["compile_nonuber_mean_ms"], o["compile_nonuber_median_ms"], o["compile_nonuber_max_ms"] = fnum(m2), fnum(md2), fnum(x2)
    else:
        hn = int(lg.get("hold_n", 0))
        inf_ms = sum(x["ms"] for x in uber_inferred)
        k = len(uber_inferred)
        if hn - k > 0:
            o["compile_nonuber_n"] = hn - k
            o["compile_nonuber_mean_ms"] = fnum((lg["hold_ms"] - inf_ms) / (hn - k))
        else:
            o["compile_nonuber_n"] = ""
            o["compile_nonuber_mean_ms"] = ""
        o["compile_nonuber_median_ms"] = ""
        o["compile_nonuber_max_ms"] = ""
    o["_nonuber_ms"] = nonuber
    o["_uber_ok_ms_list"] = [x["ms"] for x in uber_ok_vk]
    o["uber_heur_other_pipe_built"] = len(heur_built)
    o["uber_other_fail_events"] = len([x for x in results if not x["uber"]])
    o["uber_vkresults"] = ",".join(sorted({str(x["vkresult"]) for x in uber_fail} | {str(x["vkresult"]) for x in uber_bad_vk}))
    o["uber_fail_ms"] = ",".join(f"{x['ms']:.0f}" for x in fails if x.get("ms") is not None and x.get("res", {}).get("uber"))
    o["uber_ok_vk_ms"] = ",".join(str(x["ms"]) for x in uber_ok_vk)
    o["uber_ok_build_ms"] = ",".join(str(b[2]) for b in conf_built)
    variants = sorted({f"{x['vs_hash'][:8]}/{x['fs_hash'][:8]}/{x['fs_bytes']}B" for x in uber_fail}
                      | {f"{x['vs_hash'][:8]}/{x['fs_hash'][:8]}/{x['fs_bytes']}B" for x in slowvk if x["uber"]})
    o["uber_spirv_variants"] = ";".join(variants)
    big_fs = [h for h, (b, _) in lg.get("spv_fs", {}).items() if b >= UBER_FS_MIN_BYTES]
    o["uber_fs_translations"] = len(big_fs)
    xr = lg.get("xlate_ref", [])
    o["translate_refused_total"] = len(xr)
    o["uber_translate_refused"] = sum(1 for x in xr if x[5])
    o["uber_translate_refused_first_line"] = min([x[0] for x in xr if x[5]], default="")
    o["uber_translate_refused_reason"] = next((x[4] for x in xr if x[5]), "")
    ud = lg.get("uber_draws", [])
    o["uber_draw_new_lines"] = len(ud)
    reasons = {}
    for _, rs, _ in ud:
        key = re.sub(r"\(.*", "", rs)
        reasons[key] = reasons.get(key, 0) + 1
    o["uber_draw_reasons"] = ";".join(f"{k}:{v}" for k, v in sorted(reasons.items()))
    o["uber_draw_first_ms"] = min([x[2] for x in ud], default="")
    o["uber_prebuild_reject"] = sum(1 for x in lg.get("prebuild_caps", []) + lg.get("prebuild_fb", []) if x[1])
    uf = [x["line"] for x in uber_fail] + [x["line"] for x in uber_ok_vk] + [x["line"] for x in uber_bad_vk]
    o["uber_first_event_line"] = min(uf) if uf else ""
    o["uber_last_ok_line"] = max([x["line"] for x in uber_ok_vk]) if uber_ok_vk else ""

    # ---------------- downstream ----------------
    for k in ("execs", "passes", "draws", "draws_skipped", "submits", "submit_failed", "no_pipeline",
              "no_target", "mapped_written_back", "swap_events", "swap_failed"):
        o["run_" + k] = run.get(k, "")
    for k in ("cq_ok", "cq_failed_pre", "cq_hard_timeouts", "vk_wait_timeouts", "vk_wait_failed", "vk_submit_failed"):
        o["sync_" + k] = sync.get(k, "")
    for k in ("op_swap", "written_back", "gpu_content", "handed_to_shell", "surface_resolved", "surface_unresolved"):
        o["disp_" + k] = disp.get(k, "")
    o["pvg_swaps"] = swp.get("swaps", "")
    o["pvg_swaps_gpu"] = swp.get("gpu", "")
    o["pvg_swaps_unresolved"] = swp.get("unresolved", "")
    for k in ("draws", "ok", "no_pipeline", "unbound_tex", "other"):
        o["dsum_" + k] = dsum.get(k, "")
    first, count = lg.get("first", {}), lg.get("count", {})
    for k in ("device_lost_seen", "vk_wait_failed_line", "vk_wait_slow_timeout_line", "fence_wait_failed",
              "submit_refused_lost", "queue_submit_failed_line", "cq_hard_timeout_line", "exec_failed_pending",
              "exec_unfinished_pending"):
        o["first_" + k] = first.get(k, "")
        o["n_" + k] = count.get(k, 0)

    gi = lg.get("gimg", [])
    o["gpu_image_reads"] = len(gi)
    o["gpu_image_max_nonblack_pct"] = fnum(max(g[2] for g in gi), 2) if gi else ""
    o["gpu_image_last_nonblack_pct"] = fnum(gi[-1][2], 2) if gi else ""
    o["gpu_image_max_brightest"] = fnum(max(g[3] for g in gi), 3) if gi else ""
    o["gpu_image_nonblack_ge1pct_n"] = sum(1 for g in gi if g[2] >= 1.0) if gi else ""
    fr = cb.get("frames", [])
    big = [x for x in fr if x[3] is not None]
    o["frame_samples"] = len(fr)
    o["frame_last"] = f"{fr[-1][1]}:{fr[-1][2]}%/{fr[-1][3]}c" if fr else ""
    o["frame_max_nonblack_pct"] = max(x[2] for x in fr) if fr else ""

    # ---------------- classification ----------------
    lost = first.get("device_lost_seen")
    efail = first.get("exec_failed_pending")
    fencef = first.get("fence_wait_failed")
    unfin = first.get("exec_unfinished_pending")
    gpu_fault_lines = [x for x in (lost, efail, fencef, unfin, first.get("cq_hard_timeout_line")) if x]
    gfail = min(gpu_fault_lines) if gpu_fault_lines else None
    o["gpu_fault_first_line"] = gfail or ""
    cls = ""
    on = o["gpu_exec"] == "ON"
    if o["start_fail"] or (o["cboot_exit"] not in ("", "0") and not lg.get("dev_name")):
        cls = "N/A:runner_start_failed(exit %s)" % o["cboot_exit"]
    elif not on:
        cls = "N/A:gpu_exec_OFF"
    elif not lg or not lg.get("dev_name"):
        cls = "N/A:no_vulkan_device_line"
    else:
        ub_ok = bool(uber_ok_vk)
        ub_fail = bool(uber_fail or uber_bad_vk)
        ub_rej = o["uber_prebuild_reject"] > 0
        if ub_ok:
            ok_line = o["uber_last_ok_line"]
            if gfail and gfail > min(x["line"] for x in uber_ok_vk):
                cls = "FINAL_FAIL:uber_built_then_gpu_fault"
                if not (lost or efail or fencef or first.get("cq_hard_timeout_line")) and unfin:
                    # fence never signalled inside the bounded wait and the run ended with no device-lost / hard-timeout line:
                    # completion UNCONFIRMED (not a success, not proven a permanent hang)
                    cls = "UNCONFIRMED:uber_built_fence_unfinished_at_end"
            else:
                cls = "UBER_OK_NO_FAULT"
        elif ub_fail:
            cls = "PIPE_FAIL:uber_build_failed"
            if gfail:
                cls += "+gpu_fault"
        elif o["uber_translate_refused"]:
            cls = "XLATE_REFUSED:uber_not_translated(no shaderInt64)"
            if gfail:
                cls += "+gpu_fault"
        elif ub_rej:
            cls = "PIPE_REJECT:uber_not_built(prebuild)"
            if gfail:
                cls += "+gpu_fault"
        elif gfail:
            cls = "GPU_FAULT:uber_not_seen"
        elif big_fs or (first.get("uber_fs")):
            cls = "UBER_TRANSLATED_NO_BUILD_EVENT"
        else:
            cls = "UBER_NOT_REACHED"
    o["class"] = cls
    o.update(ux_flat(lg.get("ux", {})))
    o["_uber_events"] = dict(fail=uber_fail, ok=uber_ok_vk, bad=uber_bad_vk, conf_built=conf_built, fails=fails)
    return o


# ----------------------------------------------------------------------------
TSV_COLS = None


def write_tsv(rows, path):
    cols = [k for k in rows[0].keys() if not k.startswith("_")]
    with open(path, "w") as f:
        f.write("\t".join(cols) + "\n")
        for r in rows:
            f.write("\t".join(str(r.get(c, "")).replace("\t", " ").replace("\n", " ") for c in cols) + "\n")


def write_uber(rows, path):
    cols = ["run_id", "driver_class", "dev_name", "lagfx_sha", "pipe_async", "event", "lagfx_log_line", "vkresult",
            "vs_hash", "fs_hash", "fs_bytes", "vk_call_ms", "pipe_built_build_ms"]
    with open(path, "w") as f:
        f.write("\t".join(cols) + "\n")
        for r in rows:
            u = r["_uber_events"]
            base = [r["run_id"], r["driver_class"], r["dev_name"], r["lagfx_sha"], r["pipe_async"]]
            built_by_line = {}
            for b in u["conf_built"]:
                built_by_line[b[0]] = b[2]
            for x in u["ok"]:
                nxt = [x["built_ms"]] if "built_ms" in x else []
                f.write("\t".join(map(str, base + ["BUILT_OK_INFERRED" if x.get("inferred") else "BUILT_OK", x["line"], x["vkresult"], x["vs_hash"], x["fs_hash"],
                                                   x["fs_bytes"], x["ms"], nxt[0] if nxt else ""])) + "\n")
            for x in u["bad"]:
                f.write("\t".join(map(str, base + ["SLOW_VK_NONZERO", x["line"], x["vkresult"], x["vs_hash"],
                                                   x["fs_hash"], x["fs_bytes"], x["ms"], ""])) + "\n")
            for fl in u["fails"]:
                res = fl.get("res")
                if res and res["uber"]:
                    f.write("\t".join(map(str, base + ["BUILD_FAILED", fl["line"], res["vkresult"], res["vs_hash"],
                                                       res["fs_hash"], res["fs_bytes"],
                                                       "" if fl.get("ms") is None else fl["ms"], ""])) + "\n")


def write_timeline(rows, path):
    """one row per run with an Uber build: the ux_* columns (first Uber draw -> stall -> fault), see parse_uber_exec()"""
    cols = ["run_id", "driver_class", "dev_name", "lagfx_sha", "pipe_async", "clone"] + [k for k in rows[0] if k.startswith("ux_")]
    with open(path, "w") as f:
        f.write("\t".join(cols) + "\n")
        for r in rows:
            if r.get("ux_build_line") != "":
                f.write("\t".join(str(r.get(c, "")).replace("\t", " ").replace("\n", " ") for c in cols) + "\n")


def timeline_md(rows):
    """S5: per run with an Uber build - from the first Uber draw to the stall and its end (one line per run)"""
    out = ["### S5. Uber exec timeline (runs whose Uber pair was built; lagfx-uptime seconds, `~` lower bound, `*` assumed 2000 ms wait, `L` last command of the run)\n"]
    heads = ["run", "GPU / driver", "lagfx build", "build s", "first Uber draw (lagfx log line)", "stalled draw / pending listing", "n_bind / color_slots", "Uber draws before the stall",
             "at the stall (first stat block after the build): draws / execs / passes / swaps(gpu/total)", "exec arrival", "hang at", "end of stall", "hang->lost s", "run end", "obs. after hang s", "first-exec class", "run class"]
    out.append("| " + " | ".join(heads) + " |")
    out.append("|" + "|".join("---" for _ in heads) + "|")
    for r in rows:
        if r.get("ux_build_line") == "":
            continue
        if r["ux_lost_line"] != "":
            end = f"DEVICE_LOST :{r['ux_lost_line']} ({r['ux_lost_kind']}, t {r['ux_lost_est_s'] or r['ux_lost_t_bracket_s']})"
        elif r["ux_hard_line"] != "":
            end = f"hard timeout :{r['ux_hard_line']}"
        elif r["ux_class"] == "UNCONFIRMED_AT_END":
            end = "none until run end"
        else:
            end = "-"
        stall = (r["ux_stall_draw"] or "-") + (f" / L{r['ux_stall_pending_line']} {r['ux_stall_kind']}: {r['ux_stall_pending']}" if r["ux_stall_pending"] else "")
        out.append("| " + " | ".join([r["run_id"], short_drv(r), r["lagfx_sha"] + (" async" if r["pipe_async"] == "ON" else ""), f"{_i(r['ux_build_ms']) / 1000.0:.1f}",
                                      f"{r['ux_first_draw']} :{r['ux_first_draw_line']}", stall, f"{r['ux_n_bind'] or '?'} / {r['ux_color_slots'] or '?'}",
                                      r["ux_uber_draws_before_stall"] or "-", f"{r['ux_stall_draws'] or '?'} / {r['ux_stall_execs'] or '?'} / {r['ux_stall_passes'] or '?'} / {r['ux_stall_swaps'] or '?'}", r["ux_exec_arrival_s"] or "-", r["ux_hang_est_s"] or "-", end,
                                      r["ux_hang_to_lost_s"] or "-", r["ux_end_s"] or "-", r["ux_obs_after_hang_s"] or "-", r["ux_first_exec_class"] or "-", r["ux_class"] or "-"]) + " |")
    out.append("")
    return "\n".join(out)


def md_table(rows, cols, heads):
    out = ["| " + " | ".join(heads) + " |", "|" + "|".join("---" for _ in heads) + "|"]
    for r in rows:
        out.append("| " + " | ".join(str(r.get(c, "")) for c in cols) + " |")
    return "\n".join(out)


# ----------------------------------------------------------------------------
def _i(x):
    try:
        return int(x)
    except (TypeError, ValueError):
        return 0


def _pct(a, b):
    return "n/a" if not b else f"{100.0 * a / b:.0f}%"


def _ms(v):
    return "-" if v is None else (f"{v:.0f}" if v >= 100 else f"{v:.1f}")


def _st(vals):
    n, mean, med, mx = stats(vals)
    return f"n={n} mean {_ms(mean)} / med {_ms(med)} / max {_ms(mx)}" if n else "n=0"


def group_key(r):
    dev = r["dev_name"].replace("Turnip ", "")
    return f"{r['driver_class']} / {dev} / {r['drv_ver']}"


def short_drv(r):
    c = r["driver_class"]
    if not c or c == "unknown":
        return "-"
    c = c.replace("Qualcomm stock", "QC").replace("Turnip Mesa ", "TU")
    dev = re.sub(r"(Turnip )?Adreno \(TM\) ", "A", r["dev_name"])
    return f"{c}/{dev}"


def cfg(r):
    bits = []
    bits.append("exec" + (r["gpu_exec"] or "?"))
    bits.append("async=" + (r["pipe_async"] if r["pipe_async"] not in ("", "absent") else "n/a"))
    bits.append("ssa=" + (r["spv_ssa"] if r["spv_ssa"] not in ("", "absent") else "n/a"))
    bits.append("raster=" + (r["raster_order_effective"] or "?"))
    if r["compute_opt"] == "OFF":
        bits.append("compute=OFF")
    bits.append("jit" + (r["jit_mb"] or "?"))
    bits.append(r["clone"].replace("clone-", "c"))
    return " ".join(bits)


def uber_res(r):
    if _i(r["uber_ok_events"]):
        t = r["uber_ok_vk_ms"] or (str(r["_uber_ok_ms_list"][0]) if r.get("_uber_ok_ms_list") else "")
        return f"OK {t}ms" + (" (inferred)" if _i(r["uber_ok_inferred_events"]) else "")
    if _i(r["uber_fail_events"]):
        return f"FAIL {r['uber_vkresults']} x{r['uber_fail_events']}"
    if _i(r["uber_translate_refused"]):
        return f"xlate-refused x{r['uber_translate_refused']}"
    if _i(r["uber_prebuild_reject"]):
        return f"prebuild-reject x{r['uber_prebuild_reject']}"
    return "-"


def main_table_md(rows):
    heads = ["run(cboot id)", "GPU / driver", "lagfx", "config", "pipes built/failed (last g7-gpu-pipe)", "Uber pair", "draws ok/seen", "submit_failed", "swaps gpu/total (written_back)", "first DEVICE_LOST / fault line", "nonblack% max (gpu_image)", "class"]
    out = ["| " + " | ".join(heads) + " |", "|" + "|".join("---" for _ in heads) + "|"]
    for r in rows:
        bf = f"{r['gpupipe_built']}/{r['gpupipe_build_failed']}" if r["gpupipe_built"] != "" else "-"
        sw = f"{r['pvg_swaps_gpu']}/{r['pvg_swaps']} ({r['disp_written_back']})" if r["pvg_swaps"] != "" else "-"
        dl = r["first_device_lost_seen"] or r["gpu_fault_first_line"] or ""
        out.append("| " + " | ".join([r["run_id"], short_drv(r), r["lagfx_sha"], cfg(r), bf, uber_res(r),
                                      f"{r['dsum_ok'] if r['dsum_ok'] != '' else r['run_draws']}/{r['dsum_draws']}", str(r["run_submit_failed"]) if r["run_submit_failed"] != "" else "-",
                                      sw, str(dl) or "-", str(r["gpu_image_max_nonblack_pct"] or "-"), r["class"].replace("|", "/")]) + " |")
    return "\n".join(out)


def summary_md(rows):
    out = ["### S0. per-run table (all 34 cboot runs)\n", main_table_md(rows), ""]
    on = [r for r in rows if r["gpu_exec"] == "ON" and r["dev_name"] and r["lagfx_file"]]
    out.append("### S1. per driver build (GPU-exec ON runs with a lagfx log)\n")
    out.append("| driver build / GPU / driverVersion | runs | all-pipe built | all-pipe build_failed | Uber: not reached (translate refused / pre-build reject / no event) | Uber vkCreate OK | Uber vkCreate FAIL | Uber OK -> GPU fault (FINAL FAIL) | Uber OK, no fault to log end |")
    out.append("|---|---|---|---|---|---|---|---|---|")
    groups = {}
    for r in on:
        groups.setdefault(group_key(r), []).append(r)
    for k, rs in sorted(groups.items()):
        built = sum(_i(r["gpupipe_built"]) for r in rs)
        bf = sum(_i(r["gpupipe_build_failed"]) for r in rs)
        xr = sum(1 for r in rs if r["class"].startswith(("XLATE", "PIPE_REJECT")))
        nr = sum(1 for r in rs if r["class"] in ("UBER_NOT_REACHED", "UBER_TRANSLATED_NO_BUILD_EVENT") or r["class"].startswith("GPU_FAULT"))
        okr = sum(1 for r in rs if _i(r["uber_ok_events"]) > 0)
        flr = sum(1 for r in rs if _i(r["uber_fail_events"]) > 0)
        ff = sum(1 for r in rs if r["class"].startswith("FINAL_FAIL"))
        nf = sum(1 for r in rs if r["class"] == "UBER_OK_NO_FAULT")
        out.append(f"| {k} | {len(rs)} | {built} | {bf} | {xr + nr} ({xr} + {nr}) | {okr} | {flr} | {ff} | {nf} |")
    out.append("")
    out.append("### S2. Uber pair compile time (ms) of successful vkCreateGraphicsPipelines, per driver build\n")
    out.append("| driver build / GPU | Uber OK build times (ms) |")
    out.append("|---|---|")
    for k, rs in sorted(groups.items()):
        v = []
        for r in rs:
            v += r.get("_uber_ok_ms_list", [])
        if v:
            out.append(f"| {k} | {_st(v)} ; values {sorted(v)} |")
    out.append("")
    out.append("### S3. non-Uber pipelines, successful build time (ms) per driver build (pooled from g7-pipe-built lines; runs on older lagfx without that line are excluded)\n")
    out.append("| driver build / GPU | pooled non-Uber build_ms | runs contributing |")
    out.append("|---|---|---|")
    for k, rs in sorted(groups.items()):
        v = []
        c = 0
        for r in rs:
            if r.get("_nonuber_ms"):
                v += r["_nonuber_ms"]
                c += 1
        if v:
            out.append(f"| {k} | {_st(v)} | {c} |")
    out.append("")
    out.append(timeline_md(rows))
    out.append("### S4. per lagfx build (older -> newer)\n")
    out.append("| lagfx sha (build time) | Uber fs SPIR-V variant | runs ON | Qualcomm stock: Uber FAIL / runs | Turnip: Uber OK / runs reaching build | Turnip: FINAL FAIL / Uber-OK runs | gpu_image max nonblack % (per run) |")
    out.append("|---|---|---|---|---|---|---|")
    eras = {}
    for r in on:
        eras.setdefault(r["lagfx_sha"], []).append(r)

    def keyf(sha):
        import time
        ts = []
        for r in eras[sha]:
            try:
                ts.append(time.mktime(time.strptime(r["lagfx_build_time"], "%b %d %Y %H:%M:%S")))
            except ValueError:
                pass
        return min(ts) if ts else 0
    for k in sorted(eras, key=keyf):
        rs = eras[k]
        var = sorted({v for r in rs for v in r["uber_spirv_variants"].split(";") if v})
        st = [r for r in rs if r["driver_class"] == "Qualcomm stock"]
        stf = sum(1 for r in st if _i(r["uber_fail_events"]) > 0)
        tn = [r for r in rs if r["driver_class"].startswith("Turnip")]
        tn_ok = [r for r in tn if _i(r["uber_ok_events"]) > 0]
        tn_ff = [r for r in tn_ok if r["class"].startswith("FINAL_FAIL")]
        nb = ",".join(r["gpu_image_max_nonblack_pct"] or "-" for r in rs)
        bt = sorted({r["lagfx_build_time"] for r in rs})[0]
        out.append(f"| {k} ({bt}) | {', '.join(var) or '-'} | {len(rs)} | {stf} / {len(st)} | {len(tn_ok)} / {len(tn)} | {len(tn_ff)} / {len(tn_ok)} | {nb} |")
    out.append("")
    return "\n".join(out)


# ----------------------------------------------------------------------------
# Execution verdicts come from tools/gpu_exec_verdict.py (rules are defined THERE; not re-implemented here). It is loaded by file path next to this
# script (python -I has no script dir on sys.path); when it is absent (older checkout) the verdict columns stay empty and the census says so.
VERDICT_FIELDS = ("run_verdict", "exec_completion_pct", "completed_before_first_fault", "episode_counts", "uber_verdict")


def load_verdict_module(path=None):
    import importlib.util
    path = path or os.environ.get("GPU_EXEC_VERDICT_PY") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "gpu_exec_verdict.py")
    if not os.path.isfile(path):
        return None
    spec = importlib.util.spec_from_file_location("gpu_exec_verdict", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod if hasattr(mod, "classify") else None


def add_verdict(row, lagfx_path, mod):
    for k in VERDICT_FIELDS:
        row["v_" + k] = ""
    if not mod or not lagfx_path or row.get("gpu_exec") != "ON":
        return
    ref = next((int(x) for x in str(row.get("uber_pipe_ref", "")).split(",") if x.isdigit()), None)
    with open(lagfx_path, "r", errors="replace") as f:
        v = mod.classify(f.read().splitlines(), ref)
    for k in VERDICT_FIELDS:
        x = v.get(k)
        row["v_" + k] = "" if x is None else (",".join(f"{a}:{b}" for a, b in sorted(x.items())) if isinstance(x, dict) else x)


# ----------------------------------------------------------------------------
# Staged success rates (--staged / --staged-md): census rows -> the core-20 table
# (docs/research/report-format-and-master-list.md section C).  Stages per GPU-exec-ON run:
#   Build   Uber pair vkCreateGraphicsPipelines OK (and, separately, all-pipeline build_failed == 0)
#   Draw    >= 1 successful draw (g7-draw-summary ok)
#   Submit  >= 1 submit and submit_failed == 0
#   Fence   no unsignalled-fence / fence-wait-failed / DEVICE_LOST / hard-timeout line
#   Output  gpu_image readback nonblack >= 1 % (a SIGNAL, not correctness); no readback line -> unmeasured
#   Correct output is NEVER derivable from these logs -> always reported as "unmeasured".
STAGE_CORE = (
    ("Build", "1 UberShader, 9 other shader translation"),
    ("Draw", "1 UberShader, 3 framebuffer fetch, 6 texture/sampler"),
    ("Submit", "16 lock/fence/writeback, 19 stability"),
    ("Fence", "16 lock/fence/writeback, 19 stability"),
    ("Output signal", "13 PVG black screen, 18 display/4K"),
    ("Correct output", "13 PVG black screen (needs device screenshot / reference compare)"),
)
NONBLACK_SIGNAL_PCT = 1.0


def _f(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


def stage_flags(r):
    """dict of stage -> True / False / None (None = not measurable from this run's logs)."""
    if not (r.get("gpu_exec") == "ON" and r.get("dev_name") and r.get("lagfx_file")):
        return None
    uber_ok = _i(r.get("uber_ok_events")) > 0
    faults = sum(_i(r.get(k)) for k in ("n_device_lost_seen", "n_fence_wait_failed", "n_cq_hard_timeout_line",
                                        "n_exec_failed_pending", "n_exec_unfinished_pending"))
    ok_draws = r.get("dsum_ok", "")
    draws = _i(ok_draws) if ok_draws != "" else (_i(r.get("run_draws")) if r.get("run_draws") != "" else None)
    submits = r.get("run_submits", "")
    nb = _f(r.get("gpu_image_max_nonblack_pct"))
    return {
        "Build": uber_ok,
        "BuildAll": _i(r.get("gpupipe_built")) > 0 and _i(r.get("gpupipe_build_failed")) == 0,
        "Draw": None if draws is None else draws > 0,
        "Submit": None if submits == "" else (_i(submits) > 0 and _i(r.get("run_submit_failed")) == 0),
        "Fence": faults == 0,
        "Output signal": None if nb is None else nb >= NONBLACK_SIGNAL_PCT,
        "Correct output": None,
        "hang_first": bool(r.get("first_exec_unfinished_pending")) and (
            not r.get("first_device_lost_seen") or _i(r["first_exec_unfinished_pending"]) < _i(r["first_device_lost_seen"])),
        "unfinished": _i(r.get("n_exec_unfinished_pending")) > 0,
        "lost": _i(r.get("n_device_lost_seen")) > 0,
    }


def _rate(vals):
    """'k/n (p%)' over True/False; None entries are counted as unmeasured."""
    n = [v for v in vals if v is not None]
    k = sum(1 for v in n if v)
    um = len(vals) - len(n)
    base = f"{k}/{len(n)} ({_pct(k, len(n))})" if n else "unmeasured"
    return base + (f" [unmeasured {um}]" if um and n else "")


def _stage_row(label, rs):
    fl = [stage_flags(r) for r in rs]
    fl = [x for x in fl if x]
    cells = [label, str(len(fl))]
    for st in ("Build", "Draw", "Submit", "Fence", "Output signal"):
        cells.append(_rate([x[st] for x in fl]))
    cells.append("unmeasured")
    return cells, fl


def _lagfx_order(rows):
    import time
    eras = {}
    for r in rows:
        eras.setdefault(r["lagfx_sha"], []).append(r)

    def keyf(sha):
        ts = []
        for r in eras[sha]:
            try:
                ts.append(time.mktime(time.strptime(r["lagfx_build_time"], "%b %d %Y %H:%M:%S")))
            except ValueError:
                pass
        return min(ts) if ts else 0
    return eras, sorted(eras, key=keyf)


def _verdict_md(on):
    out = ["### ST5. execution verdicts (rules: tools/gpu_exec_verdict.py; 'exec not finished' alone is not a final failure) per driver build and per lagfx sha/family\n"]
    if not any(r.get("v_run_verdict") for r in on):
        return out + ["(verdict module tools/gpu_exec_verdict.py not available: no verdict columns; stage rates above are the only result)", ""]
    order = ["NORMAL_OK", "DELAYED_OK", "UNCONFIRMED", "FAILED_OTHER", "HARD_TIMEOUT", "DEVICE_LOST", "OUTPUT_ERROR", "NO_GPU_EXEC"]
    heads = ["group", "runs"] + order + ["mean exec_completion_pct (runs with a g7-gpu-run line)"]
    out += ["| " + " | ".join(heads) + " |", "|" + "|".join("---" for _ in heads) + "|"]

    def row(label, rs):
        c = {k: 0 for k in order}
        pct = []
        for r in rs:
            c[r["v_run_verdict"]] = c.get(r["v_run_verdict"], 0) + 1
            if r["v_exec_completion_pct"] != "":
                pct.append(float(r["v_exec_completion_pct"]))
        m = f"{sum(pct) / len(pct):.1f}" if pct else "unmeasured"
        return "| " + " | ".join([label, str(len(rs))] + [str(c[k]) for k in order] + [m]) + " |"
    out.append(row("ALL GPU-ON runs", on))
    groups = {}
    for r in on:
        groups.setdefault(group_key(r), []).append(r)
    for k, rs in sorted(groups.items()):
        out.append(row(k, rs))
    eras, order_sha = _lagfx_order(on)
    for sha in order_sha:
        for fam, pick in (("QC", lambda r: r["driver_class"] == "Qualcomm stock"), ("TU", lambda r: r["driver_class"].startswith("Turnip"))):
            rs = [r for r in eras[sha] if pick(r)]
            if rs:
                out.append(row(f"{sha} / {fam}", rs))
    out += ["", "Correct output stays unmeasured: OUTPUT_ERROR only means 'execs completed but every read-back < 1 % non-black'; NORMAL_OK is NOT a correct image.", ""]
    return out


def staged_md(rows):
    heads = ["group", "ON runs", "Build (Uber vkCreate OK)", "Draw (>=1 ok draw)", "Submit (no submit_failed)",
             "Fence (no unsignalled/lost/timeout)", "Output signal (nonblack>=1%)", "Correct output"]
    sep = "|" + "|".join("---" for _ in heads) + "|"
    hd = "| " + " | ".join(heads) + " |"
    on = [r for r in rows if stage_flags(r)]
    out = ["### ST0. core-20 linkage (stage -> core item numbers)\n", "| stage | core items (section C) |", "|---|---|"]
    for st, items in STAGE_CORE:
        out.append(f"| {st} | {items} |")
    out += ["", "Correct output is not derivable from the logs (no reference image, nonblack != correct): always unmeasured. "
            "Output signal uses the g7-gpu-image nonblack readback only; runs without a readback line are counted as unmeasured, not as failures.", ""]
    cells, fl = _stage_row("ALL GPU-ON runs", on)
    out += ["### ST1. overall (GPU-exec ON runs with a Vulkan device line)\n", hd, sep, "| " + " | ".join(cells) + " |", ""]
    # Uber funnel
    ub = [x for x in fl if x["Build"]]
    hang = sum(1 for x in ub if x["unfinished"])
    hf = sum(1 for x in ub if x["hang_first"])
    lost = sum(1 for x in ub if x["lost"])
    out += ["### ST2. Uber pair funnel (only runs where Uber vkCreate succeeded)\n",
            "| runs Uber built | no fence/lost fault | 'Uber exec fence unsigned' (exec not finished) | of those: unsigned BEFORE first DEVICE_LOST (or no DEVICE_LOST) | DEVICE_LOST seen |",
            "|---|---|---|---|---|",
            f"| {len(ub)} | {sum(1 for x in ub if x['Fence'])} | {hang} | {hf} | {lost} |", ""]
    # per driver
    out += ["### ST3. per driver build / GPU\n", hd, sep]
    groups = {}
    for r in on:
        groups.setdefault(group_key(r), []).append(r)
    for k, rs in sorted(groups.items()):
        out.append("| " + " | ".join(_stage_row(k, rs)[0]) + " |")
    out.append("")
    # per lagfx sha x driver family (QC stock vs Turnip), chronological; delta vs the previous sha of the SAME family
    eras, order = _lagfx_order(on)
    out += ["### ST4. per lagfx sha and driver family (older -> newer; previous-APK comparison)\n",
            "| lagfx sha / family | ON runs | Build | Draw | Submit | Fence | Output signal | Correct output | change vs previous sha of the same family (Build / Fence, percentage points) |",
            "|---|---|---|---|---|---|---|---|---|"]
    prev = {}
    for sha in order:
        for fam, pick in (("QC", lambda r: r["driver_class"] == "Qualcomm stock"),
                          ("TU", lambda r: r["driver_class"].startswith("Turnip"))):
            rs = [r for r in eras[sha] if pick(r)]
            if not rs:
                continue
            cells, fl2 = _stage_row(f"{sha} / {fam}", rs)

            def pr(st, fl2=fl2):
                n = [x[st] for x in fl2 if x[st] is not None]
                return None if not n else 100.0 * sum(1 for v in n if v) / len(n)
            cur = (pr("Build"), pr("Fence"))
            if fam not in prev:
                delta = "(first)"
            else:
                d = []
                for nm, a, b in (("Build", prev[fam][0], cur[0]), ("Fence", prev[fam][1], cur[1])):
                    d.append(f"{nm} n/a" if a is None or b is None else f"{nm} {b - a:+.0f}")
                delta = " / ".join(d)
            prev[fam] = cur
            out.append("| " + " | ".join(cells + [delta]) + " |")
    out.append("")
    out += _verdict_md(on)
    out += ["Stage rates are per run (one cboot run = one sample), not per draw/pipeline; success means 'no failure line in <= the run length' "
            "(mostly a 180 s host stop). A small sha group (n=1..3) is an anecdote, not a rate.", ""]
    return "\n".join(out)


VMOD = None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dirs", nargs="+", help="directories containing g7_lagfx_*/g7_cboot_* logs (read-only)")
    ap.add_argument("--out-tsv", help="per-run TSV (optional with --staged)")
    ap.add_argument("--out-uber", help="optional per-event Uber pair TSV")
    ap.add_argument("--out-timeline", help="optional TSV: one row per run with an Uber build, first Uber draw -> stall -> fault (ux_* columns)")
    ap.add_argument("--summary-md", help="write aggregate markdown tables (per driver build / lagfx build) to this file")
    ap.add_argument("--staged", action="store_true", help="print the staged success-rate summary (Build/Draw/Submit/Fence/Output) linked to the core-20 table")
    ap.add_argument("--staged-md", help="write the staged summary to this markdown file")
    ap.add_argument("--md", action="store_true", help="print a compact markdown table to stdout")
    a = ap.parse_args()

    global VMOD
    VMOD = load_verdict_module()
    chosen, info = collect(a.dirs)
    pairs, lone = pair_runs(chosen)
    rows = []
    for cbn, lgn in pairs:
        cbp, _, _ = chosen[cbn]
        cbd = parse_cboot(cbp)
        lgd = parse_lagfx(chosen[lgn][0]) if lgn else None
        if lgd:
            lgd["ux"] = parse_uber_exec(chosen[lgn][0])
        exp = info.get(os.path.dirname(cbp)) or info.get(os.path.dirname(os.path.dirname(cbp)))
        rid = cbn.split("_")[2].split(".")[0]
        row = summarize(rid, cbd, lgd, lgn, cbn, chosen[lgn][1] if lgn else 0, chosen[cbn][1], exp)
        add_verdict(row, chosen[lgn][0] if lgn else None, VMOD)
        row["lagfx_src"] = os.path.basename(chosen[lgn][0]) if lgn else ""
        row["cboot_src"] = os.path.basename(cbp)
        rows.append(row)
    for lgn in lone:
        rid = lgn.split("_")[2].split(".")[0]
        lgd = parse_lagfx(chosen[lgn][0])
        lgd["ux"] = parse_uber_exec(chosen[lgn][0])
        lrow = summarize(rid, None, lgd, lgn, "", chosen[lgn][1], 0, None)
        add_verdict(lrow, chosen[lgn][0], VMOD)
        rows.append(lrow)
    rows.sort(key=lambda r: int(r["run_id"]))
    if a.out_tsv:
        write_tsv(rows, a.out_tsv)
    if a.staged_md:
        with open(a.staged_md, "w") as f:
            f.write(staged_md(rows))
    if a.staged:
        print(staged_md(rows))
    if a.out_uber:
        write_uber(rows, a.out_uber)
    if a.out_timeline:
        write_timeline(rows, a.out_timeline)
    if a.summary_md:
        with open(a.summary_md, "w") as f:
            f.write(summary_md(rows))
    print(f"runs={len(rows)} lagfx_files={sum(1 for n in chosen if '_lagfx_' in n)} "
          f"cboot_files={sum(1 for n in chosen if '_cboot_' in n)} lagfx_without_cboot={len(lone)}", file=sys.stderr)
    if a.md:
        print(md_table(rows, ["run_id", "driver_class", "dev_name", "gpu_exec", "pipe_async", "gpupipe_built",
                              "gpupipe_build_failed", "uber_ok_events", "uber_fail_events", "gpu_fault_first_line", "class"],
                       ["run", "driver", "gpu", "exec", "async", "built", "failed", "uberOK", "uberFail", "fault@", "class"]))


if __name__ == "__main__":
    main()
