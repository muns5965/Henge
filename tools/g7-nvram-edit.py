#!/usr/bin/env python3
"""NVRAM variable editor for a COPY of a Henge/vmapple AUX image (CHRP 'nvram' format, see tools/g7-nvram-dump.py). It NEVER modifies IMAGE.

  g7-nvram-edit.py IMAGE --out OUT [--raw|--hidden N --start A --end B] (--set [SECTION:]NAME=VALUE | --delete [SECTION:]NAME)...
  g7-nvram-edit.py IMAGE --plan   [--raw|--hidden N --start A --end B] (--set ...|--delete ...)...      # READ-ONLY report of what would be written; creates nothing
  g7-nvram-edit.py IMAGE --plan --diff ...                                                              # also print the exact differing byte ranges (old/new hex, first 16 bytes each)
  g7-nvram-edit.py IMAGE --plan|--out OUT --boot-mode normal|recovery|auto [--candidate NAME [--candidate-value V]]   # BootModeProvider plan (mirror of G7BootModePlan.java)

Writes a new file OUT (O_EXCL: refused if it exists; refused if it is IMAGE or a hard/sym link of it) = byte-for-byte copy of IMAGE with only the NVRAM partition bytes replaced.
What is rewritten (same rules as the read side; that the guest uses this format and bank rule is [I], from the public apple-nvram crate, not confirmed on a real image):
  * the ACTIVE partition (highest generation) is parsed; entries are edited in memory; section sizes and CHRP section headers are kept;
  * unchanged entries keep their original raw bytes (escapes included), so other variables are preserved byte for byte;
  * values are escaped (0x00 run -> 0xFF n, 0xFF run -> 0xFF 0x80|n); an entry list that no longer fits its section is an error (nothing written);
  * generation = active generation + 1; Adler-32 recomputed over bytes 20..end of the 2nd section; the header/size/name of the partition are kept;
  * target = the OTHER valid partition when there is one (bank flip), else the active partition in place.
VALUE accepts plain text, or 0x<hex> for raw bytes. SECTION defaults to 'system' ('common' or 'system'). --set on a name that exists replaces it in place; a new name is appended.
Exit: 0 written, 1 usage/IO error, 2 refused (no valid partition, does not fit, name not found for --delete).
"""
import argparse
import importlib.util
import os
import shutil
import sys
import zlib

sys.dont_write_bytecode = True   # importing the dump tool must not leave a __pycache__ next to it

_here = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("g7_nvram_dump", os.path.join(_here, "g7-nvram-dump.py"))
dump = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(dump)


def escape(v):
    out = bytearray()
    i = 0
    while i < len(v):
        b = v[i]
        if b in (0x00, 0xFF):
            n = 1
            while i + n < len(v) and v[i + n] == b and n < 0x7F:
                n += 1
            out += bytes([0xFF, (0x80 if b == 0xFF else 0) | n])
            i += n
        else:
            out.append(b)
            i += 1
    return bytes(out)


def raw_entries(region, base, sec):
    """[(name, raw_value_bytes)] of a parsed section, in file order (raw = still escaped)."""
    return [(n, raw) for n, _v, raw in sec["entries"]]


def edit_region(region, ops):
    """region: bytes. ops: [("set"|"delete", section, name(bytes), value(bytes|None))]. Returns (new_region, info) or raises ValueError."""
    parts = dump.find_partitions(region)
    good = [p for p in parts if p["ok"]]
    if not good:
        raise ValueError("no valid 'nvram' partition (checksum/Adler) in the region; nothing written")
    act = max(good, key=lambda p: (p["generation"], p["offset"]))
    others = [p for p in good if p is not act]
    target = max(others, key=lambda p: p["offset"]) if others else act
    if act["order"] != "little":
        raise ValueError("only the little-endian reading explained this partition; not confirmed, refusing to write")
    secs = {s["header"]["name"]: [(n, raw) for n, _v, raw in s["entries"]] for s in act["sections"]}
    for op, sname, name, val in ops:
        if sname not in secs:
            raise ValueError("section '%s' not in the partition" % sname)
        lst = secs[sname]
        idx = next((i for i, (n, _) in enumerate(lst) if n == name), None)
        if op == "delete":
            if idx is None:
                raise ValueError("variable %s/%s not found" % (sname, name.decode("latin-1")))
            del lst[idx]
        else:
            ent = (name, escape(val))
            if idx is None:
                lst.append(ent)
            else:
                lst[idx] = ent
    out = bytearray(region)
    pos = act["offset"] + 32
    new_body = bytearray()
    for s in act["sections"]:
        sh = s["header"]
        body = b"".join(n + b"=" + raw + b"\0" for n, raw in secs[sh["name"]])
        cap = sh["bytes"] - 16
        if len(body) > cap:
            raise ValueError("section '%s' is full: %d bytes needed, %d available; nothing written" % (sh["name"], len(body), cap))
        hdr = bytes(region[act["offset"] + s["offset"]:act["offset"] + s["offset"] + 16])
        new_body += hdr + body + b"\0" * (cap - len(body))
    t = target["offset"]
    out[t:t + 16] = region[act["offset"]:act["offset"] + 16]            # partition header
    gen = (act["generation"] + 1) & 0xFFFFFFFF
    out[t + 20:t + 24] = gen.to_bytes(4, "little")
    out[t + 24:t + 32] = region[act["offset"] + 24:act["offset"] + 32]
    out[t + 32:t + 32 + len(new_body)] = new_body
    end = t + 32 + len(new_body)
    out[t + 16:t + 20] = (zlib.adler32(bytes(out[t + 20:end])) & 0xFFFFFFFF).to_bytes(4, "little")
    return bytes(out), {"from_offset": act["offset"], "to_offset": t, "generation": gen, "in_place": target is act}


