#!/usr/bin/env python3
"""Rebuild the files that the read-only boot-environment export (host/g7_bootenv.h) copied as text out of the guest's Data volume, and verify them.

Usage:  python3 -I tools/g7-diag-reassemble.py <cboot log> <out dir>

Reads every `g7-bootenv: data-diag-text` and `data-diag-textsum` line of the log. Each source line of a file is one output line (`n=<line>`), or several
(`part=i/N`, at most 360 raw bytes each). The chunk after the ` :: ` marker is escaped losslessly: `\\\\` = one backslash, `\\xHH` = the byte HH (every byte < 0x20,
>= 0x7F, and the ':' of the text "g7-bootenv:"); every other character stands for itself. Lines are joined with LF; the textsum line says whether the file ended with
a newline (final_newline), its size, the sha256 of ALL stored bytes and how many lines/parts/bytes were shown.

Per file: PASS (complete=yes, size, line/part/byte counts and sha256 all agree), FAIL (something disagrees or a part is missing), UNVERIFIED (complete, but the sha256
is not available), INCOMPLETE (complete=no(...): only head/tail/budget part was shown; what was recovered is written as <name>.partial-head / <name>.partial-tail and
CANNOT be verified as the whole file, but the sha256 of the whole file is printed so a copy of the file can be compared). Complete files are written under a safe
name taken from the short name (path separators are rejected: a replacement name is used and a note is printed). For *.ips files that are complete (or recovered) the
faulting thread's frames are printed when the JSON parses.

Safety: the log is only read as bytes and matched with regular expressions; nothing from it is executed, imported or used as a path (only a sanitised file name).
Exit code 0 = no FAIL, 1 = at least one FAIL, 2 = usage error / nothing found.
"""
import hashlib
import json
import os
import re
import sys

PREFIX = re.compile(r'g7-bootenv: (data-diag-textsum|data-diag-text) ')
QUOTED = r'"(?:[^"\\]|\\.)*"'
TEXT_RE = re.compile(r'^file=(?P<file>' + QUOTED + r') n=(?P<n>t?\d+|-)(?: part=(?P<pi>\d+)/(?P<pn>\d+))? ::(?: (?P<chunk>.*))?$', re.S)
SUM_RE = re.compile(r'^file=(?P<file>' + QUOTED + r') path=(?P<path>' + QUOTED + r') size=(?P<size>\d+) bytes_emitted=(?P<emitted>\d+) lines=(?P<lines>\d+) '
                    r'complete=(?P<complete>\S+) sha256=(?P<sha>\S+) parts_total=(?P<parts>\d+)(?: final_newline=(?P<fnl>\S+))?\s*$')
MAX_FRAMES = 400


def unquote(q):
    """The exporter's quoted value: \\" \\\\ and \\xNN."""
    inner = q[1:-1]
    out = bytearray()
    i = 0
    while i < len(inner):
        c = inner[i]
        if c == '\\':
            if i + 1 < len(inner) and inner[i + 1] in '"\\':
                out.append(ord(inner[i + 1]))
                i += 2
                continue
            m = re.match(r'x([0-9a-fA-F]{2})', inner[i + 1:i + 4])
            if m:
                out.append(int(m.group(1), 16))
                i += 4
                continue
            raise ValueError('bad escape in quoted value')
        if ord(c) > 0x7e or ord(c) < 0x20:
            raise ValueError('unexpected character in quoted value')
        out.append(ord(c))
        i += 1
    return bytes(out)


def unescape(s):
    """The lossless chunk escape -> bytes. ValueError on anything the exporter cannot have written."""
    out = bytearray()
    i = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c == '\\':
            if i + 1 < n and s[i + 1] == '\\':
                out.append(0x5c)
                i += 2
                continue
            if i + 3 < n and s[i + 1] == 'x' and re.fullmatch(r'[0-9a-f]{2}', s[i + 2:i + 4]):
                out.append(int(s[i + 2:i + 4], 16))
                i += 4
                continue
            raise ValueError('bad escape at column %d' % i)
        o = ord(c)
        if o < 0x20 or o > 0x7e:
            raise ValueError('unescaped byte 0x%02x at column %d' % (o, i))
        out.append(o)
        i += 1
    return bytes(out)


