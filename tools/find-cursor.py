#!/usr/bin/env python3
"""Offline diagnostic: find the macOS arrow cursor tip in exported PVG frames (g7_frame_pvg_surface_*.png) and compare it with the INPUT-POS
move_sent targets of the run log. Diagnostic only: never feeds the click path (afterimages, cursor shape changes, stale frames).
usage: find-cursor.py FRAME.png [--y-max N] [--x-min N] [--y-min N]"""
import sys
from PIL import Image
import numpy as np

def tip(path, x_min=0, y_min=0, y_max=None, thr=300):
    a = np.array(Image.open(path).convert("RGB")).astype(int)
    h, w, _ = a.shape
    y_max = h if y_max is None else y_max
    m = np.zeros((h, w), bool)
    m[y_min:y_max, x_min:] = a[y_min:y_max, x_min:].sum(2) > thr
    ys, xs = np.nonzero(m)
    if not len(xs):
        return None
    # the arrow's tip is its top-left-most bright pixel
    i = np.lexsort((xs, ys))[0]
    return int(xs[i]), int(ys[i]), len(xs)

if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    kw, args = {}, sys.argv[2:]
    for k in ("--x-min", "--y-min", "--y-max"):
        if k in args:
            kw[k[2:].replace("-", "_")] = int(args[args.index(k) + 1])
    print(tip(sys.argv[1], **kw))
