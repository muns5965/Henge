package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/**
 * [G7-EXEC] Packs one GPU-dump run (folder run-yyyyMMdd-HHmmss-SSS under g7_gpudump) together with the VM log (g7_cboot_*) and the lagfx log (g7_lagfx_*) of the SAME run into one new ZIP, with a manifest
 * that names the Henge and library commits. READ-ONLY on everything that exists: nothing is deleted, moved or changed; the only file written is the new ZIP (CREATE_NEW, never replaced). Runs made by older APKs
 * (no run-info.txt) are matched to their logs by time. Only after the run has ended (the caller checks).
 * The "current run" is the newest g7_cboot_ log (latest clone boot), never merely the newest dump folder: when that run has no dump folder (GPU data dump was OFF) its own logs are exported alone and
 * say so; an older run's dump, logs or PNGs are never substituted, and an explicitly chosen older run is labelled as older on the first line of export-info.txt.
 */
final class G7ExecDumpExport {
    static final Pattern RUN = Pattern.compile("run-(\\d{8}-\\d{6}-\\d{3})");
    static final String INFO = "run-info.txt";
    static final long LOG_MATCH_MS = 5_000, CBOOT_BEFORE_MS = 120_000;

    static final class DumpRun {
        final File dir; final String id; final long ms; final int files; final long bytes; final File cboot;   // dir == null: no GPU dump folder (logs-only run), cboot = its own VM log
        final File air; final String desc;                                                                   // air: this run's g7_aircapture folder (or null); desc: "clone-003 · Qualcomm ..." for the unified list
        DumpRun(File d, String i, long m, int f, long b) { this(d, i, m, f, b, null); }
        DumpRun(File d, String i, long m, int f, long b, File c) { this(d, i, m, f, b, c, null, null); }
        DumpRun(File d, String i, long m, int f, long b, File c, File a, String ds) { dir = d; id = i; ms = m; files = f; bytes = b; cboot = c; air = a; desc = ds; }
        boolean noDump() { return dir == null; }
        String label() {
            if (desc != null) return desc;
            return noDump() ? id + "  (GPU 덤프 없음: GPU data dump was OFF, 로그만)" : id + "  (" + files + " 파일, " + (bytes + 1023) / 1024 + " KiB)";
        }
    }

    static final String NO_DUMP_TEXT = "this run has no GPU dump (GPU data dump was OFF); logs only";

    /** The newest g7_cboot_ log (the latest clone-boot run), or null. */
    static File latestCboot(File filesDir) {
        File[] l = filesDir == null ? null : filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        File best = null; long bt = -1;
        if (l != null) for (File f : l) { long t = logTime(f); if (t > bt) { bt = t; best = f; } }
        return best;
    }

    /** Does this dump run belong to that clone-boot log? run-info.txt names it exactly; older dumps (no vm_log) are matched by time like the export does. */
    static boolean belongsTo(DumpRun r, File cboot) {
        if (r == null || r.dir == null || cboot == null) return false;
        String named = info(r.dir, "vm_log");
        if (named != null) return named.equals(cboot.getName());
        long d = r.ms - logTime(cboot);
        return d >= -2_000 && d <= CBOOT_BEFORE_MS;
    }

    /** What the export dialog offers: element 0 is the CURRENT run (the latest clone boot) - with its dump if it has one, otherwise a logs-only entry - followed by the older dump runs, newest first. Never a stale dump in place of the current run. */
    static List<DumpRun> choices(File filesDir, File dumpRoot) {
        List<DumpRun> runs = listRuns(dumpRoot), out = new ArrayList<>();
        File cur = latestCboot(filesDir);
        if (cur == null) return runs;   // no clone-boot log at all: nothing to compare with, the old behaviour
        DumpRun mine = null;
        for (DumpRun r : runs) if (belongsTo(r, cur)) { mine = r; break; }
        if (mine == null) mine = new DumpRun(null, newId(logTime(cur)), logTime(cur), 0, 0, cur);
        out.add(mine);
        for (DumpRun r : runs) if (r != mine) out.add(r);
        return out;
    }