def safe_name(short, used):
    """(file name, note). The name comes from the exporter's short name; anything that is not a plain file name is replaced."""
    note = ''
    try:
        raw = unquote(short)
    except ValueError:
        raw = b''
    txt = raw.decode('latin-1')
    bad = (not txt) or ('/' in txt) or ('\\' in txt) or ('\0' in txt) or txt in ('.', '..') or len(txt) > 100
    if bad:
        note = 'NAME-REJECTED (path separator / empty / dot name): written under a generated name'
        txt = 'rejected-name-%d' % (len(used) + 1)
    name = re.sub(r'[^A-Za-z0-9._+=@,() -]', '_', txt)
    if name.startswith('.'):
        name = '_' + name[1:]
    base = name
    k = 1
    while name in used:
        k += 1
        name = '%s.%d' % (base, k)
    used.add(name)
    return name, note


def parse_log(data):
    """data: bytes of the log. Returns (records, stats). A record is one file: the text lines seen since the previous textsum, closed by its textsum.
    Nothing is interpreted beyond the fixed line formats."""
    records = []
    cur = None
    stats = {'text_lines': 0, 'textsums': 0, 'bad_lines': 0}

    def new(short):
        return {'short': short, 'head': {}, 'tail': {}, 'markers': 0, 'errors': [], 'sum': None}

    for raw in data.split(b'\n'):
        line = raw.decode('latin-1').rstrip('\r')
        m = PREFIX.search(line)
        if not m:
            continue
        kind = m.group(1)
        rest = line[m.end():]
        if kind == 'data-diag-text':
            t = TEXT_RE.match(rest)
            if not t:
                stats['bad_lines'] += 1
                continue
            stats['text_lines'] += 1
            short = t.group('file')
            if cur is not None and cur['short'] != short:
                cur['errors'].append('log ends this file without a textsum line (next text line belongs to another file)')
                records.append(cur)
                cur = None
            if cur is None:
                cur = new(short)
            n = t.group('n')
            if n == '-':
                cur['markers'] += 1
                continue
            sec = cur['tail'] if n.startswith('t') else cur['head']
            num = int(n.lstrip('t'))
            pi = int(t.group('pi')) if t.group('pi') else 1
            pn = int(t.group('pn')) if t.group('pn') else 1
            try:
                chunk = unescape(t.group('chunk') or '')
            except ValueError as e:
                cur['errors'].append('line %s: %s' % (n, e))
                chunk = b''
            ent = sec.setdefault(num, {'pn': pn, 'parts': {}})
            if ent['pn'] != pn:
                cur['errors'].append('line %s: parts say both /%d and /%d' % (n, ent['pn'], pn))
            if pi in ent['parts']:
                cur['errors'].append('line %s: part %d/%d appears twice' % (n, pi, pn))
            ent['parts'][pi] = chunk
        else:
            t = SUM_RE.match(rest)
            if not t:
                stats['bad_lines'] += 1
                continue
            stats['textsums'] += 1
            short = t.group('file')
            if cur is not None and cur['short'] != short:
                cur['errors'].append('log ends this file without a textsum line (next textsum belongs to another file)')
                records.append(cur)
                cur = None
            if cur is None:
                cur = new(short)
            cur['sum'] = t.groupdict()
            records.append(cur)
            cur = None
    if cur is not None:
        cur['errors'].append('log ends before the textsum line (log cut off)')
        records.append(cur)
    return records, stats


def join_section(sec, errors, label, expect_first=1):
    """Lines of one section in order -> (list of bytes, total parts). Reports gaps and missing parts."""
    lines = []
    parts = 0
    nums = sorted(sec)
    for idx, num in enumerate(nums):
        ent = sec[num]
        if idx == 0 and num != expect_first:
            errors.append('%s starts at line %d, not %d' % (label, num, expect_first))
        if idx > 0 and num != nums[idx - 1] + 1:
            errors.append('%s: lines %d..%d are missing' % (label, nums[idx - 1] + 1, num - 1))
        miss = [i for i in range(1, ent['pn'] + 1) if i not in ent['parts']]
        if miss:
            errors.append('%s line %d: part(s) %s of %d missing' % (label, num, ','.join(map(str, miss)), ent['pn']))
        extra = [i for i in ent['parts'] if i < 1 or i > ent['pn']]
        if extra:
            errors.append('%s line %d: part number outside 1..%d' % (label, num, ent['pn']))
        lines.append(b''.join(ent['parts'][i] for i in sorted(ent['parts']) if 1 <= i <= ent['pn']))
        parts += len(ent['parts'])
    return lines, parts


