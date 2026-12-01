#!/usr/bin/env python3 -I
"""Comparison table of the screen timeline of several VM logs (one row per log; give the device / APK as LABEL=PATH). Reads the runner's own lines only:
SCREEN-FIRST kind=first-picture|first-nonblack t_ms=, SCREEN-HISTORY n= t_ms= (count, last t_ms, files), SCREEN-HISTORY final, VERDICT uptime. t_ms counts from the runner's start.
It never says which screen was reached: look at the PNGs (screen_history/ in the export) for "Apple logo / progress bar / Choose Startup Disk / Macintosh HD", then note the t_ms of that file's name.
Usage: screen-timeline-table.py S26-2429b9a=g7_cboot_x.log Y700-2429b9a=g7_cboot_y.log"""
import re, sys
def one(path):
    r = dict(first_picture="-", first_nonblack="-", saved=0, last_ms="-", final="-", failed=0, cost="-", uptime="-")
    for line in open(path, errors="replace"):
        m = re.search(r"SCREEN-FIRST kind=(first-picture|first-nonblack) t_ms=(\d+)", line)
        if m: r[m.group(1).replace("-", "_")] = m.group(2)
        m = re.search(r"SCREEN-HISTORY n=(\d+) t_ms=(\d+)", line)
        if m: r["saved"] = max(r["saved"], int(m.group(1))); r["last_ms"] = m.group(2)
        m = re.search(r"SCREEN-HISTORY final n=\d+ t_ms=(\d+)", line)
        if m: r["final"] = m.group(1)
        if "SCREEN-HISTORY write failed" in line: r["failed"] += 1
        m = re.search(r"SCREEN-HISTORY-COST looks=(\d+) avg_ms=([\d.]+) max_ms=([\d.]+)", line)
        if m: r["cost"] = f"{m.group(2)}/{m.group(3)}"
        m = re.search(r"VERDICT:.*? uptime_s=(\d+)", line)
        if m: r["uptime"] = m.group(1)
    return r
cols = ["first_picture", "first_nonblack", "saved", "last_ms", "final", "failed", "cost", "uptime"]
head = ["label", "첫 그림 ms", "첫 비검정 ms", "저장 장수", "마지막 저장 ms", "마지막 그림 ms", "저장 실패", "look 평균/최대 ms", "가동 s"]
rows = []
for a in sys.argv[1:]:
    if "=" not in a: print("usage: LABEL=PATH", file=sys.stderr); sys.exit(2)
    lab, path = a.split("=", 1); r = one(path); rows.append([lab] + [str(r[c]) for c in cols])
if not rows: print(__doc__); sys.exit(2)
print("| " + " | ".join(head) + " |\n|" + "---|" * len(head))
for r in rows: print("| " + " | ".join(r) + " |")
