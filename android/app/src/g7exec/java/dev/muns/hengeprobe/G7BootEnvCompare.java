package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeSet;
import java.util.zip.Adler32;

/**
 * [G7-EXEC] READ-ONLY comparison of the boot environment of two existing clones: the ROM (size, SHA-256), the partition table (GPT) of macos_disk.img, and the AUX NVRAM region
 * (guest offset 0xa00000..0xb00000; the AUX file starts with 16 KiB of hidden metadata, so the file offset is 0xa04000), parsed like tools/g7-nvram-dump.py (CHRP 'nvram' header, Adler-32,
 * generation, 'common'/'system' sections, name=value entries). Variable names are printed exactly as found; NO name is assumed to mean anything. The only file this class creates is the
 * text report (CREATE_NEW, in the app's files folder); clone, restore and ROM files are opened for reading only and nothing is moved, deleted or started. No Android classes.
 */
public final class G7BootEnvCompare {
    private G7BootEnvCompare() { }

    public static final int HIDDEN = G7AuxCompare.DATA_OFFSET;   // 16384
    public static final long GUEST_START = 0xA00000L, GUEST_END = 0xB00000L;
    static final int HEAD = 16, MAX_VALUE = 200;
    static final String AUX = "macos_aux.img", DISK = "macos_disk.img";

    // ---------- the clone list ----------
    /** Folders priv/clones/clone-NNN that hold a regular macos_aux.img (not only the validated ones: a clone that fails validation is still worth comparing). Looks only. */
    public static List<File> listClones(File priv) {
        List<File> out = new ArrayList<>();
        File[] k = new File(priv, "clones").listFiles();
        if (k == null) return out;
        Arrays.sort(k);
        for (File d : k) if (d.getName().matches("clone-[0-9]{3}") && d.isDirectory() && !Files.isSymbolicLink(d.toPath()) && Files.isRegularFile(new File(d, AUX).toPath(), LinkOption.NOFOLLOW_LINKS)) out.add(d);
        return out;
    }

    // ---------- NVRAM parser (port of tools/g7-nvram-dump.py) ----------
    public static final class Entry { public final byte[] name, value, raw; Entry(byte[] n, byte[] v) { this(n, v, null); } Entry(byte[] n, byte[] v, byte[] r) { name = n; value = v; raw = r; }   /* raw = the value bytes exactly as stored (escapes included); null for an entry built in memory */ public String key() { return new String(name, StandardCharsets.ISO_8859_1); } }
    public static final class Section { public String name; public int offset, bytes; public final List<Entry> entries = new ArrayList<>(); }
    public static final class Part {
        public int offset; public boolean little = true, ok, adlerOk; public int units; public long generation, adlerStored, adlerCalc; public boolean active;
        public final List<String> problems = new ArrayList<>(); public final List<Section> sections = new ArrayList<>(); public String headerHex = "";
    }

