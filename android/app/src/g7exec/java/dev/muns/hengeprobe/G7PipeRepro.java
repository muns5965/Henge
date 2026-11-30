package dev.muns.hengeprobe;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.List;
import java.util.concurrent.TimeUnit;

/**
 * [G7-EXEC] GPU pipeline reproduction WITHOUT a virtual machine. A failed vkCreateGraphicsPipelines leaves a bundle folder (pipefail_<hash>, written by libapplegfx-vulkan inside the GPU-dump run
 * folder when "셰이더·파이프라인 저장" is on). libg7pipelinerepro.so (examples/pipeline-repro.c of the library, linked statically with it) rebuilds exactly that pipeline on this phone's Vulkan device
 * and prints a report; with matrix=true it also runs the library's DIAGNOSTIC variant matrix (each variant starts from the original; nothing here is ever applied to a real run).
 * Starts one child process, reads its output (bounded), writes it to g7_pipelinerepro_<ms>.txt in the app's files folder. Touches no clone, no ROM, no disk image.
 */
final class G7PipeRepro {
    static final String LIB_NAME = "libg7pipelinerepro.so";
    /** The same tool linked against Mesa Turnip (libadrenotools + generated stubs; no libvulkan). Used when vkDriver is 1 (Turnip 26.0.0) or 2 (Turnip A8xx); 0 = the system (Qualcomm) driver and LIB_NAME. */
    static final String LIB_NAME_TU = "libg7pipelinerepro_tu.so";
    static volatile int vkDriver = 0;   // set by the repro dialog for ONE run; never remembered. Indexes G7CloneBoot.VK_DRIVER_FILES
    static String exeName() { int v = vkDriver; return v >= 1 && v < G7CloneBoot.VK_DRIVER_FILES.length ? LIB_NAME_TU : LIB_NAME; }
    static final String LOG_PREFIX = "g7_pipelinerepro_";
    static final int MAX_OUT = 512 * 1024;
    static final long TIMEOUT_S = 180;
    static final int DRAW_TIMEOUT_MS = 10_000;   // the library's own fence wait for the synthetic draw (its default when --draw-timeout is absent is the same 10 s)
    /** Whole-process limit: the base limit (build + matrix + the default 10 s fence wait) plus whatever fence wait the person chose beyond the default, so a chosen 120 s fence is never cut by the process limit while the build keeps the whole base budget (slowest observed build ~54 s, base 180 s). */
    static int procLimitS(boolean draw, int drawTimeoutMs) { return runTimeoutS + (draw ? Math.max(0, Math.min(drawTimeoutMs, 120_000) - DRAW_TIMEOUT_MS) / 1000 : 0); }
    static int runTimeoutS = 180;   // whole single run (build + optional matrix + draw); not final only so the JVM test can use a short one
    static int rowTimeoutS = 40;   // per row; not final only so the JVM test (tests/java/G7PipeReproTest.java) can use a short one

    private G7PipeRepro() {}

    /** User cancel / activity destroy. cancel() kills the running child's whole process tree at once (from any thread) and the ladder stops before the next row. */
    static final class Cancel {
        private volatile boolean cancelled; private volatile Process proc; volatile String why = ""; volatile String killReport = "";
        void cancel(String reason) { why = reason; cancelled = true; Process p = proc; if (p != null) killReport = killTree(p); }
        boolean isCancelled() { return cancelled; }
        void attach(Process p) { proc = p; if (cancelled) killReport = killTree(p); }   // cancel() raced with the start of the child
        void detach() { proc = null; }
    }
    /** Options of one ladder run; every field has the previous behaviour as default (cancel null = never cancelled). */
    static final class Options {
        Cancel cancel;
        java.util.Set<String> groups;     // null or containing "ALL" = every row (default); else group keys from GROUPS
        Listener listener;                // progress, called from the worker thread after every row
        boolean resume;                   // default false: always a fresh partial file. true: continue a partial file ONLY when the whole run identity matches
        String deviceId = "";             // what the app knows about the device/driver (Build.* + the Vulkan driver version when the app has it); part of the identity
        boolean draw;                     // --draw (single run only; never combined with the ladder): after the build, one synthetic draw with fence wait + readback, last in the report
        int drawTimeoutMs = DRAW_TIMEOUT_MS;   // --draw-timeout
        boolean noRasterOrder;            // explicit experiment choice: LAGFX_VK_NO_RASTER_ORDER=1 (the only LAGFX_* variable a run may carry besides its own; recorded in the report header)
        String libId = "";                // the library revision the APK was built with (G7ExecLauncher.LAGFX_SHA); part of the identity
        File capture;                     // --capture <dir>: a Render Replay capture whose recorded inputs the draw uses (single run with draw only; never in the ladder). null = the library's own default (the bundle's parent folder when it holds a capture)
        int captureDraw = -1;             // --capture-draw <n>; -1 = not given (the library then takes its default)
        Options capture(File dir) { capture = dir; return this; }
        Options captureDraw(int n) { captureDraw = n; return this; }
        Options resume(boolean r) { resume = r; return this; }
        Options draw(boolean d) { draw = d; return this; }
        Options drawTimeoutMs(int ms) { drawTimeoutMs = ms; return this; }
        Options noRasterOrder(boolean b) { noRasterOrder = b; return this; }
        Options ids(String device, String lib) { deviceId = device == null ? "" : device; libId = lib == null ? "" : lib; return this; }
        Options cancel(Cancel c) { cancel = c; return this; }
        Options groups(java.util.Set<String> g) { groups = g; return this; }
        Options listener(Listener l) { listener = l; return this; }
    }
    interface Listener { void onProgress(Progress p); }
    /** done = rows finished in this run (incl. n/a); failed = FAIL(any) + CRASH + TIMEOUT + NOROW + other; remaining = selected rows not yet finished. */
    static final class Progress {
        int selected, done, resumed, built, failed, na, remaining; String current = "";
        public String toString() { return "done " + done + "/" + selected + " (BUILT " + built + ", failed " + failed + ", n/a " + na + "), remaining " + remaining + (current.isEmpty() ? "" : ", now " + current); }
    }

    /** Row groups = row-id prefixes of the --list-rows output (nothing is typed: the UI shows these as check boxes with the row count). Every row belongs to exactly one group; BASE is whatever no other group claims
     *  (R0, R0V and all base/binding before-after rows: their ids are not known to this app, so they stay in BASE). R0 and R0V are ANCHORS: always run, because the status line and the verdict depend on them. */
    static final String[][] GROUPS = {
        {"BASE", "기본 행 + 바인딩 전/후 (R0, R0V 포함; 아래 그룹이 아닌 모든 행)"},
        {"XN", "CH10/CH11 입력 부분집합 XN*"},
        {"XGU", "진입 컷 격자 XG* / XU*"},
        {"PRUNE", "가지치기·SSA·지역변수 행 PB..PALLI (PB.CH10 형식)"},
        {"SPVOPT", "spirv-opt 행 F:*"},
        {"IW", "인터페이스 행 IW*"},
        {"CXF", "constexpr-sampler 행 CXF*"},
    };
    static String groupOf(String id) {
        if (id.startsWith("F:")) return "SPVOPT";
        if (id.matches("XN[0-9a-fA-F]{2}")) return "XN";
        if (id.startsWith("XG") || id.startsWith("XU")) return "XGU";
        if (id.matches("P[A-Z]+\\..*")) return "PRUNE";
        if (id.startsWith("IW")) return "IW";
        if (id.startsWith("CXF")) return "CXF";
        return "BASE";
    }
    static boolean isAnchor(String id) { return id.equals("R0") || id.equals("R0V"); }
    /** The rows to run, in list order. groups null/empty/ALL = all rows. */
    static List<String> select(List<String> ids, java.util.Set<String> groups) {
        if (groups == null || groups.isEmpty() || groups.contains("ALL")) return new ArrayList<>(ids);
        List<String> out = new ArrayList<>();
        for (String id : ids) if (isAnchor(id) || groups.contains(groupOf(id))) out.add(id);
        return out;
    }
    /** Row count per group key (LinkedHashMap in GROUPS order, empty groups included with 0). */
    static java.util.Map<String, Integer> groupCounts(List<String> ids) {
        java.util.Map<String, Integer> m = new java.util.LinkedHashMap<>();
        for (String[] g : GROUPS) m.put(g[0], 0);
        for (String id : ids) m.merge(groupOf(id), 1, Integer::sum);
        return m;
    }
    /** The runner's --list-rows output: the ids and the raw text (identity lines of the runner are read from it). */
    static final class Listing { final List<String> ids; final String raw; Listing(List<String> i, String r) { ids = i; raw = r; } }
    /** Runs --list-rows once (the UI uses it to show the group check boxes and the resume offer before a run). Empty ids = the runner gave no rows. */
    static Listing list(File nativeLibDir, File bundle, File redDir, Cancel cancel) throws IOException, InterruptedException {
        String exe = new File(nativeLibDir, exeName()).getPath();
        String raw = runOne(Arrays.asList(exe, bundle.getPath(), "--reduce", "--list-rows"), redDir, 60, null, 4_000_000, cancel, null);
        return new Listing(parseIds(raw), raw);
    }

