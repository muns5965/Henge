package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;

/**
 * An external Vulkan driver (for example a Mesa Turnip build) the person adds from a file. Two jobs:
 * (1) {@link #inspect(File)} reads the file read-only and checks that it is a 64-bit little-endian AArch64 shared library that exports the Vulkan ICD entry point,
 * (2) {@link #importFrom(InputStream, File, long)} copies a chosen file into the app's private driver folder under the name "ext-" + 12 hex digits of its SHA-256 + ".so",
 *     only if (1) accepts it. The runner checks the same things again before it loads anything. Nothing here loads or runs the file.
 * The check proves the file's shape, NOT that it works on a given GPU or that it is safe: it is native code the person chose to trust.
 */
final class G7ExternalDriver {
    private G7ExternalDriver() {}
    static final long MAX_BYTES = 256L * 1024 * 1024, MIN_BYTES = 4096;
    static final String ICD_SYMBOL = "vk_icdGetInstanceProcAddr";

    static final class Info {
        final boolean ok; final String reason; final String sha256; final long bytes; final int vkExports; final String storedName;
        Info(boolean ok, String reason, String sha256, long bytes, int vkExports) {
            this.ok = ok; this.reason = reason; this.sha256 = sha256; this.bytes = bytes; this.vkExports = vkExports;
            this.storedName = sha256 == null ? null : storedNameOf(sha256);
        }
        String summary() { return ok ? "SHA-256 " + sha256 + " · " + bytes + " B · vk* 내보내기 " + vkExports + "개" : "거부: " + reason; }
    }

    static String storedNameOf(String sha256) { return "ext-" + sha256.substring(0, 12) + ".so"; }

    /** True for the only names the runner accepts for an external driver. */
    static boolean isStoredName(String n) { return n != null && n.matches("ext-[0-9a-f]{12}\\.so"); }

    static String sha256Of(File f) throws IOException {
        try (InputStream in = Files.newInputStream(f.toPath())) {
            MessageDigest md = MessageDigest.getInstance("SHA-256"); byte[] b = new byte[1 << 16]; int n;
            while ((n = in.read(b)) > 0) md.update(b, 0, n);
            StringBuilder s = new StringBuilder(); for (byte x : md.digest()) s.append(String.format("%02x", x & 0xff));
            return s.toString();
        } catch (java.security.NoSuchAlgorithmException e) { throw new IOException(e); }
    }

