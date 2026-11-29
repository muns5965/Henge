package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.*;
import java.util.zip.*;

/** The ONE export: after clone-004 (21:23, with an analysis bundle) comes clone-003 (21:35). Whatever 003 has or lacks, a 003 export never holds 004's data, and older runs stay listed. */
public class G7RunExportTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static final long T4 = 1795955018766L, T3 = 1795955737564L;   // the real start times of clone-004 and clone-003 of 2026-11-29

    static File cboot(File fd, long t, String clone, String driver, String lagfxName) throws Exception {
        File f = new File(fd, String.format("g7_cboot_%013d.txt", t));
        String h = "g7-run-config: clone=" + clone + "; vk_driver=" + driver + ";\ng7-gpu-options: build henge=1312ec09207062685680159844228cdbbc964f64 lagfx=75ff8feeef9b65d9a247fcdf49e6a0bdf877de6f; gpu_exec=ON;\n"
            + (lagfxName == null ? "" : "g7-lagfx-log: " + lagfxName + " (the GPU log of this run)\n") + "body of " + clone + "\n";
        Files.write(f.toPath(), h.getBytes("UTF-8"));
        return f;
    }
    static File lagfx(File fd, long t, String body) throws Exception { File f = new File(fd, String.format("g7_lagfx_%013d.txt", t)); Files.write(f.toPath(), body.getBytes("UTF-8")); return f; }
    static File air(File root, long t, String marker) throws Exception {
        File run = new File(root, "run-" + G7ExecDumpExport.newId(t)); new File(run, "pipefail_aa").mkdirs();
        Files.write(new File(run, "pipefail_aa/fs.spv").toPath(), marker.getBytes("UTF-8")); return run;
    }
    static File dump(File root, long t, String marker, String vmLog) throws Exception {
        File run = new File(root, "run-" + G7ExecDumpExport.newId(t)); run.mkdirs();
        Files.write(new File(run, "g7_frame_0001.png").toPath(), marker.getBytes("UTF-8"));
        if (vmLog != null) Files.write(new File(run, "run-info.txt").toPath(), ("vm_log=" + vmLog + "\n").getBytes("UTF-8"));
        return run;
    }
    static Map<String, String> read(File zip) throws Exception {
        Map<String, String> m = new TreeMap<>();
        try (ZipFile z = new ZipFile(zip)) { for (Enumeration<? extends ZipEntry> e = z.entries(); e.hasMoreElements();) { ZipEntry ze = e.nextElement(); m.put(ze.getName(), new String(z.getInputStream(ze).readAllBytes(), "UTF-8")); } }
        return m;
    }
    static boolean has004(Map<String, String> z) { for (String v : z.values()) if (v.contains("004") || v.contains("MARK4")) return true; return false; }
    static G7ExecDumpExport.DumpRun first(List<G7ExecDumpExport.DumpRun> l) { return l.get(0); }
    static G7ExecDumpExport.DumpRun exp(File fd, G7ExecDumpExport.DumpRun r) throws Exception { return r; }

    public static void main(String[] a) throws Exception {
        // ---- scene A: both runs have the analysis bundle folder only for 004; neither has a GPU dump; 003 has NO capture folder and its lagfx log is present
        File fd = Files.createTempDirectory("runexp").toFile(), dumpRoot = new File(fd, "g7_gpudump"), airRoot = new File(fd, "g7_aircapture");
        cboot(fd, T4, "clone-004", "system", String.format("g7_lagfx_%013d.txt", T4 + 1)); lagfx(fd, T4 + 1, "LAGFX of 004 MARK4");
        cboot(fd, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1)); lagfx(fd, T3 + 1, "LAGFX of 003");
        air(airRoot, T4 + 1, "MARK4 pipefail of 004");
        List<G7ExecDumpExport.DumpRun> l = G7ExecDumpExport.unified(fd, dumpRoot, airRoot);
        check("A: both VM runs are listed (a run without a dump folder is not dropped), newest first", l.size() == 2 && l.get(0).ms == T3 && l.get(1).ms == T4);
        check("A: 003 is preselected and its label says clone-003 / driver / APK", l.get(0).label().contains("clone-003") && l.get(0).label().contains("시스템 기본") && l.get(0).label().contains("APK 1312ec0"));
        check("A: 003 has NO analysis bundle attached (004's folder is not inherited), 004 owns its bundle", l.get(0).air == null && l.get(1).air != null && l.get(0).label().contains("분석 번들 X"));
        Map<String, String> z3 = read(G7ExecDumpExport.export(fd, l.get(0), "v", "h", "l", "d").zip);
        check("A: the 003 ZIP holds 003's two logs and nothing of 004", z3.containsKey(String.format("logs/g7_cboot_%013d.txt", T3)) && z3.containsKey(String.format("logs/g7_lagfx_%013d.txt", T3 + 1)) && !has004(z3) && z3.keySet().stream().noneMatch(k -> k.startsWith("aircapture/")));
        check("A: the manifest of 003 says there is no capture folder", z3.get("export-info.txt").contains("aircapture_folder=NONE") && z3.get("export-info.txt").contains("run_clone=clone-003"));
        Map<String, String> z4 = read(G7ExecDumpExport.export(fd, l.get(1), "v", "h", "l", "d").zip);
        check("A: an explicitly chosen older run (004) exports ITS logs + bundle, labelled OLDER", z4.containsKey("aircapture/pipefail_aa/fs.spv") && z4.get("aircapture/pipefail_aa/fs.spv").contains("MARK4") && z4.containsKey(String.format("logs/g7_lagfx_%013d.txt", T4 + 1))
              && !z4.containsKey(String.format("logs/g7_lagfx_%013d.txt", T3 + 1)) && z4.get("export-info.txt").startsWith("export_of=OLDER RUN"));
        // ---- scene B: only the LATEST run has a GPU dump (named by run-info), the older run has none
        File fdB = Files.createTempDirectory("runexpB").toFile(), dB = new File(fdB, "g7_gpudump"), aB = new File(fdB, "g7_aircapture");
        cboot(fdB, T4, "clone-004", "system", String.format("g7_lagfx_%013d.txt", T4 + 1)); lagfx(fdB, T4 + 1, "L4 MARK4");
        File c3 = cboot(fdB, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1)); lagfx(fdB, T3 + 1, "L3");
        air(aB, T4 + 1, "MARK4"); dump(dB, T3 + 1, "FRAME3", c3.getName()); air(aB, T3 + 1, "PIPE3");
        List<G7ExecDumpExport.DumpRun> lb = G7ExecDumpExport.unified(fdB, dB, aB);
        Map<String, String> zb = read(G7ExecDumpExport.export(fdB, lb.get(0), "v", "h", "l", "d").zip);
        check("B: the latest run with a dump + bundle exports dump/, aircapture/ and its logs in ONE zip, none of 004", zb.get("dump/g7_frame_0001.png").equals("FRAME3") && zb.get("aircapture/pipefail_aa/fs.spv").equals("PIPE3") && !has004(zb));
        // ---- scene C: the latest run's GPU log is gone: it is said so and 004's / any other lagfx log is NOT substituted
        File fdC = Files.createTempDirectory("runexpC").toFile();
        cboot(fdC, T4, "clone-004", "system", String.format("g7_lagfx_%013d.txt", T4 + 1)); lagfx(fdC, T4 + 1, "L4 MARK4");
        cboot(fdC, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1));   // its lagfx log was never written / deleted
        List<G7ExecDumpExport.DumpRun> lc = G7ExecDumpExport.unified(fdC, new File(fdC, "x"), new File(fdC, "y"));
        Map<String, String> zc = read(G7ExecDumpExport.export(fdC, lc.get(0), "v", "h", "l", "d").zip);
        check("C: a missing GPU log is reported, and no other lagfx log is put in its place", zc.get("export-info.txt").contains("lagfx_log=NONE FOUND") && zc.keySet().stream().noneMatch(k -> k.startsWith("logs/g7_lagfx_")) && !has004(zc));
        // ---- scene D: restart = nothing is kept in memory: the same list again; and a VM log without any "g7-lagfx-log:" line (older APK) falls back to the time match
        List<G7ExecDumpExport.DumpRun> l2 = G7ExecDumpExport.unified(fd, dumpRoot, airRoot);
        check("D: listing after an app restart is identical (derived from the files only)", l2.size() == l.size() && l2.get(0).label().equals(l.get(0).label()) && l2.get(1).label().equals(l.get(1).label()));
        File fdD = Files.createTempDirectory("runexpD").toFile();
        cboot(fdD, T3, "clone-003", "system", null); lagfx(fdD, T3 + 1, "L3 old APK");
        Map<String, String> zd = read(G7ExecDumpExport.export(fdD, G7ExecDumpExport.unified(fdD, new File(fdD, "x"), new File(fdD, "y")).get(0), "v", "h", "l", "d").zip);
        check("D: an older VM log with no g7-lagfx-log line uses the time match, and says so", zd.containsKey(String.format("logs/g7_lagfx_%013d.txt", T3 + 1)) && zd.get("export-info.txt").contains("older APK"));
        // ---- scene E: folders without any VM log are listed apart and never attached to a run
        File fdE = Files.createTempDirectory("runexpE").toFile(), aE = new File(fdE, "g7_aircapture");
        cboot(fdE, T3, "clone-003", "system", null);
        air(aE, T3 - 3_600_000L, "OLDBUNDLE");   // an hour earlier: no VM log owns it
        List<G7ExecDumpExport.DumpRun> le = G7ExecDumpExport.unified(fdE, new File(fdE, "x"), aE);
        check("E: an orphan capture folder is its own entry (\"VM 로그 없음\"), not attached to 003", le.size() == 2 && le.get(0).air == null && le.get(1).cboot == null && le.get(1).label().contains("VM 로그 없음"));
        System.exit(failed == 0 ? 0 : 1);
    }
}
