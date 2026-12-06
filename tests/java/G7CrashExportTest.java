package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/** G7CrashExport on a plain JVM: the ZIP is built with no boot ever started, includes every record that exists, names every missing one, cuts a huge VM log to its tail, never touches the originals. */
public class G7CrashExportTest {
    static int fail = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fail++; }
    static Map<String, String> read(File z) throws Exception {
        Map<String, String> m = new HashMap<>();
        try (ZipFile zf = new ZipFile(z)) {
            for (java.util.Enumeration<? extends ZipEntry> e = zf.entries(); e.hasMoreElements();) { ZipEntry en = e.nextElement(); m.put(en.getName(), new String(zf.getInputStream(en).readAllBytes(), StandardCharsets.ISO_8859_1)); }
        }
        return m;
    }
    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("g7ce").toFile();
        // 1) nothing at all: still a ZIP, with every record named as missing
        G7CrashExport.Result r0 = G7CrashExport.export(d, null, "app v", "hh", "ll", "dev", 1700000001000L);
        Map<String, String> m0 = read(r0.zip);
        String i0 = m0.get("crash-export-info.txt");
        check("empty install: a ZIP is made", r0.zip.isFile() && i0 != null);
        check("empty install: every missing record is named missing, none invented", i0.contains("java_crash_record=MISSING") && i0.contains("boot_step_record=MISSING") && i0.contains("exit_info=MISSING") && i0.contains("native_tombstones=0") && i0.contains("vm_logs=0"));
        check("build identity is in the info", i0.contains("app_version=app v") && i0.contains("henge_commit=hh") && i0.contains("libapplegfx_vulkan_commit=ll"));
        check("members list is the last entry and only info + members exist", m0.containsKey("export-members.txt") && m0.size() == 2);
        // 2) everything present
        Files.write(new File(d, G7CrashLog.FILE).toPath(), "2026 thread=main last=x\njava.lang.RuntimeException: boom\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(d, G7CrashLog.STEPS).toPath(), "10:00:00.001 BOOT-STEP-01 pressed\n10:00:00.050 BOOT-STEP-04 spawn\n".getBytes(StandardCharsets.UTF_8));
        File te = new File(d, "g7exitinfo"); te.mkdirs();
        Files.write(new File(te, "tombstone_12_34.pb").toPath(), new byte[] {1, 2, 3});
        Files.write(new File(te, "other.txt").toPath(), new byte[] {9});
        for (int i = 1; i <= 5; i++) Files.write(new File(d, "g7_cboot_" + (1700000000000L + i) + ".txt").toPath(), ("vm log " + i + "\n").getBytes(StandardCharsets.UTF_8));
        Files.write(new File(d, "g7_lagfx_1700000000001.txt").toPath(), "not taken".getBytes(StandardCharsets.UTF_8));
        byte[] before = Files.readAllBytes(new File(d, G7CrashLog.FILE).toPath());
        G7CrashExport.Result r1 = G7CrashExport.export(d, "시스템 종료 기록 CRASH_NATIVE pid=12\n", "app v", "hh", "ll", "dev", 1700000002000L);
        Map<String, String> m1 = read(r1.zip);
        check("java crash record is inside, byte for byte", m1.get(G7CrashLog.FILE) != null && m1.get(G7CrashLog.FILE).equals(new String(before, StandardCharsets.ISO_8859_1)));
        check("boot step record is inside and ends with the last step", m1.get(G7CrashLog.STEPS).endsWith("BOOT-STEP-04 spawn\n"));
        check("exit info text is inside", m1.get("exit-info.txt") != null && m1.get("exit-info.txt").contains("CRASH_NATIVE"));
        check("the kept tombstone is inside, other files of that folder are not", m1.containsKey("g7exitinfo/tombstone_12_34.pb") && !m1.containsKey("g7exitinfo/other.txt"));
        check("only the 3 newest VM logs are taken, newest first by name", m1.containsKey("logs/g7_cboot_1700000000005.txt") && m1.containsKey("logs/g7_cboot_1700000000003.txt") && !m1.containsKey("logs/g7_cboot_1700000000002.txt"));
        check("the lagfx log is not part of this ZIP", !m1.containsKey("logs/g7_lagfx_1700000000001.txt"));
        check("info says present for both records", m1.get("crash-export-info.txt").contains("java_crash_record=present") && m1.get("crash-export-info.txt").contains("boot_step_record=present") && m1.get("crash-export-info.txt").contains("native_tombstones=1"));
        check("a second export the same millisecond gets another name, the first is untouched", G7CrashExport.export(d, null, "v", "h", "l", "d", 1700000002000L).zip.getName().endsWith("-2.zip") && r1.zip.isFile());
        check("the originals are unchanged", java.util.Arrays.equals(before, Files.readAllBytes(new File(d, G7CrashLog.FILE).toPath())) && new File(d, "g7_cboot_1700000000001.txt").isFile());
        check("the export name is one the log provider hands out", G7ExecLauncher.logFile(d, r1.zip.getName()) != null && G7ExecLauncher.logFile(d, "g7_crash_export_12.zip") == null);
        // 2b) the runner's independent perf files (g7_perf_<stamp>/g7_perf.csv + g7_perf_summary.json): the newest three folders are taken, byte for byte, the .tmp of an interrupted rewrite is not, nothing is deleted
        for (int i = 1; i <= 4; i++) {
            File pd = new File(d, "g7_perf_" + (1700000000000L + i)); pd.mkdirs();
            Files.write(new File(pd, "g7_perf.csv").toPath(), ("schema,seq\n1," + i + "\n").getBytes(StandardCharsets.UTF_8));
            if (i != 3) Files.write(new File(pd, "g7_perf_summary.json").toPath(), ("{\"seq\": " + i + "}\n").getBytes(StandardCharsets.UTF_8));
            if (i == 4) Files.write(new File(pd, "g7_perf_summary.json.tmp").toPath(), "{\"seq\": 9".getBytes(StandardCharsets.UTF_8));
        }
        Files.write(new File(d, "g7_perf_1700000000009").toPath(), "a file, not a folder".getBytes(StandardCharsets.UTF_8));
        Map<String, String> mp = read(G7CrashExport.export(d, null, "v", "h", "l", "d", 1700000002500L).zip);
        check("perf: the 3 newest perf folders are in the ZIP, the oldest is not", mp.containsKey("perf/g7_perf_1700000000004/g7_perf.csv") && mp.containsKey("perf/g7_perf_1700000000002/g7_perf.csv") && !mp.containsKey("perf/g7_perf_1700000000001/g7_perf.csv"));
        check("perf: file contents are byte for byte, the .tmp is not taken, a folder without a summary is listed as MISSING (not invented)", "{\"seq\": 4}\n".equals(mp.get("perf/g7_perf_1700000000004/g7_perf_summary.json")) && !mp.containsKey("perf/g7_perf_1700000000004/g7_perf_summary.json.tmp") && !mp.containsKey("perf/g7_perf_1700000000003/g7_perf_summary.json") && mp.get("crash-export-info.txt").contains("perf_file=g7_perf_1700000000003/g7_perf_summary.json MISSING") && mp.get("crash-export-info.txt").contains("perf_dirs=3"));
        check("perf: nothing was deleted or changed", new File(d, "g7_perf_1700000000001/g7_perf.csv").isFile() && new File(d, "g7_perf_1700000000004/g7_perf_summary.json.tmp").isFile());
        // 3) a huge VM log is cut to its tail
        File big = new File(d, "g7_cboot_1700000000009.txt");
        try (java.io.RandomAccessFile f = new java.io.RandomAccessFile(big, "rw")) { f.setLength(G7CrashExport.MAX_LOG_BYTES + 100); f.seek(G7CrashExport.MAX_LOG_BYTES + 92); f.write("THE-END\n".getBytes(StandardCharsets.UTF_8)); }
        Map<String, String> m2 = read(G7CrashExport.export(d, null, "v", "h", "l", "d", 1700000003000L).zip);
        String tail = m2.get("logs/g7_cboot_1700000000009.txt");
        check("a huge VM log is cut to its last bytes and still ends with the end", tail != null && tail.length() == G7CrashExport.MAX_LOG_BYTES && tail.endsWith("THE-END\n"));
        check("the cut is stated in the info", m2.get("crash-export-info.txt").contains("cut to the last"));
        check("no refusal recorded: the info says so", m2.get("crash-export-info.txt").contains("start_refusals=0"));
        java.nio.file.Files.write(new File(d, "g7_start_refused_1700000009000.txt").toPath(), "g7-start-refused v1\nreason=x\n".getBytes());
        java.nio.file.Files.write(new File(d, "g7_start_refused_1700000009000-1.txt").toPath(), "g7-start-refused v1\nreason=y\n".getBytes());
        Map<String, String> m3 = read(G7CrashExport.export(d, null, "v", "h", "l", "d", 1700000004000L).zip);
        check("refusal records go into the ZIP under refused/ and are named in the info as refusals (not crashes)", m3.containsKey("refused/g7_start_refused_1700000009000.txt") && m3.containsKey("refused/g7_start_refused_1700000009000-1.txt") && m3.get("crash-export-info.txt").contains("start_refusals=2") && m3.get("crash-export-info.txt").contains("not crashes"));
        System.out.println(fail == 0 ? "ALL PASS" : fail + " FAILED");
        System.exit(fail == 0 ? 0 : 1);
    }
}
