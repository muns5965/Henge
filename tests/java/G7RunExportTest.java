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
    /** Structural check: 004's identifiers (clone name and the test marker written into its logs), never a bare "004" (numbers such as the export clock can contain it by chance). */
    static boolean has004(Map<String, String> z) {
        String[] ids = {"clone-004", "MARK4"};   // export-info of an older run may NAME the newest run's log file (the "older run" label), so file names are not evidence of a leak; content is
        for (Map.Entry<String, String> e : z.entrySet()) for (String id : ids) if (e.getKey().contains(id) || e.getValue().contains(id)) { System.out.println("has004: '" + id + "' found in " + e.getKey()); return true; }
        return false;
    }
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
        // the clone facts inside the REAL ZIP's export-info.txt (not only the string builder): origin, copy time, both source_state records and whether they agree, g7_state now
        File vmDir = new File(fd, "vm"), cq3 = new File(new File(vmDir, "clones"), "clone-003"); cq3.mkdirs();
        Files.write(new File(vmDir, "clone_origins.txt").toPath(), "clone-003 from=clone-001 source_state=in_progress t=1795900000000\n".getBytes("UTF-8"));
        Files.write(new File(cq3, "clone_state.txt").toPath(), "state=clone_complete\nsource_state=in_progress\n".getBytes("UTF-8"));
        Files.write(new File(cq3, "g7_state.txt").toPath(), "state=in_progress\n".getBytes("UTF-8"));
        String ei = read(G7ExecDumpExport.export(fd, l.get(0), "v", "h", "l", "d").zip).get("export-info.txt");
        check("A2: the ZIP's export-info.txt carries run_clone_origin / copied_at / both source_state / agree=yes / g7_state_now", ei.contains("run_clone_origin=clone-001") && ei.contains("run_clone_copied_at_ms=1795900000000") && ei.contains("run_clone_source_state_origins_txt=in_progress") && ei.contains("run_clone_source_state_clone_state_txt=in_progress") && ei.contains("run_clone_source_state_agree=yes") && ei.contains("run_clone_g7_state_now=in_progress"));
        Files.write(new File(cq3, "clone_state.txt").toPath(), "state=clone_complete\nsource_state=done\n".getBytes("UTF-8"));
        check("A2: records that disagree show agree=NO in the ZIP", read(G7ExecDumpExport.export(fd, l.get(0), "v", "h", "l", "d").zip).get("export-info.txt").contains("run_clone_source_state_agree=NO"));
        Files.delete(new File(vmDir, "clone_origins.txt").toPath());
        // the ROM hash recorded in the run's own VM log header reaches export-info.txt (an older log without it says so)
        String eiOld = read(G7ExecDumpExport.export(fd, l.get(0), "v", "h", "l", "d").zip).get("export-info.txt");
        check("A3: a log without a ROM hash says it was not recorded", eiOld.contains("run_rom_sha256=NOT RECORDED") || eiOld.contains("run_rom_sha256=UNKNOWN") || (eiOld.contains("run_rom_sha256=") && eiOld.contains("not recorded")));
        File cb3 = new File(fd, String.format("g7_cboot_%013d.txt", T3)); String t3txt = new String(Files.readAllBytes(cb3.toPath()), "UTF-8");
        Files.write(cb3.toPath(), t3txt.replace("vk_driver=system;", "vk_driver=system; rom_sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad; rom_bytes=3;").getBytes("UTF-8"));
        String eiNew = read(G7ExecDumpExport.export(fd, G7ExecDumpExport.unified(fd, dumpRoot, airRoot).get(0), "v", "h", "l", "d").zip).get("export-info.txt");
        check("A3: the ROM hash and size of the run's VM log are in the ZIP's export-info.txt", eiNew.contains("run_rom_sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") && eiNew.contains("run_rom_bytes=3"));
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

        // ---- scene F: two boots ONE SECOND apart (the second must not take the first's folder), and each owns its own
        File fdF = Files.createTempDirectory("runexpF").toFile(), aF = new File(fdF, "g7_aircapture");
        long F1 = T3, F2 = T3 + 1000;
        cboot(fdF, F1, "clone-003", "system", String.format("g7_lagfx_%013d.txt", F1 + 1)); lagfx(fdF, F1 + 1, "LF1");
        cboot(fdF, F2, "clone-004", "system", String.format("g7_lagfx_%013d.txt", F2 + 1)); lagfx(fdF, F2 + 1, "LF2 MARK4");
        air(aF, F1 + 1, "PIPE-F1"); air(aF, F2 + 1, "PIPE-F2 MARK4");
        List<G7ExecDumpExport.DumpRun> lf = G7ExecDumpExport.unified(fdF, new File(fdF, "x"), aF);
        Map<String, String> zf1 = read(G7ExecDumpExport.export(fdF, lf.get(1), "v", "h", "l", "d").zip), zf2 = read(G7ExecDumpExport.export(fdF, lf.get(0), "v", "h", "l", "d").zip);
        check("F: boots 1 s apart: the first run keeps its OWN folder and the second its own (no theft by the later boot)",
              zf1.get("aircapture/pipefail_aa/fs.spv").equals("PIPE-F1") && zf2.get("aircapture/pipefail_aa/fs.spv").equals("PIPE-F2 MARK4") && !has004(zf1));
        // ---- scene G: run-info.txt names a VM log and a lagfx log that were deleted: neither is replaced by a time guess
        File fdG = Files.createTempDirectory("runexpG").toFile(), dG = new File(fdG, "g7_gpudump");
        cboot(fdG, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1)); lagfx(fdG, T3 + 1, "L3 other run's log");
        File runG = dump(dG, T3 + 1, "FRAMEG", "g7_cboot_0000000000001.txt");   // names a VM log that does not exist
        Files.write(new File(runG, "run-info.txt").toPath(), "vm_log=g7_cboot_0000000000001.txt\nlagfx_log=g7_lagfx_0000000000002.txt\n".getBytes("UTF-8"));
        List<G7ExecDumpExport.DumpRun> lg = G7ExecDumpExport.unified(fdG, dG, new File(fdG, "y"));
        check("G: a dump whose run-info names a missing VM log is NOT given to the nearby 003 (own entry, no VM log)", lg.size() == 2 && lg.get(0).dir == null && lg.get(1).cboot == null && lg.get(1).label().contains("VM 로그 없음"));
        Map<String, String> zg = read(G7ExecDumpExport.export(fdG, lg.get(1), "v", "h", "l", "d").zip);
        check("G: its ZIP holds the dump and NO log of another run; the manifest says NOT FOUND for both named logs", zg.get("dump/g7_frame_0001.png").equals("FRAMEG") && zg.keySet().stream().noneMatch(k -> k.startsWith("logs/")) && zg.get("export-info.txt").contains("NOT FOUND: run-info.txt names g7_lagfx_0000000000002.txt")
              && zg.get("export-info.txt").contains("NOT FOUND: run-info.txt names g7_cboot_0000000000001.txt"));
        // ---- scene H: the analysis bundle lives only INSIDE the GPU dump folder (dump ON): it is counted and exported
        File fdH = Files.createTempDirectory("runexpH").toFile(), dH = new File(fdH, "g7_gpudump");
        File cH = cboot(fdH, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1)); lagfx(fdH, T3 + 1, "LH");
        File runH = dump(dH, T3 + 1, "FRAMEH", cH.getName()); new File(runH, "aircapture/pipefail_bb").mkdirs(); Files.write(new File(runH, "aircapture/pipefail_bb/fs.spv").toPath(), "PIPEH".getBytes("UTF-8"));
        Files.write(new File(runH, "aircapture/segdump_0001.bin").toPath(), new byte[] {1});
        List<G7ExecDumpExport.DumpRun> lh = G7ExecDumpExport.unified(fdH, dH, new File(fdH, "none"));
        Map<String, String> zh = read(G7ExecDumpExport.export(fdH, lh.get(0), "v", "h", "l", "d").zip);
        check("H: pipefail/segdump inside the dump folder are counted in the list label and the manifest, and exported", lh.get(0).label().contains("pipefail 1/segdump 1") && zh.get("export-info.txt").contains("pipefail_bundles=1 (aircapture 0, dump 1)") && zh.get("dump/aircapture/pipefail_bb/fs.spv").equals("PIPEH"));
        // ---- scene I: run-info's vm_log disagrees with the clock: the NAME wins (the dump is listed under the log it names, not the nearest one)
        File fdI = Files.createTempDirectory("runexpI").toFile(), dI = new File(fdI, "g7_gpudump");
        File c4 = cboot(fdI, T4, "clone-004", "system", String.format("g7_lagfx_%013d.txt", T4 + 1)); lagfx(fdI, T4 + 1, "L4 MARK4");
        cboot(fdI, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1)); lagfx(fdI, T3 + 1, "L3");
        dump(dI, T3 + 1, "FRAMEI MARK4", c4.getName());   // made at 003's time but its run-info says it belongs to 004's VM log
        List<G7ExecDumpExport.DumpRun> li = G7ExecDumpExport.unified(fdI, dI, new File(fdI, "none"));
        check("I: a dump whose run-info names 004's VM log belongs to 004 even though 003 started closer in time", li.get(0).dir == null && li.get(1).dir != null);
        // ---- scene J: an orphan dump (no VM log at all) really exports, with no log of any other run
        File fdJ = Files.createTempDirectory("runexpJ").toFile(), dJ = new File(fdJ, "g7_gpudump");
        cboot(fdJ, T4, "clone-004", "system", String.format("g7_lagfx_%013d.txt", T4 + 1)); lagfx(fdJ, T4 + 1, "L4 MARK4");
        dump(dJ, T3 - 7_200_000L, "ORPHANFRAME", null);
        List<G7ExecDumpExport.DumpRun> lj = G7ExecDumpExport.unified(fdJ, dJ, new File(fdJ, "none"));
        Map<String, String> zj = read(G7ExecDumpExport.export(fdJ, lj.get(1), "v", "h", "l", "d").zip);
        check("J: an orphan dump exports as its own ZIP: dump files, and no log of another run", lj.size() == 2 && lj.get(1).cboot == null && zj.get("dump/g7_frame_0001.png").equals("ORPHANFRAME") && zj.keySet().stream().noneMatch(k -> k.startsWith("logs/")) && !has004(zj));
        // ---- scene K: a NEW capture folder carries run-info.txt (vm_log): that exact name decides, whatever the clock says
        File fdK = Files.createTempDirectory("runexpK").toFile(), aK = new File(fdK, "g7_aircapture");
        File k4 = cboot(fdK, T4, "clone-004", "system", String.format("g7_lagfx_%013d.txt", T4 + 1)); lagfx(fdK, T4 + 1, "L4 MARK4");
        cboot(fdK, T3, "clone-003", "system", String.format("g7_lagfx_%013d.txt", T3 + 1)); lagfx(fdK, T3 + 1, "L3");
        File ak = air(aK, T3 + 5, "PIPE-K MARK4"); Files.write(new File(ak, "run-info.txt").toPath(), ("vm_log=" + k4.getName() + "\n").getBytes("UTF-8"));   // made near 003's start, but its run-info says 004
        List<G7ExecDumpExport.DumpRun> lk = G7ExecDumpExport.unified(fdK, new File(fdK, "x"), aK);
        check("K: a capture folder whose run-info names 004's VM log belongs to 004, not to the nearer 003", lk.get(0).air == null && lk.get(1).air != null);
        System.exit(failed == 0 ? 0 : 1);
    }
}
