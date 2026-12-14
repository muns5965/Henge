package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;

/**
 * [G7-EXEC] Only in the g7exec source set. The DIAGNOSTIC CLONE flow in one safe sequence (default OFF: nothing calls it unless the person asks):
 * 1. fingerprint the source clone (read only), 2. make a separate clone from it with the existing copy code (sparse layout kept, free space checked there),
 * 3. check the copy shares no write area with the source (distinct real files, no symlink, distinct inodes), 4. apply the existing boot-choice level V1 (boot-args "-v serial=3") to the COPY only,
 * refusing when the copy already has a different boot-args (never overwritten), 5. read boot-args back from the copy, 6. fingerprint the source again and require it to be identical.
 * Nothing here says the guest received the argument: that is shown only by the boot log (kernel cmdline length, g7-serial lines). No Android classes; tests/java/G7DiagCloneTest.java runs on a plain JVM.
 */
public final class G7DiagClone {
    private G7DiagClone() {}

    /** Level of the recovery-exp level list: V1 normal-boot diagnostics, boot-args=-v serial=3. */
    public static final int LEVEL_V1 = 6;
    static final String WANT_ARGS = "-v serial=3";
    static final String[] MEMBERS = {"macos_disk.img", "macos_aux.img", "macos_aux.initial", "g7_state.txt"};
    static final int SAMPLES = 64, SAMPLE_BYTES = 64 * 1024;

    public interface Cloner { G7Clone.Result make(File source); }
    /** Writes V1 into the COPY's NVRAM and reports. Supplied by the caller (the experiment dialog's owner, G7ExecActivity), so this class never calls the NVRAM editor itself. */
    public interface Applier { Outcome apply(File copy); }

    public static final class Outcome {
        public final boolean ok; public final String message; public final File dir; public final List<String> lines;
        Outcome(boolean ok, String message, File dir, List<String> lines) { this.ok = ok; this.message = message; this.dir = dir; this.lines = lines; }
    }

