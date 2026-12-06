package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.List;
import java.util.zip.ZipOutputStream;

/**
 * One ZIP of what is needed to find out why the app (or a boot start) died, usable after a relaunch and WITHOUT any finished or even started boot:
 * the Java crash record (g7_app_crash.txt), the boot-start step record (g7_boot_steps.txt), the text of the system's process-exit records (ApplicationExitInfo),
 * the native tombstones the app already kept (g7exitinfo/), the newest VM run logs (g7_cboot_*) and the build identity. Files that do not exist are listed as
 * missing in crash-export-info.txt, never invented. READ-ONLY on everything that exists; only the new ZIP is written (CREATE_NEW). No Android classes: runs on a plain JVM.
 */
final class G7CrashExport {
    private G7CrashExport() {}
    static final int MAX_CBOOT = 3, MAX_REFUSED = 10, MAX_PERF = 3;                    // newest VM logs taken
    static final long MAX_LOG_BYTES = 8L * 1024 * 1024; // one VM log is cut to its LAST 8 MiB (the end is where a death shows)
    static final String PREFIX = "g7_crash_export_";

    static final class Result { File zip; String message; int members; }

    static Result export(File filesDir, String exitInfoText, String appVersion, String hengeSha, String lagfxSha, String device, long nowMs) throws IOException {
        Result r = new Result();
        File zip = null;
        for (int n = 1; n <= 20 && zip == null; n++) {
            File c = new File(filesDir, PREFIX + nowMs + (n == 1 ? "" : "-" + n) + ".zip");
            if (!c.exists()) zip = c;
        }
        if (zip == null) throw new IOException("no free export name");
        File crash = new File(filesDir, G7CrashLog.FILE), steps = new File(filesDir, G7CrashLog.STEPS);
        File[] tomb = new File(filesDir, "g7exitinfo").listFiles((d, n) -> n.startsWith("tombstone_") && n.endsWith(".pb"));
        List<File> tombs = tomb == null ? new ArrayList<File>() : new ArrayList<>(Arrays.asList(tomb));
        List<File> cboots = newestCboot(filesDir, MAX_CBOOT);
        StringBuilder m = new StringBuilder("g7 crash export v1\n");
        m.append("app_version=").append(appVersion).append('\n');
        m.append("henge_commit=").append(hengeSha).append('\n');
        m.append("libapplegfx_vulkan_commit=").append(lagfxSha).append('\n');
        m.append("device=").append(device).append('\n');
        m.append("exported_at_ms=").append(nowMs).append('\n');
        m.append("java_crash_record=").append(present(crash)).append("   (g7_app_crash.txt: uncaught Java exceptions, written before the process died)\n");
        m.append("boot_step_record=").append(present(steps)).append("   (g7_boot_steps.txt: the LAST line is the last step entered by the newest boot start)\n");
        m.append("exit_info=").append(exitInfoText == null || exitInfoText.isEmpty() ? "MISSING (could not be read: API < 30 or the system gave none)" : "exit-info.txt").append('\n');
        m.append("native_tombstones=").append(tombs.size()).append(tombs.isEmpty() ? " (none kept: no native crash record had a trace, or the system gave no trace)" : "").append('\n');
        m.append("vm_logs=").append(cboots.size()).append(cboots.isEmpty() ? " (none: a normal boot never started on this install)" : "").append('\n');
        for (File f : cboots) m.append("vm_log_file=").append(f.getName()).append(" bytes=").append(f.length()).append(f.length() > MAX_LOG_BYTES ? " (cut to the last " + MAX_LOG_BYTES + " bytes)" : "").append('\n');
        List<File> refused = G7StartRefusal.all(filesDir); if (refused.size() > MAX_REFUSED) refused = new ArrayList<>(refused.subList(refused.size() - MAX_REFUSED, refused.size()));
        m.append("start_refusals=").append(refused.size()).append(refused.isEmpty() ? " (none recorded: no boot request was refused before the VM started)" : " (g7_start_refused_*: the request was refused BEFORE a VM log existed; not crashes)").append('\n');
        for (File f : refused) m.append("start_refusal_file=").append(f.getName()).append(" bytes=").append(f.length()).append('\n');
        List<File> perfs = newestPerfDirs(filesDir, MAX_PERF);   // the runner's independent perf files (g7_perf_<stamp>/g7_perf.csv, g7_perf_summary.json): small, and not subject to the VM log's size cap
        m.append("perf_dirs=").append(perfs.size()).append(perfs.isEmpty() ? " (none: no run since this feature, or the runner could not make the folder)" : " (g7_perf_<stamp>/: g7_perf.csv per 10 s + g7_perf_summary.json, rewritten atomically; counters/measured values, empty/null = not available)").append('\n');
        for (File d : perfs) for (String leaf : PERF_FILES) { File f = new File(d, leaf); m.append("perf_file=").append(d.getName()).append('/').append(leaf).append(f.isFile() ? " bytes=" + f.length() : leaf.equals("g7_wb_audit.json") ? " (not made: LAGFX_WB_AUDIT was off, or the library has no audit summary)" : " MISSING").append('\n'); }
        m.append("note=originals are not deleted or changed; a native crash is only visible as a CRASH_NATIVE line in exit-info.txt and, when the system gave one, a tombstone\n");
        G7ExecDumpExport.Tally t = new G7ExecDumpExport.Tally();
        try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(zip.toPath(), StandardOpenOption.CREATE_NEW))) {
            G7ExecDumpExport.put(z, "crash-export-info.txt", m.toString().getBytes(StandardCharsets.UTF_8), t);
            if (crash.isFile()) G7ExecDumpExport.putFile(z, G7CrashLog.FILE, crash, t);
            if (steps.isFile()) G7ExecDumpExport.putFile(z, G7CrashLog.STEPS, steps, t);
            if (exitInfoText != null && !exitInfoText.isEmpty()) G7ExecDumpExport.put(z, "exit-info.txt", exitInfoText.getBytes(StandardCharsets.UTF_8), t);
            for (File f : tombs) G7ExecDumpExport.putFile(z, "g7exitinfo/" + f.getName(), f, t);
            for (File f : cboots) putTail(z, "logs/" + f.getName(), f, t);
            for (File f : refused) G7ExecDumpExport.putFile(z, "refused/" + f.getName(), f, t);
            for (File d : perfs) for (String leaf : PERF_FILES) { File f = new File(d, leaf); if (f.isFile()) G7ExecDumpExport.putFile(z, "perf/" + d.getName() + "/" + leaf, f, t); }   // read-only; the .tmp of an interrupted rewrite is not taken
            G7ExecDumpExport.put(z, G7ExecDumpExport.MEMBERS, t.text().getBytes(StandardCharsets.UTF_8));
            r.members = 1;
        } catch (IOException | RuntimeException e) {
            try { Files.deleteIfExists(zip.toPath()); } catch (IOException ignored) { }   // only this half-written new file, never anything older
            throw new IOException("ZIP write failed: " + e.getMessage(), e);
        }
        r.zip = zip;
        r.message = zip.getName() + " (java 오류 기록 " + (crash.isFile() ? "있음" : "없음") + ", 부팅 단계 기록 " + (steps.isFile() ? "있음" : "없음") + ", 종료 기록 " + (exitInfoText == null || exitInfoText.isEmpty() ? "없음" : "있음") + ", tombstone " + tombs.size() + "개, VM 로그 " + cboots.size() + "개)";
        return r;
    }

    private static String present(File f) { return f.isFile() ? "present " + f.length() + " bytes" : "MISSING (file does not exist)"; }

    static final String[] PERF_FILES = { "g7_perf.csv", "g7_perf_summary.json", "g7_wb_audit.json" };
    /** The newest `max` g7_perf_<13 digits> folders (by name = by run start). */
    static List<File> newestPerfDirs(File filesDir, int max) {
        File[] l = filesDir.listFiles((d, n) -> n.matches("g7_perf_[0-9]{13}") && new File(d, n).isDirectory());
        if (l == null) return new ArrayList<>();
        Arrays.sort(l, Comparator.comparing(File::getName).reversed());
        return new ArrayList<>(Arrays.asList(l).subList(0, Math.min(max, l.length)));
    }

    static List<File> newestCboot(File filesDir, int max) {
        File[] l = filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        if (l == null) return new ArrayList<>();
        Arrays.sort(l, Comparator.comparing(File::getName).reversed());
        return new ArrayList<>(Arrays.asList(l).subList(0, Math.min(max, l.length)));
    }

    private static void putTail(ZipOutputStream z, String name, File f, G7ExecDumpExport.Tally t) throws IOException {
        if (f.length() <= MAX_LOG_BYTES) { G7ExecDumpExport.putFile(z, name, f, t); return; }
        byte[] b = new byte[(int) MAX_LOG_BYTES];
        try (java.io.RandomAccessFile in = new java.io.RandomAccessFile(f, "r")) { in.seek(f.length() - MAX_LOG_BYTES); in.readFully(b); }
        G7ExecDumpExport.put(z, name, b, t);
    }
}
