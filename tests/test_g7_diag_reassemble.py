#!/usr/bin/env python3
"""Unit test of tools/g7-diag-reassemble.py on SYNTHETIC log text (an independent Python escaper stands in for the C exporter; the C output is cross-checked by tools/g7-bootenv-test.sh).
Run: python3 -I tests/test_g7_diag_reassemble.py"""
import hashlib, importlib.util, io, json, os, shutil, subprocess, sys, tempfile, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'tools', 'g7-diag-reassemble.py')
spec = importlib.util.spec_from_file_location('reasm', TOOL)
R = importlib.util.module_from_spec(spec)
spec.loader.exec_module(R)
P = 'g7-bootenv: '


def esc(b, line=None, off=0):
    o = []
    for i, c in enumerate(b):
        if c == 0x5c: o.append('\\\\')
        elif c < 0x20 or c >= 0x7f or (c == 0x3a and (off + i) >= 10 and (line or b)[off + i - 10:off + i] == b'g7-bootenv'): o.append('\\x%02x' % c)
        else: o.append(chr(c))
    return ''.join(o)


def quote(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def export(short, data, complete='yes', sha=None, drop=(), size=None, fnl=None, extra=None):
    """The lines the C exporter would write for a whole file (independent re-implementation of the documented format)."""
    out = []
    lines = data.split(b'\n')
    final_nl = data.endswith(b'\n')
    if final_nl: lines = lines[:-1]
    parts_total = 0
    emitted = 0
    for n, ln in enumerate(lines, 1):
        np_ = max(1, (len(ln) + 359) // 360)
        for p in range(np_):
            parts_total += 1
            if (n, p + 1) in drop: continue
            chunk = esc(ln[p * 360:(p + 1) * 360], ln, p * 360)
            mid = ' part=%d/%d' % (p + 1, np_) if np_ > 1 else ''
            out.append('%sdata-diag-text file=%s n=%d%s :: %s' % (P, quote(short), n, mid, chunk))
        emitted += len(ln) + (1 if (n < len(lines) or final_nl) else 0)
    out.append('%sdata-diag-textsum file=%s path=%s size=%d bytes_emitted=%d lines=%d complete=%s sha256=%s parts_total=%d final_newline=%s' % (
        P, quote(short), quote('/private/var/log/' + short), len(data) if size is None else size, emitted, len(lines), complete, sha or hashlib.sha256(data).hexdigest(), parts_total,
        fnl or ('yes' if final_nl else 'no')))
    return out


def rd(p):
    with open(p, 'rb') as f:
        return f.read()


def wr(p, t):
    with open(p, 'w') as f:
        f.write(t)


def run(lines, junk=True):
    text = '\n'.join((['[boot] start', 'g7-bootenv: end lines=1'] if junk else []) + lines + (['tail noise'] if junk else [])) + '\n'
    recs, st = R.parse_log(text.encode('latin-1'))
    d = tempfile.mkdtemp(prefix='agentAS-ut-')
    msgs = []
    try:
        res = R.process(recs, d, out=msgs.append)
        files = {n: rd(os.path.join(d, n)) for n in os.listdir(d)}
    finally:
        shutil.rmtree(d)
    return res, files, msgs


class T(unittest.TestCase):
    def test_roundtrip_hard_bytes(self):
        data = b'plain\n' + bytes(range(256)) * 5 + b'\r\n\\x41 g7-bootenv: fake\n\n\nlast'
        res, files, msgs = run(export('a.log', data))
        self.assertEqual(res[0]['status'], 'PASS', msgs)
        self.assertEqual(files['a.log'], data)

    def test_boundaries_and_split_prefix(self):
        for n in (0, 1, 359, 360, 361, 719, 720, 721, 1080, 40000):
            data = (b'x' * n + b'\n') * 2 + b'g7-bootenv' + b'a' * 0
            res, files, msgs = run(export('b%d.log' % n, data))
            self.assertEqual(res[0]['status'], 'PASS', (n, msgs))
            self.assertEqual(files['b%d.log' % n], data)
        data = b'a' * 350 + b'g7-bootenv: fake line\n'    # ':' is the first byte of part 2
        ex = export('s.log', data)
        self.assertTrue(any(':: \\x3a fake line' in l for l in ex), ex)
        self.assertTrue(all(P not in l[len(P):] for l in ex))
        res, files, msgs = run(ex)
        self.assertEqual(files['s.log'], data)

    def test_no_trailing_newline_and_empty(self):
        for data in (b'alpha\nbeta', b'\n\n', b'a\n\n\nb\n\n', b'\n', b'x'):
            res, files, msgs = run(export('e.log', data))
            self.assertEqual(res[0]['status'], 'PASS', (data, msgs)); self.assertEqual(files['e.log'], data)

    def test_detects_damage(self):
        data = b'one\ntwo\n' + b'z' * 1000 + b'\nend\n'
        res, _, msgs = run(export('d.log', data, drop={(3, 2)}))
        self.assertEqual(res[0]['status'], 'FAIL'); self.assertIn('missing', ' '.join(msgs))
        res, _, msgs = run(export('d.log', data, sha='0' * 64)); self.assertEqual(res[0]['status'], 'FAIL'); self.assertIn('sha256', ' '.join(msgs))
        res, _, msgs = run(export('d.log', data, size=len(data) + 1)); self.assertEqual(res[0]['status'], 'FAIL')
        ex = export('d.log', data); del ex[0]
        res, _, msgs = run(ex); self.assertEqual(res[0]['status'], 'FAIL')                # a whole line gone
        ex = export('d.log', data); ex.insert(1, ex[1]); res, _, msgs = run(ex); self.assertEqual(res[0]['status'], 'FAIL')   # duplicate
        ex = export('d.log', data); ex[0] = ex[0].replace('one', 'on\\q'); res, _, msgs = run(ex); self.assertEqual(res[0]['status'], 'FAIL')   # bad escape
        ex = export('d.log', data)[:-1]; res, _, msgs = run(ex); self.assertEqual(res[0]['status'], 'FAIL'); self.assertIn('textsum', ' '.join(msgs))

    def test_incomplete_and_unverified(self):
        data = b'head1\nhead2\n'
        ex = export('big.log', data, complete='no(head+tail)', size=300000, fnl='n/a', sha='ab' * 32)
        ex = [l for l in ex if 'textsum' not in l] + ['%sdata-diag-text file="big.log" n=t1 :: tail1' % P] + [l for l in ex if 'textsum' in l]
        ex[-1] = ex[-1].replace('bytes_emitted=12', 'bytes_emitted=18')
        res, files, msgs = run(ex)
        self.assertEqual(res[0]['status'], 'INCOMPLETE', msgs); self.assertEqual(files['big.log.partial-head'], b'head1\nhead2'); self.assertEqual(files['big.log.partial-tail'], b'tail1')
        self.assertNotIn('big.log', files); self.assertIn('NOT verifiable', ' '.join(msgs)); self.assertIn('ab' * 32, ' '.join(msgs))
        res, files, msgs = run(export('u.log', b'abc\n', sha='skipped(file-larger-than-33554432)'))
        self.assertEqual(res[0]['status'], 'UNVERIFIED'); self.assertEqual(files['u.log'], b'abc\n')

    def test_names_and_repeats(self):
        res, files, msgs = run(export('..', b'x\n') + export('a/b', b'y\n') + export('ok.log', b'1\n') + export('ok.log', b'1\n'))
        self.assertEqual(sorted(files), ['ok.log', 'ok.log.2', 'rejected-name-1', 'rejected-name-2'], files.keys())
        self.assertEqual([r['status'] for r in res], ['PASS'] * 4)
        self.assertTrue(any('NAME-REJECTED' in m for m in msgs))
        res, files, msgs = run(export('we"ird\\', b'q\n'))   # quote/backslash in the name -> sanitised, the log parse still works
        self.assertEqual(res[0]['status'], 'PASS')

    def test_log_noise_and_cut(self):
        ex = export('n.log', b'a\nb\n')
        res, files, msgs = run(['[12.3] ' + ex[0]] + ['unrelated line'] + ex[1:])
        self.assertEqual(res[0]['status'], 'PASS')
        res, files, msgs = run(ex[:1])            # the log is cut right after the first line
        self.assertEqual(res[0]['status'], 'FAIL'); self.assertIn('cut off', ' '.join(msgs))

    def test_ips(self):
        body = {'usedImages': [{'name': 'WindowServer'}, {'name': 'SkyLight', 'path': '/x'}], 'faultingThread': 1,
                'threads': [{'id': 1, 'frames': []}, {'id': 2, 'triggered': True, 'queue': 'q', 'frames': [
                    {'imageIndex': 1, 'imageOffset': 4660, 'symbol': 'foo', 'symbolLocation': 12}, {'imageIndex': 0, 'imageOffset': 16}, {'imageIndex': 9, 'imageOffset': 1}, 'junk', {}]}]}
        data = (json.dumps({'app_name': 'WindowServer', 'bug_type': '309'}) + '\n' + json.dumps(body)).encode()
        res, files, msgs = run(export('WindowServer_1.ips', data))
        txt = '\n'.join(msgs)
        self.assertEqual(res[0]['status'], 'PASS'); self.assertIn('thread 1 (triggered)', txt)
        self.assertIn('SkyLight', txt); self.assertIn('+0x1234', txt); self.assertIn('foo+12', txt); self.assertIn('WindowServer', txt); self.assertIn('image#9', txt); self.assertIn('not an object', txt)
        res, files, msgs = run(export('bad.ips', b'{"a":1}\n{not json'))
        self.assertIn('does not parse', '\n'.join(msgs)); self.assertEqual(res[0]['status'], 'PASS')
        res, files, msgs = run(export('empty.ips', b'{}\n{}\n')); self.assertIn('no "threads"', '\n'.join(msgs))

    def test_cli(self):
        d = tempfile.mkdtemp(prefix='agentAS-ut-')
        try:
            lg = os.path.join(d, 'log.txt'); wr(lg, '\n'.join(export('c.log', b'x\ny\n')) + '\n')
            r = subprocess.run([sys.executable, '-I', TOOL, lg, os.path.join(d, 'out')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr); self.assertIn('PASS', r.stdout); self.assertEqual(rd(os.path.join(d, 'out', 'c.log')), b'x\ny\n')
            r = subprocess.run([sys.executable, '-I', TOOL, lg, os.path.join(d, 'out')], capture_output=True, text=True); self.assertEqual(r.returncode, 2)   # not empty
            wr(lg, '\n'.join(export('c.log', b'x\ny\n', sha='1' * 64)) + '\n')
            r = subprocess.run([sys.executable, '-I', TOOL, lg, os.path.join(d, 'out2')], capture_output=True, text=True); self.assertEqual(r.returncode, 1)
            wr(lg, 'nothing\n'); r = subprocess.run([sys.executable, '-I', TOOL, lg, os.path.join(d, 'out3')], capture_output=True, text=True); self.assertEqual(r.returncode, 2)
        finally:
            shutil.rmtree(d)


if __name__ == '__main__':
    unittest.main(verbosity=1)