def plan_report(region, ops, new, info):
    """Text lines: what editing `ops` would change, from the in-memory result `new` (nothing is written anywhere). Variable VALUES are not printed, only names, lengths and a changed/unchanged mark."""
    def table(reg, offset):
        out = {}
        for p in dump.find_partitions(reg):
            if p["ok"] and p["offset"] == offset:
                for sec in p["sections"]:
                    for n, v, raw in sec["entries"]:
                        out[(sec["header"]["name"], n)] = (len(v), bytes(raw))
                    out[(sec["header"]["name"], None)] = (sec["header"]["bytes"] - 16, sum(len(n) + 1 + len(r) + 1 for n, _v, r in sec["entries"]))
        return out
    before, after = table(region, info["from_offset"]), table(new, info["to_offset"])
    lines = ["g7-nvram-edit PLAN (nothing is written): active partition at region +0x%x -> would be written to +0x%x (%s), generation %d -> %d" % (
        info["from_offset"], info["to_offset"], "in place" if info["in_place"] else "bank flip, the old active partition stays as it is", info["generation"] - 1, info["generation"])]
    names = sorted({k for k in list(before) + list(after) if k[1] is not None}, key=lambda k: (k[0], k[1]))
    n_chg = 0
    for sec, n in names:
        b, a = before.get((sec, n)), after.get((sec, n))
        nm = n.decode("latin-1")
        if b is None:
            lines.append("  ADD     %s/%s  new length %d" % (sec, nm, a[0])); n_chg += 1
        elif a is None:
            lines.append("  DELETE  %s/%s  old length %d" % (sec, nm, b[0])); n_chg += 1
        elif a[1] != b[1]:
            lines.append("  CHANGE  %s/%s  length %d -> %d" % (sec, nm, b[0], a[0])); n_chg += 1
        else:
            lines.append("  same    %s/%s  length %d (raw bytes unchanged)" % (sec, nm, b[0]))
    for sec in ("common", "system"):
        if (sec, None) in after:
            lines.append("  section %s: %d of %d bytes used after the change (was %d)" % (sec, after[(sec, None)][1], after[(sec, None)][0], before.get((sec, None), (0, 0))[1]))
    differing = sum(1 for x, y in zip(region, new) if x != y)
    lines.append("  %d variable(s) changed; %d byte(s) of the %d-byte region differ (header, generation, Adler-32 and the section bytes of the target partition)" % (n_chg, differing, len(region)))
    lines.append("  [I] the bank-flip / generation / Adler rules are from the public apple-nvram crate; that a Recovery selection depends on any variable here is NOT established (docs/research/boot-mode-nvram-evidence.md)")
    return lines