    // ---------------------------------------------------------------- run identity and resume
    /** Version of the Java side of the row selection/classification/resume rules (bump when classify/select/resume change). The pinned library prints no row-generator version (known gap, see runnerIdent): then the library SHA and the SHA-256 of the .so are the generator identity. */
    static final String ROW_GEN_VERSION = "java-rows-v1";
    /** Optional lines the runner may print with --list-rows to identify device/driver/compiler/features/extensions/row generator: "pipeline-reduce: <key> ...". The pinned library prints none of them. */
    static final String[] RUNNER_IDENT_KEYS = { "device", "driver", "compiler", "vulkan", "features", "extensions", "rowgen", "version" };

    static String hex(byte[] d) { StringBuilder sb = new StringBuilder(); for (byte x : d) sb.append(String.format("%02x", x & 0xff)); return sb.toString(); }
    static String sha256(byte[] b) { try { return hex(java.security.MessageDigest.getInstance("SHA-256").digest(b)); } catch (java.security.NoSuchAlgorithmException e) { throw new IllegalStateException(e); } }
    static String sha256(File f) {
        if (f == null || !f.isFile()) return "none";
        try (InputStream in = new java.io.FileInputStream(f)) {
            java.security.MessageDigest md = java.security.MessageDigest.getInstance("SHA-256"); byte[] t = new byte[65536]; int n; while ((n = in.read(t)) > 0) md.update(t, 0, n); return hex(md.digest());
        } catch (IOException | java.security.NoSuchAlgorithmException e) { return "unreadable"; }
    }
    /** Hash over names, sizes and SHA-256 of every plain file of a folder (not recursive), name order. */
    static String folderHash(File dir) {
        File[] fs = dir == null ? null : dir.listFiles(File::isFile); if (fs == null) return "none";
        Arrays.sort(fs, Comparator.comparing(File::getName)); StringBuilder sb = new StringBuilder();
        for (File f : fs) sb.append(f.getName()).append(':').append(f.length()).append(':').append(sha256(f)).append('\n');
        return sha256(sb.toString().getBytes(StandardCharsets.UTF_8));
    }
    /** The runner's own identity lines (device, driver, compiler, features, extensions, row-generator version) from the --list-rows text; "none(gap)" when it prints none. */
    static String runnerIdent(String raw) {
        StringBuilder sb = new StringBuilder(); java.util.TreeSet<String> keys = new java.util.TreeSet<>();
        for (String ln : raw.split("\n")) {
            int k = ln.indexOf("pipeline-reduce: "); if (k < 0) continue;
            String t = ln.substring(k + "pipeline-reduce: ".length()).trim();
            for (String key : RUNNER_IDENT_KEYS) if (t.startsWith(key + " ") || t.startsWith(key + "=") || t.equals(key)) { sb.append(t).append('\n'); keys.add(key); break; }
        }
        return keys.isEmpty() ? "none(gap)" : sha256(sb.toString().getBytes(StandardCharsets.UTF_8)).substring(0, 16) + keys;
    }
    /** One line "key=value | key=value ...". Everything that decides whether an earlier row result is valid for this run: row-generator version, library SHA and .so hash, device/driver, runner identity lines,
     *  full VS and FS hashes, pipeline state hash, bundle folder hash (state/layout files), the listed row ids, the staged red assets, mode. */
    static String identity(File nativeLibDir, File bundle, File redDir, boolean matrix, Listing l, Options opt) {
        File exe = new File(nativeLibDir, exeName());
        StringBuilder rows = new StringBuilder(); for (String id : l.ids) rows.append(id).append('\n');
        String red = redDir != null && redDir.isDirectory() ? folderHash(redDir) : "none";
        String[][] kv = {
            {"gen", ROW_GEN_VERSION}, {"lib", sha256(exe)}, {"lagfx", opt.libId.isEmpty() ? "unknown" : opt.libId}, {"device", opt.deviceId.isEmpty() ? "unknown" : opt.deviceId},
            {"runner", runnerIdent(l.raw)}, {"bundle", bundle.getName()}, {"vs", sha256(new File(bundle, "vs.spv"))}, {"fs", sha256(new File(bundle, "fs.spv"))},
            {"state", sha256(new File(bundle, "state"))}, {"layout", folderHash(bundle)}, {"rows", sha256(rows.toString().getBytes(StandardCharsets.UTF_8))}, {"red", red},
            {"mode", "ladder matrix=" + matrix} };
        StringBuilder sb = new StringBuilder();
        for (String[] e : kv) { if (sb.length() > 0) sb.append(" | "); sb.append(e[0]).append('=').append(e[1].replace(" | ", " ").replace('\n', ' ')); }
        return sb.toString();
    }
    static java.util.Map<String, String> parseIdentity(String id) {
        java.util.Map<String, String> m = new java.util.LinkedHashMap<>();
        for (String part : id.split(" \\| ")) { int k = part.indexOf('='); if (k > 0) m.put(part.substring(0, k), part.substring(k + 1)); }
        return m;
    }
    /** Names of the identity fields that differ. */
    static String identityDiff(String a, String b) {
        java.util.Map<String, String> x = parseIdentity(a), y = parseIdentity(b); List<String> d = new ArrayList<>();
        java.util.Set<String> keys = new java.util.LinkedHashSet<>(x.keySet()); keys.addAll(y.keySet());
        for (String k : keys) if (!java.util.Objects.equals(x.get(k), y.get(k))) d.add(k);
        return d.toString();
    }

    static final class ResumeInfo {
        File file; boolean usable; String reason;
        java.util.Map<String, String> done = new java.util.LinkedHashMap<>();   // id -> row line, only results that count as completed
        int retry;                                                                 // rows whose last result was indeterminate (TIMEOUT, NOROW, CRASH, other): they are run again
    }
    static final String IDENT_PREFIX = "identity: ";
    /** Completed = BUILT, FAIL (any VkResult) or n/a. TIMEOUT, NOROW, CRASH and anything else is indeterminate and is NEVER taken over. */
    static boolean countsAsDone(String cls) { return cls.equals("BUILT") || cls.equals("FAIL13") || cls.equals("FAILOTHER") || cls.equals("NA"); }

    /** Newest partial file of this bundle whose identity line equals identity; otherwise usable=false with the reason (what differs / nothing found). */
    static ResumeInfo findResume(File logDir, String bundleName, String identity) {
        ResumeInfo ri = new ResumeInfo(); ri.reason = "no earlier partial file for this bundle in " + logDir;
        File[] fs = logDir == null ? null : logDir.listFiles((d, n) -> n.startsWith(LOG_PREFIX) && n.endsWith("-ladder-partial.txt"));
        if (fs == null) return ri;
        Arrays.sort(fs, Comparator.comparing(File::getName).reversed());
        boolean noted = false;
        for (File f : fs) {
            List<String> lines;
            try { lines = java.nio.file.Files.readAllLines(f.toPath(), StandardCharsets.UTF_8); } catch (IOException | RuntimeException e) { continue; }
            if (lines.isEmpty() || !lines.get(0).startsWith("bundle=" + bundleName + " ")) continue;
            String idl = null; for (String ln : lines) if (ln.startsWith(IDENT_PREFIX)) { idl = ln.substring(IDENT_PREFIX.length()); break; }
            if (idl == null) { if (!noted) { ri.reason = f.getName() + " has no identity line (written by an older app): not used"; noted = true; } continue; }
            if (!idl.equals(identity)) { if (!noted) { ri.reason = "the newest partial file for this bundle (" + f.getName() + ") is from a different run identity; differs in " + identityDiff(idl, identity); noted = true; } continue; }
            ri.file = f; ri.usable = true; ri.reason = "identity matches " + f.getName();
            java.util.Map<String, String> last = new java.util.LinkedHashMap<>();
            for (String ln : lines) { if (!ln.startsWith("pipeline-reduce: row=")) continue; int sp = ln.indexOf(' ', 21); if (sp < 0) continue; last.put(ln.substring(21, sp), ln); }
            for (java.util.Map.Entry<String, String> e : last.entrySet()) { if (countsAsDone(classify(e.getValue()))) ri.done.put(e.getKey(), e.getValue()); else ri.retry++; }
            return ri;
        }
        return ri;
    }