def write_new(outdir, name, data):
    path = os.path.join(outdir, name)
    if os.path.dirname(os.path.abspath(path)) != os.path.abspath(outdir):
        raise ValueError('refusing a path outside the output folder')
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, 'O_NOFOLLOW', 0), 0o644)
    try:
        _write_all(fd, data)
    finally:
        os.close(fd)
    return path


def _write_all(fd, data):
    mv = memoryview(data)
    while mv:
        k = os.write(fd, mv[:1 << 20])
        mv = mv[k:]


def process(records, outdir, out=print):
    """Verify and write. Returns a list of per-file result dicts: status in PASS/FAIL/UNVERIFIED/INCOMPLETE."""
    used = set()
    results = []
    for rec in records:
        s = rec['sum']
        errs = list(rec['errors'])
        try:
            short_txt = unquote(rec['short']).decode('latin-1')
        except ValueError:
            short_txt = '?'
        name, note = safe_name(rec['short'], used)
        res = {'short': short_txt, 'name': name, 'status': None, 'files': [], 'data': None}
        results.append(res)
        if note:
            out('NOTE  %s: %s -> %s' % (short_txt.encode('unicode_escape').decode(), note, name))
        head_lines, hparts = join_section(rec['head'], errs, 'head')
        tail_lines, tparts = join_section(rec['tail'], errs, 'tail', expect_first=1)
        if s is None:
            out('FAIL  %s: no textsum line - %s' % (short_txt, '; '.join(errs) or 'nothing to verify against'))
            res['status'] = 'FAIL'
            if head_lines:
                res['files'].append(write_new(outdir, name + '.partial-head', b'\n'.join(head_lines)))
            continue
        complete = s['complete']
        size = int(s['size'])
        sha = s['sha']
        if complete == 'yes':
            body = b'\n'.join(head_lines)
            if head_lines and s['fnl'] == 'yes':
                body += b'\n'
            if s['fnl'] not in ('yes', 'no'):
                errs.append('complete=yes but final_newline=%s' % s['fnl'])
            if tail_lines:
                errs.append('tail lines present although complete=yes')
            if len(head_lines) != int(s['lines']):
                errs.append('lines: got %d, textsum says %s' % (len(head_lines), s['lines']))
            if hparts != int(s['parts']):
                errs.append('parts: got %d, textsum says %s' % (hparts, s['parts']))
            if int(s['emitted']) != size:
                errs.append('bytes_emitted %s != size %d although complete=yes' % (s['emitted'], size))
            if len(body) != size:
                errs.append('size: rebuilt %d bytes, textsum says %d' % (len(body), size))
            digest = hashlib.sha256(body).hexdigest()
            hexok = re.fullmatch(r'[0-9a-f]{64}', sha) is not None
            if hexok and digest != sha:
                errs.append('sha256: rebuilt %s, textsum says %s' % (digest, sha))
            res['data'] = body
            res['files'].append(write_new(outdir, name, body))
            if errs:
                res['status'] = 'FAIL'
                out('FAIL  %s (%s): %s' % (short_txt, name, '; '.join(errs)))
            elif not hexok:
                res['status'] = 'UNVERIFIED'
                out('UNVERIFIED  %s (%s): size %d ok, sha256 not available (%s); rebuilt sha256=%s' % (short_txt, name, size, sha, digest))
            else:
                res['status'] = 'PASS'
                out('PASS  %s (%s): %d bytes, %d lines, %d parts, sha256 %s' % (short_txt, name, size, len(head_lines), hparts, digest))
        else:
            hb = b'\n'.join(head_lines)
            tb = b'\n'.join(tail_lines)
            if head_lines:
                res['files'].append(write_new(outdir, name + '.partial-head', hb))
            if tail_lines:
                res['files'].append(write_new(outdir, name + '.partial-tail', tb))
            res['data'] = hb
            res['status'] = 'FAIL' if errs else 'INCOMPLETE'
            out('%s  %s (%s): complete=%s - only %d head line(s) / %d tail line(s) of the %d-byte file were shown (%s bytes covered); NOT verifiable as the whole file. '
                'sha256 of the whole file (to compare with a copy): %s%s'
                % (res['status'], short_txt, name, complete, len(head_lines), len(tail_lines), size, s['emitted'], sha, ('; PROBLEMS: ' + '; '.join(errs)) if errs else ''))
        if res['data'] is not None and (short_txt.lower().endswith('.ips') or name.lower().endswith('.ips')):
            print_ips(res['data'], short_txt, out, complete == 'yes')
    return results


def _int(v):
    return v if isinstance(v, int) and not isinstance(v, bool) else None


