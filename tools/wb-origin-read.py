#!/usr/bin/env python3
"""Reads the write-after-release records of a device run (BOOT-005, GPU-021) and applies the reading rules, so that no single field is taken as a proof.
Usage: tools/wb-origin-read.py <g7_cboot log> [<g7_lagfx log>] [--near-ms 50]        exit 0 = readable run, 2 = the diagnostics were not on / not readable
Rules (docs/research/wb-origin-reading.md):
 - write_after_release is an observation, not an error. Without any record the missing g7-wshadow-origin line is normal: the run is judged by the totals (g7-wshadow, g7-wb-origin).
 - "same page read again after the release" needs ALL of: a valid upload page (up_gpa != 0, cls not no_upload / unmapped_at_upload), up_gpa = the written page, page_moved=0, released_after_upload=0.
 - upload and release closer than --near-ms: the order is NOT decided (library 827461e stamps the START of the object's upload on all its pages; later ones stamp each page, but reads still take time).
 - task-object writes (sync_to_guest, task_write: BOOT-005) and mapped-surface writes (mapped_wb: GPU-021) are separate paths; one says nothing about the other."""
import re, sys, collections
KV = re.compile(r'([A-Za-z_][A-Za-z0-9_]*)=("[^"]*"|\S+)')
def kv(line, tag): return dict(KV.findall(line[line.index(tag) + len(tag):]))
def num(d, k, dflt=None):
    v = d.get(k)
    if v is None: return dflt
    try: return int(v, 16) if v.lower().startswith('0x') else float(v) if '.' in v else int(v)
    except ValueError: return dflt
def lines(p):
    with open(p, 'rb') as f: return f.read().decode('utf-8', 'replace').split('\n')
def last(ls, tag):
    r = None
    for l in ls:
        if tag in l: r = l
    return kv(r, tag) if r else None
VIOL_MAX = 32   # devices/pvg_wshadow.h HV_WS_VIOL
def judge(v, o, near):
    """(code, text) of one record"""
    w = v.get('writer', '?')
    if w == 'mapped_wb' or num(v, 'ctx', 0): return 'GPU-021', '매핑된 표면 쓰기(별도 경로): 진행 중=%s' % v.get('in_flight', '?')
    if not o:
        if w in ('sync_to_guest', 'task_write'): return 'NO-ORIGIN', '출처 기록이 있어야 하는 경로인데 없음 → 계측 누락 조사'
        return 'OTHER-PATH', '출처 계측 대상이 아닌 쓰기 경로(writer=%s)' % w
    cls = o.get('cls', '?')
    if cls == 'no_upload': return 'UNDECIDED', '업로드 기록 없음 → 판정 유보'
    if cls == 'unmapped_at_upload': return 'CHECK', '업로드 때 페이지를 읽지 못함(page_moved는 의미 없음) → 별도 조사'
    up, wb, page = num(o, 'up_gpa', 0), num(o, 'wb_gpa', 0), num(v, 'page', num(v, 'gpa', 0))
    ra, mv, gap = num(o, 'released_after_upload', -1), num(o, 'page_moved', 0), num(o, 'up_minus_release_ms', 0.0)
    valid = bool(up) and bool(wb) and (wb & ~0x3fff) == (page & ~0x3fff)
    same_page = valid and not mv and (up & ~0x3fff) == (wb & ~0x3fff)
    order = 'unknown' if ra == -1 else 'near' if abs(gap) <= near else 'upload_after_release' if ra == 0 else 'upload_before_release'
    ot = {'unknown': '선후 비교 불가', 'near': '해제와 업로드가 %.1f ms 차이라 선후 미확정' % abs(gap), 'upload_after_release': '해제 뒤 업로드', 'upload_before_release': '업로드 뒤 해제'}[order]
    pt = '같은 물리 페이지' if same_page else '물리 페이지가 다름' if valid else '물리주소 확인 불가'
    gw = num(o, 'gpu_wr', -1); nd = num(v, 'ndiff', 0) if num(v, 'probe', 0) else None
    tail = '%s, %s, 기록된 GPU 쓰기 %s, 다른 바이트 %s' % (ot, pt, gw, '미측정' if nd is None else nd)
    if cls in ('same', 'guest_same'):
        if order == 'upload_after_release' and same_page: return 'REUSE', '내용 변화 없음 + 정상 재사용 정황: ' + tail
        return 'NO-CHANGE', '이 시점에 바뀐 내용 없음: ' + tail
    if cls == 'revert':
        if gw == 0 and same_page and order == 'upload_before_release' and nd: return 'STALE-STRONG', '낡은 사본이 게스트의 새 내용을 되돌리는 유형(손상 확정 아님): ' + tail
        return 'STALE', '과거 업로드 내용으로 되돌림(일부 조건 불충족): ' + tail
    if cls == 'both': return 'BOTH', '게스트·호스트 양쪽 변경: ' + tail
    if cls == 'host_new': return 'HOST-NEW', '호스트 쪽만 변경(일반 GPU 결과일 수 있음): ' + tail
    return 'UNDECIDED', '알 수 없는 유형 %s' % cls