    /** Everything the UI needs before a run: the listed rows, the group counts and whether a resume is possible. */
    static final class Preview { Listing listing; String identity; ResumeInfo resume; java.util.Map<String, Integer> groupCounts; }
    static Preview preview(File nativeLibDir, File bundle, File redDir, boolean matrix, File logDir, Options opt) throws IOException, InterruptedException {
        Preview pv = new Preview(); pv.listing = list(nativeLibDir, bundle, redDir, opt.cancel);
        pv.identity = identity(nativeLibDir, bundle, redDir, matrix, pv.listing, opt);
        pv.resume = findResume(logDir, bundle.getName(), pv.identity); pv.groupCounts = groupCounts(pv.listing.ids);
        return pv;
    }
    static List<String> parseIds(String listOut) {
        List<String> ids = new ArrayList<>();
        for (String ln : listOut.split("\n")) { int k = ln.indexOf("pipeline-reduce: id "); if (k >= 0) ids.add(ln.substring(k + "pipeline-reduce: id ".length()).trim()); }
        return ids;
    }
    private static volatile Cancel ACTIVE;
    /** For the activity's onDestroy: kills the running reproduction (child and its children). No-op when nothing runs. */
    static void cancelActive(String why) { Cancel c = ACTIVE; if (c != null) c.cancel(why); }

    /** Kills p and all its descendants (snapshot taken BEFORE the parent dies: afterwards orphans cannot be found), then WAITS up to 3 s and checks that every one is really gone.
     *  ProcessHandle is used by reflection (Android API 33+, JDK 9+; this app's compileSdk is 34 but minSdk 30). Returns a one-line report: "tree gone (N processes)" or "STILL ALIVE: ..." / "descendants not enumerable". */
    static String killTree(Process p) {
        List<Object> hs = new ArrayList<>(); String enumNote = "";
        Class<?> phc = null; java.lang.reflect.Method destroy = null, alive = null;
        try {
            phc = Class.forName("java.lang.ProcessHandle");
            destroy = phc.getMethod("destroyForcibly"); alive = phc.getMethod("isAlive");
            Object stream = Process.class.getMethod("descendants").invoke(p);
            java.util.Iterator<?> it = ((java.util.stream.Stream<?>) stream).iterator();
            while (it.hasNext()) hs.add(it.next());
        } catch (ReflectiveOperationException | RuntimeException e) { enumNote = "descendants not enumerable (" + e.getClass().getSimpleName() + "): only the direct child was killed"; }
        try {
            if (destroy != null) for (Object h : hs) { try { destroy.invoke(h); } catch (ReflectiveOperationException | RuntimeException ignored) {} }
        } finally { p.destroyForcibly(); }
        boolean parentGone = false;
        try { parentGone = p.waitFor(3, TimeUnit.SECONDS); } catch (InterruptedException ie) { Thread.currentThread().interrupt(); }
        int still = 0;
        long until = System.currentTimeMillis() + 3000;
        while (alive != null) {
            still = 0;
            for (Object h : hs) { try { if ((Boolean) alive.invoke(h)) still++; } catch (ReflectiveOperationException | RuntimeException ignored) {} }
            if (still == 0 || System.currentTimeMillis() > until) break;
            try { Thread.sleep(50); } catch (InterruptedException ie) { Thread.currentThread().interrupt(); break; }
        }
        String r = (parentGone && still == 0) ? "process tree gone (child + " + hs.size() + " descendant(s))" : "STILL ALIVE after kill: child=" + (parentGone ? "gone" : "alive") + " descendants=" + still + "/" + hs.size();
        return enumNote.isEmpty() ? r : r + "; " + enumNote;
    }

    static boolean isPackaged(File nativeLibDir) { return nativeLibDir != null && new File(nativeLibDir, exeName()).isFile() && (vkDriver < 1 || G7CloneBoot.missingTurnipFile(nativeLibDir, vkDriver, LIB_NAME_TU) == null); }

    /** All pipefail_* bundle folders under dumpRoot/run-*, newest first (by the run folder name, then the bundle name). */
    static List<File> listBundles(File dumpRoot) {
        List<File> out = new ArrayList<>();
        File[] runs = dumpRoot == null ? null : dumpRoot.listFiles();
        if (runs == null) return out;
        Arrays.sort(runs, Comparator.comparing(File::getName).reversed());
        for (File r : runs) {
            if (!r.isDirectory() || !r.getName().startsWith("run-")) continue;
            File[] b = r.listFiles();
            if (b == null) continue;
            Arrays.sort(b, Comparator.comparing(File::getName));
            for (File d : b) if (d.isDirectory() && d.getName().startsWith("pipefail_") && new File(d, "state").isFile()) out.add(d);
        }
        return out;
    }

    /** Bundles of several roots (the GPU-dump folder, the air-capture folder, and a drop-in folder where extracted export ZIPs can be copied to): run-NNN/pipefail_* in each, plus pipefail_* directly under a root. Same-path duplicates dropped. */
    static List<File> listBundles(File... roots) {
        List<File> out = new ArrayList<>(); java.util.Set<String> seen = new java.util.HashSet<>();
        for (File root : roots) {
            if (root == null) continue;
            List<File> l = new ArrayList<>(listBundles(root));
            File[] direct = root.listFiles();
            if (direct != null) { Arrays.sort(direct, Comparator.comparing(File::getName)); for (File d : direct) if (d.isDirectory() && d.getName().startsWith("pipefail_") && new File(d, "state").isFile()) l.add(d); }
            for (File d : l) if (seen.add(d.getAbsolutePath())) out.add(d);
        }
        return out;
    }

    /** Result class of one row line. FAIL13 = vk=-13, FAILOTHER = another VkResult. */
    static String classify(String rowLine) {
        int k = rowLine.indexOf(" result="); if (k < 0) return "OTHER";
        String t = rowLine.substring(k + 8); int e = t.indexOf(' '); if (e >= 0) t = t.substring(0, e);
        if (t.equals("BUILT")) return "BUILT";
        if (t.equals("FAIL")) return rowLine.contains("result=FAIL vk=-13(") ? "FAIL13" : "FAILOTHER";
        if (t.equals("n/a")) return "NA";
        if (t.equals("CRASH") || t.equals("TIMEOUT") || t.equals("NOROW")) return t;
        return "OTHER";
    }

    /** The ladder without fork (the library has no process creation in this build): list the rows once, then one process per row (--only id) so a compiler crash or hang
     *  costs one row, not the run. Adaptive rows (ddmin/greedy) depend on earlier results and are therefore NOT generated here. Returns 0 when R0 reproduced the failure, -5 when cancelled. */
    static int runLadder(File nativeLibDir, File bundle, File redDir, boolean matrix, ByteArrayOutputStream buf, File logDir) throws IOException, InterruptedException {
        return runLadder(nativeLibDir, bundle, redDir, matrix, buf, logDir, new Options());
    }

