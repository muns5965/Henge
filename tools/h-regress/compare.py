#!/usr/bin/env python3
"""Compare two meson testlog.json files by test NAME (':' in names is already replaced by '_' by meson).
usage: compare.py <current testlog.json> <baseline testlog.json> -> markdown table summary on stdout, exit 1 if there are new failures."""
import json, sys, collections
def load(p):
    r = {}
    for line in open(p, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line.startswith("{"): continue
        try: d = json.loads(line)
        except Exception: continue
        r[d["name"]] = d["result"]
    return r
BAD = {"FAIL", "TIMEOUT", "ERROR", "UNEXPECTEDPASS"}
cur, base = load(sys.argv[1]), load(sys.argv[2])
def cnt(m): return dict(collections.Counter(m.values()))
print("| set | tests | by result |\n|---|---|---|")
print("| current | %d | %s |" % (len(cur), cnt(cur)))
print("| baseline | %d | %s |" % (len(base), cnt(base)))
new_fail  = sorted(n for n in cur if n in base and cur[n] in BAD and base[n] not in BAD)
fixed     = sorted(n for n in cur if n in base and base[n] in BAD and cur[n] not in BAD)
still_bad = sorted(n for n in cur if n in base and cur[n] in BAD and base[n] in BAD)
new_tests = sorted(n for n in cur if n not in base)
new_bad   = [n for n in new_tests if cur[n] in BAD]
base_only = sorted(n for n in base if n not in cur)
skip_chg  = sorted(n for n in cur if n in base and (cur[n] == "SKIP") != (base[n] == "SKIP") and n not in new_fail and n not in fixed)
print("\n| category | count |\n|---|---|")
for k, v in (("new failures (pass in baseline, bad now)", new_fail), ("fixed (bad in baseline, ok now)", fixed),
             ("bad in both", still_bad), ("tests only in current", new_tests), ("  of which bad", new_bad),
             ("baseline-only (missing now)", base_only), ("SKIP status changed", skip_chg)):
    print("| %s | %d |" % (k, len(v)))
def lst(t, names, show):
    if names:
        print("\n### %s" % t)
        for n in names: print("- `%s`: %s" % (n, show(n)))
lst("NEW FAILURES", new_fail, lambda n: "%s -> %s" % (base[n], cur[n]))
lst("FIXED", fixed, lambda n: "%s -> %s" % (base[n], cur[n]))
lst("BAD IN BOTH", still_bad, lambda n: "%s / %s" % (base[n], cur[n]))
lst("NEW TESTS THAT ARE BAD", new_bad, lambda n: cur[n])
lst("BASELINE-ONLY", base_only, lambda n: base[n])
lst("SKIP CHANGED", skip_chg, lambda n: "%s -> %s" % (base[n], cur[n]))
print("\nnew tests (all): %s" % (", ".join(new_tests) if len(new_tests) < 60 else "%d tests" % len(new_tests)))
sys.exit(1 if (new_fail or new_bad) else 0)
