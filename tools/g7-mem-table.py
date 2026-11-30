#!/usr/bin/env python3
"""Memory over time of one or more G7 VM logs (task #39). Reads only. Needs the `g7-mem:` lines (every 10 s) and optionally `g7-jit:` and the lagfx log.
Prints, per run: ram_mb / jit_mb, then rows at the start, the end of the ramp, the middle and the end:
  t, rss, anon, shmem (the JIT's two views of one memfd are both counted, so shmem is about 2 x jit_mb), swap, available (phone-wide), JIT used, flushes
and the figures that tell a leak from a transient:
  plateau       (anon + swap) at the end minus (anon + swap) at the end of the ramp (the first sample with rss at 90% of the final rss); rss alone falls when pages are swapped out. Near 0: no growth after the ramp.
  spike         VmHWM (peak) minus the highest rss sample. VmHWM is the process's own high-water mark, so a spike shorter than the 10 s sample interval
                still shows here. spike_at = the first sample whose peak is higher than the sample before.
  slow_pipe     with --lagfx <log>: the longest `g7-pipe-slow-vk` build ms of that run (a Turnip compile of the big fragment shader is the usual cause of a spike)
Usage: g7-mem-table.py [--lagfx <lagfx log>] <vm log> [more vm logs]   (--lagfx applies to the vm logs given after it)"""
import re, sys

def mib(line, key):
    m = re.search(r'\b' + key + r'=(\d+)MiB', line)
    return int(m.group(1)) if m else None

def num(line, key):
    m = re.search(r'\b' + key + r'=(\d+)', line)
    return int(m.group(1)) if m else None

def parse(text):
    mem, jit = [], {}
    for l in text.split('\n'):
        if l.startswith('g7-mem: '):
            t = num(l, 't')
            if t is not None: mem.append((t, l))
        elif l.startswith('g7-jit: t='):
            t = num(l, 't')
            if t is not None: jit[t] = l
    cfg = re.search(r'ram_mb=(\d+).*?jit_mb=(\d+)', text)
    return mem, jit, (int(cfg.group(1)), int(cfg.group(2))) if cfg else (None, None)

def analyse(text, lagfx_text=None):
    mem, jit, (ram, jmb) = parse(text)
    out = {"samples": len(mem), "ram_mb": ram, "jit_mb": jmb, "rows": []}
    if not mem: return out
    rss = [mib(l, 'rss') or 0 for _, l in mem]
    final = rss[-1]
    ramp_i = next((i for i, v in enumerate(rss) if v >= 0.9 * final), len(rss) - 1)
    pick = sorted(set([0, ramp_i, len(mem) // 2, len(mem) - 1]))
    for i in pick:
        t, l = mem[i]; j = jit.get(t, '')
        out["rows"].append({"t": t, "rss": mib(l, 'rss'), "anon": mib(l, 'anon'), "shmem": mib(l, 'shmem'), "swap": mib(l, 'swap'),
                            "available": mib(l, 'available'), "jit_used_mb": num(j, 'used_mb'), "flushes": num(j, 'flushes')})
    fp = [(mib(l, 'anon') or 0) + (mib(l, 'swap') or 0) for _, l in mem]   # anon + swapped: pages moved to swap leave rss but are still the process's
    out["plateau"] = fp[-1] - fp[ramp_i]
    out["ramp_s"] = mem[ramp_i][0]
    peak = mib(mem[-1][1], 'peak') or 0
    out["peak"] = peak
    out["spike"] = max(0, peak - max(rss))
    at, hi = None, 0
    for (t, l), r in zip(mem, rss):   # the first sample whose high-water mark is 200 MiB above every rss sampled so far: the spike happened in the interval before it
        hi = max(hi, r)
        if at is None and (mib(l, 'peak') or 0) > hi + 200: at = t
    out["spike_at"] = at
    if lagfx_text:
        ms = [int(x) for x in re.findall(r'g7-pipe-slow-vk: vkCreateGraphicsPipelines alone took (\d+) ms', lagfx_text)]
        out["slow_pipe_ms"] = max(ms) if ms else 0
    return out

def show(name, o):
    print("%s: samples=%d ram_mb=%s jit_mb=%s" % (name, o["samples"], o["ram_mb"], o["jit_mb"]))
    for r in o["rows"]:
        print("  t=%4ds rss=%s anon=%s shmem=%s swap=%s avail=%s | jit_used=%s flushes=%s" % (r["t"], r["rss"], r["anon"], r["shmem"], r["swap"], r["available"], r["jit_used_mb"], r["flushes"]))
    if "plateau" in o:
        extra = " slow_pipe=%dms" % o["slow_pipe_ms"] if "slow_pipe_ms" in o else ""
        print("  ramp_to_90pct=%ds plateau_anon_swap_growth=%+dMiB peak=%dMiB spike=%dMiB spike_at=%s%s" % (o["ramp_s"], o["plateau"], o["peak"], o["spike"], o["spike_at"], extra))

def main(argv):
    lag = None; n = 0
    i = 1
    while i < len(argv):
        if argv[i] == '--lagfx' and i + 1 < len(argv):
            lag = open(argv[i + 1], errors='replace').read(); i += 2; continue
        show(argv[i], analyse(open(argv[i], errors='replace').read(), lag)); n += 1; i += 1
    if not n: print(__doc__); return 2
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv))