    static int add(int a, int b) { int s = a + b; return s > 0xFF ? (s & 0xFF) + 1 : s; }
    static int chrpSum(byte[] name12, int sig, int size) {
        int c = 0;
        for (byte b : name12) c = add(c, b & 0xFF);
        c = add(c, sig); c = add(c, size & 0xFF);
        return add(c, (size >> 8) & 0xFF);
    }
    /** {sig, size(units), bytes, ok(1/0)} + name via the out parameter; null when no header fits. */
    static final class Hdr { int sig, size; String name; }
    static Hdr header(byte[] b, int off, boolean little) {
        if (off < 0 || off + HEAD > b.length) return null;
        int sig = b[off] & 0xFF, ck = b[off + 1] & 0xFF;
        int lo = b[off + 2] & 0xFF, hi = b[off + 3] & 0xFF;
        int size = little ? lo | hi << 8 : hi | lo << 8;
        byte[] n = Arrays.copyOfRange(b, off + 4, off + 16);
        if (chrpSum(n, sig, size) != ck) return null;
        int e = n.length; while (e > 0 && n[e - 1] == 0) e--;
        Hdr h = new Hdr(); h.sig = sig; h.size = size; h.name = new String(n, 0, e, StandardCharsets.ISO_8859_1);
        return h;
    }
    static byte[] unescape(byte[] v) {
        java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
        for (int i = 0; i < v.length; ) {
            if ((v[i] & 0xFF) == 0xFF && i + 1 < v.length) {
                int n = v[i + 1] & 0xFF, c = n & 0x7F;
                for (int k = 0; k < c; k++) o.write((n & 0x80) != 0 ? 0xFF : 0);
                i += 2;
            } else o.write(v[i++]);
        }
        return o.toByteArray();
    }
    static List<Entry> entries(byte[] b, int from, int to) {
        List<Entry> out = new ArrayList<>();
        int i = from;
        while (i < to) {
            int z = i; while (z < to && b[z] != 0) z++;
            if (z >= to) break;
            int eq = -1; for (int k = i; k < z; k++) if (b[k] == '=') { eq = k; break; }
            if (eq < 0) break;   // as the crate / the Python tool: the first candidate without '=' ends the section (also the zero padding)
            byte[] rawV = Arrays.copyOfRange(b, eq + 1, z); out.add(new Entry(Arrays.copyOfRange(b, i, eq), unescape(rawV), rawV));
            i = z + 1;
        }
        return out;
    }
    static Part parsePart(byte[] b, int base, boolean little) {
        Hdr h = header(b, base, little);
        if (h == null || !h.name.equals("nvram") || h.sig != 0x5A) return null;
        Part p = new Part(); p.offset = base; p.little = little; p.units = h.size; p.headerHex = hex(b, base, 4);
        if (base + 32 > b.length) { p.problems.add("truncated before +32"); return p; }
        p.adlerStored = le32(b, base + 16); p.generation = le32(b, base + 20);
        int pos = base + 32;
        for (int s = 0; s < 2; s++) {
            Hdr sh = header(b, pos, little);
            int sb = sh == null ? 0 : sh.size * 16;
            if (sh == null || !(sh.name.equals("common") || sh.name.equals("system")) || sb < HEAD || pos + sb > b.length) {
                p.problems.add(String.format(Locale.ROOT, "section header at +0x%x invalid (bad checksum/name/size or past the region)", pos - base)); break;
            }
            Section sec = new Section(); sec.name = sh.name; sec.offset = pos - base; sec.bytes = sb;
            sec.entries.addAll(entries(b, pos + HEAD, pos + sb));
            p.sections.add(sec); pos += sb;
        }
        if (p.sections.size() == 2) {
            Adler32 a = new Adler32(); a.update(b, base + 20, pos - (base + 20));
            p.adlerCalc = a.getValue(); p.adlerOk = p.adlerCalc == p.adlerStored;
            if (!p.adlerOk) p.problems.add(String.format(Locale.ROOT, "Adler-32 mismatch (stored %08x, computed %08x)", p.adlerStored, p.adlerCalc));
        }
        p.ok = p.problems.isEmpty();
        return p;
    }
    static long le32(byte[] b, int o) { return (b[o] & 0xFFL) | (b[o + 1] & 0xFFL) << 8 | (b[o + 2] & 0xFFL) << 16 | (b[o + 3] & 0xFFL) << 24; }

    /** All 'nvram' partitions at 16-byte steps; little endian first, big endian only when little explained nothing (flagged as unconfirmed by the report). The active one = highest generation among the valid ones, a tie goes to the later one. */
    public static List<Part> findPartitions(byte[] region) {
        List<Part> found = new ArrayList<>();
        for (boolean little : new boolean[] {true, false}) {
            for (int off = 0; off + 32 <= region.length; off += 16) {
                if ((region[off] & 0xFF) != 0x5A) continue;
                Part p = parsePart(region, off, little);
                if (p != null) found.add(p);
            }
            boolean any = false; for (Part p : found) if (p.ok) any = true;
            if (any) break;
        }
        Part act = null;
        for (Part p : found) if (p.ok && (act == null || p.generation >= act.generation)) act = p;
        if (act != null) act.active = true;
        return found;
    }
    public static Part active(List<Part> ps) { for (Part p : ps) if (p.active) return p; return null; }

