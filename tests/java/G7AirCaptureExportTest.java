package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.*;
import java.util.zip.*;

public class G7AirCaptureExportTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    public static void main(String[] a) throws Exception {
        File fd = Files.createTempDirectory("aircap").toFile(), root = new File(fd, "g7_aircapture");
        String id = "20261128-225407-209"; long ms = G7ExecDumpExport.parseId(id);
        File run = new File(root, "run-" + id);
        new File(run, "pipefail_97616db90c97964c").mkdirs(); new File(run, "pipefail_5c94ee185eb48f9c").mkdirs();
        Files.write(new File(run, "pipefail_97616db90c97964c/vs.spv").toPath(), new byte[] {1, 2, 3, 4});
        Files.write(new File(run, "pipefail_97616db90c97964c/state.txt").toPath(), "s".getBytes());
        Files.write(new File(run, "pipefail_5c94ee185eb48f9c/vs.spv").toPath(), new byte[] {5});
        Files.write(new File(run, "segdump_0001.bin").toPath(), new byte[] {9, 9}); Files.write(new File(run, "segdump_0002.bin").toPath(), new byte[] {8});
        Files.write(new File(run, "rejected.air").toPath(), new byte[] {7});
        Files.write(new File(fd, String.format("g7_lagfx_%013d.txt", ms)).toPath(), "L".getBytes());              // this run's lagfx log
        Files.write(new File(fd, String.format("g7_cboot_%013d.txt", ms - 1)).toPath(), "C".getBytes());          // its VM log (opened just before)
        Files.write(new File(fd, String.format("g7_lagfx_%013d.txt", ms + 900000)).toPath(), "other".getBytes()); // another run's log
        File beD = new File(fd, String.format("g7_bootenv_%013d", ms - 1)); beD.mkdirs();                          // this run's automatic boot-environment record (same stamp as its VM log)
        for (String bn : new String[] {"before.txt", "after.txt", "diff.txt", "info.txt"}) Files.write(new File(beD, bn).toPath(), ("rec-" + bn).getBytes());
        File otherBe = new File(fd, String.format("g7_bootenv_%013d", ms + 5555)); otherBe.mkdirs(); Files.write(new File(otherBe, "before.txt").toPath(), "OTHER".getBytes());
        new File(root, "run-20260101-000000-000").mkdirs();
        List<G7ExecDumpExport.DumpRun> rs = G7AirCaptureExport.listRuns(root);
        check("two runs listed, newest first", rs.size() == 2 && rs.get(0).id.equals(id));
        int[] c = G7AirCaptureExport.count(run);
        check("count: 2 pipefail bundle folders, 2 segdump files, 1 other file (rejected.air; the files inside a bundle belong to it)", c[0] == 2 && c[1] == 2 && c[2] == 1);
        check("describe names the counts", G7AirCaptureExport.describe(rs.get(0)).contains("pipefail 2") && G7AirCaptureExport.describe(rs.get(0)).contains("segdump 2"));
        G7ExecDumpExport.Result r = G7AirCaptureExport.export(fd, rs.get(0), "v", "henge-sha", "lagfx-sha", "dev");
        Set<String> n = new TreeSet<>(); String info;
        try (ZipFile z = new ZipFile(r.zip)) {
            for (Enumeration<? extends ZipEntry> e = z.entries(); e.hasMoreElements();) n.add(e.nextElement().getName());
            info = new String(z.getInputStream(z.getEntry("export-info.txt")).readAllBytes(), "UTF-8");
            byte[] vs = z.getInputStream(z.getEntry("aircapture/pipefail_97616db90c97964c/vs.spv")).readAllBytes();
            boolean beOk = true; for (String bn : new String[] {"before.txt", "after.txt", "diff.txt", "info.txt"}) { ZipEntry be = z.getEntry("bootenv/" + bn); beOk &= be != null && new String(z.getInputStream(be).readAllBytes(), "UTF-8").equals("rec-" + bn); }
            check("air-capture ZIP: bootenv/ holds THIS run's four record files byte-exact, nothing from another run's folder", beOk && n.stream().filter(x -> x.startsWith("bootenv/")).count() == 4);
            check("a bundle file is byte-exact", Arrays.equals(vs, new byte[] {1, 2, 3, 4}));
        }
        String lg = String.format("logs/g7_lagfx_%013d.txt", ms), cb = String.format("logs/g7_cboot_%013d.txt", ms - 1);
        check("zip holds the whole run folder, THIS run's two logs (not the other run's) and the manifest",
              n.equals(new TreeSet<>(Arrays.asList("aircapture/pipefail_97616db90c97964c/vs.spv", "aircapture/pipefail_97616db90c97964c/state.txt", "aircapture/pipefail_5c94ee185eb48f9c/vs.spv",
                  "aircapture/segdump_0001.bin", "aircapture/segdump_0002.bin", "aircapture/rejected.air", lg, cb, "export-info.txt", "bootenv/before.txt", "bootenv/after.txt", "bootenv/diff.txt", "bootenv/info.txt"))));
        check("manifest: run id, counts, log names, commits", info.contains("run_id=" + id) && info.contains("pipefail_bundles=2 segdump_files=2") && info.contains("lagfx_log=g7_lagfx_")
              && info.contains("exporter_henge_commit=henge-sha") && info.contains("exporter_libapplegfx_vulkan_commit=lagfx-sha") && info.contains("unreadable_files=0"));
        check("zip name is served by the log provider's name rule", r.zip.getName().equals("g7_aircap_" + id + ".zip") && G7ExecLauncher.logFile(fd, r.zip.getName()) != null);
        check("originals untouched", new File(run, "segdump_0001.bin").length() == 2 && new File(fd, String.format("g7_lagfx_%013d.txt", ms)).isFile() && rs.get(0).dir.isDirectory());
        G7ExecDumpExport.Result r2 = G7AirCaptureExport.export(fd, rs.get(0), "v", "h", "l", "d");
        check("a second export never replaces the first", !r2.zip.equals(r.zip) && r.zip.isFile() && r2.zip.getName().endsWith("-2.zip") && G7ExecLauncher.logFile(fd, r2.zip.getName()) != null);
        check("name rule still refuses other names", G7ExecLauncher.logFile(fd, "g7_aircap_x.zip") == null && G7ExecLauncher.logFile(fd, "../g7_aircap_" + id + ".zip") == null);
        Files.delete(new File(fd, String.format("g7_lagfx_%013d.txt", ms)).toPath());
        G7ExecDumpExport.Result r3 = G7AirCaptureExport.export(fd, rs.get(0), "v", "h", "l", "d");
        try (ZipFile z = new ZipFile(r3.zip)) {
            String inf = new String(z.getInputStream(z.getEntry("export-info.txt")).readAllBytes(), "UTF-8");
            check("a missing lagfx log is said so (and the other run's log is not taken instead)", inf.contains("lagfx_log=NONE FOUND") && z.getEntry(String.format("logs/g7_lagfx_%013d.txt", ms + 900000)) == null && r3.message.contains("lagfx 로그 없음"));
        }
        boolean threw = false;
        try { G7AirCaptureExport.export(fd, new G7ExecDumpExport.DumpRun(null, id, ms, 0, 0), "v", "h", "l", "d"); } catch (java.io.IOException e) { threw = true; }
        check("a run without a folder is refused", threw);
        System.exit(failed == 0 ? 0 : 1);
    }
}