def main(a):
    near = 50.0
    if '--near-ms' in a: i = a.index('--near-ms'); near = float(a[i + 1]); del a[i:i + 2]
    if not a or a[0] in ('-h', '--help'): print(__doc__); return 2
    cb = lines(a[0]); lg = lines(a[1]) if len(a) > 1 else []
    ws, wo = last(cb, 'g7-wshadow: '), last(lg, 'g7-wb-origin: ') or last(cb, 'g7-wb-origin: ')
    V = {num(d, 'n'): d for d in (kv(l, 'g7-wshadow-violation: ') for l in cb if 'g7-wshadow-violation: ' in l)}
    O = {num(d, 'n'): d for d in (kv(l, 'g7-wshadow-origin: ') for l in cb if 'g7-wshadow-origin: ' in l)}
    print('== 1. 계측 상태')
    if not ws: print('무효: g7-wshadow 요약 줄이 없음 → 쓰기 섀도가 켜지지 않았거나 로그가 잘림'); return 2
    war = num(ws, 'write_after_release', 0); grp = num(ws, 'write_after_release_groups', war)
    print('해제 후 쓰기 %s건(묶음 %s), 상세 기록 %d건, 출처 기록 %d건, 최종 요약 %s' % (war, grp, len(V), len(O), '있음' if num(ws, 'final', 0) else '없음(중간 요약까지만)'))
    warn = []
    if not wo: warn.append('g7-wb-origin 합계가 없음 → lagfx 로그 누락, 또는 출처 계측이 없는 APK' + ('' if lg else ' (lagfx 로그를 함께 주지 않음)'))
    else:
        print('되쓰기 페이지 %s: ' % wo.get('wb_pages') + ', '.join('%s=%s' % (k, wo.get(k)) for k in ('same', 'host_new', 'guest_same', 'revert', 'revert_without_gpu_write', 'both', 'unmapped_at_upload', 'no_upload', 'page_moved')))
        print('계측 비용: 업로드 %s ms, 되쓰기 %s ms' % (wo.get('up_ms'), wo.get('wb_ms')))
        for k, t in (('no_mem', '메모리 부족으로 기록하지 못한 업로드'), ('cur_unreadable', '쓰기 직전 내용을 읽지 못한 페이지'), ('lines_dropped', '상세 줄 한도(128) 초과로 생략된 페이지')):
            if num(wo, k, 0): warn.append('%s %s=%s' % (t, k, wo[k]))
        if num(wo, 'up_pages', 0) == 0: warn.append('업로드 기록이 0쪽 → 판독 불가')
    if len(V) >= VIOL_MAX or (grp or 0) > len(V): warn.append('위반 상세 기록이 전부가 아님(한도 %d, 묶음 %s, 기록 %d)' % (VIOL_MAX, grp, len(V)))
    if any('g7-wshadow-truncated' in l for l in cb): warn.append('쓰기 섀도 줄 한도에 도달(g7-wshadow-truncated)')
    for k, t in (('evicted_unflagged', '해제 페이지 목록에서 밀려난 페이지'), ('release_nodesc', '페이지 목록을 읽지 못한 해제'), ('hits_rec_lost', '해제 기록이 덮인 위반')):
        if num(ws, k, 0): warn.append('%s %s=%s' % (t, k, ws[k]))
    pend = [n for n, d in V.items() if num(d, 'pending', 0)]
    if pend: warn.append('비교가 끝나지 않은 기록: n=%s' % pend)
    for x in warn: print('주의: ' + x)
    if not warn: print('누락 징후 없음')
    print('== 2. 기록별 판독')
    if not V: print('해제 후 쓰기 기록 없음 → 출처 줄이 없는 것은 정상. 합계의 revert·both로 판단' if not war else '해제 후 쓰기는 있으나 상세 줄이 없음 → 로그 잘림 확인')
    C = collections.Counter(); gens = collections.defaultdict(set)
    for n in sorted(V, key=lambda x: (x is None, x)):
        v, o = V[n], O.get(n); code, txt = judge(v, o, near); C[code] += 1
        if o: gens[(v.get('w_task'), v.get('w_ref'))].add(o.get('obj_gen'))
        print('n=%s t=%s %s task=%s ref=%s gen=%s page=%s [%s] %s' % (n, v.get('t'), v.get('writer'), v.get('w_task'), v.get('w_ref'), o.get('obj_gen') if o else '-', v.get('page', v.get('gpa')), code, txt))
    orphan = [n for n in O if n not in V]
    if orphan: print('주의: 위반 줄 없이 출처 줄만 있음 n=%s' % orphan)
    for (t, r), g in sorted(gens.items()):
        if len(g) > 1: print('주의: task=%s ref=%s 는 객체 세대가 여러 개(%s) → 같은 객체로 묶지 말 것' % (t, r, ', '.join(sorted(map(str, g)))))
    print('== 3. 경로별 요약')
    print('BOOT-005(버퍼·텍스처 동기화): ' + (', '.join('%s=%d' % (k, C[k]) for k in ('STALE-STRONG', 'STALE', 'BOTH', 'HOST-NEW', 'NO-CHANGE', 'REUSE', 'CHECK', 'UNDECIDED', 'NO-ORIGIN') if C[k]) or '해당 기록 없음'))
    mw = re.search(r'war_by_writer=\S*?mapped_wb:(\d+)', next((l for l in reversed(cb) if 'g7-wshadow: ' in l), ''))
    print('GPU-021(매핑된 표면): 상세 %d건, 전체 집계 mapped_wb=%s' % (C['GPU-021'], mw.group(1) if mw else '?'))
    if C['OTHER-PATH']: print('그 밖의 쓰기 경로: %d건' % C['OTHER-PATH'])
    print('한쪽 결과로 다른 쪽을 판단하지 말 것. 어떤 유형도 WindowServer 충돌의 원인을 단독으로 증명하지 않음.')
    return 0
if __name__ == '__main__': sys.exit(main(sys.argv[1:]))
