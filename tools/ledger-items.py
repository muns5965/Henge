#!/usr/bin/env python3
"""Item-level scan of docs/research/followup-ledger.md (stdlib only).
Units: every '## ' section AND every numbered item ('123. ' or '123) ' at line start, or '**123' forms) inside it.
Prints counts and writes a table of units that contain open-item marker words. A marker hit is a CANDIDATE only."""
import re, sys
src = sys.argv[1] if len(sys.argv) > 1 else 'docs/research/followup-ledger.md'
out = sys.argv[2] if len(sys.argv) > 2 else 'docs/research/ledger-item-index.md'
L = open(src, encoding='utf-8').read().split('\n')
head = re.compile(r'^## (.*)')
item = re.compile(r'^\s{0,3}(?:[-*]\s+)?(?:\*\*)?(L?\d{1,3})[.)]\s')
units = []   # (line, kind, id, title, text)
cur = None; sec = ''
for i, l in enumerate(L, 1):
    m = head.match(l)
    if m:
        if cur: units.append(cur)
        sec = m.group(1)[:80]
        cur = [i, 'section', '', sec, [l]]
        continue
    n = item.match(l)
    if n:
        if cur: units.append(cur)
        cur = [i, 'item', n.group(1), (sec + ' / ' + l.strip())[:140], [l]]
        continue
    if cur: cur[4].append(l)
if cur: units.append(cur)
pat = {'미구현': r'미구현|not implemented|unimplemented', '미연결': r'미연결|not wired|no caller|호출자 0|0 callers', '보류': r'보류|deferred|on hold|held back',
       '결정 필요': r'결정 필요|미결정|undecided|decision needed|결정 대기', '후속': r'후속 (검토|과제|확인)|follow-?up item|TODO|next step', '임시 안전조치': r'임시 안전조치|temporary safeguard',
       '미확인': r'미확인|unverified|not verified',
       '미착수·미해결·미지원·미평가·미대조': r'미착수|미해결|미지원|미평가|미대조|미검증|미시험'}
rows = []
for ln, kind, uid, title, body in units:
    t = '\n'.join(body); hit = [k for k, p in pat.items() if re.search(p, t, re.I)]
    if hit: rows.append((ln, kind, uid, len(body), hit, re.sub('|'.join(['G7'+'Exec\\w*','libg7'+'runner','G7'+'Isolation']),'(launcher)',title.replace('|', '/'))))
ns = sum(1 for u in units if u[1] == 'section'); ni = sum(1 for u in units if u[1] == 'item')
nrs = sum(1 for r in rows if r[1] == 'section'); nri = sum(1 for r in rows if r[1] == 'item')
with open(out, 'w', encoding='utf-8') as f:
    f.write('# Ledger item index (tools/ledger-items.py)\n\n')
    f.write(f'Units: {ns} sections + {ni} numbered items. With at least one marker word: {nrs} sections, {nri} items. A hit is a CANDIDATE (resolved and open mixed); a unit with no marker word may still hold an open item.\n\n')
    f.write('| line | kind | no. | lines | markers | where |\n|---|---|---|---|---|---|\n')
    for ln, kind, uid, n, h, t in rows: f.write(f'| {ln} | {kind} | {uid} | {n} | {", ".join(h)} | {t} |\n')
print(f'sections {ns}, numbered items {ni}; with markers: sections {nrs}, items {nri}; written {out}')