# ---- BootModeProvider plan table (mirror of G7BootModePlan.java; tests/ compares the rendered text byte for byte) --------------------------------------------------------------
# NOTHING here is a confirmed way to select Recovery on a vma2ap guest. recovery/auto are UNSUPPORTED (the missing datum is named); the candidates are public-source guesses for OFFLINE experiments on a copy only.
MODES = ("normal", "recovery", "auto")
MISSING = {
    "recovery": "NVRAM variable (or LocalPolicy/boot-policy field) that makes iBoot of this vma2ap guest pick recoveryOS (rp0=...arm64eBaseSystem.dmg): needs a --nvram-capture log of clone-003 vs a never-Recovery clone, see docs/research/boot-mode-nvram-evidence.md section 6",
    "auto": "rule that decides recovery vs normal for one restore (needs the recovery selector above plus the state to test, e.g. restore finished / volume present)",
}
# name -> (steps [(op, section, name, value|None)], needs_value_for or None, source, caveat)
CANDIDATES = {
    "intel-recovery-boot-mode": ([("set", "system", "recovery-boot-mode", b"unused")], None,
        "https://talk.tidbits.com/t/how-to-reboot-to-recovery-from-the-command-line/10943", "Intel-era macOS only; no evidence it works on Apple silicon/vmapple"),
    "autoboot-off": ([("set", "system", "auto-boot", b"false")], None,
        "https://eclecticlight.co/2024/07/30/nvram-in-apple-silicon-macs/", "documents the variable only; does NOT select recovery, expected to stop booting (effect on this guest unconfirmed)"),
    "boot-volume": (None, "boot-volume",
        "https://asahilinux.org/docs/fw/boot/", "needs the Recovery volume GPT type UUID:partition UUID:volume group UUID of this clone (datum not available offline); value must be given with --candidate-value"),
}


def boot_mode_plan(mode, candidate=None, cvalue=None):
    """Returns (status, steps, lines). status: CONFIRMED-NOOP (normal) | UNSUPPORTED | EXPERIMENTAL-UNCONFIRMED. steps: [(op, section, name, value)]. Lines contain lengths, never values."""
    if mode not in MODES:
        raise ValueError("unknown boot mode '%s'" % mode)
    if mode == "normal":
        if candidate:
            raise ValueError("normal has no candidates")
        return "CONFIRMED-NOOP", [], ["boot-mode plan: mode=normal status=CONFIRMED-NOOP", "  no NVRAM change (steps: 0)"]
    if candidate is None:
        return "UNSUPPORTED", [], ["boot-mode plan: mode=%s status=UNSUPPORTED" % mode, "  steps: 0", "  missing datum: " + MISSING[mode],
                                   "  offline candidates (experiments on a copy only): " + ", ".join(sorted(CANDIDATES)) if mode == "recovery" else "  offline candidates: none"]
    if mode != "recovery" or candidate not in CANDIDATES:
        raise ValueError("no candidate '%s' for mode %s" % (candidate, mode))
    steps, needs, src, caveat = CANDIDATES[candidate]
    if steps is None:
        if cvalue is None:
            raise ValueError("candidate %s needs --candidate-value (%s)" % (candidate, caveat))
        steps = [("set", "system", needs, cvalue.encode("utf-8"))]
    lines = ["boot-mode plan: mode=%s candidate=%s status=EXPERIMENTAL-UNCONFIRMED" % (mode, candidate), "  steps: %d" % len(steps)]
    for i, (op, sec, n, v) in enumerate(steps, 1):
        lines.append("  step %d %s %s/%s%s" % (i, op, sec, n, "" if v is None else " len=%d" % len(v)))
    lines.append("  source: " + src)
    lines.append("  caveat: " + caveat)
    lines.append("  the launcher still REFUSES this mode (G7BootMode.CONFIRMED); this plan is for offline copies")
    return "EXPERIMENTAL-UNCONFIRMED", steps, lines


def diff_report(region, new, start=0xA00000, gap=8, show=16):
    """Exact byte differences between two equal-length regions as ranges (ranges closer than `gap` equal bytes are merged). Offsets: region offset and guest aux offset (start + region offset)."""
    rng = []
    i, n = 0, len(region)
    while i < n:
        if region[i] != new[i]:
            j = i
            last = i
            while j < n and j - last <= gap:
                if region[j] != new[j]:
                    last = j
                j += 1
            rng.append((i, last + 1))
            i = last + 1
        else:
            i += 1
    def hx(b):
        return b[:show].hex() + (".." if len(b) > show else "")
    lines = ["byte diff (%d range(s), %d differing byte(s)); offsets = region +0x.. [guest aux 0x..]" % (len(rng), sum(1 for x, y in zip(region, new) if x != y))]
    for a, b in rng:
        lines.append("  +0x%x..+0x%x [0x%x] %d byte(s) old=%s new=%s" % (a, b, start + a, b - a, hx(region[a:b]), hx(new[a:b])))
    return lines