    // ---------- read-only file access ----------
    static void requireRegular(File f) throws IOException {
        if (Files.isSymbolicLink(f.toPath()) || !Files.isRegularFile(f.toPath(), LinkOption.NOFOLLOW_LINKS)) throw new IOException(f.getName() + ": 일반 파일이 아닙니다");
    }
    /** The NVRAM region bytes of an AUX file (file offset HIDDEN + GUEST_START), possibly shorter when the file is short; read-only. */
    static byte[] readRegion(File aux) throws IOException {
        requireRegular(aux);
        try (RandomAccessFile f = new RandomAccessFile(aux, "r")) {
            long fo = HIDDEN + GUEST_START;
            if (f.length() <= fo) throw new IOException(aux.getName() + ": 파일이 짧아 NVRAM 영역이 없습니다(크기 " + f.length() + ")");
            int n = (int) Math.min(GUEST_END - GUEST_START, f.length() - fo);
            byte[] b = new byte[n];
            f.seek(fo); f.readFully(b);
            return b;
        }
    }
    static byte[] readHead(File f, int n) throws IOException {
        requireRegular(f);
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) { byte[] b = new byte[(int) Math.min(n, r.length())]; r.readFully(b); return b; }
    }
    static String sha256(File f) throws IOException {
        requireRegular(f);
        try (InputStream in = Files.newInputStream(f.toPath(), StandardOpenOption.READ)) {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            byte[] buf = new byte[1 << 16]; int n;
            while ((n = in.read(buf)) > 0) md.update(buf, 0, n);
            return hex(md.digest(), 0, 32);
        } catch (java.security.NoSuchAlgorithmException e) { throw new IOException(e); }
    }
    static String hex(byte[] b, int off, int n) { StringBuilder s = new StringBuilder(); for (int i = off; i < off + n && i < b.length; i++) s.append(String.format(Locale.ROOT, "%02x", b[i] & 0xff)); return s.toString(); }

    static String show(byte[] v, int cap) {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < v.length && i < cap; i++) { int c = v[i] & 0xFF; if (c >= 0x20 && c < 0x7F && c != 0x22) s.append((char) c); else s.append(String.format(Locale.ROOT, "\\x%02x", c)); }
        if (v.length > cap) s.append("...(+").append(v.length - cap).append(" bytes)");
        return s.toString();
    }

    // ---------- per-clone facts ----------
    static final class Env {
        String name; String aux = "", rom = "", disk = ""; List<Part> parts = new ArrayList<>(); String regionSha = "", regionError, nonZero = "";
        List<String> diskLines = new ArrayList<>();
    }

    /** romCandidates: the files the runner may use (ext vm/rom.bin, app vm/AVPBooter.vmapple2.bin); every clone uses the same ROM file, there is no per-clone ROM. */
    static Env describe(File cloneDir) {
        Env e = new Env(); e.name = cloneDir.getName();
        File aux = new File(cloneDir, AUX), disk = new File(cloneDir, DISK);
        try {
            e.aux = aux.length() + " 바이트, 머리 32바이트 " + hex(readHead(aux, 32), 0, 32);
            byte[] region = readRegion(aux);
            e.regionSha = sha256bytes(region);
            int nz = 0; for (byte x : region) if (x != 0) nz++;
            e.nonZero = nz + " / " + region.length + " 바이트가 0이 아님";
            e.parts = findPartitions(region);
        } catch (IOException ex) { e.regionError = ex.getMessage(); }
        G7DiskLayout.Layout l = G7DiskLayout.read(disk);
        if (!l.gpt) e.diskLines.add("GPT 읽지 못함: " + l.error);
        else {
            e.diskLines.add("GPT 섹터 " + l.sector + " B, 파티션 " + l.parts.size() + "개 (디스크 파일 " + disk.length() + " 바이트)");
            int i = 1;
            for (G7DiskLayout.Part p : l.parts) e.diskLines.add("  #" + (i++) + " " + G7DiskLayout.typeName(p.type) + " 이름=\"" + p.name + "\" 크기=" + p.bytes() + " 시작LBA=" + p.firstLba + " 끝LBA=" + p.lastLba);
        }
        return e;
    }
    static String sha256bytes(byte[] b) throws IOException {
        try { return hex(MessageDigest.getInstance("SHA-256").digest(b), 0, 32); } catch (java.security.NoSuchAlgorithmException x) { throw new IOException(x); }
    }

    static String romLine(File rom) {
        if (rom == null) return "(없음)";
        try { return rom.getPath() + " : " + rom.length() + " 바이트, SHA-256 " + sha256(rom); } catch (IOException e) { return rom.getPath() + " : 읽지 못함(" + e.getMessage() + ")"; }
    }

    // ---------- the report ----------
    static void appendNvram(StringBuilder r, Env e) {
        if (e.regionError != null) { r.append("  NVRAM 영역을 읽지 못했습니다: ").append(e.regionError).append('\n'); return; }
        r.append("  NVRAM 영역(게스트 0xa00000..0xb00000 = 파일 0x").append(Long.toHexString(HIDDEN + GUEST_START)).append("): SHA-256 ").append(e.regionSha).append(", ").append(e.nonZero).append('\n');
        if (e.parts.isEmpty()) { r.append("  유효한 'nvram' 파티션 헤더(0x5a, CHRP 체크섬)를 찾지 못했습니다 [이 이미지의 형식 미확인]\n"); return; }
        boolean big = false;
        for (Part p : e.parts) {
            if (!p.little) big = true;
            r.append(String.format(Locale.ROOT, "  파티션 guest_off=0x%x file_off=0x%x header=%s size=%d units byte_order=%s generation=%d adler=%s%s%n", GUEST_START + p.offset, HIDDEN + GUEST_START + p.offset, p.headerHex, p.units, p.little ? "little" : "big", p.generation, p.adlerOk ? "ok" : "BAD", p.active ? "  ACTIVE" : ""));
            for (String pr : p.problems) r.append("    문제: ").append(pr).append('\n');
            for (Section s : p.sections) {
                r.append(String.format(Locale.ROOT, "    section '%s' +0x%x %d 바이트 항목 %d개%n", s.name, s.offset, s.bytes, s.entries.size()));
                for (Entry en : s.entries) r.append("      ").append(en.key()).append(" = \"").append(show(en.value, MAX_VALUE)).append("\" (").append(en.value.length).append(" bytes)\n");
            }
        }
        if (big) r.append("  참고: big-endian 크기 해석으로만 설명되는 헤더가 있습니다. 문서상 little-endian이므로 미확인으로 취급하세요.\n");
    }

    /** name -> display value for the ACTIVE partition: key "section/name" (a name present twice keeps the first, the count is shown by the report above). */
    static Map<String, String> flat(Env e) {
        Map<String, String> m = new LinkedHashMap<>();
        Part a = active(e.parts);
        if (a != null) for (Section s : a.sections) for (Entry en : s.entries) { String k = s.name + "/" + en.key(); if (!m.containsKey(k)) m.put(k, "\"" + show(en.value, MAX_VALUE) + "\" (" + en.value.length + " bytes)"); }
        return m;
    }

    static void appendDiff(StringBuilder r, Env a, Env b) {
        r.append("\n[나란히 비교: ").append(a.name).append(" ↔ ").append(b.name).append("]\n");
        if (a.regionError != null || b.regionError != null) { r.append("NVRAM을 한쪽 이상 읽지 못해 비교하지 않았습니다.\n"); return; }
        r.append("NVRAM 영역 SHA-256: ").append(a.regionSha.equals(b.regionSha) ? "같음(바이트 단위로 동일)" : "다름").append('\n');
        Part pa = active(a.parts), pb = active(b.parts);
        r.append("활성 파티션: ").append(a.name).append(pa == null ? " 없음" : String.format(Locale.ROOT, " guest_off=0x%x generation=%d", GUEST_START + pa.offset, pa.generation))
                .append(" / ").append(b.name).append(pb == null ? " 없음" : String.format(Locale.ROOT, " guest_off=0x%x generation=%d", GUEST_START + pb.offset, pb.generation)).append('\n');
        if (pa == null || pb == null) { r.append("활성 파티션이 없는 쪽이 있어 항목 비교를 하지 않았습니다.\n"); return; }
        Map<String, String> fa = flat(a), fb = flat(b);
        TreeSet<String> keys = new TreeSet<>(fa.keySet()); keys.addAll(fb.keySet());
        int same = 0, diff = 0;
        StringBuilder d = new StringBuilder();
        for (String k : keys) {
            String va = fa.get(k), vb = fb.get(k);
            if (va != null && va.equals(vb)) { same++; continue; }
            diff++;
            if (va == null) d.append("  ").append(k).append("  [").append(a.name).append(": 없음] [").append(b.name).append(": ").append(vb).append("]\n");
            else if (vb == null) d.append("  ").append(k).append("  [").append(a.name).append(": ").append(va).append("] [").append(b.name).append(": 없음]\n");
            else d.append("  ").append(k).append("  [").append(a.name).append(": ").append(va).append("] [").append(b.name).append(": ").append(vb).append("]\n");
        }
        r.append("활성 파티션 항목: 같은 것 ").append(same).append("개, 다른 것/한쪽에만 있는 것 ").append(diff).append("개\n").append(d);
        if (diff == 0) r.append("  (활성 파티션의 모든 항목이 같습니다)\n");
        r.append("주의: 변수 이름의 의미는 가정하지 않았습니다. 이 비교는 값이 같은지/다른지만 보여 줍니다.\n");
    }


    /** Recovery-selection CANDIDATES between two clones: every variable of the active partitions whose value differs or that exists on one side only (no name is assumed to mean anything). Each line = "key | kind | hint-or-empty". Empty list = no difference in the active partitions (or no comparison possible). */
    static List<String> bootDiffCandidates(Env a, Env b) {
        List<String> out = new ArrayList<>();
        if (a.regionError != null || b.regionError != null || active(a.parts) == null || active(b.parts) == null) return out;
        Map<String, String> fa = flat(a), fb = flat(b);
        TreeSet<String> keys = new TreeSet<>(fa.keySet()); keys.addAll(fb.keySet());
        for (String k : keys) {
            String va = fa.get(k), vb = fb.get(k);
            if (va != null && va.equals(vb)) continue;
            String kind = va == null ? a.name + "에 없음" : vb == null ? b.name + "에 없음" : "값이 다름";
            String hint = G7NvramNameHints.hintFor(k);
            out.add(k + " | " + kind + " | " + (hint == null ? "" : hint));
        }
        return out;
    }

    static void appendBootDiffCandidates(StringBuilder r, Env a, Env b) {
        r.append("\n[Recovery 선택 후보: 두 복제본의 활성 NVRAM에서 서로 다른 변수]\n");
        if (a.regionError != null || b.regionError != null || active(a.parts) == null || active(b.parts) == null) { r.append("한쪽 이상의 활성 파티션을 읽지 못해 후보를 뽑지 못했습니다.\n"); return; }
        List<String> c = bootDiffCandidates(a, b);
        if (c.isEmpty()) r.append("차이 나는 변수가 없습니다. 두 복제본의 부팅 경로 차이가 NVRAM 변수가 아닌 다른 곳(커널 인자, 디스크/볼륨, LocalPolicy)에 있을 수 있습니다(미확인).\n");
        else { r.append("후보 ").append(c.size()).append("개(이름: 값이 다르거나 한쪽에만 있음). 어느 것도 Recovery 선택 변수라고 확인된 것은 아닙니다:\n"); for (String l : c) r.append("  ").append(l).append('\n'); }
        r.append("사용 순서(제안): 변수 하나만 바꾼 새 복제본 사본으로 시험 -> 덤프 비교 -> 기기 부팅. 실제 값 쓰기는 이 앱에서 연결하지 않았습니다.\n");
        r.append("결정에 필요한 다음 로그(부팅 시작 대화상자의 'NVRAM 변수 이름·길이 캡처'를 켜고, 두 복제본을 각각 일반 부팅 1회): 'g7-nvram: n=.. chrp W|R var section=.. name=.. len=..' 줄 전부, ")
         .append("'chrp W partition ... generation=..' 줄, 'g7-nvram: chrp-summary' 줄, 그리고 'g7-boot-fb: boot_args tail'의 cmdline. 한쪽에만 나오는 변수 이름, 또는 003 쪽에서만 값(해시)이 바뀌는 변수가 있으면 그것이 선택 후보입니다(확정은 아님).\n");
    }

    static void appendDiskDiff(StringBuilder r, Env a, Env b) {
        r.append("\n[GPT 비교]\n");
        r.append(a.diskLines.equals(b.diskLines) ? "두 복제본의 파티션 표 요약이 같습니다.\n" : "파티션 표 요약이 다릅니다(위 각 복제본 목록을 비교하세요).\n");
    }

    /** The whole report for two clone folders. liveBoot: a clone boot is running now (the files may change while they are read). */
    public static String report(File priv, String nameA, String nameB, File extRom, File intRom, boolean liveBoot) {
        StringBuilder r = new StringBuilder("[G7 복제본 부팅 환경 비교] 읽기 전용 — 복제본·복원·ROM 파일을 쓰거나 지우거나 옮기지 않고, VM을 시작하지 않으며, NVRAM을 쓰지 않습니다.\n");
        if (liveBoot) r.append("경고: 복제본 부팅이 실행 중입니다. 읽는 동안 AUX가 바뀔 수 있어 결과가 일관되지 않을 수 있습니다.\n");
        r.append("\n[ROM] 모든 복제본이 같은 ROM 파일을 씁니다(복제본별 ROM은 없음)\n  외부 vm/rom.bin: ").append(romLine(extRom)).append("\n  앱 내부 vm/AVPBooter.vmapple2.bin: ").append(romLine(intRom)).append('\n');
        if (nameA.equals(nameB)) { r.append("\n같은 복제본을 두 번 골랐습니다.\n"); return r.toString(); }
        Env[] env = new Env[2];
        String[] names = {nameA, nameB};
        for (int i = 0; i < 2; i++) {
            if (!names[i].matches("clone-[0-9]{3}")) { r.append("\n").append(names[i]).append(": 복제본 이름이 아닙니다\n"); return r.toString(); }
            File dir = new File(new File(priv, "clones"), names[i]);
            if (!dir.isDirectory() || Files.isSymbolicLink(dir.toPath())) { r.append("\n").append(names[i]).append(": 폴더가 없습니다\n"); return r.toString(); }
            env[i] = describe(dir);
            r.append("\n[").append(names[i]).append("]\n  AUX 파일: ").append(env[i].aux.isEmpty() ? "읽지 못함" : env[i].aux).append('\n');
            for (String l : env[i].diskLines) r.append("  ").append(l).append('\n');
            appendNvram(r, env[i]);
        }
        appendDiskDiff(r, env[0], env[1]);
        appendDiff(r, env[0], env[1]);
        appendBootDiffCandidates(r, env[0], env[1]);
        return r.toString();
    }

    /** Saves the report as a NEW text file files/g7_bootenv_<a>_<b>_<ms>.txt (CREATE_NEW: never overwrites). Returns the file, or null when it could not be written. */
    public static File save(File filesDir, String nameA, String nameB, String text) {
        try {
            if (filesDir == null || !nameA.matches("clone-[0-9]{3}") || !nameB.matches("clone-[0-9]{3}")) return null;
            File f = new File(filesDir, "g7_bootenv_" + nameA + "_" + nameB + "_" + new SimpleDateFormat("yyyyMMdd_HHmmss", Locale.ROOT).format(new Date()) + ".txt");
            Files.write(f.toPath(), text.getBytes(StandardCharsets.UTF_8), StandardOpenOption.CREATE_NEW);
            return f;
        } catch (IOException | RuntimeException e) { return null; }
    }
}