    /**
     * Read-only fingerprint: for every member, length + mtime; the AUX image (about 32 MiB) is hashed whole; a large disk is hashed at SAMPLES fixed 64 KiB places (head, tail and evenly between),
     * so checking a 128 GiB sparse disk reads about 4 MiB, not the disk. A sampled hash cannot prove the unread parts are unchanged: length + mtime + the samples are a cheap tripwire, and the AUX
     * (where the boot-args write would land by mistake) is checked in full.
     */
    static String fingerprint(File dir) throws IOException {
        StringBuilder sb = new StringBuilder();
        try {
            for (String m : MEMBERS) {
                File f = new File(dir, m);
                if (!f.exists()) { sb.append(m).append("=absent\n"); continue; }
                MessageDigest md = MessageDigest.getInstance("SHA-256");
                long len = f.length();
                try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
                    byte[] buf = new byte[SAMPLE_BYTES];
                    boolean full = m.equals("macos_aux.img") || len <= (long) SAMPLES * SAMPLE_BYTES;
                    if (full) { r.seek(0); int n; while ((n = r.read(buf)) > 0) md.update(buf, 0, n); }
                    else for (int i = 0; i < SAMPLES; i++) {
                        long off = (len - SAMPLE_BYTES) * i / (SAMPLES - 1);
                        r.seek(off); int got = 0; while (got < SAMPLE_BYTES) { int n = r.read(buf, got, SAMPLE_BYTES - got); if (n <= 0) break; got += n; }
                        md.update(buf, 0, got);
                    }
                }
                StringBuilder h = new StringBuilder(); for (byte b : md.digest()) h.append(String.format("%02x", b));
                sb.append(m).append(" len=").append(len).append(" mtime=").append(f.lastModified()).append(" sha=").append(h).append('\n');
            }
        } catch (java.security.NoSuchAlgorithmException e) { throw new IOException(e); }
        return sb.toString();
    }

    /** null when the copy shares nothing writable with the source; else the reason. */
    static String independence(File src, File dst) {
        try {
            if (src.getCanonicalFile().equals(dst.getCanonicalFile())) return "복제본이 원본과 같은 폴더입니다";
            for (String m : MEMBERS) {
                Path a = new File(src, m).toPath(), b = new File(dst, m).toPath();
                boolean ea = Files.exists(a, LinkOption.NOFOLLOW_LINKS), eb = Files.exists(b, LinkOption.NOFOLLOW_LINKS);
                if (!eb) { if (m.equals("macos_disk.img") || m.equals("macos_aux.img")) return "복제본에 " + m + " 가 없습니다"; continue; }
                if (!Files.isRegularFile(b, LinkOption.NOFOLLOW_LINKS)) return "복제본의 " + m + " 가 일반 파일이 아닙니다(링크 등)";
                if (ea) {
                    if (!Files.isRegularFile(a, LinkOption.NOFOLLOW_LINKS)) return "원본의 " + m + " 가 일반 파일이 아닙니다";
                    Object ia = null, ib = null;
                    try { ia = Files.getAttribute(a, "unix:ino", LinkOption.NOFOLLOW_LINKS); ib = Files.getAttribute(b, "unix:ino", LinkOption.NOFOLLOW_LINKS); } catch (Exception | Error e) { /* no inode on this platform: path + link checks above still hold */ }
                    if (ia != null && ia.equals(ib)) return m + " 가 원본과 같은 파일입니다(하드 링크)";
                }
            }
            return null;
        } catch (IOException e) { return "독립성 확인 실패: " + e.getMessage(); }
    }

    static String bootArgsOf(File clone) throws IOException {
        byte[] cur = G7BootEnvCompare.readRegion(new File(clone, "macos_aux.img"));
        G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(cur));
        if (act == null) return null;
        for (G7BootEnvCompare.Section s : act.sections) for (G7BootEnvCompare.Entry e : s.entries) if (e.key().equals("boot-args")) return new String(e.value, StandardCharsets.ISO_8859_1);
        return null;
    }

    public static Outcome make(File source, Cloner cloner, Applier applier) {
        List<String> L = new ArrayList<>();
        try {
            String before = fingerprint(source);
            L.add("원본 지문(읽기만): " + source.getName());
            G7Clone.Result cr = cloner.make(source);
            if (cr == null || !cr.ok || cr.dir == null) return new Outcome(false, "복제본을 만들지 못했습니다: " + (cr == null ? "" : cr.message), null, L);
            File copy = cr.dir;
            L.add("복제본: " + copy.getName());
            String why = independence(source, copy);
            if (why != null) return new Outcome(false, "복제본이 원본과 독립적이지 않아 부팅 설정을 쓰지 않았습니다: " + why, copy, L);
            String had = bootArgsOf(copy);
            if (had != null && !had.trim().isEmpty() && !had.equals(WANT_ARGS)) return new Outcome(false, "복제본에 이미 다른 boot-args 가 있어 덮어쓰지 않았습니다(추가 병합은 하지 않음).", copy, L);
            if (!WANT_ARGS.equals(had)) {
                Outcome o = applier.apply(copy);
                L.addAll(o.lines);
                if (!o.ok) return new Outcome(false, "복제본에 V1을 적용하지 못했습니다: " + o.message, copy, L);
            } else L.add("복제본에 이미 같은 boot-args 가 있어 다시 쓰지 않았습니다");
            String back = bootArgsOf(copy);
            if (!WANT_ARGS.equals(back)) return new Outcome(false, "NVRAM 읽기 확인 실패: boot-args=" + back, copy, L);
            L.add("NVRAM 읽기 확인: boot-args=" + back + " (펌웨어가 커널에 전달했는지는 부팅 로그의 cmdline_len / g7-serial 줄로만 확인됨)");
            String after = fingerprint(source);
            if (!before.equals(after)) return new Outcome(false, "원본 지문이 달라졌습니다! 원본을 확인하세요.\n전: " + before + "후: " + after, copy, L);
            L.add("원본 지문 동일(길이·mtime·AUX 전체 해시·디스크 표본 해시)");
            return new Outcome(true, "진단 복제본 " + copy.getName() + " 준비됨(원본 " + source.getName() + " 불변 확인, V1 적용). 일반 부팅으로 시험하세요.", copy, L);
        } catch (IOException | RuntimeException e) { return new Outcome(false, "진단 복제본 흐름 실패: " + e.getMessage(), null, L); }
    }
}
