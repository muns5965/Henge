#!/usr/bin/env python3
"""Render docs/research/issue-register.md from docs/research/issues.json and docs/research/open-items-register.md (legacy rows imported as OIR-n).
Usage: python3 tools/render-issue-register.py   (writes the .md; prints the counts). Run after every change of issues.json."""
import json, re, sys, collections, os
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
d = json.load(open(os.path.join(root, 'docs/research/issues.json'), encoding='utf-8'))
iss = d['issues']
STATES = ['미판정', '미착수', '분석중', '개발중', '검증대기', '부분해결', '보류', '완료', '재발']
ICON = {'미판정': '⚪', '미착수': '🔴', '분석중': '🔵', '개발중': '🟡', '검증대기': '🟠', '부분해결': '🟣', '보류': '⚫', '완료': '🟢', '재발': '🔄'}
def legacy_state(s):
    s = s.lower()
    return '미판정'   # strings are NEVER turned into 완료 automatically (review 482bd8dc); a human sets state in issues.json 'legacy'
    if '보류' in s: return '보류'
    if '부분' in s or 'partial' in s: return '부분해결'
    if 'host verified' in s or '검증' in s and '대기' in s: return '검증대기'
    if '진단' in s or '결정 대기' in s: return '분석중'
    if 'not started' in s or 'not run' in s or 'missing' in s or 'open' in s or '미해결' in s or '미착수' in s: return '미착수'
    return '미판정'   # never decided by string matching: needs a manual judgement
leg = []
p = os.path.join(root, 'docs/research/open-items-register.md')
for l in open(p, encoding='utf-8').read().split('\n'):
    if re.match(r'\| *\d+ \|', l):
        c = [x.strip() for x in l.strip('|').split('|')]
        lid = 'OIR-%s' % c[0]; ov = d.get('legacy', {}).get(lid, {}); leg.append({'id': lid, 'title': c[1], 'raw': c[5] if len(c) > 5 else '', 'state': ov.get('state', '미판정'), 'into': ov.get('into', ''), 'note': ov.get('note', '')})
uleg = [l for l in leg if not l['into']]   # a legacy row linked to a curated item is that item (no double count; fixed after review dc5cc036)
cnt = collections.Counter(i['state'] for i in iss); lcnt = collections.Counter(l['state'] for l in uleg)
out = ['# 미결 사항 관리대장 (issue register)', '',
 '이 파일은 `tools/render-issue-register.py`가 `docs/research/issues.json`(원본)과 `open-items-register.md`(기존 행, OIR-n으로 가져옴)에서 만든다. **직접 고치지 말고 issues.json을 고친 뒤 다시 만든다.** `followup-ledger.md`는 작업 이력으로 유지한다.',
 '', '규칙: 문서 작성만으로 완료 처리하지 않는다. 구현·호스트·CI·APK·기기 검증을 따로 적는다. 현재 상태는 항상 최신으로 갱신하고, 지난 해결 시도는 각 항목의 이력에 남긴다. 작업 시작 전 이 장부를 읽고, 끝날 때 갱신한다. 담당: 에이전트를 실행하고 있지 않으므로 모두 총괄(단일).', '',
 '## 집계', '', '| 상태 | 정리된 항목(issues.json) | 기존 행 중 별도 항목으로 남는 것(OIR) | 합계(중복 제거) |', '|---|---|---|---|']
for s in STATES: out.append('| %s %s | %d | %d | %d |' % (ICON[s], s, cnt[s], lcnt[s], cnt[s] + lcnt[s]))
out.append('| 합계 | %d | %d | %d |' % (len(iss), sum(lcnt.values()), len(iss) + sum(lcnt.values()))); out.append('')
out.append('기존 OIR %d행 중 %d행은 정리된 항목에 대응(중복 제거), %d행은 아직 사람이 판정하지 않아 미판정으로 남는다.' % (len(leg), sum(1 for l in leg if l['into']), sum(1 for l in leg if not l['into']))); out.append('')
out += ['기존 행은 문자열로 상태를 추정하지 않는다. 사람이 판정한 것만 상태를 가지고, 나머지는 미판정(⚪)이다.', '', '## 정리된 항목', '',
 '| ID | 문제 | 상태 | 우선 | 담당 | 구현 | 호스트 | CI | APK | 기기 | 다음 작업 |', '|---|---|---|---|---|---|---|---|---|---|---|']
order = {'P0': 0, 'P1': 1, 'P2': 2, 'P3': 3}
for i in sorted(iss, key=lambda x: (order.get(x['pri'], 9), x['id'])):
    out.append('| %s | %s | %s %s | %s | %s | %s | %s | %s | %s | %s | %s |' % (i['id'], i['title'], ICON[i['state']], i['state'], i['pri'], i['owner'], i['impl'], i['host'], i['ci'], i['apk'], i['device'], i['next']))
out += ['', '## 항목별 상세', '']
for i in iss:
    out += ['### %s — %s' % (i['id'], i['title']), '', '| 항목 | 내용 |', '|---|---|']
    for k, n in [('state', '진행 상태'), ('pri', '우선순위'), ('cond', '발생 조건'), ('symptom', '증상'), ('confirmed', '확정된 것'), ('suspect', '추정 원인'), ('prereq', '선행 작업'), ('next', '다음 작업'), ('done', '완료 기준')]:
        out.append('| %s | %s |' % (n, i[k]))
    out.append('')
    if i['attempts']:
        out += ['해결 시도 이력', '', '| 차수 | 시도 | 결과 | 후속 판단 |', '|---|---|---|---|'] + ['| %s |' % ' | '.join(a) for a in i['attempts']] + ['']
out += ['## 기존 행 (open-items-register.md 가져옴)', '', '| ID | 항목 | 현재 판정 | 대응 항목 | 원문 상태 / 비고 |', '|---|---|---|---|---|']
for l in leg: out.append('| %s | %s | %s %s | %s | %s %s |' % (l['id'], l['title'], ICON[l['state']], l['state'], l['into'] or '-', l['raw'][:80], l['note']))
open(os.path.join(root, 'docs/research/issue-register.md'), 'w', encoding='utf-8').write('\n'.join(out) + '\n')
print('issues', len(iss), dict(cnt)); print('legacy', len(leg), dict(lcnt))
