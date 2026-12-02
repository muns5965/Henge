package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipOutputStream;

/**
 * [G7-EXEC] Packs one air-capture run (folder run-yyyyMMdd-HHmmss-SSS under g7_aircapture: the pipeline failure bundles pipefail_*, the segment dumps segdump_*.bin, rejected-AIR files)
 * together with the VM log (g7_cboot_*) and the lagfx log (g7_lagfx_*) of the same run into ONE new ZIP g7_aircap_<run id>.zip in the app's files folder (served by G7LogProvider, so the share
 * sheet and the save dialog work as for the GPU dump export). READ-ONLY on everything that exists: nothing is deleted, moved or changed; the only file written is the new ZIP (CREATE_NEW,
 * never replaced: a second export of the same run is -2, -3 ...). Only after the run has ended (the caller checks). Reuses the run listing, log matching and ZIP helpers of G7ExecDumpExport.
 */
final class G7AirCaptureExport {
    private G7AirCaptureExport() {}

    /** The air-capture runs under `base` (newest first). Same folder naming and listing as the GPU dump runs. */
    static List<G7ExecDumpExport.DumpRun> listRuns(File base) { return G7ExecDumpExport.listRuns(base); }

    /** What a run holds, for the selection list: "8 pipefail, 40 segdump, 123 KiB". */
    static String describe(G7ExecDumpExport.DumpRun r) {
        int[] c = count(r.dir);
        return r.id + "  (pipefail " + c[0] + ", segdump " + c[1] + ", 기타 " + c[2] + ", " + (r.bytes + 1023) / 1024 + " KiB)";
    }

    /** {pipefail_* folders, segdump_* files, other files} anywhere under the run folder. */
    static int[] count(File runDir) {
        int[] c = new int[3];
        File[] top = runDir == null ? null : runDir.listFiles();
        if (top == null) return c;
        for (File f : top) {
            String n = f.getName();
            if (f.isDirectory() && n.startsWith("pipefail_")) c[0]++;
            else if (f.isFile() && n.startsWith("segdump_")) c[1]++;
            else if (f.isFile()) c[2]++;
            else if (f.isDirectory()) { List<File> in = new ArrayList<>(); G7ExecDumpExport.walk(f, f, in, new long[2]); c[2] += in.size(); }
        }
        return c;
    }

    /** {pipefail_* folders, segdump_* files, other files} ANYWHERE under the folder (a GPU dump folder keeps its bundles in sub-folders). */
    static int[] countDeep(File dir) {
        int[] c = new int[3];
        List<File> all = new ArrayList<>(); deepDirs(dir, c, all);
        return c;
    }
    private static void deepDirs(File d, int[] c, List<File> unused) {
        File[] k = d == null ? null : d.listFiles();
        if (k == null) return;
        for (File f : k) {
            try { if (Files.isSymbolicLink(f.toPath())) continue; } catch (RuntimeException e) { continue; }
            String n = f.getName();
            if (f.isDirectory()) { if (n.startsWith("pipefail_")) c[0]++; else deepDirs(f, c, unused); }   // the files inside a bundle belong to it
            else if (f.isFile()) { if (n.startsWith("segdump_")) c[1]++; else c[2]++; }
        }
    }

    static File newZipFile(File filesDir, String id) throws IOException {
        for (int n = 1; n <= 99; n++) {
            File c = new File(filesDir, "g7_aircap_" + id + (n == 1 ? "" : "-" + n) + ".zip");
            if (!c.exists()) return c;
        }
        throw new IOException("too many exports of this run");
    }

    static G7ExecDumpExport.Result export(File filesDir, G7ExecDumpExport.DumpRun run, String appVersion, String hengeSha, String lagfxSha, String device) throws IOException {
        if (run == null || run.dir == null) throw new IOException("no air-capture run");
        G7ExecDumpExport.Result r = new G7ExecDumpExport.Result();
        File cboot = G7ExecDumpExport.matchLog(filesDir, "g7_cboot_", run.ms, G7ExecDumpExport.CBOOT_BEFORE_MS, 2_000);
        File lagfx = G7ExecDumpExport.lagfxNamed(filesDir, cboot);   // the exact name the VM log wrote; time only when that VM log names none (older APK)
        if (lagfx == null && (cboot == null || G7ExecDumpExport.lagfxName(cboot) == null)) lagfx = G7ExecDumpExport.matchLog(filesDir, "g7_lagfx_", run.ms, G7ExecDumpExport.LOG_MATCH_MS, G7ExecDumpExport.LOG_MATCH_MS);
        File zip = newZipFile(filesDir, run.id);
        List<File> files = new ArrayList<>();
        G7ExecDumpExport.walk(run.dir, run.dir, files, new long[2]);
        int[] c = count(run.dir);
        StringBuilder m = new StringBuilder();
        m.append("Henge air-capture export (pipefail_* bundles, segdump_*.bin, logs of the same run)\n");
        m.append("run_id=").append(run.id).append('\n');
        m.append("run_started_local_ms=").append(run.ms).append('\n');
        m.append("pipefail_bundles=").append(c[0]).append(" segdump_files=").append(c[1]).append(" other_files=").append(c[2]).append(" total_files=").append(files.size()).append('\n');
        m.append("lagfx_log=").append(lagfx == null ? "NONE FOUND (no g7_lagfx_ log within 5 s of the run start)" : lagfx.getName()).append('\n');
        m.append("vm_log=").append(cboot == null ? "NONE FOUND (no g7_cboot_ log just before the run start)" : cboot.getName()).append('\n');
        m.append("exporter_app=").append(appVersion).append('\n');
        m.append("exporter_henge_commit=").append(hengeSha).append('\n');
        m.append("exporter_libapplegfx_vulkan_commit=").append(lagfxSha).append('\n');
        m.append("device=").append(device).append('\n');
        int failed = 0;
        try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(zip.toPath(), StandardOpenOption.CREATE_NEW))) {
            for (File f : files) {
                String rel = run.dir.toPath().relativize(f.toPath()).toString().replace('\\', '/');
                try { G7ExecDumpExport.putFile(z, "aircapture/" + rel, f); }
                catch (IOException e) { failed++; m.append("unreadable=").append(rel).append(" (").append(e.getClass().getSimpleName()).append(")\n"); }
            }
            if (lagfx != null) G7ExecDumpExport.putFile(z, "logs/" + lagfx.getName(), lagfx);
            if (cboot != null) G7ExecDumpExport.putFile(z, "logs/" + cboot.getName(), cboot);
            File beDir = G7BootEnvAuto.dirFor(filesDir, cboot);
            for (File f : G7BootEnvAuto.files(beDir)) G7ExecDumpExport.putFile(z, "bootenv/" + f.getName(), f);
            m.append("unreadable_files=").append(failed).append('\n');
            G7ExecDumpExport.put(z, "export-info.txt", m.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException | RuntimeException e) {
            try { Files.deleteIfExists(zip.toPath()); } catch (IOException ignored) {}   // only the half-written NEW zip of this call
            throw e;
        }
        r.zip = zip;
        r.message = zip.getName() + " (" + (zip.length() + 1023) / 1024 + " KiB): pipefail " + c[0] + ", segdump " + c[1] + ", 기타 " + c[2] + ", lagfx 로그 " + (lagfx == null ? "없음" : "포함")
                + ", VM 로그 " + (cboot == null ? "없음" : "포함") + (failed > 0 ? ", 읽지 못한 파일 " + failed : "");
        return r;
    }
}