def print_ips(data, label, out=print, complete=True):
    """.ips: line 1 = a small JSON header, the rest = one JSON object. Prints the faulting thread's frames, robust against missing keys."""
    try:
        first, _, rest = data.partition(b'\n')
        try:
            header = json.loads(first.decode('utf-8', 'replace'))
        except ValueError:
            header = None
        body = json.loads(rest.decode('utf-8', 'replace')) if rest.strip() else None
        if body is None:
            body = json.loads(data.decode('utf-8', 'replace'))   # a file that is a single JSON object
    except ValueError as e:
        out('  ips %s: JSON does not parse (%s)%s' % (label, str(e)[:100], '' if complete else ' - the file was only partly shown' ))
        return
    if not isinstance(body, dict):
        out('  ips %s: body is not a JSON object' % label)
        return
    if isinstance(header, dict):
        out('  ips %s: header %s' % (label, ' '.join('%s=%s' % (k, str(header[k])[:60]) for k in ('app_name', 'bug_type', 'os_version', 'timestamp') if k in header)))
    images = body.get('usedImages') if isinstance(body.get('usedImages'), list) else []
    threads = body.get('threads') if isinstance(body.get('threads'), list) else []
    if not threads:
        out('  ips %s: no "threads" list' % label)
        return
    pick = None
    for i, t in enumerate(threads):
        if isinstance(t, dict) and t.get('triggered') is True:
            pick = i
            break
    if pick is None and _int(body.get('faultingThread')) is not None and 0 <= body['faultingThread'] < len(threads):
        pick = body['faultingThread']
    why = 'triggered' if pick is not None and isinstance(threads[pick], dict) and threads[pick].get('triggered') is True else 'faultingThread'
    if pick is None:
        pick = 0
        why = 'no triggered/faulting thread marked: first thread'
    t = threads[pick] if isinstance(threads[pick], dict) else {}
    out('  ips %s: thread %d (%s) id=%s name=%s queue=%s' % (label, pick, why, t.get('id', '?'), str(t.get('name', '-'))[:60], str(t.get('queue', '-'))[:60]))
    frames = t.get('frames') if isinstance(t.get('frames'), list) else []
    if not frames:
        out('    (no frames)')
    for i, fr in enumerate(frames[:MAX_FRAMES]):
        if not isinstance(fr, dict):
            out('    #%-3d (frame is not an object)' % i)
            continue
        ii = _int(fr.get('imageIndex'))
        img = '?'
        if ii is not None and 0 <= ii < len(images) and isinstance(images[ii], dict):
            img = str(images[ii].get('name') or images[ii].get('path') or images[ii].get('source') or '?')
        elif ii is not None:
            img = 'image#%d' % ii
        off = _int(fr.get('imageOffset'))
        sym = fr.get('symbol')
        loc = _int(fr.get('symbolLocation'))
        out('    #%-3d %-34s %-12s %s' % (i, img[:34], ('+0x%x' % off) if off is not None else '+?', ('%s+%d' % (sym, loc) if loc is not None else str(sym)) if isinstance(sym, str) else ''))
    if len(frames) > MAX_FRAMES:
        out('    ... %d more frames not printed' % (len(frames) - MAX_FRAMES))


def main(argv):
    if len(argv) != 3:
        sys.stderr.write(__doc__.split('\n\n')[0] + '\nusage: python3 -I tools/g7-diag-reassemble.py <cboot log> <out dir>\n')
        return 2
    logp, outdir = argv[1], argv[2]
    try:
        with open(logp, 'rb') as f:
            data = f.read()
    except OSError as e:
        sys.stderr.write('cannot read %s: %s\n' % (logp, e))
        return 2
    os.makedirs(outdir, exist_ok=True)
    if os.listdir(outdir):
        sys.stderr.write('output folder %s is not empty (nothing is overwritten)\n' % outdir)
        return 2
    records, stats = parse_log(data)
    if not records:
        sys.stderr.write('no data-diag-text / data-diag-textsum lines in %s\n' % logp)
        return 2
    results = process(records, outdir)
    cnt = {}
    for r in results:
        cnt[r['status']] = cnt.get(r['status'], 0) + 1
    print('summary: %d file(s): %s; %d text lines, %d textsum lines, %d unparsable lines' % (len(results), ', '.join('%s=%d' % kv for kv in sorted(cnt.items())), stats['text_lines'], stats['textsums'], stats['bad_lines']))
    return 1 if cnt.get('FAIL') else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
