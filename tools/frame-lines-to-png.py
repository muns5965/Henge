#!/usr/bin/env python3 -I
"""Restores the low-resolution pictures that older VM logs carry in their "ui_runner_vm_clone FRAME src=WxH out=wxh ... data=<hex rgb>" lines into PNG files (and, with --timeline, lists the
screen-timeline lines of a log: SCREEN-FIRST / SCREEN-HISTORY / FRAME-STAMP). Reads logs only; writes PNGs into the output folder. It does NOT recognise what is on screen.
Usage: frame-lines-to-png.py LOG [LOG...] -o OUTDIR [--scale 4] [--timeline]"""
import re, sys, zlib, struct, os, argparse

def png(path, rgb, w, h):
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def ch(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))

FRAME = re.compile(r"ui_runner_vm_clone FRAME src=(\d+)x(\d+) out=(\d+)x(\d+) class=(\S+) nonblack_pct=(\d+) colors=(\d+) .*?data=([0-9a-f]+)")
TL = re.compile(r"ui_runner_vm_clone (SCREEN-FIRST|SCREEN-HISTORY|FRAME-STAMP)\b(.*)")

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("logs", nargs="+"); ap.add_argument("-o", "--out", required=True); ap.add_argument("--scale", type=int, default=4); ap.add_argument("--timeline", action="store_true")
    a = ap.parse_args(); os.makedirs(a.out, exist_ok=True); n = 0
    for log in a.logs:
        base = os.path.basename(log)
        with open(log, "r", errors="replace") as f:
            for i, line in enumerate(f, 1):
                m = FRAME.search(line)
                if m:
                    w, h = int(m.group(3)), int(m.group(4)); data = bytes.fromhex(m.group(8))
                    if len(data) != w * h * 3: print(f"skip {base}:{i}: data length {len(data)} != {w*h*3}", file=sys.stderr); continue
                    s = max(1, a.scale); big = bytearray()
                    for y in range(h):
                        row = b"".join(data[(y * w + x) * 3:(y * w + x) * 3 + 3] * s for x in range(w)); big += row * s
                    n += 1; name = f"{base}.line{i}_{m.group(5)}_{m.group(6)}pct.png"; png(os.path.join(a.out, name), bytes(big), w * s, h * s); print(name)
                elif a.timeline:
                    t = TL.search(line)
                    if t: print(f"{base}:{i}: {t.group(1)}{t.group(2)}")
    print(f"restored {n} picture(s) into {a.out}", file=sys.stderr)

if __name__ == "__main__": main()