    static int runLadder(File nativeLibDir, File bundle, File redDir, boolean matrix, ByteArrayOutputStream buf, File logDir, Options opt) throws IOException, InterruptedException {
        Cancel cancel = opt.cancel;
        String exe = new File(nativeLibDir, exeName()).getPath();
        Listing lst = list(nativeLibDir, bundle, redDir, cancel); String listOut = lst.raw; List<String> ids = lst.ids;
        if (cancel != null && cancel.isCancelled()) { buf.write("ladder: CANCELLED before the row list was complete\n".getBytes(StandardCharsets.UTF_8)); return -5; }
        if (ids.isEmpty()) { buf.write(("ladder: --list-rows gave no rows; output:\n" + listOut + "\n").getBytes(StandardCharsets.UTF_8)); return 2; }
        StringBuilder o = new StringBuilder("ladder: " + ids.size() + " rows (one process per row; adaptive rows not generated; BUILT = creation returned success on this device, not rendering)\n");
        int r0 = -9, built = 0, fail = 0, bad = 0, na = 0; boolean complete = false, cancelled = false; String r0v = "not run";
        java.util.Map<String, Integer> cls = new java.util.TreeMap<>();
        List<String> sel = select(ids, opt.groups);
        boolean partialSel = sel.size() != ids.size();
        Progress pg = new Progress(); pg.selected = sel.size(); pg.remaining = sel.size();
        if (partialSel) o.append("ladder-selection: groups=").append(new java.util.TreeSet<>(opt.groups)).append(" -> ").append(sel.size()).append(" of ").append(ids.size()).append(" rows (R0 and R0V always run); the other rows were NOT run\n");
        if (opt.listener != null) opt.listener.onProgress(pg);
        long end = System.currentTimeMillis() + 840_000L;
        // each row is appended to its own file as soon as it is done, so an app kill or a crash keeps everything finished so far (the final window/file still comes at the end)
        String ident = identity(nativeLibDir, bundle, redDir, matrix, lst, opt);
        ResumeInfo ri = opt.resume ? findResume(logDir, bundle.getName(), ident) : null;
        File partial; java.util.Map<String, String> prior = java.util.Collections.emptyMap();
        if (ri != null && ri.usable) { partial = ri.file; prior = ri.done; }
        else partial = new File(logDir, LOG_PREFIX + String.format("%013d", System.currentTimeMillis()) + "-ladder-partial.txt");
        try {
            if (ri != null && ri.usable) appendLine(partial, "resume: " + System.currentTimeMillis() + " rows taken over from this file are those with BUILT/FAIL/n/a; TIMEOUT, NOROW, CRASH and other rows are run again");
            else { appendLine(partial, "bundle=" + bundle.getName() + " " + o.substring(0, o.indexOf("\n")).trim()); appendLine(partial, IDENT_PREFIX + ident); }
        } catch (IOException e) { o.append("(partial file not writable: ").append(e).append(")\n"); }
        if (ri != null) o.append(ri.usable ? "ladder-resume: RESUMED from " + ri.file.getName() + ": " + takenOver(prior, sel) + " selected row(s) taken over, " + ri.retry + " indeterminate row(s) of that file are run again\n"
            : "ladder-resume: requested but NOT used, starting fresh: " + ri.reason + "\n");
        try {
        for (String id : sel) {
            if (cancel != null && cancel.isCancelled()) { cancelled = true; break; }
            if (System.currentTimeMillis() > end) { o.append("ladder: time budget used up before row ").append(id).append("\n"); break; }
            if (prior.containsKey(id)) {   // completed earlier under the same identity: taken over, not run
                String rl = prior.get(id); o.append(rl).append("\n"); String c0 = classify(rl); cls.merge(c0, 1, Integer::sum);
                if (c0.equals("BUILT")) built++; else if (c0.startsWith("FAIL")) fail++; else na++;
                if (id.equals("R0V")) r0v = c0.equals("BUILT") ? "BUILT" : c0.equals("FAIL13") ? "same -13" : "FAIL (other VkResult)";
                if (id.equals("R0")) r0 = c0.equals("BUILT") ? 0 : c0.equals("FAIL13") ? 1 : c0.equals("FAILOTHER") ? 4 : 3;
                pg.done++; pg.resumed++; pg.remaining = sel.size() - pg.done; pg.built = built; pg.na = na; pg.failed = fail + bad;
                if (opt.listener != null) { try { opt.listener.onProgress(pg); } catch (RuntimeException ignored) {} }
                continue;
            }
            int[] ec = new int[1]; String[] kr = new String[1]; pg.current = id;
            String out = runOne(Arrays.asList(exe, bundle.getPath(), "--reduce", "--only", id), redDir, rowTimeoutS, ec, 4_000_000, cancel, kr);
            if (ec[0] == -6) { cancelled = true; o.append("ladder: CANCELLED during row ").append(id).append(" (").append(cancel.why).append("); this row is NOT recorded; kill check: ").append(kr[0]).append("\n"); break; }
            String rowLine = null;
            for (String ln : out.split("\n")) if (ln.contains("pipeline-reduce: row=" + id + " ")) { rowLine = ln.substring(ln.indexOf("pipeline-reduce:")); break; }
            if (rowLine == null) {
                // exit 0 with no row line is NOT a crash: an older library (the pinned one) prints no row for an offline-file row (F:<name>) whose file is absent, only the summary
                // "N offline file row(s) absent ..."; a signal or a non-zero exit is a crash, -2 a timeout
                boolean absent = ec[0] == 0 && id.startsWith("F:") && out.contains("offline file row(s) absent");
                rowLine = absent ? "pipeline-reduce: row=" + id + " result=n/a exit=0 (offline file absent: the row was NOT run; the library printed no row line for it)"
                        : "pipeline-reduce: row=" + id + " result=" + (ec[0] == -2 ? "TIMEOUT" : ec[0] == 0 ? "NOROW" : "CRASH") + " exit=" + ec[0] + (ec[0] == 0 ? " (no row line although the process exited normally)" : " (no row line; process ended)")
                          + (ec[0] == -2 && kr[0] != null ? " kill: " + kr[0] : "");
            }
            o.append(rowLine).append("\n"); appendQuiet(partial, rowLine);
            String c = classify(rowLine); cls.merge(c, 1, Integer::sum);
            if (c.equals("BUILT")) built++; else if (c.startsWith("FAIL")) fail++; else if (c.equals("NA")) na++; else bad++;
            pg.done++; pg.remaining = sel.size() - pg.done; pg.built = built; pg.na = na; pg.failed = fail + bad; pg.current = "";
            if (opt.listener != null) { try { opt.listener.onProgress(pg); } catch (RuntimeException ignored) {} }
            if (id.equals("R0V")) r0v = c.equals("BUILT") ? "BUILT" : c.equals("FAIL13") ? "same -13" : c.equals("FAILOTHER") ? "FAIL (other VkResult)" : c.equals("CRASH") || c.equals("TIMEOUT") || c.equals("NOROW") ? c : "undecided";
            if (id.equals("R0")) r0 = c.equals("BUILT") ? 0 : c.equals("FAIL13") ? 1 : c.equals("FAILOTHER") ? 4 : c.equals("CRASH") ? 5 : c.equals("TIMEOUT") ? 6 : c.equals("NOROW") ? 7 : 3;   // CRASH/TIMEOUT/NOROW/INVALID on R0 is NOT "failure reproduced"
        }
        o.append("ladder: rows=").append(sel.size()).append(" built=").append(built).append(" fail=").append(fail).append(" n/a=").append(na).append(" other=").append(bad).append("\n");
        o.append("ladder-classes: FAIL(-13)=").append(cls.getOrDefault("FAIL13", 0)).append(" FAIL(other VkResult)=").append(cls.getOrDefault("FAILOTHER", 0)).append(" BUILT=").append(built)
         .append(" CRASH=").append(cls.getOrDefault("CRASH", 0)).append(" TIMEOUT=").append(cls.getOrDefault("TIMEOUT", 0)).append(" NOROW=").append(cls.getOrDefault("NOROW", 0)).append(" n/a=").append(na).append(" other=").append(cls.getOrDefault("OTHER", 0)).append("\n");
            complete = !cancelled && System.currentTimeMillis() <= end && !sel.isEmpty();
        } catch (RuntimeException | InterruptedException | IOException e) {
            o.append("ladder: ABORTED: ").append(e).append(" (the rows above were completed)\n");
            if (e instanceof InterruptedException) Thread.currentThread().interrupt();
        } finally {
            o.append("ladder-status: R0=").append(r0 == 1 ? "same -13 (reproduced)" : r0 == 0 ? "BUILT (not reproduced)" : r0 == 4 ? "FAIL with a different VkResult" : r0 == 5 ? "CRASH (the R0 process crashed; undecided, NOT reproduced)" : r0 == 6 ? "TIMEOUT (undecided)" : r0 == 7 ? "NOROW (exit 0, no R0 line; undecided)" : r0 == -9 ? "no R0 line" : "undecided (invalid)")
             .append("; R0V (original FS + REAL VS) = ").append(r0v).append("; run=").append(complete ? "complete" : cancelled ? "CANCELLED by the user (rows above are the finished ones)" : "INCOMPLETE (aborted, time budget, or no rows)").append(" (the two are independent)\n");
            buf.write(o.toString().getBytes(StandardCharsets.UTF_8));   // whatever was collected so far is always handed to the result window
        }
        return cancelled ? -5 : !complete ? -3 : r0 == 1 ? 0 : r0 == 0 ? 1 : 2;   // an incomplete run never reports a plain verdict   // 0 reproduced (R0 FAIL), 1 not reproduced (R0 BUILT), 2 undecided, -5 cancelled
    }