    /** Read-only structural check. Never throws for a bad file: the reason is in the result. */
    static Info inspect(File f) {
        long len = f.length();
        if (!f.isFile()) return new Info(false, "파일이 아닙니다", null, len, 0);
        if (len < MIN_BYTES || len > MAX_BYTES) return new Info(false, "크기가 비정상입니다(" + len + " B)", null, len, 0);
        String sha;
        try { sha = sha256Of(f); } catch (IOException e) { return new Info(false, "읽지 못했습니다", null, len, 0); }
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
            byte[] h = new byte[64]; r.readFully(h);
            if (h[0] != 0x7f || h[1] != 'E' || h[2] != 'L' || h[3] != 'F') return new Info(false, "ELF 파일이 아닙니다", sha, len, 0);
            if (h[4] != 2) return new Info(false, "64비트 ELF가 아닙니다", sha, len, 0);
            if (h[5] != 1) return new Info(false, "리틀 엔디언이 아닙니다", sha, len, 0);
            ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN);
            if (b.getShort(16) != 3) return new Info(false, "공유 라이브러리(ET_DYN)가 아닙니다", sha, len, 0);
            if (b.getShort(18) != 183) return new Info(false, "AArch64용이 아닙니다(e_machine=" + (b.getShort(18) & 0xffff) + ")", sha, len, 0);
            long shoff = b.getLong(0x28); int shentsize = b.getShort(0x3A) & 0xffff, shnum = b.getShort(0x3C) & 0xffff;
            if (shoff <= 0 || shentsize != 64 || shnum < 2 || shoff + (long) shnum * 64 > len) return new Info(false, "섹션 표가 올바르지 않습니다", sha, len, 0);
            byte[] sh = new byte[shnum * 64]; r.seek(shoff); r.readFully(sh);
            ByteBuffer s = ByteBuffer.wrap(sh).order(ByteOrder.LITTLE_ENDIAN);
            int dynsym = -1;
            for (int i = 0; i < shnum; i++) if (s.getInt(i * 64 + 4) == 11) { dynsym = i; break; }   // SHT_DYNSYM
            if (dynsym < 0) return new Info(false, "동적 심볼 표가 없습니다", sha, len, 0);
            long symOff = s.getLong(dynsym * 64 + 0x18), symSize = s.getLong(dynsym * 64 + 0x20); int link = s.getInt(dynsym * 64 + 0x28);
            if (link <= 0 || link >= shnum) return new Info(false, "문자열 표 연결이 올바르지 않습니다", sha, len, 0);
            long strOff = s.getLong(link * 64 + 0x18), strSize = s.getLong(link * 64 + 0x20);
            if (symOff < 0 || symSize <= 0 || symSize > 64L << 20 || symOff + symSize > len || strOff < 0 || strSize <= 0 || strSize > 64L << 20 || strOff + strSize > len) return new Info(false, "심볼 표 범위가 올바르지 않습니다", sha, len, 0);
            byte[] sym = new byte[(int) symSize], str = new byte[(int) strSize];
            r.seek(symOff); r.readFully(sym); r.seek(strOff); r.readFully(str);
            ByteBuffer y = ByteBuffer.wrap(sym).order(ByteOrder.LITTLE_ENDIAN);
            boolean icd = false; int vk = 0;
            for (int o = 0; o + 24 <= sym.length; o += 24) {
                int nameOff = y.getInt(o); int shndx = y.getShort(o + 6) & 0xffff;
                if (shndx == 0 || nameOff <= 0 || nameOff >= str.length) continue;   // undefined imports and the null entry do not count as exports
                int e = nameOff; while (e < str.length && str[e] != 0) e++;
                String name = new String(str, nameOff, e - nameOff, StandardCharsets.ISO_8859_1);
                if (name.equals(ICD_SYMBOL)) icd = true;
                if (name.startsWith("vk")) vk++;
            }
            if (!icd) return new Info(false, "Vulkan ICD 진입점(" + ICD_SYMBOL + ")을 내보내지 않습니다", sha, len, vk);
            return new Info(true, "", sha, len, vk);
        } catch (IOException | RuntimeException e) { return new Info(false, "ELF 구조를 읽지 못했습니다", sha, len, 0); }
    }

    /** Copies a chosen file into dir as ext-<sha12>.so when it passes {@link #inspect}. Returns the Info; ok=false leaves nothing behind. Same content twice = same name, no second copy. */
    static Info importFrom(InputStream in, File dir, long maxBytes) {
        File part = null;
        try {
            if (!dir.isDirectory() && !dir.mkdirs()) return new Info(false, "드라이버 폴더를 만들지 못했습니다", null, 0, 0);
            part = File.createTempFile("import-", ".part", dir);
            long total = 0; byte[] b = new byte[1 << 16]; int n;
            try (java.io.OutputStream out = Files.newOutputStream(part.toPath())) {
                while ((n = in.read(b)) > 0) { total += n; if (total > Math.min(maxBytes, MAX_BYTES)) { return new Info(false, "파일이 너무 큽니다", null, total, 0); } out.write(b, 0, n); }
            }
            Info i = inspect(part);
            if (!i.ok) return i;
            File dst = new File(dir, i.storedName);
            if (dst.isFile() && dst.length() == i.bytes) return i;   // already there (the name carries the hash)
            Files.move(part.toPath(), dst.toPath(), StandardCopyOption.ATOMIC_MOVE);
            part = null;
            return i;
        } catch (IOException e) { return new Info(false, "가져오지 못했습니다: " + e.getClass().getSimpleName(), null, 0, 0); }
        finally { if (part != null) part.delete(); }
    }
}