    private static String when(long ms) { return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date(ms)); }

    /** First line of export-info.txt: which run this is, and whether it is the current one. */
    static String firstLine(DumpRun run, File cboot, File latest, boolean older) {
        if (run.noDump()) return "export_of=" + (older ? "OLDER RUN (NOT the latest clone-boot run: " + (latest == null ? "?" : latest.getName()) + ") " : "CURRENT RUN ") + (cboot == null ? run.id : cboot.getName()) + " - " + NO_DUMP_TEXT;
        if (!older) return "export_of=CURRENT RUN run_id=" + run.id + " (latest clone-boot run" + (cboot == null ? "" : ", vm log " + cboot.getName()) + ")";
        return "export_of=OLDER RUN run_id=" + run.id + " date=" + when(run.ms) + " - NOT the latest run (latest clone-boot log: " + (latest == null ? "?" : latest.getName() + ", " + when(logTime(latest))) + ")";
    }

    /** A value from one header line of the run's own VM log (null when the line or the value is not there). Reads only the first 64 KiB. */
    static String logOpt(File cboot, String linePrefix, String regex) {
        if (cboot == null || !cboot.isFile()) return null;
        try (InputStream in = Files.newInputStream(cboot.toPath())) {
            byte[] b = new byte[64 * 1024]; int n = in.read(b); if (n <= 0) return null;
            for (String line : new String(b, 0, n, StandardCharsets.UTF_8).split("\n")) if (line.startsWith(linePrefix)) { Matcher m = Pattern.compile(regex).matcher(line); return m.find() ? m.group(1).trim() : null; }
        } catch (IOException | RuntimeException e) { return null; }
        return null;
    }

    /** First match of a regex anywhere in the first 64 KiB of the VM log (for lines the runner itself prints, which older logs already have); null if none. */
    static String logScan(File cboot, String regex) {
        if (cboot == null || !cboot.isFile()) return null;
        try (InputStream in = Files.newInputStream(cboot.toPath())) {
            byte[] b = new byte[64 * 1024]; int n = in.read(b); if (n <= 0) return null;
            Matcher m = Pattern.compile(regex).matcher(new String(b, 0, n, StandardCharsets.UTF_8));
            return m.find() ? m.group(1).trim() : null;
        } catch (IOException | RuntimeException e) { return null; }
    }

    /** The screen-history folder THIS run wrote: the one its own VM log names ("SCREEN-HISTORY: ON, folder X,"), and only when it is a g7_screen_history* folder directly under the app's files folder. null = none (option was off, or the log names nothing usable). Never "the newest folder". */
    static File screenHistoryDir(File filesDir, File cboot) {
        String p = logScan(cboot, "SCREEN-HISTORY: ON, folder ([^,\\n]+),");
        if (p == null || filesDir == null) return null;
        try {
            File d = new File(p).getCanonicalFile(), root = filesDir.getCanonicalFile();
            if (!d.isDirectory() || !root.equals(d.getParentFile()) || !d.getName().startsWith("g7_screen_history")) return null;
            return d;
        } catch (IOException | RuntimeException e) { return null; }
    }
    /** The PNGs of that folder, oldest name first (names carry the count and the time), at most 200. */
    static java.util.List<File> screenHistoryFiles(File d) {
        java.util.List<File> out = new java.util.ArrayList<>();
        File[] a = d == null ? null : d.listFiles();
        if (a == null) return out;
        java.util.Arrays.sort(a, (x, y) -> x.getName().compareTo(y.getName()));
        for (File f : a) if (f.isFile() && f.getName().startsWith("hist_") && f.getName().endsWith(".png") && out.size() < 200) out.add(f);
        return out;
    }

    /** The frame-capture folder THIS run wrote: the one its own VM log names ("FRAME-CAPTURE: ON, folder X,"), only when it is a g7_frame_capture* folder directly under the app's files folder. null = none. */
    static File frameCaptureDir(File filesDir, File cboot) {
        String p = logScan(cboot, "FRAME-CAPTURE: ON, folder ([^,\\n]+),");
        if (p == null || filesDir == null) return null;
        try {
            File d = new File(p).getCanonicalFile(), root = filesDir.getCanonicalFile();
            if (!d.isDirectory() || !root.equals(d.getParentFile()) || !d.getName().startsWith("g7_frame_capture")) return null;
            return d;
        } catch (IOException | RuntimeException e) { return null; }
    }
    /** Files of the capture sets, "set-NNN/name" relative, at most 8 sets and 64 files; only regular files one level below a set-NNN folder (a set without meta.txt is an unfinished set and is skipped). */
    static java.util.List<String> frameCaptureFiles(File d) {
        java.util.List<String> out = new java.util.ArrayList<>();
        File[] sets = d == null ? null : d.listFiles();
        if (sets == null) return out;
        java.util.Arrays.sort(sets, (x, y) -> x.getName().compareTo(y.getName()));
        int n = 0;
        for (File s : sets) {
            if (!s.isDirectory() || !s.getName().matches("set-\\d{3}") || n >= 8 || !new File(s, "meta.txt").isFile()) continue;
            n++;
            File[] fs = s.listFiles();
            if (fs == null) continue;
            java.util.Arrays.sort(fs, (x, y) -> x.getName().compareTo(y.getName()));
            for (File f : fs) if (f.isFile() && f.getName().matches("[a-z0-9_]+\\.(raw|png|txt)") && out.size() < 64) out.add(s.getName() + "/" + f.getName());
        }
        return out;
    }

    private static String first(String a, String b) { return a != null ? a : b; }

    private static String opt(String v, String why) { return v == null ? "UNKNOWN (" + why + ")" : v; }

    /** The lagfx log NAMED by a VM log's "g7-lagfx-log:" header line (exact; never the newest or a time guess), or null when the log names none / the file is gone. */
    static File lagfxNamed(File filesDir, File cboot) { String n = lagfxName(cboot); return n == null ? null : G7ExecLauncher.logFile(filesDir, n); }

    /** The name written after "g7-lagfx-log:" in a VM log (a file name or a placeholder text), or null when the log has no such line (a run of an older APK). */
    static String lagfxName(File cboot) {
        if (cboot == null) return null;
        try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader(cboot))) {
            String ln;
            for (int i = 0; i < 60 && (ln = r.readLine()) != null; i++) {
                if (!ln.startsWith("g7-lagfx-log: ")) continue;
                String v = ln.substring(14); int sp = v.indexOf(' '); String name = sp < 0 ? v : v.substring(0, sp);
                return name;
            }
        } catch (IOException | RuntimeException e) { return null; }
        return null;
    }

    /** The VM log that OWNS a run folder made at `ms`. In this order, and a stronger rule is never overridden by a weaker one:
     *  1. `named` (the VM log run-info.txt names): exactly that file, or NO owner when it is gone - never a time guess;
     *  2. the VM log whose own "g7-lagfx-log:" line names a lagfx log started within 5 ms of the folder (the folder and the GPU log are created together);
     *  3. only for logs that name no lagfx log (older APK): the newest VM log started at most 100 ms after the folder (clock rounding) and at most CBOOT_BEFORE_MS before it.
     *  A run that started later - even one second later - never owns an earlier run's folder. */
    static File ownerCboot(List<File> cboots, long ms, String named) {
        if (named != null) { for (File c : cboots) if (c.getName().equals(named)) return c; return null; }
        for (File c : cboots) {
            String nm = lagfxName(c);
            if (nm != null && nm.matches("g7_lagfx_[0-9]{13}\\.txt") && Math.abs(Long.parseLong(nm.substring(9, 22)) - ms) <= 5) return c;
        }
        File best = null; long bt = -1;
        for (File c : cboots) {
            String nm = lagfxName(c);
            if (nm != null && nm.matches("g7_lagfx_[0-9]{13}\\.txt")) continue;   // it names its GPU log (and that is not this folder's): rule 2 decided, no time guess
            long t = logTime(c), d = ms - t;
            if (d >= -100 && d <= CBOOT_BEFORE_MS && t > bt) { bt = t; best = c; }
        }
        return best;
    }

    private static String clean(String v, String dflt) { return v == null || v.isEmpty() ? dflt : v; }

    /** ONE list for every export: each VM boot log is a run (newest first) - with its own GPU-dump folder and air-capture folder when it has them, with no folder when it has none. Older runs without a dump
     *  are listed too. A dump / capture folder with no VM log is listed last as its own run ("VM 로그 없음"); it is never attached to a different run. */
    static List<DumpRun> unified(File filesDir, File dumpRoot, File airRoot) {
        List<File> cboots = new ArrayList<>();
        File[] l = filesDir == null ? null : filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        if (l != null) { Arrays.sort(l, (a, b) -> Long.compare(logTime(b), logTime(a))); cboots.addAll(Arrays.asList(l)); }
        List<DumpRun> dumps = listRuns(dumpRoot), airs = listRuns(airRoot), out = new ArrayList<>();
        Set<DumpRun> used = new HashSet<>();
        for (File c : cboots) {
            DumpRun dump = null, air = null;
            for (DumpRun r : dumps) if (!used.contains(r) && ownerCboot(cboots, r.ms, info(r.dir, "vm_log")) == c) { dump = r; used.add(r); break; }
            for (DumpRun r : airs) if (!used.contains(r) && ownerCboot(cboots, r.ms, info(r.dir, "vm_log")) == c) { air = r; used.add(r); break; }
            long t = logTime(c);
            String clone = clean(logOpt(c, "g7-run-config:", "clone=([^;]+)"), "clone ?"), drv = clean(logOpt(c, "g7-run-config:", "vk_driver=([A-Za-z0-9_.\\-]+)"), "드라이버 ?");
            String build = clean(logOpt(c, "g7-gpu-options:", "build henge=([0-9a-f]{7,40})"), "?");
            int[] ca = air == null ? new int[3] : G7AirCaptureExport.countDeep(air.dir), cd = dump == null ? new int[3] : G7AirCaptureExport.countDeep(dump.dir);   // the bundles of BOTH folders: with the GPU dump on, they live in the dump folder
            int pf = ca[0] + cd[0], sg = ca[1] + cd[1];
            File lg = lagfxNamed(filesDir, c);
            String d = clone.trim() + " · " + when(t) + " · " + ("system".equals(drv) ? "시스템 기본" : drv) + " · APK " + build.substring(0, Math.min(7, build.length()))
                + " | VM 로그 O, GPU 로그 " + (lg != null ? "O" : "X") + (dump != null ? ", GPU 덤프 " + dump.files + "파일" : ", GPU 덤프 X")
                + ", 분석 번들 " + (air != null || dump != null ? "pipefail " + pf + "/segdump " + sg : "X");
            out.add(new DumpRun(dump != null ? dump.dir : null, newId(t), t, dump != null ? dump.files : 0, dump != null ? dump.bytes : 0, c, air != null ? air.dir : null, d));
        }
        for (DumpRun r : dumps) if (!used.contains(r)) out.add(new DumpRun(r.dir, r.id, r.ms, r.files, r.bytes, null, null, r.id + "  (VM 로그 없음: GPU 덤프 " + r.files + "파일)"));
        for (DumpRun r : airs) if (!used.contains(r)) out.add(new DumpRun(null, r.id, r.ms, 0, 0, null, r.dir, r.id + "  (VM 로그 없음: 분석 번들만)"));
        return out;
    }

    static long parseId(String id) {
        try { return new SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US).parse(id).getTime(); } catch (java.text.ParseException e) { return -1; }
    }

    static String newId(long ms) { return new SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US).format(new Date(ms)); }

    /** All run folders under the dump root, newest first (also those made by older APKs). */
    static List<DumpRun> listRuns(File dumpRoot) {
        List<DumpRun> out = new ArrayList<>();
        File[] k = dumpRoot == null ? null : dumpRoot.listFiles();
        if (k == null) return out;
        for (File d : k) {
            Matcher m = RUN.matcher(d.getName());
            if (!d.isDirectory() || !m.matches()) continue;
            long[] st = {0, 0};
            walk(d, d, new ArrayList<>(), st);
            out.add(new DumpRun(d, m.group(1), parseId(m.group(1)), (int) st[0], st[1]));
        }
        Collections.sort(out, (a, b) -> b.id.compareTo(a.id));
        return out;
    }

    static void walk(File root, File d, List<File> into, long[] st) {
        File[] k = d.listFiles();
        if (k == null) return;
        Arrays.sort(k);
        for (File f : k) {
            try { if (Files.isSymbolicLink(f.toPath())) continue; } catch (RuntimeException e) { continue; }
            if (f.isDirectory()) walk(root, f, into, st);
            else if (f.isFile()) { into.add(f); st[0]++; st[1] += f.length(); }
        }
    }

    static long logTime(File f) { Matcher m = Pattern.compile("_(\\d{13})\\.txt").matcher(f.getName()); return m.find() ? Long.parseLong(m.group(1)) : -1; }

    /** Closest log of this prefix whose time lies in [runMs - before, runMs + after]; null if none. */
    static File matchLog(File filesDir, String prefix, long runMs, long before, long after) {
        File[] l = filesDir.listFiles((d, n) -> n.matches(prefix + "[0-9]{13}\\.txt"));
        File best = null; long bd = Long.MAX_VALUE;
        if (l != null) for (File f : l) {
            long t = logTime(f), d = t - runMs;
            if (t < 0 || d < -before || d > after) continue;
            if (Math.abs(d) < bd) { bd = Math.abs(d); best = f; }
        }
        return best;
    }

    /** The value of a key=value line in the run's run-info.txt, or null. */
    static String info(File runDir, String key) {
        File f = new File(runDir, INFO);
        if (!f.isFile() || f.length() > 64 * 1024) return null;
        try {
            for (String line : new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).split("\n")) if (line.startsWith(key + "=")) return line.substring(key.length() + 1).trim();
        } catch (IOException | RuntimeException e) { return null; }
        return null;
    }

    static final class Result { File zip; String message; }

    /** Builds the ZIP. Never touches an existing file except by reading it. */
    static Result export(File filesDir, DumpRun run, String appVersion, String hengeSha, String lagfxSha, String device) throws IOException {
        Result r = new Result();
        File lagfx = null, cboot = null; String how, vmHow;
        if (run.noDump()) {
            cboot = run.cboot; vmHow = cboot != null ? "unified run list (the VM log that owns this run)" : "none";
            String nm = lagfxName(cboot);
            if (nm != null) { lagfx = lagfxNamed(filesDir, cboot); how = lagfx != null ? "g7-lagfx-log: line of the VM log (exact name)" : "NOT FOUND: the VM log names " + nm + " but that file is missing; no other lagfx log is substituted"; }
            else if (cboot != null) { lagfx = matchLog(filesDir, "g7_lagfx_", run.ms, LOG_MATCH_MS, 60_000); how = "time (the VM log has no g7-lagfx-log: line: an older APK)"; }
            else { how = "none (no VM log)"; }
        }
        else {
        String named = info(run.dir, "lagfx_log"), vmNamed = info(run.dir, "vm_log");
        if (vmNamed != null) { cboot = G7ExecLauncher.logFile(filesDir, vmNamed); vmHow = cboot != null ? "run-info.txt" : "NOT FOUND: run-info.txt names " + vmNamed + " but that file is missing; no other VM log is substituted"; }
        else { cboot = run.cboot; vmHow = cboot != null ? "unified run list" : "time"; if (cboot == null) cboot = matchLog(filesDir, "g7_cboot_", run.ms, CBOOT_BEFORE_MS, 2_000); }   // no vm_log in run-info: a dump of an older APK
        if (named != null) { lagfx = G7ExecLauncher.logFile(filesDir, named); how = lagfx != null ? "run-info.txt" : "NOT FOUND: run-info.txt names " + named + " but that file is missing; no other lagfx log is substituted"; }
        else if (cboot != null && lagfxName(cboot) != null) { lagfx = lagfxNamed(filesDir, cboot); how = lagfx != null ? "g7-lagfx-log: line of the VM log (exact name)" : "NOT FOUND: the VM log names " + lagfxName(cboot) + " but that file is missing; no other lagfx log is substituted"; }
        else { lagfx = matchLog(filesDir, "g7_lagfx_", run.ms, LOG_MATCH_MS, LOG_MATCH_MS); how = "시간 일치(옛 APK의 덤프 또는 run-info 없음)"; }
        }
        File latest = latestCboot(filesDir);
        boolean older = latest != null && (cboot != null ? logTime(latest) > logTime(cboot) : logTime(latest) > run.ms + 2_000);
        File zip = null;
        for (int n = 1; n <= 99 && zip == null; n++) {
            File c = new File(filesDir, "g7_export_" + run.id + (n == 1 ? "" : "-" + n) + ".zip");
            if (!c.exists()) zip = c;
        }
        if (zip == null) throw new IOException("too many exports of this run");
        List<File> files = new ArrayList<>();
        if (!run.noDump()) walk(run.dir, run.dir, files, new long[2]);
        List<File> airFiles = new ArrayList<>();
        if (run.air != null) walk(run.air, run.air, airFiles, new long[2]);
        int[] airCnt = run.air == null ? new int[3] : G7AirCaptureExport.countDeep(run.air), dumpCnt = run.noDump() ? new int[3] : G7AirCaptureExport.countDeep(run.dir);
        StringBuilder m = new StringBuilder();
        m.append(firstLine(run, cboot, latest, older)).append('\n');
        m.append("Henge GPU dump export\n");
        m.append("run_id=").append(run.id).append('\n');
        m.append("run_started_local_ms=").append(run.ms).append('\n');
        String loggedId = logOpt(cboot, G7RunId.LINE, "^g7-run-id: (\\d{8}-\\d{6}-\\d{3})");
        m.append("run_id_logged=").append(loggedId == null ? "UNKNOWN (the VM log has no g7-run-id line: a run of an older APK)" : loggedId).append('\n');
        m.append("run_id_consistent=").append(loggedId == null ? "UNKNOWN" : loggedId.equals(run.id) ? "yes" : "NO (the VM log says " + loggedId + ", this export says " + run.id + ")").append('\n');
        { String co = logOpt(cboot, G7RunId.LINE, "clone_origin_at_start=(\\S+)"); m.append("run_clone_origin_at_start=").append(co == null ? "UNKNOWN (not recorded at the start of this run)" : co).append('\n'); }
        String runHenge = run.noDump() ? null : info(run.dir, "henge_commit"), runLagfx = run.noDump() ? null : info(run.dir, "lagfx_commit");
        String logHenge = logOpt(cboot, "g7-gpu-options:", "build henge=([0-9a-f]{7,40})"), logLagfx = logOpt(cboot, "g7-gpu-options:", "lagfx=([0-9a-f]{7,40})");   // the run's own VM log header: present also for a logs-only run (no run-info.txt)
        m.append("run_henge_commit=").append(runHenge != null ? runHenge + "   (the build that PRODUCED this run, from run-info.txt)" : logHenge != null ? logHenge + "   (from g7-gpu-options in the run's own VM log; no run-info.txt)" : "UNKNOWN").append('\n');
        m.append("run_libapplegfx_vulkan_commit=").append(runLagfx != null ? runLagfx : logLagfx != null ? logLagfx + "   (from g7-gpu-options in the run's own VM log)" : "UNKNOWN").append('\n');
        m.append("run_spv_ssa=").append(opt(logOpt(cboot, "g7-gpu-options:", "spv_ssa=(ON|OFF)"), "not recorded in this run's VM log (an APK before the option)")).append('\n');
        m.append("run_vk_driver=").append(opt(logOpt(cboot, "g7-run-config:", "vk_driver=([A-Za-z0-9_.\\-]+)"), "not recorded in this run's VM log")).append('\n');
        String runJit = run.noDump() ? null : info(run.dir, "jit_mb");
        String logJit = logOpt(cboot, "g7-jit-config:", "jit_mb=(\\d+)");
        m.append("run_jit_mb=").append(runJit != null ? runJit : logJit != null ? logJit + " (from g7-jit-config in the run's own VM log)" : "UNKNOWN (older run: the runner default 64 was always passed)").append('\n');
        String runExact = run.noDump() ? null : info(run.dir, "jit_exact");
        String logExact = logOpt(cboot, "g7-gpu-options:", "jit_exact=(ON|OFF)");
        m.append("run_jit_exact=").append(runExact != null ? runExact : logExact != null ? logExact + " (from g7-gpu-options in the run's own VM log)" : "UNKNOWN (older run: the exact seen-set was never switched on)").append('\n');
        String runPeak = run.noDump() ? null : info(run.dir, "jit_exact_peak_mib");
        m.append("run_jit_exact_peak_mib=").append(runPeak == null ? "UNKNOWN (a run before the peak budget was passed: the engine's unlimited default applied if exact was ON)" : runPeak).append('\n');
        String why = "not recorded in this run's VM log";
        String gpuLine = logOpt(cboot, "g7-gpu-options:", "^(.*)$");
        m.append("run_options_source=").append(cboot == null ? "NONE (no VM log)" : cboot.getName() + " (g7-gpu-options / g7-run-config / g7-engine-diag header lines; nothing is guessed)").append('\n');
        String ev = logOpt(cboot, "g7-engine-diag:", "display_events=(ON|OFF)");
        if (ev == null && gpuLine != null) ev = gpuLine.contains("display events experiment ON") ? "ON" : "OFF";
        m.append("run_gpu_exec=").append(opt(logOpt(cboot, "g7-gpu-options:", "gpu_exec=(ON|OFF)"), why)).append('\n');
        m.append("run_vbl_exp=").append(opt(logOpt(cboot, "g7-gpu-options:", "vbl_exp=([A-Za-z0-9_]+)"), why)).append('\n');
        m.append("run_display_events=").append(opt(ev, why)).append('\n');
        String wbOld = logOpt(cboot, "g7-gpu-options:", "wb_verify=(ON|OFF)");
        m.append("wb_verify_requested=").append(opt(logOpt(cboot, "g7-gpu-options:", "wb_verify_requested=([^;]*);"), why)).append('\n');
        m.append("wb_verify_effective=").append(opt(logOpt(cboot, "g7-gpu-options:", "wb_verify_effective=([^;]*);"), wbOld != null ? "older log: only 'wb_verify=" + wbOld + "', which did not show the write-back mode's own setting" : why)).append('\n');
        m.append("wb_verify_reason=").append(opt(logOpt(cboot, "g7-gpu-options:", "wb_verify_reason=([^;]*)"), why)).append('\n');
        m.append("run_usb_mode=").append(opt(first(logOpt(cboot, "g7-run-config:", "usb_mode=(\\d+)"), logScan(cboot, "ui_runner_vm_clone usb mode (\\d+)")), why)).append('\n');
        m.append("run_clone=").append(opt(first(logOpt(cboot, "g7-run-config:", "clone=([^;]+)"), logScan(cboot, "ui_runner_vm_clone: clone folder (?:\\S*/)?([^/\\s]+) verified")), why)).append('\n');
        { String rc = first(logOpt(cboot, "g7-run-config:", "clone=([^;]+)"), logScan(cboot, "ui_runner_vm_clone: clone folder (?:\\S*/)?([^/\\s]+) verified")); m.append(G7CloneHistory.manifestLines(new File(filesDir, "vm"), rc)); }
        String cmdLen = logScan(cboot, "g7-boot-fb: boot_args tail .*?cmdline_len=([0-9]+)"), cmdLine = logScan(cboot, "g7-boot-fb: boot_args tail .*? cmdline=\"([^\"]*)\"");
        m.append("run_rom_sha256=").append(opt(logOpt(cboot, "g7-run-config:", "rom_sha256=([0-9a-f]{64}|unreadable)"), "not recorded in this run's VM log (APK before the ROM hash was recorded)")).append('\n');
        m.append("run_rom_bytes=").append(opt(logOpt(cboot, "g7-run-config:", "rom_bytes=(\\d+)"), "not recorded in this run's VM log")).append('\n');
        m.append("run_boot_cmdline_len=").append(opt(cmdLen, "not logged in this run's VM log")).append(cmdLine == null ? "" : cmdLine.contains("BaseSystem.dmg") ? "  (names a BaseSystem.dmg root: a recovery-environment style boot; the log alone does not prove which environment it is)" : cmdLine.isEmpty() ? "  (empty kernel command line)" : "  (no BaseSystem.dmg root)").append('\n');
        m.append("exporter_henge_commit=").append(hengeSha).append("   (the build that made this ZIP; may differ from the run's)\n");
        m.append("exporter_libapplegfx_vulkan_commit=").append(lagfxSha).append('\n');
        m.append("app_version=").append(appVersion).append('\n');
        m.append("device=").append(device).append('\n');
        m.append(G7GpuIdentity.lines(lagfx, cboot, device));   // gpu_name / gpu_device_id / gpu_vulkan_api / driver / dynamicRendering / extension list, from this run's own logs only
        m.append("exported_at_ms=").append(System.currentTimeMillis()).append('\n');
        m.append("dump_files=").append(files.size()).append(" dump_bytes=").append(run.bytes).append('\n');
        m.append("lagfx_log=").append(lagfx == null ? "NONE FOUND" : lagfx.getName()).append(" (matched by ").append(how).append(")\n");
        m.append("vm_log=").append(cboot == null ? "NONE FOUND" : cboot.getName()).append(" (matched by ").append(vmHow).append(cboot != null && "time".equals(vmHow) && !run.noDump() ? ": g7_cboot_ log closest to the run folder, up to 2 min before it" : "").append(")\n");
        File beDir = G7BootEnvAuto.dirFor(filesDir, cboot); java.util.List<File> beFiles = G7BootEnvAuto.files(beDir);   // the automatic before/after boot-environment record of THIS run's VM log (same stamp), if the option was on
        m.append("bootenv_record=").append(beDir == null ? "none (--boot-env-auto was off for this run, or it was a direct/COW boot)" : beDir.getName() + " " + beFiles.size() + " files (bootenv/before.txt, after.txt, diff.txt, info.txt; read-only export, no raw NVRAM bytes)").append('\n');
        StringBuilder fr = new StringBuilder(); int nfr = 0;
        for (File f : files) if (f.getName().startsWith("g7_frame_") && f.getName().endsWith(".png")) { nfr++; fr.append(' ').append(f.getName()).append('(').append(f.length()).append(" B)"); }
        m.append("frame_files=").append(nfr).append(run.noDump() ? " (none: " + NO_DUMP_TEXT + ")" : nfr == 0 ? " (none: the dump folder was off, or no frame was seen)" : " (boot_args_* = the framebuffer XNU's boot_args points at; pvg_surface_* = the guest's PVG surface, n = time series, _last_ = newest at stop):" + fr).append('\n');
        File shDir = screenHistoryDir(filesDir, cboot); java.util.List<File> shFiles = screenHistoryFiles(shDir);
        m.append("screen_history=").append(shDir == null ? "none (the option was off for this run, or the VM log names no folder)" : shDir.getName() + " " + shFiles.size() + " pictures (screen_history/*.png in this ZIP; names = number, ms since the runner started, hash; the log's SCREEN-HISTORY / SCREEN-FIRST / FRAME-STAMP lines carry the same times)").append('\n');
        File fcDir = frameCaptureDir(filesDir, cboot); java.util.List<String> fcFiles = frameCaptureFiles(fcDir);
        m.append("frame_capture=").append(fcDir == null ? "none (the option was off for this run, or the VM log names no folder)" : fcDir.getName() + " " + fcFiles.size() + " files (frame_capture/set-NNN/: meta.txt = run_id, frame_id, swap_id, mapping_id, surface generation, size, fourcc, pixel format, stride, page map, trigger, SHA-256 of every file; pvg_raw.raw / pvg_bgra.raw = stage C, android_frame.raw = stage D, boot_args_fb.raw; gpu_render.raw / guest_surface.raw = stages A / B, written by libapplegfx-vulkan, 'not collected' in meta.txt when the library did not write them)").append('\n');
        m.append("aircapture_folder=").append(run.air == null ? "NONE (no g7_aircapture folder belongs to this run; an older run's folder is never substituted)" : run.air.getName()).append('\n');
        m.append("pipefail_bundles=").append(airCnt[0] + dumpCnt[0]).append(" (aircapture ").append(airCnt[0]).append(", dump ").append(dumpCnt[0]).append(") segdump_files=").append(airCnt[1] + dumpCnt[1]).append(" (aircapture ").append(airCnt[1]).append(", dump ").append(dumpCnt[1]).append(") aircapture_total_files=").append(airFiles.size()).append('\n');
        m.append("note=originals are not deleted or changed; the app keeps its own copies\n");
        File recExp = new File(filesDir, "g7_recovery_exp.txt");
        boolean hasRecExp = recExp.isFile() && recExp.length() > 0 && recExp.length() <= 256 * 1024;
        m.append("recovery_exp_log=").append(hasRecExp ? "recovery_exp.txt (every Recovery-selection experiment edit made on this phone, all runs; the entry that belongs to this run is the last one before its start time)" : "none").append('\n');
        Tally tally = new Tally();
        try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(zip.toPath(), StandardOpenOption.CREATE_NEW))) {
            put(z, "export-info.txt", m.toString().getBytes(StandardCharsets.UTF_8), tally);
            if (lagfx != null) putFile(z, "logs/" + lagfx.getName(), lagfx, tally);
            if (cboot != null) putFile(z, "logs/" + cboot.getName(), cboot, tally);
            if (hasRecExp) putFile(z, "recovery_exp.txt", recExp, tally);
            if (cboot != null && cboot.isFile() && cboot.length() <= 16L * 1024 * 1024) {   // what this run's log says about the chosen boot target (text only; see G7RecoveryStages for the limits)
                try { put(z, "recovery_stages.txt", G7RecoveryStages.analyze(new String(Files.readAllBytes(cboot.toPath()), StandardCharsets.UTF_8), null).getBytes(StandardCharsets.UTF_8), tally); } catch (IOException ignored) { }
            }
            if (run.air != null) {
                String ab = run.air.getCanonicalPath() + File.separator;
                for (File f : airFiles) { String p = f.getCanonicalPath(); if (p.startsWith(ab)) putFile(z, "aircapture/" + p.substring(ab.length()).replace(File.separatorChar, '/'), f, tally); }
            }
            for (File f : beFiles) putFile(z, "bootenv/" + f.getName(), f, tally);
            for (File f : shFiles) putFile(z, "screen_history/" + f.getName(), f, tally);
            if (fcDir != null) for (String rel : fcFiles) putFile(z, "frame_capture/" + rel, new File(fcDir, rel), tally);
            String base = run.noDump() ? null : run.dir.getCanonicalPath() + File.separator;
            for (File f : files) {
                String p = f.getCanonicalPath();
                if (!p.startsWith(base)) continue;   // never leaves the run folder
                putFile(z, "dump/" + p.substring(base.length()).replace(File.separatorChar, '/'), f, tally);
            }
            put(z, MEMBERS, tally.text().getBytes(StandardCharsets.UTF_8));   // LAST: what every other member should be (size, CRC-32), for G7ZipVerify
        } catch (IOException | RuntimeException e) {
            throw new IOException("ZIP write failed: " + e.getMessage(), e);
        }
        r.zip = zip;
        r.message = (run.noDump() ? "이 실행에는 GPU 덤프가 없습니다(" + NO_DUMP_TEXT + "). " : older ? "이전 실행(" + run.id + ", " + when(run.ms) + ")의 내보내기입니다 - 최신 실행이 아닙니다. " : "") + zip.getName() + " (" + (zip.length() + 1023) / 1024 + " KiB): 덤프 " + files.size() + "개, lagfx 로그 " + (lagfx == null ? "없음" : "있음") + ", VM 로그 " + (cboot == null ? "없음" : "있음");
        return r;
    }

    static final String MEMBERS = G7ZipVerify.MEMBERS;

    /** Size and CRC-32 of every member written through put/putFile with a Tally, as the text of export-members.txt (the last member). */
    static final class Tally {
        private final StringBuilder lines = new StringBuilder(); private int n;
        void add(String name, long size, long crc) { n++; lines.append("crc32=").append(String.format("%08x", crc)).append(" size=").append(size).append(" name=").append(name).append('\n'); }
        String text() { return "export-members v1 count=" + n + "\n" + lines; }
    }

    static void put(ZipOutputStream z, String name, byte[] b) throws IOException { put(z, name, b, null); }
    static void put(ZipOutputStream z, String name, byte[] b, Tally t) throws IOException {
        z.putNextEntry(new ZipEntry(name)); z.write(b); z.closeEntry();
        if (t != null) { java.util.zip.CRC32 c = new java.util.zip.CRC32(); c.update(b, 0, b.length); t.add(name, b.length, c.getValue()); }
    }

    static void putFile(ZipOutputStream z, String name, File f) throws IOException { putFile(z, name, f, null); }
    static void putFile(ZipOutputStream z, String name, File f, Tally t) throws IOException {
        z.putNextEntry(new ZipEntry(name));
        java.util.zip.CRC32 c = new java.util.zip.CRC32(); long size = 0;
        try (InputStream in = Files.newInputStream(f.toPath())) {
            byte[] b = new byte[64 * 1024]; int n;
            while ((n = in.read(b)) > 0) { z.write(b, 0, n); c.update(b, 0, n); size += n; }
        }
        z.closeEntry();
        if (t != null) t.add(name, size, c.getValue());
    }

    /** Copies an export ZIP to a stream the user chose (save dialog). Reads only the ZIP. */
    static void copyTo(File zip, OutputStream out) throws IOException {
        try (InputStream in = Files.newInputStream(zip.toPath()); OutputStream o = out) {
            byte[] b = new byte[64 * 1024]; int n;
            while ((n = in.read(b)) > 0) o.write(b, 0, n);
        }
    }
}
