#!/bin/bash
# Prints all 42 technical tasks (number, name, status) from docs/research/report-format-and-master-list.md and the counts per status class,
# so a report never has to be typed by hand. Usage: tools/report-status.sh
set -u
cd "$(dirname "$0")/.."
F=docs/research/report-format-and-master-list.md
python3 - "$F" <<'PY'
import re, sys, collections
rows = []
for ln in open(sys.argv[1], encoding="utf-8"):
    m = re.match(r"^\|\s*(\d+)\s*\|\s*(.*?)\s*\|\s*(.*?)\s*\|", ln)
    if m and 1 <= int(m.group(1)) <= 42 and not any(r[0] == int(m.group(1)) for r in rows): rows.append((int(m.group(1)), m.group(2), m.group(3)))
def cls(s):
    if s.startswith("완료"): return "완료"
    if s.startswith("검증 대기") or s.startswith("구현 완료"): return "검증 대기"
    if s.startswith("부분"): return "부분 구현"
    if s.startswith("분석"): return "분석 중"
    if s.startswith("미착수"): return "미착수"
    return "기타"
c = collections.Counter()
for n, name, st in rows:
    k = cls(st); c[k] += 1
    print(f"#{n:<2} [{k}] {name} — {st[:70]}")
print()
print("합계 %d건: " % len(rows) + ", ".join(f"{k} {v}" for k, v in sorted(c.items())))
txt = open(sys.argv[1], encoding="utf-8").read()
m = re.search(r"기술 과제 집계.*?최종 완료 (\d+).*?검증 대기 (\d+).*?부분 구현 (\d+).*?분석 중 (\d+)", txt)
if m:
    want = dict(zip(["완료", "검증 대기", "부분 구현", "분석 중"], map(int, m.groups())))
    got = {k: c.get(k, 0) for k in want}
    if want != got: print("경고: 집계 줄과 표 행이 다릅니다 — 줄 %s / 행 %s" % (want, got)); sys.exit(1)
    print("집계 줄과 표 행 일치")
if len(rows) != 42: print("경고: 42건이 아님 — 표 형식을 확인하세요"); sys.exit(1)
PY
