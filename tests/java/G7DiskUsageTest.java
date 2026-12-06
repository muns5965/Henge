package dev.muns.hengeprobe;

import java.io.File;
import java.io.RandomAccessFile;
import java.nio.file.Files;
import java.util.List;

/** G7Storage.diskUsage / usageSummary / lowSpaceWarning on a plain JVM with temp files (HOST_SIZER = du, no Android classes). Nothing real is touched. */
public class G7DiskUsageTest {
    static int fails = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fails++; }
    static G7Storage.UsageRow row(List<G7Storage.UsageRow> l, String label) { for (G7Storage.UsageRow r : l) if (r.label.equals(label)) return r; return null; }
    static void sparse(File f, long len) throws Exception { try (RandomAccessFile r = new RandomAccessFile(f, "rw")) { r.setLength(len); r.seek(0); r.write(1); } }

    public static void main(String[] x) throws Exception {
        File vm = Files.createTempDirectory("g7du").toFile();
        try {
            long big = 256L << 20;
            sparse(new File(vm, "macos_disk.img"), big);                                      // sparse: logical big, physical ~4 KiB
            Files.write(new File(vm, "macos_aux.img").toPath(), new byte[3 * 4096]);          // regular, fully written
            File c1 = new File(vm, "clones/clone-001"); c1.mkdirs();
            sparse(new File(c1, "macos_disk.cow"), 64L << 20);                                // COW overlay
            File c2 = new File(vm, "clones/clone-002"); c2.mkdirs();
            Files.write(new File(c2, "macos_aux.img").toPath(), new byte[4096]);
            new File(vm, "clones/not-a-clone").mkdirs();
            File target = new File(vm, "target.bin"); sparse(target, 128L << 20);
            Files.createSymbolicLink(new File(vm, G7ExecLauncher.IPSW_NAME).toPath(), target.toPath());   // symlink as the IPSW: not followed

            List<G7Storage.UsageRow> u = G7Storage.diskUsage(vm, G7Storage.HOST_SIZER);
            G7Storage.UsageRow d = row(u, "macos_disk.img"), a = row(u, "macos_aux.img"), cow = row(u, "clones/clone-001/macos_disk.cow");
            System.out.println("INFO disk logical=" + d.logical + " allocated=" + d.allocated + " aux allocated=" + a.allocated + " cow logical=" + cow.logical + " allocated=" + cow.allocated);
            check("sparse disk: logical = 256 MiB", d.exists && d.logical == big);
            check("sparse disk: physical measured and much smaller than logical", d.allocated >= 0 && d.allocated < d.logical / 8 && d.sparse());
            check("regular file: logical 12288, physical >= logical, not sparse", a.logical == 3 * 4096 && a.allocated >= a.logical && !a.sparse());
            check("COW overlay in clone-001 is listed, sparse", cow != null && cow.exists && cow.kind.equals("cow") && cow.logical == (64L << 20) && cow.sparse());
            check("clone-002 aux listed, clone-002 disk listed as missing", row(u, "clones/clone-002/macos_aux.img").exists && !row(u, "clones/clone-002/macos_disk.img").exists);
            check("folder not named clone-NNN ignored", row(u, "clones/not-a-clone/macos_disk.img") == null);
            G7Storage.UsageRow ip = row(u, G7ExecLauncher.IPSW_NAME);
            check("symlink IPSW: reported as link, not followed (logical 0, physical 0)", ip.exists && ip.symlink && ip.logical == 0 && ip.allocated == 0);
            Files.delete(new File(vm, G7ExecLauncher.IPSW_NAME).toPath());
            G7Storage.UsageRow miss = row(G7Storage.diskUsage(vm, G7Storage.HOST_SIZER), G7ExecLauncher.IPSW_NAME);
            check("missing IPSW: exists=false, zeros", miss != null && !miss.exists && miss.logical == 0 && miss.allocated == 0);
            check("target of the link is unchanged", target.length() == (128L << 20));

            G7Storage.UsageRow bad = row(G7Storage.diskUsage(vm, f -> { throw new java.io.IOException("x"); }), "macos_disk.img");
            check("sizer failure: allocated -1 (not 0), logical still known", bad.allocated == -1 && bad.logical == big && !bad.sparse());

            String s = G7Storage.usageSummary(vm, G7Storage.HOST_SIZER, 5L << 30);
            System.out.println(s);
            check("summary: lists existing files with 희소 mark, free space, skips missing", s.contains("macos_disk.img") && s.contains("희소 파일") && s.contains("기기 여유 공간: 5.0 GB") && !s.contains("clone-002/macos_disk.img"));
            File empty = Files.createTempDirectory("g7du-e").toFile();
            check("summary on an empty dir: (파일 없음)", G7Storage.usageSummary(empty, G7Storage.HOST_SIZER, 0).contains("(파일 없음)"));
            empty.delete();
            check("summary with unmeasurable file says 최소", G7Storage.usageSummary(vm, f -> { throw new java.io.IOException("x"); }, 1).contains("측정 불가"));

            check("lowSpaceWarning: enough -> null", G7Storage.lowSpaceWarning(100, 100) == null && G7Storage.lowSpaceWarning(100, 101) == null);
            String w = G7Storage.lowSpaceWarning(17L << 30, 10L << 30);
            check("lowSpaceWarning: short -> Korean text with needed/free/shortfall", w != null && w.contains("여유 공간이 부족") && w.contains("17.0 GB") && w.contains("10.0 GB") && w.contains("7.0 GB 부족"));
        } finally {
            try (java.util.stream.Stream<java.nio.file.Path> w = Files.walk(vm.toPath())) { w.sorted(java.util.Comparator.reverseOrder()).forEach(p -> p.toFile().delete()); }
        }
        System.out.println(fails == 0 ? "ALL PASS" : fails + " FAIL");
        System.exit(fails == 0 ? 0 : 1);
    }
}