def parse_spec(s, need_value):
    sec = "system"
    if ":" in s.split("=", 1)[0]:
        sec, s = s.split(":", 1)
    if need_value:
        if "=" not in s:
            raise ValueError("--set needs NAME=VALUE")
        n, v = s.split("=", 1)
        val = bytes.fromhex(v[2:]) if v.startswith("0x") else v.encode("utf-8")
    else:
        n, val = s, None
    if not n or b"=" in n.encode() or "\0" in n:
        raise ValueError("bad variable name")
    if sec not in ("common", "system"):
        raise ValueError("section must be common or system")
    return sec, n.encode("latin-1"), val


def main(argv):
    ap = argparse.ArgumentParser(description="edit NVRAM variables in a COPY of an AUX image")
    ap.add_argument("image")
    ap.add_argument("--out")
    ap.add_argument("--plan", action="store_true", help="print what WOULD change; reads IMAGE only, creates no file")
    ap.add_argument("--hidden", type=lambda x: int(x, 0), default=16384)
    ap.add_argument("--start", type=lambda x: int(x, 0), default=0xA00000)
    ap.add_argument("--end", type=lambda x: int(x, 0), default=0xB00000)
    ap.add_argument("--raw", action="store_true")
    ap.add_argument("--set", action="append", default=[])
    ap.add_argument("--delete", action="append", default=[])
    ap.add_argument("--diff", action="store_true", help="with --plan: also print the exact differing byte ranges")
    ap.add_argument("--boot-mode", choices=MODES, help="expand a BootModeProvider plan into ops (recovery/auto need --candidate: they are UNSUPPORTED otherwise, exit 2)")
    ap.add_argument("--candidate")
    ap.add_argument("--candidate-value")
    a = ap.parse_args(argv)
    if a.diff and not a.plan:
        print("g7-nvram-edit: --diff needs --plan", file=sys.stderr)
        return 1
    bm_lines = []
    ops = []
    if a.boot_mode:
        try:
            status, steps, bm_lines = boot_mode_plan(a.boot_mode, a.candidate, a.candidate_value)
        except ValueError as e:
            print("g7-nvram-edit: %s" % e, file=sys.stderr)
            return 1
        print("\n".join(bm_lines))
        if status == "UNSUPPORTED":
            print("g7-nvram-edit: REFUSED: boot mode %s has no confirmed variable; nothing written" % a.boot_mode, file=sys.stderr)
            return 2
        ops = [(op, sec, n.encode("latin-1"), v) for op, sec, n, v in steps]
        if not ops and not a.set and not a.delete:
            return 0       # normal: nothing to edit
    elif a.candidate or a.candidate_value:
        print("g7-nvram-edit: --candidate needs --boot-mode", file=sys.stderr)
        return 1
    if not a.set and not a.delete and not ops:
        print("g7-nvram-edit: nothing to do (--set / --delete)", file=sys.stderr)
        return 1
    try:
        for s in a.set:
            sec, n, v = parse_spec(s, True)
            ops.append(("set", sec, n, v))
        for s in a.delete:
            sec, n, _ = parse_spec(s, False)
            ops.append(("delete", sec, n, None))
    except ValueError as e:
        print("g7-nvram-edit: %s" % e, file=sys.stderr)
        return 1
    if a.plan == bool(a.out):
        print("g7-nvram-edit: give exactly one of --out OUT (write a copy) or --plan (report only)", file=sys.stderr)
        return 1
    try:
        if a.out and os.path.lexists(a.out):
            print("g7-nvram-edit: --out already exists, refusing to overwrite", file=sys.stderr)
            return 1
        fo = 0 if a.raw else a.hidden + a.start
        with open(a.image, "rb") as f:
            f.seek(fo)
            region = f.read(a.end - a.start)
    except OSError as e:
        print("g7-nvram-edit: %s" % e, file=sys.stderr)
        return 1
    try:
        new, info = edit_region(region, ops)
    except ValueError as e:
        print("g7-nvram-edit: REFUSED: %s" % e, file=sys.stderr)
        return 2
    if a.plan:
        print("\n".join(plan_report(region, ops, new, info)))
        if a.diff:
            print("\n".join(diff_report(region, new, a.start)))
        return 0
    try:
        fd = os.open(a.out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o644)
        with os.fdopen(fd, "wb") as o, open(a.image, "rb") as src:
            shutil.copyfileobj(src, o, 1 << 20)
            o.seek(fo)
            o.write(new)
    except OSError as e:
        print("g7-nvram-edit: %s" % e, file=sys.stderr)
        return 1
    print("g7-nvram-edit: wrote %s (copy of %s; image unchanged): partition 0x%x -> 0x%x generation %d%s" % (a.out, a.image, info["from_offset"], info["to_offset"], info["generation"], " (in place)" if info["in_place"] else " (bank flip)"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
