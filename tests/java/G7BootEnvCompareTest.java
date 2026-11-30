package dev.muns.hengeprobe;

import java.io.File;
import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.zip.Adler32;

/** Synthetic fixtures only (ideas from tools/g7-nvram-dump-test.sh): the read-only boot environment comparison. */
public class G7BootEnvCompareTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static final int HIDDEN = 16384; static final long GUEST = 0xA00000L;

    static int add(int a, int b) { int s = a + b; return s > 0xFF ? (s & 0xFF) + 1 : s; }
    static byte[] hdr(int sig, String name, int units, boolean little) {
        byte[] n = new byte[12]; byte[] nb = name.getBytes(StandardCharsets.US_ASCII); System.arraycopy(nb, 0, n, 0, nb.length);
        int c = 0; for (byte b : n) c = add(c, b & 0xFF); c = add(c, sig); c = add(c, units & 0xFF); c = add(c, units >> 8);
        byte[] h = new byte[16]; h[0] = (byte) sig; h[1] = (byte) c;
        h[2] = (byte) (little ? units & 0xFF : units >> 8); h[3] = (byte) (little ? units >> 8 : units & 0xFF);
        System.arraycopy(n, 0, h, 4, 12); return h;
    }
    static byte[] section(String name, int units, String[][] ents, boolean little) throws Exception {
        ByteArrayOutputStream o = new ByteArrayOutputStream(); o.write(hdr(0x70, name, units, little));
        for (String[] e : ents) { o.write(e[0].getBytes(StandardCharsets.ISO_8859_1)); o.write('='); o.write(e[1].getBytes(StandardCharsets.ISO_8859_1)); o.write(0); }
        byte[] s = new byte[units * 16]; byte[] b = o.toByteArray(); System.arraycopy(b, 0, s, 0, b.length); return s;
    }
    static byte[] part(long gen, String[][] common, String[][] system, boolean little, boolean badAdler) throws Exception {
        byte[] c = section("common", 0x40, common, little), s = section("system", 0x80, system, little);
        byte[] body = new byte[12 + c.length + s.length];
        for (int i = 0; i < 4; i++) body[i] = (byte) (gen >> (8 * i));
        System.arraycopy(c, 0, body, 12, c.length); System.arraycopy(s, 0, body, 12 + c.length, s.length);
        Adler32 a = new Adler32(); a.update(body); long ad = a.getValue(); if (badAdler) ad ^= 1;
        byte[] out = new byte[20 + body.length]; System.arraycopy(hdr(0x5A, "nvram", 2, little), 0, out, 0, 16);
        for (int i = 0; i < 4; i++) out[16 + i] = (byte) (ad >> (8 * i));
        System.arraycopy(body, 0, out, 20, body.length); return out;
    }
    static byte[] aux(byte[] p1, byte[] p2) {
        byte[] img = new byte[HIDDEN + 0xC00000]; System.arraycopy("AUXMETA!".getBytes(), 0, img, 0, 8);
        if (p1 != null) System.arraycopy(p1, 0, img, (int) (HIDDEN + GUEST), p1.length);
        if (p2 != null) System.arraycopy(p2, 0, img, (int) (HIDDEN + GUEST + 0x10000), p2.length);
        return img;
    }
    /** A tiny GPT: protective MBR area untouched, header at LBA 1, one APFS entry at LBA 2. */
    static byte[] gpt(String name) {
        byte[] d = new byte[512 * 40]; byte[] h = new byte[92]; System.arraycopy("EFI PART".getBytes(), 0, h, 0, 8);
        java.nio.ByteBuffer b = java.nio.ByteBuffer.wrap(h).order(java.nio.ByteOrder.LITTLE_ENDIAN); b.putLong(72, 2); b.putInt(80, 1); b.putInt(84, 128);
        System.arraycopy(h, 0, d, 512, 92);
        int o = 1024; int[] g = {0xEF, 0x57, 0x34, 0x7C, 0x00, 0x00, 0xAA, 0x11, 0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC};
        for (int i = 0; i < 16; i++) d[o + i] = (byte) g[i];
        d[o + 32] = 40; d[o + 40] = 99;
        byte[] nm = name.getBytes(StandardCharsets.UTF_16LE); System.arraycopy(nm, 0, d, o + 56, nm.length);
        return d;
    }
    static String sha(byte[] b) throws Exception { return G7BootEnvCompare.sha256bytes(b); }

    public static void main(String[] a) throws Exception {
        Path dir = Files.createTempDirectory("bootenv");
        try {
            Path cl = Files.createDirectories(dir.resolve("clones"));
            Path c3 = Files.createDirectory(cl.resolve("clone-003")), c4 = Files.createDirectory(cl.resolve("clone-004")), c5 = Files.createDirectory(cl.resolve("clone-005"));
            Files.createDirectory(cl.resolve("junk"));
            byte[] p5 = part(5, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"fixture-sys-a", "xyz"}}, true, false);
            byte[] p6 = part(6, new String[][] {{"fixture-common-var", "c2"}}, new String[][] {{"auto-boot", "false"}, {"fixture-esc", "aÿ\u0083b"}, {"fixture-sys-a", "xyz"}}, true, false);
            byte[] p7 = part(7, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"fixture-sys-a", "xyz"}, {"only-in-four", "1"}}, true, false);
            Files.write(c3.resolve("macos_aux.img"), aux(p5, p6)); Files.write(c4.resolve("macos_aux.img"), aux(p5, p7));
            Files.write(c3.resolve("macos_disk.img"), gpt("Macintosh HD")); Files.write(c4.resolve("macos_disk.img"), gpt("Macintosh HD"));
            Files.write(c5.resolve("macos_aux.img"), aux(null, null));   // no partition, no disk
            File rom = dir.resolve("rom.bin").toFile(); Files.write(rom.toPath(), "ROMDATA".getBytes());
            check("listClones: clone folders with an AUX only, sorted", G7BootEnvCompare.listClones(dir.toFile()).size() == 3 && G7BootEnvCompare.listClones(dir.toFile()).get(0).getName().equals("clone-003"));

            // parser
            byte[] region = G7BootEnvCompare.readRegion(c3.resolve("macos_aux.img").toFile());
            check("region read at file offset 0xa04000 (hidden 16 KiB skipped), 1 MiB", region.length == 0x100000 && (region[0] & 0xFF) == 0x5A);
            java.util.List<G7BootEnvCompare.Part> ps = G7BootEnvCompare.findPartitions(region);
            check("two partitions found, both valid, Adler ok", ps.size() == 2 && ps.get(0).ok && ps.get(1).ok && ps.get(0).adlerOk && ps.get(1).adlerOk);
            check("higher generation (6) is active, 5 is not", ps.get(1).active && !ps.get(0).active && ps.get(1).generation == 6 && ps.get(0).generation == 5);
            check("header bytes 5a820200 and sections common/system", ps.get(0).headerHex.equals("5a820200") && ps.get(0).sections.get(0).name.equals("common") && ps.get(0).sections.get(1).name.equals("system") && ps.get(0).sections.get(1).bytes == 0x800);
            G7BootEnvCompare.Entry esc = ps.get(1).sections.get(1).entries.get(1);
            check("name=value entries, names as found", esc.key().equals("fixture-esc") && ps.get(1).sections.get(1).entries.get(0).key().equals("auto-boot"));
            byte[] cap = G7BootEnvCompare.unescape(new byte[] {'a', (byte) 0xff, (byte) 0x83, 'b', (byte) 0xff, 0x02});
            check("0xFF escape: 0x83 = three 0xFF, 0x02 = two zero bytes", cap.length == 7 && cap[1] == (byte) 0xff && cap[3] == (byte) 0xff && cap[4] == 'b' && cap[5] == 0 && cap[6] == 0);
            byte[] bad = aux(part(7, new String[0][], new String[][] {{"x", "y"}}, true, true), null); byte[] badRegion = new byte[0x100000]; System.arraycopy(bad, (int) (HIDDEN + GUEST), badRegion, 0, 0x100000);
            java.util.List<G7BootEnvCompare.Part> bp = G7BootEnvCompare.findPartitions(badRegion);
            check("bad Adler-32 reported, no active partition", bp.size() >= 1 && !bp.get(0).ok && !bp.get(0).adlerOk && bp.get(0).problems.get(0).contains("Adler-32 mismatch") && G7BootEnvCompare.active(bp) == null);
            check("empty region: no partition", G7BootEnvCompare.findPartitions(new byte[0x100000]).isEmpty());
            byte[] big = new byte[0x100000]; byte[] bq = part(3, new String[0][], new String[][] {{"be-var", "1"}}, false, false); System.arraycopy(bq, 0, big, 0, bq.length);
            java.util.List<G7BootEnvCompare.Part> bg = G7BootEnvCompare.findPartitions(big);
            check("big-endian only as a fallback", G7BootEnvCompare.active(bg) != null && !G7BootEnvCompare.active(bg).little && G7BootEnvCompare.active(bg).generation == 3 && !bg.get(0).ok);

            // report
            byte[] before3 = Files.readAllBytes(c3.resolve("macos_aux.img")), before4 = Files.readAllBytes(c4.resolve("macos_aux.img"));
            long mt3 = c3.resolve("macos_aux.img").toFile().lastModified();
            String r = G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-004", rom, new File(dir.toFile(), "AVPBooter.vmapple2.bin"), false);
            if (a.length > 0) System.out.println(r);
            check("ROM size and SHA-256 shown", r.contains("7 바이트, SHA-256 " + sha("ROMDATA".getBytes())) && r.contains("(없음)") == false && r.contains("읽지 못함"));
            check("GPT partition listed", r.contains("APFS 이름=\"Macintosh HD\"") && r.contains("시작LBA=40 끝LBA=99"));
            check("NVRAM header line with active marker", r.contains("generation=6 adler=ok  ACTIVE") && r.contains("file_off=0xa04000") && r.contains("guest_off=0xa00000"));
            check("entries printed as found", r.contains("auto-boot = \"false\" (5 bytes)") && r.contains("fixture-esc = \"a\\xff\\xff\\xffb\" (5 bytes)"));
            check("diff: activity partitions differ (c1/c2 and auto-boot)", r.contains("common/fixture-common-var  [clone-003: \"c2\" (2 bytes)] [clone-004: \"c1\" (2 bytes)]") && r.contains("system/auto-boot  [clone-003: \"false\""));
            check("diff: entry only in one clone", r.contains("system/only-in-four  [clone-003: 없음]") && r.contains("같은 것 1개"));
            check("report says no variable meaning is assumed", r.contains("가정하지 않았습니다"));
            String same = G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-003", rom, null, false);
            check("same clone twice refused", same.contains("두 번 골랐습니다"));
            String none = G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-005", rom, null, true);
            check("no partition / no GPT / live warning, no exception", none.contains("찾지 못했습니다") && none.contains("GPT 읽지 못함") && none.contains("부팅이 실행 중") && none.contains("활성 파티션이 없는 쪽"));
            check("bad names refused", G7BootEnvCompare.report(dir.toFile(), "../x", "clone-004", rom, null, false).contains("복제본 이름이 아닙니다") && G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-099", rom, null, false).contains("폴더가 없습니다"));

            // symlinked aux is refused
            Path c6 = Files.createDirectory(cl.resolve("clone-006")); Files.createSymbolicLink(c6.resolve("macos_aux.img"), c3.resolve("macos_aux.img"));
            check("a symlinked AUX is refused", G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-006", rom, null, false).contains("일반 파일이 아닙니다") && G7BootEnvCompare.listClones(dir.toFile()).size() == 3);
            // short aux
            Files.write(c6.resolve("x"), new byte[1]); Files.delete(c6.resolve("macos_aux.img")); Files.write(c6.resolve("macos_aux.img"), new byte[100]);
            check("a short AUX file is reported, no exception", G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-006", rom, null, false).contains("NVRAM 영역을 읽지 못했습니다"));

            // save: new file, CREATE_NEW semantic
            File files = Files.createDirectory(dir.resolve("files")).toFile();
            File s1 = G7BootEnvCompare.save(files, "clone-003", "clone-004", r);
            check("report saved as a new text file with the same content", s1 != null && s1.getName().startsWith("g7_bootenv_clone-003_clone-004_") && new String(Files.readAllBytes(s1.toPath()), StandardCharsets.UTF_8).equals(r));
            check("save never overwrites (same second -> null or other name)", s1 != null && (G7BootEnvCompare.save(files, "clone-003", "clone-004", "other") == null || new String(Files.readAllBytes(s1.toPath()), StandardCharsets.UTF_8).equals(r)));
            check("save refuses a bad name", G7BootEnvCompare.save(files, "../a", "clone-004", "x") == null);

            // read-only: nothing changed
            check("inputs unchanged (bytes, mtime), no extra files in clone folders", java.util.Arrays.equals(before3, Files.readAllBytes(c3.resolve("macos_aux.img"))) && java.util.Arrays.equals(before4, Files.readAllBytes(c4.resolve("macos_aux.img"))) && c3.resolve("macos_aux.img").toFile().lastModified() == mt3 && c3.toFile().list().length == 2 && c4.toFile().list().length == 2 && "ROMDATA".equals(new String(Files.readAllBytes(rom.toPath()))));
            // read-only files (0444) still readable
            c3.resolve("macos_aux.img").toFile().setReadOnly(); c3.resolve("macos_disk.img").toFile().setReadOnly();
            check("read-only (0444) files can be compared", G7BootEnvCompare.report(dir.toFile(), "clone-003", "clone-004", rom, null, false).contains("ACTIVE"));
        } finally {
            Files.walk(dir).sorted(java.util.Comparator.reverseOrder()).forEach(p -> { p.toFile().setWritable(true); p.toFile().delete(); });
        }
        System.out.println(failed == 0 ? "G7BOOTENVCOMPARE OK" : "G7BOOTENVCOMPARE FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }
}