    private static int takenOver(java.util.Map<String, String> prior, List<String> sel) { int n = 0; for (String id : sel) if (prior.containsKey(id)) n++; return n; }

    private static void appendLine(File f, String line) throws IOException {
        try (java.io.FileOutputStream fo = new java.io.FileOutputStream(f, true)) { fo.write((line + "\n").getBytes(StandardCharsets.UTF_8)); fo.getFD().sync(); }
    }
    private static void appendQuiet(File f, String line) { try { appendLine(f, line); } catch (IOException ignored) {} }

    /** The environment of the child: every LAGFX_* variable inherited from the app process is removed (LAGFX_REPRO_DRAW, LAGFX_PIPELINE_MATRIX, log switches ... must never change what a run does behind the dialog's back;
     *  draw is switched on by --draw only), then the one variable this tool sets itself and the Turnip driver choice (same fixed names as G7CloneBoot). */
    private static final ThreadLocal<Boolean> RUN_NO_RASTER = ThreadLocal.withInitial(() -> false);   // per running thread (one run = one worker thread), so two runs can never share a setting; recorded in the header
    static void prepareEnv(java.util.Map<String, String> env, String exe, File redDir, int driver) { prepareEnv(env, exe, redDir, driver, false); }
    /** noRasterOrder = an explicit, recorded experiment choice: the only inherited-name variable that is set again after the cleaning. */
    static void prepareEnv(java.util.Map<String, String> env, String exe, File redDir, int driver, boolean noRasterOrder) {
        env.keySet().removeIf(k -> k.startsWith("LAGFX_"));
        if (noRasterOrder) env.put("LAGFX_VK_NO_RASTER_ORDER", "1");
        env.remove("G7_TURNIP_DRIVER");
        if (exe.endsWith("/" + LIB_NAME_TU)) {   // the Turnip build: its libraries are in its own folder (exec does not search the app's native library directory)
            env.put("LD_LIBRARY_PATH", new File(exe).getParent());
            if (driver >= 1 && driver < G7CloneBoot.VK_DRIVER_FILES.length) env.put("G7_TURNIP_DRIVER", G7CloneBoot.VK_DRIVER_FILES[driver]);
        }
        if (redDir != null) env.put("LAGFX_PIPELINE_MATRIX_DIR", redDir.getPath());
    }
    /** The argument list of a single (non-ladder-row) run. --draw is added only for a plain single run: the ladder starts one process per row and rows never draw. */
    static List<String> buildCommand(File nativeLibDir, File bundle, boolean matrix, boolean reduce, Options opt) {
        List<String> cmd = new ArrayList<>();
        cmd.add(new File(nativeLibDir, exeName()).getPath());
        cmd.add(bundle.getPath());
        if (reduce) cmd.add("--reduce");
        if (matrix) { cmd.add("--matrix"); cmd.add("--m13"); }
        if (opt.draw && !reduce) {
            cmd.add("--draw");
            if (opt.capture != null) { cmd.add("--capture"); cmd.add(opt.capture.getPath()); if (opt.captureDraw >= 0) { cmd.add("--capture-draw"); cmd.add(String.valueOf(opt.captureDraw)); } }   // before --draw-timeout (the header reads the timeout as the last argument)
            cmd.add("--draw-timeout"); cmd.add(String.valueOf(Math.max(1000, Math.min(opt.drawTimeoutMs, 120_000))));
        }
        return cmd;
    }
    // ---- capture draw list (library: pipeline-repro --list-capture-draws; lines CAPLIST / CAPDRAW / CAPAUTO, see lagfx src/vulkan/repro_replay.h) ----
    /** One executed capture draw whose vertex + fragment SPIR-V equal the bundle's. refMatch: 1 = same pipe_ref as the bundle, 0 = another pipe_ref, -1 = the bundle names none. */
    static final class CapDraw { int n = -1, pass, pipeRef, w, h, refMatch = -1; long count, instances; boolean fetch; String vs = "-", fs = "-"; }
    /** The parsed list. error != null: the library could not list (nothing usable). autoDraw = the draw a run WITHOUT a draw number uses (-1 = none). */
    static final class CapList {
        String error, autoReason = ""; String vsFn = "-", fsFn = "-";
        int draws, executed, skipped, pipeRef, firstDraw, spirvMatch, sameRef, sameRefOtherSpirv, fetchBundle = -1, fetchSpirv, autoDraw = -1, more;
        final List<CapDraw> list = new ArrayList<>();
        boolean hasMatch() { return error == null && !list.isEmpty(); }
    }
    private static String kv(String line, String key) {
        String k = " " + key + "="; int i = (" " + line).indexOf(k); if (i < 0) return null;
        int st = i + k.length() - 1; int e = line.indexOf(' ', st); return e < 0 ? line.substring(st) : line.substring(st, e);
    }
    private static int ki(String line, String key, int def) { String v = kv(line, key); if (v == null) return def; try { return Integer.parseInt(v); } catch (NumberFormatException e) { return def; } }
    private static long kl(String line, String key) { String v = kv(line, key); if (v == null) return 0; try { return Long.parseLong(v); } catch (NumberFormatException e) { return 0; } }
    /** Parses the library's list output; unknown keys / lines are ignored. Never throws. */
    static CapList parseCapList(String out) {
        CapList L = new CapList(); boolean sawList = false;
        if (out == null) { L.error = "출력 없음"; return L; }
        for (String ln : out.split("\n")) {
            if (ln.startsWith("CAPLIST:")) {
                sawList = true; String er = kv(ln, "error");
                if (er != null) { String why = ln.contains(" why=") ? ln.substring(ln.indexOf(" why=") + 5) : ""; L.error = er + (why.isEmpty() ? "" : ": " + why); continue; }
                L.draws = ki(ln, "draws", 0); L.executed = ki(ln, "executed", 0); L.skipped = ki(ln, "skipped", 0); L.pipeRef = ki(ln, "pipe_ref", 0); L.firstDraw = ki(ln, "first_draw", 0);
                L.spirvMatch = ki(ln, "spirv_match", 0); L.sameRef = ki(ln, "same_ref", 0); L.sameRefOtherSpirv = ki(ln, "same_ref_other_spirv", 0); L.fetchBundle = ki(ln, "fetch_bundle", -1); L.fetchSpirv = ki(ln, "fetch_spirv", 0);
                String v = kv(ln, "vs_fn"), f = kv(ln, "fs_fn"); if (v != null) L.vsFn = v; if (f != null) L.fsFn = f;
                String au = kv(ln, "auto"); if (au != null && !au.equals("none")) { try { L.autoDraw = Integer.parseInt(au); } catch (NumberFormatException ignored) {} }
            } else if (ln.startsWith("CAPDRAW (+")) {
                try { L.more = Integer.parseInt(ln.substring(10, ln.indexOf(' ', 10))); } catch (RuntimeException ignored) {}
            } else if (ln.startsWith("CAPDRAW n=")) {
                CapDraw d = new CapDraw(); d.n = ki(ln, "n", -1); if (d.n < 0) continue;
                d.pass = ki(ln, "pass", 0); d.pipeRef = ki(ln, "pipe_ref", 0); d.count = kl(ln, "count"); d.instances = kl(ln, "instances"); d.fetch = ki(ln, "fetch", 0) == 1; d.refMatch = ki(ln, "ref", -1);
                String t = kv(ln, "target"); if (t != null && t.indexOf('x') > 0) { try { d.w = Integer.parseInt(t.substring(0, t.indexOf('x'))); d.h = Integer.parseInt(t.substring(t.indexOf('x') + 1)); } catch (NumberFormatException ignored) {} }
                String v = kv(ln, "vs_fn"), f = kv(ln, "fs_fn"); if (v != null) d.vs = v; if (f != null) d.fs = f;
                L.list.add(d);
            } else if (ln.startsWith("CAPAUTO:")) {
                String r = kv(ln, "reason"); if (r != null) L.autoReason = r;
                String dn = kv(ln, "draw"); if (dn != null) { try { L.autoDraw = Integer.parseInt(dn); } catch (NumberFormatException ignored) {} }
            }
        }
        if (!sawList && L.error == null) L.error = "라이브러리가 draw 목록을 내지 않았습니다(이 APK의 라이브러리가 --list-capture-draws를 모를 수 있습니다)";
        return L;
    }
    /** Spinner text: 셰이더명 VfxXgh/A2Xghfc · pipe_ref=86 · draw N · pass P · 타깃 1920x1080 (+ framebuffer fetch / 자동 선택 / 다른 pipe_ref). */
    static String capDrawLabel(CapList L, CapDraw d) {
        StringBuilder b = new StringBuilder("셰이더명 ").append(d.vs).append('/').append(d.fs).append(" · pipe_ref=").append(d.pipeRef).append(" · draw ").append(d.n).append(" · pass ").append(d.pass)
            .append(" · 타깃 ").append(d.w).append('x').append(d.h);
        if (d.fetch) b.append(" · FB fetch");
        if (d.refMatch == 0) b.append(" · (번들과 다른 pipe_ref)");
        if (d.n == L.autoDraw) b.append(" · 자동 선택(번들 일치)");
        return b.toString();
    }
    /** What to show when nothing usable is in the list. */
    static String capListEmptyText(CapList L) {
        if (L.error != null) return "(draw 목록을 읽지 못했습니다: " + L.error + ")";
        return "(번들과 SPIR-V가 같은 실행 draw가 캡처에 없습니다" + (L.autoReason.isEmpty() ? "" : ": " + L.autoReason) + (L.sameRefOtherSpirv > 0 ? "; 같은 pipe_ref인데 SPIR-V가 다른 draw " + L.sameRefOtherSpirv + "개" : "") + ")";
    }
    /** One-line summary above the spinner. */
    static String capListSummary(CapList L) {
        if (L.error != null) return capListEmptyText(L);
        return "번들 셰이더 " + L.vsFn + "/" + L.fsFn + " · pipe_ref=" + (L.pipeRef == 0 ? "-" : String.valueOf(L.pipeRef)) + " · 캡처 draw " + L.draws + "개(실행 " + L.executed + ", 건너뜀 " + L.skipped + ") · SPIR-V 일치 " + L.spirvMatch
            + " · 같은 pipe_ref인데 SPIR-V 다름 " + L.sameRefOtherSpirv + " · 번들 FB fetch " + (L.fetchBundle < 0 ? "알 수 없음" : L.fetchBundle == 1 ? "예" : "아니오") + " · 자동 선택 " + (L.autoDraw >= 0 ? "draw " + L.autoDraw : "없음")
            + (L.more > 0 ? " · (목록은 앞 " + L.list.size() + "개, +" + L.more + "개 더 있음)" : "");
    }
    /** Index of the entry to preselect: the automatic (bundle-matching) draw, else 0. */
    static int capDefaultIndex(CapList L) { for (int i = 0; i < L.list.size(); i++) if (L.list.get(i).n == L.autoDraw) return i; return 0; }
    static List<String> buildListCommand(File nativeLibDir, File bundle, File capture) {
        List<String> cmd = new ArrayList<>();
        cmd.add(new File(nativeLibDir, exeName()).getPath()); cmd.add(bundle.getPath()); cmd.add("--list-capture-draws");
        if (capture != null) { cmd.add("--capture"); cmd.add(capture.getPath()); }
        return cmd;
    }
    /** Runs the library's list mode (no Vulkan device is created by it). Blocking: worker thread. Never throws; a failure is CapList.error. */
    static CapList listCaptureDraws(File nativeLibDir, File bundle, File capture, Cancel cancel) {
        CapList e = new CapList();
        if (!isPackaged(nativeLibDir)) { e.error = "재현 실행 파일이 이 APK에 없습니다"; return e; }
        if (bundle == null || !bundle.isDirectory()) { e.error = "번들 폴더가 없습니다"; return e; }
        if (!hasCapture(capture)) { e.error = "캡처 폴더에 색인(index.txt, cap_header)이 없습니다"; return e; }
        try {
            int[] ec = new int[1]; String out = runOne(buildListCommand(nativeLibDir, bundle, capture), null, 60, ec, 1_000_000, cancel, new String[1]);
            if (ec[0] == -6) { e.error = "취소됨"; return e; }
            if (ec[0] == -2) { e.error = "시간 초과(60초)"; return e; }
            CapList L = parseCapList(out);
            if (L.error != null && ec[0] != 0) L.error += " (종료 코드 " + ec[0] + ")";
            return L;
        } catch (IOException | InterruptedException | RuntimeException x) { if (x instanceof InterruptedException) Thread.currentThread().interrupt(); e.error = String.valueOf(x); return e; }
    }

