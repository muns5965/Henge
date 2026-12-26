"""tools/wb-origin-read.py: every reading rule on lines in the format of devices/pvg_wshadow.h (v() / o() below follow its printf strings). Run: python3 tests/test_wb_origin_read.py"""
import importlib.util, io, os, sys, tempfile, contextlib
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sp = importlib.util.spec_from_file_location('w', os.path.join(R, 'tools/wb-origin-read.py')); W = importlib.util.module_from_spec(sp); sp.loader.exec_module(W)
bad = 0
def ck(c, m):
    global bad; print(('PASS ' if c else 'FAIL ') + m); bad += not c
def v(n=1, writer='sync_to_guest', page=0xab8e0000, nd=100, ctx=0, pend=0): return '[x] g7-wshadow-violation: n=%d kind=write_after_release_no_reregistration t=+74.365s after_release_ms=10148.0 gpa=0x%x len=16384 ref=0 in_flight=0 ctx=%d rec=9 writer=%s w_task=2 w_ref=273 w_kind=buffer page=0x%x probe=1 pending=%d ndiff=%d cur_head=-' % (n, page, ctx, writer, page, pend, nd)
def o(n=1, cls='revert', gen=7, up=0xab8e0000, wb=0xab8e0000, mv=0, ra=1, gap=-9000.0, gw=0): return '[x] g7-wshadow-origin: n=%d cls=%s w_task=2 w_ref=273 obj_gen=%d recreated=0 root_pfn=0x380a8 va=0xcc0000 up_n=1 up_gpa=0x%x wb_gpa=0x%x page_moved=%d released_after_upload=%d up_age_ms=19000.0 up_minus_release_ms=%.3f gpu_wr=%d up_mono_ms=1.0 up_hash=00 cur_hash=11 src_hash=00' % (n, cls, gen, up, wb, mv, ra, gap, gw)
def s(war=1, grp=None, extra='', mw=0): return 'g7-wshadow: t=+80.0s final=1 writes=5 write_after_release=%d write_after_release_groups=%d release_nodesc=0 evicted_unflagged=0 hits_rec_lost=0 %s war_by_writer=untagged:0,sync_to_guest:%d,mapped_wb:%d,ring:0' % (war, war if grp is None else grp, extra, war - mw, mw)
def t(**k): d = dict(up_pages=9, up_ms=1.0, wb_pages=5, wb_ms=1.0, no_upload=0, same=1, host_new=1, guest_same=0, revert=1, revert_without_gpu_write=1, both=0, unmapped_at_upload=0, page_moved=0, cur_unreadable=0, no_mem=0, lines=1, lines_dropped=0); d.update(k); return '[+1 ms] g7-wb-origin: ' + ' '.join('%s=%s' % x for x in d.items())
def run(cb, lg=None):
    fs = []
    for x in (cb, lg):
        if x is None: continue
        f = tempfile.NamedTemporaryFile('w', delete=False, suffix='.txt', encoding='utf-8'); f.write('\n'.join(x)); f.close(); fs.append(f.name)
    b = io.StringIO()
    with contextlib.redirect_stdout(b): rc = W.main(fs)
    for f in fs: os.unlink(f)
    return rc, b.getvalue()
def code(vl, ol): return W.judge(W.kv(vl, 'g7-wshadow-violation: '), W.kv(ol, 'g7-wshadow-origin: ') if ol else None, 50.0)[0]
ck(code(v(), o()) == 'STALE-STRONG', 'the full combination (revert, no GPU write, released after upload, same page, ndiff > 0)')
for k, a, b in (('a recorded GPU write', v(), o(gw=3)), ('page moved', v(), o(up=0x1000000, mv=1)), ('order undecided (20 ms apart)', v(), o(gap=-20.0)), ('host probe saw no difference', v(nd=0), o()), ('release before the upload', v(), o(ra=0, gap=500.0))): ck(code(a, b) == 'STALE', 'revert but ' + k + ': weaker class')
ck(code(v(), o(cls='same', ra=0, gap=500.0)) == 'REUSE', 'same + released before the upload + same page = reuse evidence')
ck(code(v(), o(cls='same', ra=0, gap=500.0, up=0x1000000, mv=1)) == 'NO-CHANGE', 'released_after_upload=0 with page_moved=1 is NOT reuse evidence')
ck(code(v(), o(cls='same', ra=0, gap=5.0)) == 'NO-CHANGE', 'released_after_upload=0 but 5 ms apart is NOT reuse evidence')
ck(code(v(), o(cls='unmapped_at_upload', up=0, ra=0, gap=500.0)) == 'CHECK', 'unmapped_at_upload: page_moved=0 proves nothing')
ck(code(v(), o(cls='no_upload', up=0, ra=-1)) == 'UNDECIDED' and code(v(), o(cls='host_new', gw=1)) == 'HOST-NEW' and code(v(), o(cls='both')) == 'BOTH' and code(v(), o(cls='guest_same')) == 'NO-CHANGE', 'no_upload / host_new / both / guest_same')
ck(code(v(writer='mapped_wb', ctx=1), None) == 'GPU-021' and code(v(), None) == 'NO-ORIGIN' and code(v(writer='stamp'), None) == 'OTHER-PATH', 'mapped surface = its own path; a missing origin is a fault only for task-object writers')
rc, x = run([s(war=0)], [t()]); ck(rc == 0 and '출처 줄이 없는 것은 정상' in x and '누락 징후 없음' in x, 'no violation at all: a valid run without any origin line')
rc, x = run(['nothing'], [t()]); ck(rc == 2 and '무효' in x, 'no ledger summary: not readable')
rc, x = run([s(), v(), o()]); ck(rc == 0 and '합계가 없음' in x, 'no lagfx log: said, not hidden')
rc, x = run([s(war=40, grp=40), v(), o(), 'g7-wshadow-truncated: line budget'], [t(no_mem=2, cur_unreadable=3, lines_dropped=4)]); ck(all(k in x for k in ('no_mem=2', 'cur_unreadable=3', 'lines_dropped=4', '전부가 아님', 'truncated')), 'every loss counter is reported')
rc, x = run([s(war=3, mw=1), v(1), o(1), v(2), o(2, gen=8), v(3, writer='mapped_wb', ctx=1)], [t()]); ck('객체 세대가 여러 개(7, 8)' in x and 'GPU-021(매핑된 표면): 상세 1건, 전체 집계 mapped_wb=1' in x and 'STALE-STRONG=2' in x, 'generations of one ref are not merged; the two paths are summed apart')
src = open(os.path.join(R, 'devices/pvg_wshadow.h'), encoding='utf-8').read()
ck(all(f + '=' in src for f in 'cls up_gpa wb_gpa page_moved released_after_upload up_minus_release_ms gpu_wr obj_gen ndiff pending write_after_release_groups evicted_unflagged hits_rec_lost war_by_writer'.split()) and 'define HV_WS_VIOL %du' % W.VIOL_MAX in src, 'the field names and the record limit are those of the C source')
print('ALL PASS' if not bad else 'FAILED %d' % bad); sys.exit(bad != 0)