    /** A Render Replay capture folder as the library accepts it (lagfx_replay_dir_has_capture): index.txt with a line starting "cap_header". */
    static boolean hasCapture(File dir) {
        File ix = dir == null ? null : new File(dir, "index.txt"); if (ix == null || !ix.isFile()) return false;
        try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.InputStreamReader(new java.io.FileInputStream(ix), StandardCharsets.UTF_8))) {
            String l; int n = 0; while ((l = r.readLine()) != null && n++ < 100000) if (l.startsWith("cap_header")) return true;
        } catch (IOException | RuntimeException ignored) {}
        return false;
    }
    /** null = the capture choice of opt is usable (or none was made); else the reason the run is refused. A capture is used by the draw only, so it needs a plain single run with draw on. */
    static String captureError(Options opt, boolean reduce) {
        if (opt.capture == null) return opt.captureDraw >= 0 ? "--capture-draw needs a capture folder" : null;
        if (reduce) return "Render Replay 캡처는 축소 사다리(Reduce)에서 쓸 수 없습니다(단일 실행의 Draw 전용)";
        if (!opt.draw) return "Render Replay 캡처는 Draw(--draw)를 켠 단일 실행에서만 쓰입니다";
        if (!opt.capture.isDirectory()) return "캡처 폴더가 없습니다: " + opt.capture;
        if (!hasCapture(opt.capture)) return "캡처 폴더에 캡처 색인(index.txt, cap_header)이 없습니다: " + opt.capture;
        if (opt.captureDraw < -1) return "Draw 번호는 0 이상이어야 합니다";
        return null;
    }
    /** Capture folders worth offering for a bundle: the bundle's parent (what the library takes by default), its sibling folders, and the folders directly in / one level below each root (run-*). Only folders that really hold a capture index; no duplicates; bounded. */
    static List<File> listCaptures(File bundle, File... roots) {
        List<File> out = new ArrayList<>(); java.util.Set<String> seen = new java.util.HashSet<>();
        List<File> cand = new ArrayList<>();
        File par = bundle == null ? null : bundle.getParentFile();
        if (par != null) { cand.add(par); addKids(cand, par); }
        for (File root : roots) {
            if (root == null) continue;
            cand.add(root);
            File[] k = root.listFiles(); if (k == null) continue;
            Arrays.sort(k, Comparator.comparing(File::getName).reversed());
            for (File d : k) if (d.isDirectory()) { cand.add(d); addKids(cand, d); }
        }
        for (File c : cand) { if (out.size() >= 200) break; if (seen.add(c.getAbsolutePath()) && hasCapture(c)) out.add(c); }
        return out;
    }
    private static void addKids(List<File> cand, File dir) {
        File[] k = dir.listFiles(); if (k == null) return;
        Arrays.sort(k, Comparator.comparing(File::getName).reversed());
        for (File d : k) if (d.isDirectory() && !d.getName().startsWith("pipefail_")) cand.add(d);
    }
    /** One verdict word per stage the draw reached, from the DRAW: lines: NONE (no DRAW line), BUILD_FAILED, SKIPPED, SUBMIT_FAILED, FENCE_TIMEOUT, DEVICE_LOST (only when the library reports device_lost=1 or VK_ERROR_DEVICE_LOST), FENCE_WAIT_FAILED_OTHER, COMPLETED_OUTPUT_CHANGED, COMPLETED_NOT_PROVEN, COMPLETED_UNKNOWN.
     *  A completed draw is never called a rendering success unless a colour output differs from the clear colour; SYNTHETIC inputs are appended as a flag (not a reproduction of the recorded failure). */
    static String drawVerdict(String out) {
        String v = "NONE"; boolean changed = false, notProven = false, unknown = false, completed = false, syn = false;
        for (String ln : out.split("\n")) {
            int k = ln.indexOf("DRAW:"); if (k < 0) { if (ln.contains("DRAW INPUTS:") && ln.contains("SYNTHETIC")) syn = true; continue; }
            String t = ln.substring(k);
            if (t.contains("NOT RUN")) v = "BUILD_FAILED";
            else if (t.contains("SUBMIT FAILED")) v = t.contains("VK_ERROR_DEVICE_LOST") ? "DEVICE_LOST" : "SUBMIT_FAILED";
            else if (t.contains("FENCE NOT SIGNALLED")) v = "FENCE_TIMEOUT";
            else if (t.contains("FENCE WAIT FAILED")) v = t.contains("device_lost=1") ? "DEVICE_LOST" : "FENCE_WAIT_FAILED_OTHER";
            else if (t.contains("SKIPPED")) v = "SKIPPED";
            else if (t.contains("COMPLETED")) completed = true;
            else if (t.contains("FRAGMENT OUTPUT")) { if (t.contains(": CHANGED")) changed = true; else if (t.contains("NOT PROVEN")) notProven = true; else if (t.contains("UNKNOWN")) unknown = true; }
        }
        if (v.equals("NONE") && completed) v = changed ? "COMPLETED_OUTPUT_CHANGED" : notProven ? "COMPLETED_NOT_PROVEN" : unknown ? "COMPLETED_UNKNOWN" : "COMPLETED_NOT_PROVEN";
        return v + (syn ? " (SYNTHETIC inputs: not a reproduction)" : "");
    }
    /** The "DRAW:" result lines of the report (verdict lines the library prints last), or a note that there are none. */
    static String drawSummary(String out) {
        StringBuilder sb = new StringBuilder();
        for (String ln : out.split("\n")) { int k = ln.indexOf("DRAW:"); if (k >= 0 && (ln.contains("COMPLETED") || ln.contains("NOT RUN") || ln.contains("SKIPPED") || ln.contains("FAILED") || ln.contains("NOT SIGNALLED") || ln.contains("FRAGMENT OUTPUT") || ln.contains("submit/fence"))) sb.append("  ").append(ln.substring(k)).append('\n'); }
        String inp = drawInputs(out); if (!inp.isEmpty()) sb.append(inp);
        return sb.length() == 0 ? "  (no DRAW: line in the output: the draw did not run, or the process ended before it)\n" : sb.toString();
    }
    private static final java.util.regex.Pattern INPUT_LINE = java.util.regex.Pattern.compile("DRAW INPUT\\s+(?!DEMOTED)(\\S.*?)\\s+(REAL|SYNTHETIC|NONE)\\s*:");
    /** The library's "DRAW INPUT <item> REAL|SYNTHETIC|NONE: ..." lines (and "DRAW INPUT DEMOTED", "DRAW INPUTS:") copied as they are, plus "inputs: N REAL / M SYNTHETIC": a binding demoted while the resources were created counts as SYNTHETIC, not REAL.
     *  Empty string when the output has no such line. M = 0 and nothing demoted = every recorded input was restored from the capture/bundle. */
    static String drawInputs(String out) {
        StringBuilder sb = new StringBuilder(); int real = 0, syn = 0, none = 0, dem = 0, lines = 0;
        for (String ln : out.split("\n")) {
            int k = ln.indexOf("DRAW INPUT"); if (k < 0) continue;
            String t = ln.substring(k); sb.append("  ").append(t).append('\n'); lines++;
            if (t.startsWith("DRAW INPUT DEMOTED")) { dem++; continue; }
            java.util.regex.Matcher m = INPUT_LINE.matcher(t);
            if (m.find()) { String kd = m.group(2); if (kd.equals("REAL")) real++; else if (kd.equals("SYNTHETIC")) syn++; else none++; }
        }
        if (lines == 0) return "";
        int r = Math.max(0, real - dem), s = syn + Math.min(dem, real);
        sb.append("  inputs: ").append(r).append(" REAL / ").append(s).append(" SYNTHETIC").append(none > 0 ? " / " + none + " NONE" : "").append(dem > 0 ? " (" + dem + " demoted to SYNTHETIC while the resources were created)" : "")
          .append(s == 0 && none == 0 && dem == 0 && r > 0 ? " -> every listed input is REAL" : s > 0 ? " -> NOT a reproduction of the recorded failure" : "").append('\n');
        return sb.toString();
    }

    private static String runOne(List<String> c, File redDir, int timeoutS, int[] exitOut, int maxBytes) throws IOException, InterruptedException { return runOne(c, redDir, timeoutS, exitOut, maxBytes, null, null); }

    /** exitOut[0]: exit value, -2 timeout (tree killed), -6 cancelled (tree killed). killOut[0] gets the kill report when the tree was killed. */
    private static String runOne(List<String> c, File redDir, int timeoutS, int[] exitOut, int maxBytes, Cancel cancel, String[] killOut) throws IOException, InterruptedException {
        ProcessBuilder pb = new ProcessBuilder(c).redirectErrorStream(true);
        prepareEnv(pb.environment(), c.isEmpty() ? "" : c.get(0), redDir, vkDriver, RUN_NO_RASTER.get());
        if (cancel != null && cancel.isCancelled()) { if (exitOut != null) exitOut[0] = -6; return ""; }
        Process p = pb.start();
        if (cancel != null) cancel.attach(p);
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        Thread rd = new Thread(() -> { try (InputStream in = p.getInputStream()) { byte[] t = new byte[8192]; int n; while ((n = in.read(t)) > 0) if (b.size() < maxBytes) b.write(t, 0, Math.min(n, maxBytes - b.size())); } catch (IOException ignored) {} });
        rd.start();
        int ec; String kr = null;
        try {
            long until = System.currentTimeMillis() + timeoutS * 1000L; boolean done = false;
            while (!(done = p.waitFor(100, TimeUnit.MILLISECONDS))) {
                if (cancel != null && cancel.isCancelled()) break;
                if (System.currentTimeMillis() >= until) break;
            }
            // checked first: cancel() itself kills the tree, so the child may already look "done" (exit 137) here
            if (cancel != null && cancel.isCancelled()) { ec = -6; kr = cancel.killReport.isEmpty() ? killTree(p) : cancel.killReport; }
            else if (done) ec = p.exitValue();
            else { ec = -2; kr = killTree(p); }
        } catch (InterruptedException | RuntimeException e) { killTree(p); throw e; }
        finally { if (cancel != null) cancel.detach(); }
        rd.join(2000);
        if (exitOut != null) exitOut[0] = ec;
        if (killOut != null) killOut[0] = kr;
        return new String(b.toByteArray(), StandardCharsets.UTF_8);
    }

    /** Copies assets/red/* (ladder input files) into dir once per size; returns a one-line note. Never touches anything else. */
    static String stageRedAssets(android.content.res.AssetManager am, File dir) {
        int n = 0, bad = 0;
        try {
            String[] names = am.list("red");
            if (names == null) return "red_assets=0";
            if (!dir.isDirectory() && !dir.mkdirs()) return "red_assets=mkdir_failed";
            for (String nm : names) {
                File out = new File(dir, nm);
                try (InputStream in = am.open("red/" + nm)) {
                    // always rewritten: a same-size file from an older APK must never be reused
                    try (java.io.FileOutputStream fo = new java.io.FileOutputStream(out)) { byte[] t = new byte[65536]; int k; while ((k = in.read(t)) > 0) fo.write(t, 0, k); }
                    n++;
                } catch (Exception e) { bad++; }
            }
        } catch (Exception e) { return "red_assets=error"; }
        return "red_assets=" + n + (bad > 0 ? " failed=" + bad : "");
    }

    static final class Result { final boolean started; final int exitCode; final String text; final File file; Result(boolean s, int c, String t, File f) { started = s; exitCode = c; text = t; file = f; } }

    /** Runs the repro on one bundle. Blocking: call from a worker thread. */
    private static final java.util.concurrent.atomic.AtomicBoolean BUSY = new java.util.concurrent.atomic.AtomicBoolean(false);

    static Result run(File nativeLibDir, File bundle, boolean matrix, boolean reduce, android.content.res.AssetManager assets, File logDir) { return run(nativeLibDir, bundle, matrix, reduce, assets, logDir, new Options()); }

    static Result run(File nativeLibDir, File bundle, boolean matrix, boolean reduce, android.content.res.AssetManager assets, File logDir, Options opt) {
        if (!BUSY.compareAndSet(false, true)) return new Result(false, -1, "다른 재현 시험이 이미 실행 중입니다.", null);
        if (opt.cancel == null) opt.cancel = new Cancel();
        ACTIVE = opt.cancel;
        try { return run0(nativeLibDir, bundle, matrix, reduce, assets, logDir, opt); } finally { ACTIVE = null; BUSY.set(false); }
    }

    private static Result run0(File nativeLibDir, File bundle, boolean matrix, boolean reduce, android.content.res.AssetManager assets, File logDir, Options opt) {
        if (!isPackaged(nativeLibDir)) return new Result(false, -1, "재현 실행 파일(" + exeName() + ") 또는 선택한 Turnip 드라이버 파일이 이 APK에 없습니다.", null);
        if (bundle == null || !bundle.isDirectory()) return new Result(false, -1, "번들 폴더가 없습니다.", null);
        RUN_NO_RASTER.set(opt.noRasterOrder);
        final boolean draw = opt.draw && !reduce;
        String capErr = captureError(opt, reduce); if (capErr != null) return new Result(false, -1, capErr + "\n(아무것도 실행하지 않았습니다.)", null);
        List<String> cmd = buildCommand(nativeLibDir, bundle, matrix, reduce, opt);
        File redDir = null; String redNote = "";
        if (reduce) { redDir = new File(logDir, "red-assets"); redNote = stageRedAssets(assets, redDir); }   // --reduce: the A2Xghfc reduction ladder (library f486810), crash-isolated per row
        StringBuilder head = new StringBuilder();
        head.append("g7-pipelinerepro: bundle=").append(bundle.getName()).append(" run=").append(bundle.getParentFile() == null ? "?" : bundle.getParentFile().getName())
            .append(" matrix=").append(matrix).append(" reduce=").append(reduce).append(reduce && matrix ? "(matrix NOT run in ladder mode)" : "").append(redNote.isEmpty() ? "" : " " + redNote).append(" env=").append(opt.noRasterOrder ? "LAGFX_VK_NO_RASTER_ORDER=1" : "(none: all LAGFX_* removed)").append(" limits=process ").append(procLimitS(draw, opt.drawTimeoutMs)).append("s(build+matrix+draw), fence ").append(draw ? opt.drawTimeoutMs + "ms(draw only)" : "n/a").append(" draw=").append(draw ? "on(timeout " + cmd.get(cmd.size() - 1) + " ms)" : opt.draw ? "OFF(not available in ladder mode)" : "off").append(opt.capture != null ? " capture=" + opt.capture.getPath() + " capture-draw=" + (opt.captureDraw >= 0 ? String.valueOf(opt.captureDraw) : "(library default)") : "").append(" henge=").append(G7ExecLauncher.HENGE_SHA).append(" lagfx=").append(G7ExecLauncher.LAGFX_SHA).append("\n");
        head.append("g7-pipelinerepro-vk-driver: ").append(G7CloneBoot.vkDriverName(vkDriver)).append(" (exe ").append(exeName()).append(")\n");
        ByteArrayOutputStream buf = new ByteArrayOutputStream();
        int code = -1; String note = "";
        try {
            if (reduce) { code = runLadder(nativeLibDir, bundle, redDir, matrix, buf, logDir, opt); return beside(finish(head, code, buf, note, logDir, false), bundle); }
            int[] ec = new int[1];
            String[] kr = new String[1];
            final int procLimitS = procLimitS(draw, opt.drawTimeoutMs);
            String outText = runOne(cmd, redDir, procLimitS, ec, MAX_OUT, opt.cancel, kr);
            buf.write(outText.getBytes(StandardCharsets.UTF_8));
            if (ec[0] == -2) note += "\n[시간 제한 " + procLimitS + "초: 강제 종료; " + kr[0] + "]\n";
            if (ec[0] == -6) note += "\n[사용자 취소: " + kr[0] + "]\n";
            if (buf.size() >= MAX_OUT) note += "\n[출력이 " + MAX_OUT + " 바이트에서 잘렸을 수 있습니다]\n";
            code = ec[0];
        } catch (IOException | InterruptedException | RuntimeException e) {
            if (buf.size() == 0) return new Result(false, -1, head + "실행하지 못했습니다: " + e, null);
            note += "\n[중단: " + e + "; 그때까지의 출력은 위에 있습니다]\n"; code = -3;   // partial output stays visible and copyable
        }
        return beside(finish(head, code, buf, note, logDir, draw), bundle);
    }

    /** A second copy of the report next to the bundle (in the run folder that holds it): <bundle>-repro-<driver>-<ms>.txt. Failure to write it never changes the result. */
    static Result beside(Result r, File bundle) {
        if (!r.started || bundle == null || bundle.getParentFile() == null || !bundle.getParentFile().canWrite()) return r;
        try {
            File f = new File(bundle.getParentFile(), bundle.getName() + "-repro-" + G7CloneBoot.vkDriverName(vkDriver) + "-" + String.format("%013d", System.currentTimeMillis()) + ".txt");
            java.nio.file.Files.write(f.toPath(), r.text.getBytes(StandardCharsets.UTF_8), java.nio.file.StandardOpenOption.CREATE_NEW);
            return new Result(true, r.exitCode, r.text + "[copy next to the bundle: " + f.getPath() + "]\n", r.file);
        } catch (IOException | RuntimeException e) { return r; }
    }

    private static Result finish(StringBuilder head, int code, ByteArrayOutputStream buf, String note, File logDir, boolean draw) {
        String verdict = code == 0 ? "재현됨(기록된 실패가 같은 결과로 다시 발생)" : code == 1 ? "재현되지 않음(생성 성공 또는 다른 결과)" : code == 2 ? "재현 도구 오류(사용법·번들·Vulkan)" : code == -2 ? "시간 초과" : code == -3 ? "중단(예외): 그때까지의 결과만 표시" : code == -5 || code == -6 ? "사용자 취소: 그때까지의 결과만 표시" : code == -4 ? "실행 오류" : "비정상 종료(코드 " + code + ", 신호 종료는 128 이상일 수 있음)";
        String outS = new String(buf.toByteArray(), StandardCharsets.UTF_8);
        String text = head + "g7-pipelinerepro: exit=" + code + " -> " + verdict + "\n" + (draw ? "g7-pipelinerepro-draw-verdict: " + drawVerdict(outS) + "\ng7-pipelinerepro-draw (exit code is about the BUILD; the draw lines are below):\n" + drawSummary(outS) : "") + outS + note;
        File f = null;
        try {
            f = new File(logDir, LOG_PREFIX + String.format("%013d", System.currentTimeMillis()) + ".txt");
            java.nio.file.Files.write(f.toPath(), text.getBytes(StandardCharsets.UTF_8), java.nio.file.StandardOpenOption.CREATE_NEW);
        } catch (IOException e) { f = null; text += "\n[결과 파일을 저장하지 못했습니다: " + e + "]\n"; }
        return new Result(true, code, text, f);
    }
}
