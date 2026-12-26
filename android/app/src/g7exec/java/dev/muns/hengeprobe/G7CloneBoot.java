package dev.muns.hengeprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import java.util.function.IntSupplier;

/**
 * [G7-EXEC] Only in the g7exec source set, and the ONLY place that starts the clone-boot runner (libg7cloneboot.so = host/ui_runner_vm_clone.c): a normal (non-installer) boot of a VERIFIED CLONE of the
 * install pair, whose disk and AUX the runner may write. It is a boot test of the COPY: it never names the original pair's files.
 *
 * Before a process is created, in this order, each refusing on its own: the build's start switch (the same switch as the restore and the deletion: false in the g7exec build, true only in the start build);
 * a typed consent; no live G7 run and no live clone boot; no runner process found (or unknown); no unfinished isolation; the runner file packaged; a usable ROM; a valid ECID; and G7Clone.validate() of the
 * folder (finished marker, only known files, no links, sizes, ECID tag equal to the current ECID). The ECID is not on the command line: the runner reads vm_ecid.txt from --ecid-dir itself.
 * The run is bounded (RUN_SECONDS), writes its own log (g7_cboot_*.txt, CREATE_NEW) and records the stage estimate (G7BootStage). Cancel asks the runner to stop ("quit"), then ends it after a wait.
 * No Android classes: tests/java/G7CloneBootTest.java runs on a plain JVM with a fake process.
 */
public final class G7CloneBoot {
    private G7CloneBoot() {}

    static final String LIB_NAME = "libg7cloneboot.so";
    /** The Mesa Turnip variant of the same runner (tools/lagfx-clone-build.sh TURNIP=1): every Vulkan call goes to libvulkan_freedreno.so through libadrenotools. A separate binary, so the normal runner and the S26 path are untouched. */
    static final String LIB_NAME_TU = "libg7cloneboot_tu.so";
    /** The GUEST-NETWORK build of the same runner (tools/lagfx-clone-build.sh NET_PREFIX=...): user-mode NAT through libslirp, DNS through the system resolver; the guest network is ON only in this binary. Chosen on the start dialog (never remembered, default OFF). With a Turnip driver it starts LIB_NAME_NET_TU instead. */
    static final String LIB_NAME_NET = "libg7cloneboot_net.so";
    /** The same runner with the guest network AND Mesa Turnip (every Vulkan call through libadrenotools); chosen when the network checkbox is ON and a Turnip driver is selected. */
    static final String LIB_NAME_NET_TU = "libg7cloneboot_net_tu.so";
    static volatile boolean guestNet = false;
    /** The runner binary for a Vulkan-driver choice (tu = Turnip) and the guest-internet switch: four fixed names, no other combination exists. */
    static String runnerName(boolean tu, boolean net) { return tu ? (net ? LIB_NAME_NET_TU : LIB_NAME_TU) : net ? LIB_NAME_NET : LIB_NAME; }
    /** LAGFX_VERTEX_FMT9=rgba: MTLVertexFormat 9 (UChar4Normalized) in Metal order (R8G8B8A8) instead of the library default B8G8R8A8; a device experiment to see which one the screen needs. Never remembered, default OFF. */
    static volatile boolean fmt9Rgba = false;
    /** Chosen on the start dialog (never remembered, default OFF = the system driver). ON starts LIB_NAME_TU; if Turnip cannot load, the run stops and says so: there is NO fallback to the system driver. */
    static volatile int vkDriver = 0;
    /** Start-dialog choices of the Vulkan driver, index = vkDriver. 0 = the system (Qualcomm) driver; 1 = Mesa 26.0.0 Turnip for Adreno 6xx/7xx (Tab S8); 2 = Mesa main + A8xx stack for Adreno 8xx (S26 Ultra, experimental). */
    static final String[] VK_DRIVER_LABELS = { "Qualcomm 기본 드라이버", "Mesa Turnip 26.0.0 (Adreno 6xx/7xx, 탭 S8)", "Mesa Turnip A8xx (Adreno 8xx, S26, 실험)" };
    static final String[] VK_DRIVER_FILES = { null, "libvulkan_freedreno.so", "libvulkan_freedreno_a8.so" };
    /** vkDriver value for a driver file the person added (G7ExternalDriver); the list above stays three entries so the other dialogs never offer it. The file's own stored name and its folder are set with it. */
    static final int VK_EXTERNAL = 3;
    static volatile String externalDriverName = null; static volatile File externalDriverDir = null;
    static String vkDriverName(int v) { return v == 1 ? "turnip" : v == 2 ? "turnip-a8xx" : v == VK_EXTERNAL ? "external-" + externalDriverName : "system"; }
    static final int RUN_SECONDS = 900;
    /** The run times a person may choose (seconds; 0 = no limit, the run then ends by the stop button, a guest end, a fatal engine error or the app closing). Anything else is refused. The stop, quiesce and flush path is the same for all of them. */
    /** What a clone boot passes to the runner when nothing else is chosen: RAM_MB is the DEFAULT guest RAM (the person may choose 3072 or 4096 per VM, see G7GuestRam; the value is read from the VM's own setting at every start). */
    public static final int RAM_MB = G7GuestRam.DEFAULT_MB, CPUS = 2;
    public static final int[] RUN_SECONDS_CHOICES = {180, 300, 600, 900, 1800, 3600, 0};
    static boolean validSeconds(int seconds) { for (int c : RUN_SECONDS_CHOICES) if (c == seconds) return true; return false; }
    /** JIT code region sizes (MiB) a person may choose for the runner's --jit-mb (the runner itself accepts 16..768). The default 64 is what every earlier build passed; anything outside this set is refused here and never reaches the command line. */
    public static final int[] JIT_MB_CHOICES = {64, 128, 256, 384, 512, 768};
    public static final int JIT_MB_DEFAULT = 256;
    static boolean validJitMb(int mb) { for (int c : JIT_MB_CHOICES) if (c == mb) return true; return false; }
    /** Chosen on the start dialog; read once per start. */
    static volatile int jitMb = JIT_MB_DEFAULT;
    /** vCPU count of the guest: 2 is the default and the only value the earlier builds ran; 4 is an experiment (the engine arrays hold 8, the runner accepts 1..4, but no host test boots more than 2 and device-lock contention may make 4 slower). */
    public static final int[] CPU_CHOICES = {2, 4};
    static volatile int cpus = CPUS;
    static boolean validCpus(int n) { for (int c : CPU_CHOICES) if (c == n) return true; return false; }
    /** Library log level (LAGFX_LOG_LEVEL). info is the default: trace wrote ~1.0 M flushed lines in a 21-minute Tab S8 run and charged them to the GPU drain (the host cost per line is small, the device cost is not measured). trace stays selectable for diagnosis. */
    public static final String[] LOG_LEVEL_CHOICES = {"info", "trace", "warn"};
    static volatile String logLevel = "info";
    static boolean validLogLevel(String v) { for (String c : LOG_LEVEL_CHOICES) if (c.equals(v)) return true; return false; }
    /** LAGFX_WB_DIRTY: 0 = whole-surface write-back (every earlier build), 1 = dirty-row bands (experiment), 2 = verify only (full copies, counts what mode 1 would save and any violation), 3 = mode 1 plus LAGFX_WB_DIRTY_DIFF=1 (row compare of full write-backs; experiment, off by default). */
    public static final String[] WB_DIRTY_CHOICES = {"0", "1", "2", "3"};
    static volatile String wbDirty = "0";
    /** LAGFX_WB_AUDIT: "0" = off (DEFAULT, variable not set), "1" = per-resource write-back audit with content hashing (a DIAGNOSIS run: about 3x the copy cost on the host; never use its FPS or install time as a performance number). Writes g7_wb_audit.json next to g7_perf.csv. */
    public static final String[] WB_AUDIT_CHOICES = {"0", "1"};
    static volatile String wbAudit = "0";
    static boolean validWbAudit(String v) { for (String c : WB_AUDIT_CHOICES) if (c.equals(v)) return true; return false; }
    /** --disk-vectored: "0" = one host I/O per descriptor segment (earlier path, DEFAULT until the vectored path is verified on a device), "1" = one vectored host I/O per guest request. Chosen at VM start; the runner never changes it while the VM runs. */
    public static final String[] DISK_VEC_CHOICES = {"0", "1"};
    static volatile String diskVectored = "0";
    /** G7_LOCK_NARROW (the runner reads it from its environment): "0" = off (DEFAULT, nothing set), "1" = frame-pump copy outside the device lock, "2" = GPU fence wait + write-back outside the device lock (own library lock), "3" = both. Experiments, host-tested only; 1/3 can show a torn or dropped frame. */
    public static final String[] LOCK_NARROW_CHOICES = {"0", "1", "2", "3"};
    static volatile String lockNarrow = "0";
    static boolean validLockNarrow(String v) { for (String c : LOCK_NARROW_CHOICES) if (c.equals(v)) return true; return false; }
    static void lockEnv(java.util.Map<String, String> env) { env.remove("G7_LOCK_NARROW"); if (validLockNarrow(lockNarrow) && !"0".equals(lockNarrow)) env.put("G7_LOCK_NARROW", lockNarrow); }
    static boolean validDiskVectored(String v) { for (String c : DISK_VEC_CHOICES) if (c.equals(v)) return true; return false; }
    static boolean validWbDirty(String v) { for (String c : WB_DIRTY_CHOICES) if (c.equals(v)) return true; return false; }
    /** Test hook (no Intent input exists in this build): a one-line marker file "jit_mb" next to vm_ecid.txt, e.g. adb shell run-as <pkg> sh -c 'echo 256 > files/vm/jit_mb' (same folder as nvram_preseed). It only PRESELECTS the dialog's spinner; the person still starts the run. Missing, unreadable, larger than 16 bytes, a link, or a value outside JIT_MB_CHOICES = JIT_MB_DEFAULT (256). */
    public static int readJitMarker(File priv) {
        try {
            java.nio.file.Path p = new File(priv, "jit_mb").toPath();
            if (!Files.isRegularFile(p, java.nio.file.LinkOption.NOFOLLOW_LINKS) || Files.size(p) > 16) return JIT_MB_DEFAULT;
            String t = new String(Files.readAllBytes(p), StandardCharsets.US_ASCII).trim();
            if (!t.matches("[0-9]{1,4}")) return JIT_MB_DEFAULT;
            int v = Integer.parseInt(t);
            return validJitMb(v) ? v : JIT_MB_DEFAULT;
        } catch (IOException | RuntimeException e) { return JIT_MB_DEFAULT; }
    }
    /** Exact "translated before" set of the engine's stats (core/jitstats.h; env G7_STATS_EXACT = max keys in thousands). Default OFF, never remembered. It costs memory (up to a 96 MiB table, 144 MiB while it grows) and a little time under the translation lock, so it is OFF for general A/B runs; the plan is jit-mb 64 (J0) against 256 (J1) with it OFF, J2 = 128, J3 = 512, J4 = exact ON. Only the one validated value STATS_EXACT_VALUE is ever passed (no other number, no HV_ name: the runner scrubs HV_*). */
    public static final String STATS_EXACT_VALUE = "2048";
    static volatile boolean statsExact = false;
    /** Test hook, same shape as jit_mb: a one-line marker file "jit_exact" next to vm_ecid.txt whose content is exactly 1 PRESELECTS the dialog's checkbox (adb shell run-as <pkg> sh -c 'echo 1 > files/vm/jit_exact'). Missing, unreadable, larger than 16 bytes, a link, or any other content = OFF. The person still starts the run. */
    public static boolean readStatsExactMarker(File priv) {
        try {
            java.nio.file.Path p = new File(priv, "jit_exact").toPath();
            if (!Files.isRegularFile(p, java.nio.file.LinkOption.NOFOLLOW_LINKS) || Files.size(p) > 16) return false;
            return "1".equals(new String(Files.readAllBytes(p), StandardCharsets.US_ASCII).trim());
        } catch (IOException | RuntimeException e) { return false; }
    }
    /** integ7b (T2): the peak-memory budget (MiB) of the exact set while its table grows (G7_STATS_EXACT_PEAK_MIB, core/jitstats.h: a growth whose old + new table would pass it is refused). The table is up to 96 MiB (2^22 slots, 2,936,012 keys) and up to 144 MiB at its peak while the last
     *  doubling runs (48 + 96). With 100 the last doubling is refused: the table stays at 48 MiB (peak 72 MiB, about 1.47 M keys), so it CANNOT record all of the ~2 M unique blocks a boot translates; the rest are counted as exact_overflow and the
     *  retranslation figures are then PARTIAL. 150 and 200 allow the full table (peak 144 MiB). 0 = unlimited = the variable is not set. Default 100: the smaller footprint on a phone; choose 150 for a complete set. Only these four values can be passed. */
    public static final int[] STATS_EXACT_PEAK_CHOICES = {100, 150, 200, 0};
    public static final int STATS_EXACT_PEAK_DEFAULT = 100;
    static boolean validStatsExactPeak(int v) { for (int c : STATS_EXACT_PEAK_CHOICES) if (c == v) return true; return false; }
    static volatile int statsExactPeakMib = STATS_EXACT_PEAK_DEFAULT;
    static String statsExactPeakName(int v) { return v == 0 ? "unlimited" : String.valueOf(v); }
    /** Test hook like jit_exact: a one-line marker file "jit_exact_peak" next to vm_ecid.txt, content exactly 100, 150, 200 or unlimited, PRESELECTS the spinner. Anything else (missing, link, over 16 bytes, other content) = the default 100. */
    public static int readStatsExactPeakMarker(File priv) {
        try {
            java.nio.file.Path p = new File(priv, "jit_exact_peak").toPath();
            if (!Files.isRegularFile(p, java.nio.file.LinkOption.NOFOLLOW_LINKS) || Files.size(p) > 16) return STATS_EXACT_PEAK_DEFAULT;
            String t = new String(Files.readAllBytes(p), StandardCharsets.US_ASCII).trim();
            for (int c : STATS_EXACT_PEAK_CHOICES) if (statsExactPeakName(c).equals(t)) return c;
            return STATS_EXACT_PEAK_DEFAULT;
        } catch (IOException | RuntimeException e) { return STATS_EXACT_PEAK_DEFAULT; }
    }
    /** What the exact set costs and can do, in words, for the dialog, the log header and the notes. */
    static String statsExactCapacityText(int peak) {
        return peak == 100 ? "peak budget 100 MiB: the table stops at 48 MiB (peak 72 MiB, about 1.47 M keys), so it CANNOT record all of a boot's ~2 M unique blocks; the rest are counted as exact_overflow and the exact_* figures are PARTIAL"
                : "peak budget " + statsExactPeakName(peak) + ": table up to 96 MiB final and up to 144 MiB peak while it grows (48 + 96), 2,936,012 keys, enough for ~2 M unique blocks";
    }
    static String statsExactText(boolean on) { return on ? "ON (G7_STATS_EXACT=" + STATS_EXACT_VALUE + ", " + statsExactCapacityText(statsExactPeakMib) + ")" : "OFF"; }
    /** One line at the top of the run log: which engine diagnostics are on in this run (the engine's own --stats lines every 10 s are always on in the clone runner). */
    static String engineDiagLine(boolean exact) {
        return "g7-engine-diag: stats_lines=ON (every 10 s, always); exact_seen_set=" + statsExactText(exact) + "; draw_diag=" + (drawDiag ? "ON" : "OFF") + "; fb0=" + (fb0 ? "ON" : "OFF") + "; display_events=" + (displayEvents ? "ON" : "OFF") + "; fmt9_rgba=" + (fmt9Rgba ? "ON" : "OFF") + "; guest_net=" + (guestNet ? "ON(user-mode NAT)" : "OFF")
                + "; vbl_exp=" + (validVblExp(vblExp) ? vblExp : "?") + "; gpu_exec=" + (gpuExec ? "ON" : "OFF") + "; gpu_dump=" + (gpuDumpDir != null ? "ON" : "OFF") + "; render_replay=" + (captureData ? "REQUESTED" : "OFF") + "\n";
    }
    static final String LOG_PREFIX = "g7_cboot_", LOG_SUFFIX = ".txt";
    static final int MAX_LOG_BYTES = 2 * 1024 * 1024;
    /** After the ordinary cap is reached only the periodic statistics lines (and the runner's VERDICT / RESULT) are still written, up to this many more bytes: the 2 MiB cap alone ended wd-cpu / g7-jit / g7-mem / stats at 390-680 s of 900-2347 s runs (three device logs), so the late part of a long run had no CPU / JIT / memory numbers. */
    static final int PERIODIC_EXTRA_BYTES = 6 * 1024 * 1024;
    /** OBSERVATION ONLY. Past the ordinary cap the runner's own input records (INJECT / INJECT-CMD / INPUT-POS, g7-input) have budgets of their own so the input history is not lost when the first 2 MiB are used up (R1/R2: 69-78 % of those 2 MiB were input lines). Keys and pointer moves are counted apart so mouse moves cannot push key records out; neither budget touches PERIODIC_EXTRA_BYTES. The xhci-input / xhci-tablet lines that follow each INJECT line are NOT in these budgets (the 30 s status lines carry the same counters). Largest log: MAX_LOG_BYTES + PERIODIC_EXTRA_BYTES + INPUT_KEY_EXTRA_BYTES + INPUT_POINTER_EXTRA_BYTES = 9 MiB (+ one marker line, which is not counted). */
    static final int INPUT_KEY_EXTRA_BYTES = 256 * 1024, INPUT_POINTER_EXTRA_BYTES = 768 * 1024, INPUT_EXTRA_BYTES = INPUT_KEY_EXTRA_BYTES + INPUT_POINTER_EXTRA_BYTES;
    static final String RUNNER_PFX = "ui_runner_vm_clone ";
    /** A key record of the injector: the app's INJECT-CMD for a key, and the INJECT lines that queue / start / send / release keys. */
    static boolean inputKeyLine(String t) {
        if (t.startsWith(RUNNER_PFX + "INJECT-CMD: 'key")) return true;
        if (!t.startsWith(RUNNER_PFX + "INJECT: ")) return false;
        String r = t.substring((RUNNER_PFX + "INJECT: ").length());
        if (r.startsWith("JOB ") && (r.contains(" kind=key ") || r.contains(" kind=keydown ") || r.contains(" kind=keyup "))) return true;   // the injector's per-job record of a key (host/input_inject.c "JOB id=N kind=... end=...")
        return r.startsWith("key") || r.startsWith("queued: key") || r.startsWith("start: key") || r.startsWith("tap") || r.startsWith("stuck-key") || r.startsWith("release_all") || r.startsWith("exit release");
    }
    private static final java.util.regex.Pattern INJECT_ANSWER_REJECT = java.util.regex.Pattern.compile("^ui_runner_vm_clone INJECT-CMD: '.*' -> (REJECTED|refused)(:.*)?$");
    private static final java.util.regex.Pattern INJECT_JOB_STALE = java.util.regex.Pattern.compile("^ui_runner_vm_clone INJECT: JOB id=\\d+ kind=(click|key|down) .* end=stale( .*)?$");
    /** The runner's answer to one injected command or a job it did not execute, when the input did NOT reach the guest: "INJECT-CMD ... -> REJECTED" (the device is missing), "INJECT-CMD ... -> refused: ..." (syntax, machine not running, "queue full") and a click that waited past the stale limit ("JOB ... end=stale"). Returns the line without the runner prefix, or null for any other line (queued, accepted, other INJECT lines). The same path shows all of them as "rejected". */
    static String rejectedInject(String line) {
        if (line == null) return null;
        if (INJECT_ANSWER_REJECT.matcher(line).matches() || INJECT_JOB_STALE.matcher(line).matches()) return line.substring(RUNNER_PFX.length());
        return null;
    }
    /** Any other injector line (moves, clicks, INPUT-POS, INPUT-SPACE, the once-per-run g7-input) that belongs to the pointer budget. The xhci-input / xhci-tablet follow-up lines are neither. */
    static boolean inputPointerLine(String t) { return !inputKeyLine(t) && (t.startsWith(RUNNER_PFX + "INJECT") || t.startsWith(RUNNER_PFX + "g7-input:")); }
    /** 1 = key budget, 2 = pointer budget, 0 = no input budget (this includes the xhci-input / xhci-tablet follow-up lines). */
    static int inputBudgetKind(String t) { return inputKeyLine(t) ? 1 : inputPointerLine(t) ? 2 : 0; }
    /** Key of a repeated whole-device state line (30 s status / final xhci-input, xhci-tablet, virtio-input-*): past the cap only a changed text is written. null = not such a line. */
    static String deviceStateKey(String t) {
        for (String k : new String[] { "status", "final" }) {
            String h = RUNNER_PFX + k + " ";
            if (t.startsWith(h + "xhci-input:") || t.startsWith(h + "xhci-tablet:") || t.startsWith(h + "virtio-input-")) { int c = t.indexOf(':'); return c > 0 ? t.substring(0, c) : null; }
        }
        return null;
    }
    /** The runner's one-time line when the library's device-lost latch is first seen (devices/pvg_lagfx.c). */
    static boolean isGpuLostLine(String t) { return t.contains("hengevm: lagfx: GPU device LOST"); }
    static boolean periodicLine(String t) {
        return isGpuLostLine(t) || t.startsWith("wd: ") || t.startsWith("wd-cpu:") || t.startsWith("g7-jit") || t.startsWith("g7-mem") || t.startsWith("g7-diag") || t.startsWith("g7-lock") || t.startsWith("stats")
                // INSTR-001 (core/idlediag.h): what each vCPU waits for in WFI, where it runs, guest vs host time; every 10 s, about 1.7 KB (0.17 KB/s)
                || t.startsWith("g7-wfi:") || t.startsWith("g7-pc-hist:") || t.startsWith("g7-vtime:")
                // the TLB-sync switch (applied once, then its counter every 10 s) and the write-shadow ledger (its own 190-line bound, summary about 0.9 KB every 10 s while the GPU ticks): without these here the general budget cut them at 80-100 s and the final line never reached the file (2026-12-22 22:16 run)
                || t.startsWith("g7-hv-knobs:") || t.startsWith("g7-tlbi-sync:") || t.startsWith("g7-wshadow")
                // display state for black-screen analysis (about 0.3 KB/s together): frame hash, display-policy transitions/summary, display/swap counters, command-gap summary
                || t.startsWith("ui_runner_vm_clone BLACKWATCH") || t.startsWith("ui_runner_vm_clone FRAME-STAMP") || t.startsWith("hengevm: display-policy:") || t.startsWith("ui_runner_vm_clone status display-policy:") || t.startsWith("ui_runner_vm_clone final display-policy:")
                || t.startsWith("g7-gpu-display:") || t.startsWith("g7-gap-final:") || t.startsWith("g7-gap: ")
                // is a long silence the guest's or the host's? ring read/write pointers (every 10 s, about 0.5 KB), completion/barrier hold counters (about 1 KB) and the silent/final ring-state line (at most 7 lines): about 100 KB for a 10 minute run
                || t.startsWith("gfx-ch:") || t.startsWith("g7-gpu-sync:") || t.startsWith("g7-ring-state:")
                // network state for the RST analysis (the runner prints it as its own line and as the 30 s status line; the black-watch copy is already kept by its prefix): about 0.6 KB every 30 s
                || t.startsWith("g7-net-status:") || t.startsWith("ui_runner_vm_clone status net:")
                // input counters at 30 s and at the end (key_events / kbd reports / pointer events; about 2.3 KB per 30 s) and the guest serial console (the runner caps it at 20000 lines)
                || t.startsWith("ui_runner_vm_clone status input:") || t.startsWith("ui_runner_vm_clone final input:") || t.startsWith("ui_runner_vm_clone status xhci-input:") || t.startsWith("ui_runner_vm_clone final xhci-input:")
                || t.startsWith("ui_runner_vm_clone status xhci-tablet:") || t.startsWith("ui_runner_vm_clone final xhci-tablet:") || t.startsWith("ui_runner_vm_clone status virtio-input-") || t.startsWith("ui_runner_vm_clone final virtio-input-")
                || t.startsWith("g7-serial")
                || t.startsWith("ui_runner_vm_clone VERDICT:") || t.startsWith("ui_runner_vm_clone RESULT:");
    }
    static final long STATUS_EVERY_MS = 30_000, STOP_WAIT_MS = 25_000;
    /** How long the runner itself waits for the machine to stop (quiesce + the final disk flush) before it ends the process anyway. Its default (5 s) is shorter than one bounded join of the engine (5 s) plus the flush, so a slow flush could be cut off; the app's own wait (STOP_WAIT_MS, then SIGTERM) must be longer than this. */
    static final long RUNNER_STOP_WAIT_MS = 20_000;

    interface Spawner { Process spawn(List<String> command) throws IOException; }
    private static final Spawner REAL = c -> {
        ProcessBuilder pb = new ProcessBuilder(c).redirectErrorStream(true);
        lagfxEnv(pb.environment(), c);
        lockEnv(pb.environment());
        pb.environment().remove("HV_DISPLAY_MM"); if (G7CloneBoot.displayMm) pb.environment().put("HV_DISPLAY_MM", "400x300");
        pb.environment().remove("HV_AAUDIO"); if (G7CloneBoot.aaudio) pb.environment().put("HV_AAUDIO", "1");   // guest sound through AAudio (host/audio_android.c); the runner then leaves no_sound off
        pb.environment().remove("G7_INJECT_FAST"); if (G7CloneBoot.injectFast) pb.environment().put("G7_INJECT_FAST", "1");
        pb.environment().remove("G7_INJECT_TAP"); if (G7CloneBoot.injectTap) pb.environment().put("G7_INJECT_TAP", "1");
        // The Turnip runner needs libadrenotools.so from its own folder; a process started with exec does not search the app's native library directory (device log: CANNOT LINK EXECUTABLE ... libadrenotools.so not found).
        if (!c.isEmpty() && (c.get(0).endsWith("/" + LIB_NAME_TU) || c.get(0).endsWith("/" + LIB_NAME_NET_TU))) {
            pb.environment().put("LD_LIBRARY_PATH", new File(c.get(0)).getParent());
            int vd = vkDriver; if (vd >= 1 && vd < VK_DRIVER_FILES.length) pb.environment().put("G7_TURNIP_DRIVER", VK_DRIVER_FILES[vd]);
            else if (vd == VK_EXTERNAL && G7ExternalDriver.isStoredName(externalDriverName) && externalDriverDir != null) { pb.environment().put("G7_TURNIP_DRIVER", externalDriverName); pb.environment().put("G7_TURNIP_EXT_DIR", externalDriverDir.getPath()); }   // a fixed name from the list above; the runner validates it again
        }
        { java.util.Map<String, String> pv = G7CloneBoot.profileValues; G7CloneBoot.profileMismatch = pv == null ? null : G7BootProfile.verify(pv, pb.environment(), c); }   // the last look before the process starts: what was chosen against what it really gets
        return pb.start();
    };

    static final String LAGFX_LOG_PREFIX = "g7_lagfx_";
    /** Two LAGFX_ variables for the lagfx build of the runner (libapplegfx-vulkan reads them; the normal runner ignores them, and the runner removes only HV_* ones): the log goes to its own file next to the run
     *  log, and at trace level (the guest's GPU commands). Not an HV_ name, so the runner's scrub does not touch it. The folder comes from the --shm path, which is always in the app's files folder. */
    /** Experimental GPU switches chosen on the start dialog (read when the runner is started; default off). gpuExec = LAGFX_ARM64_EXEC=1 (really execute the guest's Render/Blit commands on Vulkan); gpuDumpDir != null =
     *  LAGFX_ARM64_DUMP=1 plus LAGFX_ARM64_DUMP_DIR (the library saves the guest's pipeline/shader data there, size-capped, new files only). */
    /** Name of the VM log (g7_cboot_*) of the run being started; written to run-info.txt so the export needs no time matching. */
    static volatile String vmLogName = "";
    static volatile boolean gpuExec = false;
    /** Start-dialog default of "GPU 실제 실행" (LAGFX_ARM64_EXEC): ON. OFF is a diagnostic mode the user picks (and the dialog then remembers). */
    static final boolean GPU_EXEC_DEFAULT = true;
    static boolean gpuExecInitial(boolean hasChoice, boolean choice) { return hasChoice ? choice : GPU_EXEC_DEFAULT; }
    /** Experiment switch, independent of gpuExec (only meaningful with it): LAGFX_ARM64_MAPPED_WRITEBACK. 0 = not set, 1 = "1" (write back after every exec that drew), 2 = "swap" (owed surfaces are paid before a display command). */
    static volatile int gpuWritebackMode = 0;
    /** SHA-256 (hex) of a file, streamed; "unreadable" when it cannot be read. Read only. */
    static String sha256Of(File f) {
        try (java.io.InputStream in = new java.io.FileInputStream(f)) {
            java.security.MessageDigest md = java.security.MessageDigest.getInstance("SHA-256"); byte[] b = new byte[1 << 16]; int n;
            while ((n = in.read(b)) > 0) md.update(b, 0, n);
            StringBuilder sb = new StringBuilder(); for (byte x : md.digest()) sb.append(String.format("%02x", x)); return sb.toString();
        } catch (java.io.IOException | java.security.NoSuchAlgorithmException | RuntimeException e) { return "unreadable"; }
    }

    /** integ7b T7: independent readback (LAGFX_GPU_READBACK=1) and write-back verify (LAGFX_WB_VERIFY=1) of the library. Default OFF, never remembered, only set when exactly asked (otherwise the variable is removed, never "0"); logged in g7-gpu-options. WB_VERIFY alone does not enable the readback sync. */
    static volatile boolean resLookupVerifyRootOff = false, renderPipeVerifyDepOff = false;   // render-cache fixes A and B are ON in the library by default; these two diagnostic switches (regression test only) set LAGFX_RES_LOOKUP_VERIFY_ROOT=0 / LAGFX_RENDER_PIPE_VERIFY_DEP=0. Default OFF (= library default, fixes stay on), never remembered
    static volatile boolean dropTaskOperandTask = false;   // experiment (device-unverified): LAGFX_DROP_TASK_OPERAND=task reads the 0x20 drop-task-cache operand as the task id directly. Default OFF (= library default slot>>1, variable not set), never remembered
    static volatile boolean gpuReadback = false, wbVerify = false, gammaApply = false, msLocalReadForce = false;   // gammaApply: LAGFX_GAMMA_APPLY=1; msLocalReadForce: LAGFX_VK_FORCE_MS_LOCAL_READ=1 (device property says no, run it anyway). Both default OFF, never remembered.
    static volatile boolean noRasterOrder = false;   // noRasterOrder: LAGFX_VK_NO_RASTER_ORDER=1 (experiment: do not enable VK_EXT/ARM rasterization-order attachment access, so the framebuffer-fetch pipelines are built without the raster-order flag; default OFF, never remembered)
    /** Render path: 0 = automatic (the library picks Legacy VkRenderPass only when the device has dynamic rendering but no local read: default), 1 = keep Dynamic (LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ=0), 2 = force Legacy (LAGFX_VK_FORCE_LEGACY_RENDERPASS=1). Never remembered. */
    static volatile int renderPath = 0;
    static volatile boolean oldDispatch = false;   // LAGFX_DISPATCH_ACYCLIC=0: old state-machine shader lowering for comparison; default OFF, never remembered
    static final String[] RENDER_PATH_LABELS = {"자동 (기본: Local Read가 없는 GPU만 Legacy)", "Dynamic 유지 (자동 Legacy 끔)", "Legacy 강제"};
    static volatile boolean autoLegacyExp = false;   // legacy name, unused: the library default is automatic now   // LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ=1 (experiment: VkRenderPass backend when the device has dynamic rendering but no local read; default OFF, never remembered)
    static final String[] RGB541_LABELS = {"끔 (OFF: 541 면은 이전처럼 지원 안 함으로 거절)", "원본 그대로 raw (기본: 게스트 변환 커널이 받는 값 그대로 올림; raw 의미는 가정이며 Apple 값과의 대조는 없음)", "RGB 변환 (=1: CPU 변환, 게스트 커널이 다시 변환하면 이중 변환)"};
    static final int RGB541_RAW = 1;
    static volatile int rgb541Mode = RGB541_RAW;   // 0 OFF, 1 RAW (the app default; the library default stays OFF), 2 RGB; never remembered
    static volatile boolean computeExp = false;   // computeExp: LAGFX_ARM64_COMPUTE=1 (experiment: run the guest's compute segments; several wire layouts are ASSUMED in the library, default OFF, never remembered; only with GPU exec)
    static volatile boolean pipeChanHold = false;   // pipeChanHold: LAGFX_PIPE_CHAN_HOLD=1 (only with pipeAsync: a channel that waits for its own pipeline compile holds only itself; other channels' execs keep running. Default OFF, never remembered; host-tested with a fake slow compile only, NOT verified on a device)
    static volatile boolean pipeAsync = false;   // pipeAsync: LAGFX_PIPE_ASYNC=1 (experiment: a graphics pipeline that is still compiling defers the command in the ring instead of stalling the whole device thread; default OFF, never remembered)
    static volatile boolean holdLastSurface = false; // --hold-last-surface (default OFF): keep the last non-black PVG surface instead of the bar-only boot framebuffer; a held picture is NOT a fresh render (see the 'hold-last-surface:' log line)
    static volatile boolean nvramCapture = false;   // --nvram-capture (default OFF, not remembered): the runner logs the NAME + LENGTH of every NVRAM variable it can see in the aux disk requests (read-only, 300 lines max); decides nothing, changes nothing (docs/research/boot-mode-nvram-evidence.md)
    /** D45 continuous presentation: the runner writes g7_frame.bin by itself every this many ms WHEN THE PICTURE CHANGED (--frame-file-auto-ms; host/frame_auto.h), and prints a FRAMEFILE line the app loads (at most once a second). 0 = off (the picture then appears only on a "frame" request). Default 1000: the app showed nothing between requests before. */
    static volatile int frameFileAutoMs = 1000;
    /** Live screen: how often the runner publishes the picture into the shared file (--shm-frame-ms, 16..1000). 0 = leave the runner's own default (100 ms) and put nothing on the command line. */
    static volatile int shmFrameMs = 0;
    /** Diagnostic screen history (--screen-history-dir): a 480x270 picture whenever the screen changed (at most 1/s, 60 files / 32 MiB), saved in a folder of the app's files and put into the log export. Off by default; not remembered. */
    static volatile boolean screenHistory = false;
    /** Staged frame capture (--frame-capture-dir, host/frame_capture.h): on a trigger (first PVG output, path/resolution change, large content change) or the capture button, the runner saves the PVG surface raw + BGRA8, the shared frame and the boot_args framebuffer with swap/mapping ids and SHA-256 into a folder of the app's files (at most 8 sets / 400 MiB) that the log export puts into the ZIP. Stages A and B come from libapplegfx-vulkan and are marked not collected. Off by default; not remembered. */
    static volatile boolean frameCapture = false;
    /** --boot-env-auto (default OFF; the dialog checks it): the runner prints the same read-only boot-environment export once BEFORE the machine exists and once AFTER it stopped and flushed; plain clones only (a direct or copy-on-write boot just logs that it was skipped). */
    static volatile boolean bootEnvAuto = false;
    static volatile boolean bootEnvExport = false;   // --boot-env-export (default OFF, not remembered): the runner opens the clone's disk and AUX READ-ONLY, writes 'g7-bootenv:' lines (GPT, APFS volumes, Preboot/Recovery names, NVRAM variable names, LocalPolicy sha256; never the ECID) to the run log and exits WITHOUT creating a machine. Clone only (refused for the direct boot). docs/research/boot-env-export.md
    static volatile boolean pointerOverlay = false;  // --pointer-overlay (default OFF, not remembered): the runner paints the HOST's tracked pointer into the frame file copy the preview shows. Host-drawn marker labelled HOST; NOT evidence that the guest moved its own cursor
    static volatile boolean jitRelease = false;     // HV_JIT_RELEASE=1 (audit D65, default OFF, never remembered): at each whole JIT flush the dead code region's pages are given back (MADV_REMOVE); the 256 MB limit is unchanged
    static volatile boolean tlbiSyncSingle = false;   // HV_TLBI_SYNC_SINGLE=1 (experiment, default OFF, never remembered: a single-page or small-range inner-shareable TLBI waits for the other CPUs' running blocks; host tests only)
    static volatile boolean xhciIntrZero = false;    // --xhci-intr-zero (default OFF, not remembered): every xHCI event goes to interrupter 0 (QEMU vmapple conditional-intr-mapping in pin mode). Experiment for the keyboard not reaching the guest; effect UNVERIFIED
    static volatile boolean usbTablet = false;      // --usb-tablet (default OFF, not remembered): a USB HID tablet (absolute pointer) on the xHCI's second port; the pointer input then goes to it instead of the virtio mouse. Effect UNVERIFIED
    static volatile String quarantineFile = null;   // LAGFX_QUARANTINE_FILE (null = off = the library is unchanged). Default OFF until verified on a device. With the file alone the library only RECORDS the pipelines in use when the GPU device was lost (never skips anything).
    static volatile boolean quarantineApply = false; // LAGFX_QUARANTINE_MODE=apply: recorded pipelines are skipped on later runs by the library's evidence policy (a loss during the compile of one pipeline, a failing exec with a single pipeline, or the same suspect in two runs). Experimental fault avoidance, not a fix.
    static volatile boolean unwrittenMaskOff = false;   // true = LAGFX_UNWRITTEN_OUTPUT_MASK=0: colour attachments the fragment shader never writes keep write mask 0xf (the behaviour before lagfx 29a63d6) - A/B on the same APK
    static volatile int dontCareMode = 0;   // 0 off (Vulkan DONT_CARE as before); 1 = LAGFX_COLOR_DONTCARE_LOAD=1 (DontCare attachments load the old contents); 2 = =2 (DontCare attachments are cleared to 0). Diagnostic A/B for the Adreno 730 pass 28 slot1 NaN/Inf
    static volatile int pipeRetry = 0;   // 0 off; 1 = LAGFX_PIPE_RETRY=1 (exact rungs only); 2 = also LAGFX_PIPE_RETRY_APPROX=1 (approximate rungs, logged APPROX)
    static volatile boolean quarantineReset = false; // LAGFX_QUARANTINE_RESET=1: the library empties the list once at the start of this run (the app itself never deletes or rewrites the file)
    static volatile boolean skipUber = false;       // LAGFX_SKIP_UBER=1 (TEMPORARY compatibility path, default OFF: the Uber pair VfxXgh/A2Xghfc is not built and its draws are skipped; NOT a fix)
    static volatile boolean dispatchCap256 = false; // LAGFX_DISPATCH_MAX_ITERS=256 (diagnostic, default OFF: shorter dispatch-loop guard in the translated Uber)
    static volatile File pipeCacheFile = null;   // LAGFX_PIPELINE_CACHE=<file> (experiment: a persistent VkPipelineCache so a repeat of the 17-54 s Turnip compile can be answered by the driver's cache; null = OFF, never remembered; the file lives in the app's external files folder, one per device/driver (the driver ignores a foreign blob))
    /** GPU feature profile (experiment, default 0 = default = nothing set, never remembered): LAGFX_ARM64_GPU_PROFILE, read by libapplegfx-vulkan for the CmdGetDeviceInfo2 reply of the ARM64 guest.
     *  What the guest is TOLD about Tile Shaders (key 0x17) / Imageblocks (key 0x18); the host GPU, Vulkan and every shader stage stay on. Whether the guest then picks another rendering path is unverified. */
    static final String[] GPU_PROFILE_ENV = { null, "no_tile", "no_imageblock", "no_tile_imageblock" };
    static final String[] GPU_PROFILE_LABEL = { "기본값 (Tile Shader·Imageblock 지원이라고 보고)", "Tile Shader 미지원 보고", "Imageblock 미지원 보고", "Tile Shader + Imageblock 미지원 보고" };
    static volatile int gpuProfile = 0;
    static volatile boolean mappedRelease = false, writeShadow = false;   // mappedRelease: LAGFX_ARM64_MAPPED_RELEASE=1 (the guest's IOSurface unmap reaches the library, which then stops writing that surface back); writeShadow: LAGFX_ARM64_WRITE_SHADOW=1 (read-only ledger of guest-memory writes after an unmap). Both default OFF, never remembered, set only to 1.
    static volatile boolean spvSsa = false;   // spvSsa: LAGFX_SPV_SSA=3 + LAGFX_SPV_SSA_MAXPHI=8 (experiment: promote the shader's Function variables to SSA values; default OFF, never remembered)   // gammaApply: LAGFX_GAMMA_APPLY=1; msLocalReadForce: LAGFX_VK_FORCE_MS_LOCAL_READ=1 (device property says no, run it anyway). Both default OFF, never remembered.
    static volatile int captureDrawFrom = 0;   // LAGFX_ARM64_DUMP_DATA_DRAWS="<n>-" (capture only from draw n on, 256 MiB total); 0 = off (library default: the first 256 draws)
    /** LAGFX_ARM64_DUMP_FINAL=1 (final-composite dump: the last display-mapped passes, written when a display swap names their surface; size-capped, own budget). Default OFF, not remembered; needs GPU execution and the shader/pipeline dump (the dump folder). */
    static volatile boolean captureFinal = false;
    /** LAGFX_ARM64_NAN_ATTR=1: observation-only NaN first-occurrence attribution (nothing is clamped or replaced). Default OFF, not remembered. */
    static volatile boolean nanAttr = false;
    /** LAGFX_ARM64_NAN_ATTR_DRAWS=1 (only with nanAttr): per-draw NaN state before/after each draw of a pass (observation only; splits the pass at each draw, so it costs time). Default OFF, not remembered. */
    static volatile boolean nanAttrDraws = false;
    /** LAGFX_GAPWATCH=1: observation-only sampling of host-side state while the guest sends no GPU command for >= 10 s (nothing is answered, completed, raised or held). Default OFF, not remembered. */
    static volatile boolean gapWatch = false;
    /** LAGFX_ARM64_DUMP_COMPUTE=vtmts (+ LAGFX_ARM64_DUMP_EXEC_SPV=1): observation-only capture of VTMTS compute dispatches (own budgets). Default OFF, not remembered. */
    static volatile boolean vtmtsCapture = false;
    /** LAGFX_ARM64_COMPUTE_SKIP_KERNEL=VTMTS: diagnostic switch, dispatches of kernels whose name contains VTMTS are skipped and counted. Default OFF, not remembered. */
    static volatile boolean vtmtsSkip = false;
    /** LAGFX_ARM64_DUMP_COMPUTE_MARGIN=1 (only together with vtmtsCapture): an over-budget VTMTS destination is stored as its bottom 32 rows + right 32 columns, so the sampled source keeps the image budget. Default OFF, not remembered. */
    static volatile boolean vtmtsMargin = false;
    static volatile boolean captureData = false;   // LAGFX_ARM64_DUMP_DATA=1 (Render Replay capture: buffers/textures/attachments of up to 256 draws, 128 MiB total; needs the dump + GPU execution)
    /** Selective Render Replay window (ledger 386): LAGFX_ARM64_DUMP_DATA_PASSES takes PROCESS-WIDE pass numbers (1-based, every pass the executor reached; the log's "pass=" in g7-draw lines), NOT the capture ids in index.txt. Fixed presets only (no typed input). 0 = off (library defaults). With a window the per-exec cap is raised too: in run 20261208-145711-397 the 64 MiB per-exec cap (stop_reason=exec_cap, scope=per_blob_skip) dropped the vertex/uniform buffers of the composite draws from pass 57 on. */
    static final String[] CAPTURE_PASS_LABELS = { "캡처 패스 창: 없음 (기본, 라이브러리 기본 한도; 정지 직후 구간 예약 64 MiB 포함)", "캡처 패스 창: 55~100 (2배 합성 + 1배 재생성 시작, 최대 768 MiB; 정지 직후 구간 예약 64 MiB 포함)", "캡처 패스 창: 55~130 (더 넓게, 최대 1 GiB; 정지 직후 구간 예약 64 MiB 포함)", "캡처: 작업 재정의(0x38→0x44) 뒤 명령 공백 직후 구간 (패스 8개·Swap 3회, 최대 768 MiB)" };
    static final int[][] CAPTURE_PASS_RANGES = { { 0, 0 }, { 55, 100 }, { 55, 130 }, { 0, 0 } };
    static final long[] CAPTURE_PASS_TOTAL_MIB = { 0, 768, 1024, 768 };
    /** Preset 3 (diagnostic): LAGFX_ARM64_DUMP_DATA_ON_GAP=1, the library captures only the passes of the window an idle gap after a task redefinition (op 0x38, then 0x44) opens: 8 passes, 3 swaps, at most 2 events per run. No pass numbers or task / pipeline ids are fixed. */
    static boolean captureOnGap(int preset) { return preset == 3; }
    static volatile int capturePassPreset = 0;
    /** Performance experiment, default OFF: the library writes capture files on a worker (LAGFX_CAPTURE_ASYNC=1). Its own queue limits (48 MiB per exec, 64 MiB queued) are below the capture budgets, so they are raised with it. */
    static volatile boolean captureAsync = false;
    /** Experimental display size offered to the guest (runner --mode WxH, host/display_mode.h), default OFF = index 0 = the runner's own 1920x1080 (no argument). Fixed choices only, never persisted. The size is what the host ADVERTISES; the guest's own choice of logical resolution is not visible to the host. */
    static final String[] DISPLAY_MODE_VALUES = { null, "1600x900", "1280x720" };
    static final String[] DISPLAY_MODE_LABELS = { "화면 크기: 기본 1920x1080 (기본)", "화면 크기 실험: 1600x900 (--mode)", "화면 크기 실험: 1280x720 (--mode)" };
    static volatile int displayModeIdx = 0;
    static String displayModeArg(int idx) { return idx > 0 && idx < DISPLAY_MODE_VALUES.length ? DISPLAY_MODE_VALUES[idx] : null; }
    /** G7_INJECT_FAST=1 (input experiment, default OFF): the injector ends the absolute-move settle early when nothing is queued for the guest, and starts the next key job in the same tick. */
    static volatile boolean injectFast = false;
    /** Guest sound out through AAudio (HV_AAUDIO=1 in the runner). Experimental, default off, never persisted. */
    static volatile boolean aaudio = false;
    /** HV_DISPLAY_MM=400x300 in the runner: the physical display size told to the guest (the original Mac host value). Experimental A/B for the display scale, default off, never persisted. */
    static volatile boolean displayMm = false;
    /** G7_INJECT_TAP=1 (input experiment, default OFF): a key tap waits until its own DOWN report reached the guest, holds at least 20 ms, then sends UP; 100 ms without delivery triggers recovery, not a normal UP. */
    static volatile boolean injectTap = false;
    /** "lo-hi" for a valid preset index (closed range, lo >= 1, lo <= hi), else null (= no window). */
    static String capturePassValue(int preset) {
        if (preset <= 0 || preset >= CAPTURE_PASS_RANGES.length) return null;
        int lo = CAPTURE_PASS_RANGES[preset][0], hi = CAPTURE_PASS_RANGES[preset][1];
        return lo >= 1 && lo <= hi ? lo + "-" + hi : null;
    }
    /** Per-draw diagnostics of the library (G7_DRAW_DIAG; not an HV_ name, so the runner's scrub leaves it alone). Default ON: the library's own default is on, the dialog always sends an explicit 1 or 0. Independent of captureData (Render Replay). */
    static volatile boolean drawDiag = true;
    /** Early framebuffer observation (G7_FB0=1; host/g7_fb0.h: "g7-fb0:" lines, 250 ms x 60 s, at most 3 dumps). integ7b: default OFF (G7_FB0 is not set at all); the dialog checkbox, never remembered, turns it on for the dedicated F0 run. The runner logs the real cost (total_ms/max_ms) in its end line. */
    static volatile boolean fb0 = false;
    /** VBL experiment switch (research/g7-hjit2; env LAGFX_VBL_EXP read by devices/pvg_lite.c; only meaningful together with the display-events checkbox). "0" = off = the behaviour of every earlier build, and then the variable is NOT set at all. */
    public static final String[] VBL_EXP_CHOICES = {"0", "tick_none", "bit3_once", "swap_no_or2", "bit3_on_enable", "upstream"};
    static boolean validVblExp(String v) { for (String c : VBL_EXP_CHOICES) if (c.equals(v)) return true; return false; }
    static volatile String vblExp = "0";
    /** fmt 53 (Metal R32Uint) view choice of a BGRA8 mapped surface, default FMT53_OFF (never remembered): FMT53_FORCE = LAGFX_FMT53_UINTVIEW=1 (every such surface bound as an R32_UINT view, for the integer VTMTS consumer texture2d<uint, read>); FMT53_AUTO = LAGFX_FMT53_UINTVIEW=auto (the library picks the view from the shader's sampled number type; needs a lagfx that knows "auto", 7256378 or newer, an older one ignores the value = same as OFF). Not valid with RAWHALF: RAWHALF is ignored for FORCE and AUTO. */
    static final int FMT53_OFF = 0, FMT53_FORCE = 1, FMT53_AUTO = 2;
    static final String[] FMT53_LABELS = {"끔 (기본)", "강제 정수 뷰 R32_UINT (=1: fmt 53 면을 항상 정수 뷰로 묶음)", "자동 (=auto: 셰이더의 수치 타입으로 뷰 선택, lagfx 7256378 이상 필요, 기기 검증 전)"};
    static volatile int fmt53Mode = FMT53_OFF;
    static volatile boolean fmt53RawHalf = false;   // LAGFX_FMT53_RAWHALF=1 (default OFF): Metal-53 (R32Uint) description of a BGRA8 mapped surface sampled as the low 16 bits read as a half (A17 Pro P1 measurement); independent of the 541 mode and of the VBL experiment
    static volatile boolean displayEvents = false;   // HV_PVG_DISPLAY_EVENTS: VBL + display cause bit (experiment)
    static volatile File gpuDumpDir = null;
    static volatile File airCaptureBase = null;   // LAGFX_AIR_CAPTURE_DIR parent: rejected-AIR + pipeline-failure bundles only (not the full dump), on whenever GPU execution is on

    /** The identity of the run being started (G7RunId): set by startCore around the spawn, so the GPU log and the dump / capture folders of THIS run carry the same stamp as its VM log. null (tests, other callers): each reads the clock itself, as before. */
    static volatile G7RunId spawningRun = null;

    /** Start-dialog line naming the remembered diagnostic values (they carry over to the next start). Indices are the dialog's own choice indices; "" when everything remembered is at its normal-boot value. */
    static String savedDiagText(boolean replay, int replayFrom, int logIdx, int wbdIdx, int dvIdx, int lnIdx, int waIdx) {
        StringBuilder b = new StringBuilder();
        if (replay) b.append("Render Replay 캡처 켜짐").append(replayFrom > 0 ? "(draw " + replayFrom + "번부터)" : "").append(", ");
        else if (replayFrom > 0) b.append("캡처 구간 draw ").append(replayFrom).append("번부터, ");
        if (logIdx > 0 && logIdx < LOG_LEVEL_CHOICES.length) b.append("로그 수준 ").append(LOG_LEVEL_CHOICES[logIdx]).append(", ");
        if (wbdIdx > 0) b.append("되쓰기 범위 ").append(wbdIdx).append(", ");
        if (dvIdx > 0) b.append("디스크 I/O 방식 ").append(dvIdx).append(", ");
        if (lnIdx > 0) b.append("장치 잠금 축소 ").append(lnIdx).append(", ");
        if (waIdx > 0) b.append("되쓰기 감사 켜짐, ");
        if (b.length() == 0) return "";
        return b.substring(0, b.length() - 2);
    }

    static void lagfxEnv(java.util.Map<String, String> env, List<String> cmd) {
        lastLagfxLogName = "";   // reset FIRST: a run whose runner gets no LAGFX_LOG_FILE (the early returns below) must not inherit the previous run's name
        int i = cmd.indexOf("--shm");
        if (i < 0 || i + 1 >= cmd.size()) return;
        File dir = new File(cmd.get(i + 1)).getParentFile();
        if (dir == null) return;
        env.put("LAGFX_LOG_LEVEL", validLogLevel(logLevel) ? logLevel : "info");
        if (validWbDirty(wbDirty) && !"0".equals(wbDirty)) { env.put("LAGFX_WB_DIRTY", "3".equals(wbDirty) ? "1" : wbDirty); if ("3".equals(wbDirty)) env.put("LAGFX_WB_DIRTY_DIFF", "1"); }
        env.remove("LAGFX_WB_AUDIT"); env.remove("LAGFX_WB_READBENCH"); if (validWbAudit(wbAudit) && "1".equals(wbAudit)) { env.put("LAGFX_WB_AUDIT", "1"); env.put("LAGFX_WB_READBENCH", "1"); }   /* the audit run is a diagnosis run: also log (6 lines at most) how fast the CPU reads the staging buffer vs plain RAM */
        final G7RunId rid = spawningRun;
        final File lagfxLog = new File(dir, rid != null ? rid.lagfxName() : LAGFX_LOG_PREFIX + String.format("%013d", System.currentTimeMillis()) + ".txt");
        if (rid != null) env.put("LAGFX_RUN_ID", rid.id);   // the library may print it in its own first line; the file name already carries the stamp
        env.put("LAGFX_LOG_FILE", lagfxLog.getPath());
        lastLagfxLogName = lagfxLog.getName();   // written to the run log header (g7-lagfx-log:) so the lagfx log of THIS run is found by name, never by 'newest'
        StringBuilder note = new StringBuilder();
        int ji = cmd.indexOf("--jit-mb"); String jitArg = ji >= 0 && ji + 1 < cmd.size() ? cmd.get(ji + 1) : "?";
        note.append("gpu_exec=" + (gpuExec ? "ON" : "OFF") + " (start dialog checkbox: GPU 실제 실행); ");   // first item on purpose: the state of the one switch that changes what the library does
        note.append("jit_mb=" + jitArg + "; ");
        final boolean exact = statsExact;   // read once for the note, the environment and run-info.txt
        note.append("jit_exact=" + statsExactText(exact) + "; ");
        note.append("build henge=" + G7ExecLauncher.HENGE_SHA + " lagfx=" + G7ExecLauncher.LAGFX_SHA + "; ");   // ties every log to the exact commits (integration-APK traceability)
        env.remove("LAGFX_ARM64_DUMP_FINAL"); env.remove("LAGFX_ARM64_NAN_ATTR"); env.remove("LAGFX_ARM64_NAN_ATTR_DRAWS"); env.remove("LAGFX_GAPWATCH"); env.remove("LAGFX_ARM64_DUMP_COMPUTE"); env.remove("LAGFX_ARM64_DUMP_EXEC_SPV"); env.remove("LAGFX_ARM64_COMPUTE_SKIP_KERNEL"); env.remove("LAGFX_ARM64_DUMP_COMPUTE_MARGIN");   // absent unless this start asks for it
        env.remove("LAGFX_GAPCAP_RESERVE"); env.remove("LAGFX_GAPCAP_RESERVE_MB");   // an inherited value must not change the post-gap reserve
        env.remove("LAGFX_RES_HISTORY"); env.remove("LAGFX_RES_HISTORY_WATCH_SIG"); env.remove("LAGFX_ARM64_DUMP_PASS"); env.remove("LAGFX_ARM64_DUMP_DATA_PASSES"); env.remove("LAGFX_ARM64_DUMP_DATA_MAX_DRAWS"); env.remove("LAGFX_ARM64_DUMP_DATA_MAX_EXEC"); env.remove("LAGFX_ARM64_DUMP_SMALL_RESERVE"); env.remove("LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE"); env.remove("LAGFX_ARM64_DUMP_COMPOSITE"); env.remove("LAGFX_CAPTURE_ASYNC"); env.remove("LAGFX_CAPTURE_ASYNC_MAX_EXEC_MB"); env.remove("LAGFX_CAPTURE_ASYNC_MAX_MB"); env.remove("G7_MARGIN_PROBE"); env.remove("G7_MARGIN_RECT"); env.remove("LAGFX_ARM64_EXEC"); env.remove("LAGFX_AIR_CAPTURE_DIR"); env.remove("LAGFX_VK_LEGACY_RENDERPASS_GPU"); env.remove("LAGFX_ARM64_MAPPED_WRITEBACK"); env.remove("HV_PVG_DISPLAY_EVENTS"); env.remove("G7_PVG_DISPLAY_EVENTS"); env.remove("LAGFX_ARM64_DUMP_DATA"); env.remove("LAGFX_ARM64_DUMP_DATA_ON_GAP"); env.remove("LAGFX_GAPCAP_GAP_MS"); env.remove("LAGFX_ARM64_DUMP_PASS_BYTES"); env.remove("LAGFX_ARM64_DUMP_DATA_DRAWS"); env.remove("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL"); env.remove("G7_DRAW_DIAG"); env.remove("G7_FB0"); env.remove("LAGFX_VBL_EXP"); env.remove("LAGFX_PIPELINE_MATRIX"); env.remove("LAGFX_WB_VERIFY"); env.remove("LAGFX_GPU_READBACK"); env.remove("G7_STATS_EXACT"); env.remove("G7_STATS_EXACT_PEAK_MIB"); env.remove("HV_STATS_EXACT"); env.remove("HV_STATS_EXACT_PEAK_MIB");   // never inherit these from the parent environment: the start dialog alone decides
        if (exact) {   // the only place it is set; absent (not "0") when OFF
            env.put("G7_STATS_EXACT", STATS_EXACT_VALUE);
            int pk = statsExactPeakMib;   // one validated value; unlimited (0) = the variable stays unset
            if (validStatsExactPeak(pk) && pk > 0) env.put("G7_STATS_EXACT_PEAK_MIB", String.valueOf(pk));
        }
        if (drawDiag) { env.put("LAGFX_PIPELINE_MATRIX", "1"); note.append("pipeline_matrix=ON (LAGFX_PIPELINE_MATRIX=1, with draw diag; runs on pipeline creation failure only); "); } env.put("G7_DRAW_DIAG", drawDiag ? "1" : "0"); note.append("draw_diag=" + (drawDiag ? "ON" : "OFF") + " (G7_DRAW_DIAG=" + (drawDiag ? "1" : "0") + "); ");
        { String vx = vblExp; if (validVblExp(vx) && !"0".equals(vx)) { env.put("LAGFX_VBL_EXP", vx); note.append("vbl_exp=" + vx + " (LAGFX_VBL_EXP, device experiment; needs display events ON to matter except swap_no_or2); "); } else note.append("vbl_exp=off; "); }
        if (gpuReadback) env.put("LAGFX_GPU_READBACK", "1");
        if (wbVerify) env.put("LAGFX_WB_VERIFY", "1");
        env.remove("LAGFX_ARM64_MAPPED_RELEASE"); env.remove("LAGFX_ARM64_WRITE_SHADOW");   // inherited values must not switch these on
        env.remove("LAGFX_GAMMA_APPLY"); env.remove("LAGFX_VK_FORCE_MS_LOCAL_READ");   // a value inherited from the launching environment must not switch an experiment on
        if (gammaApply) env.put("LAGFX_GAMMA_APPLY", "1");
        env.remove("LAGFX_RES_LOOKUP_VERIFY_ROOT"); env.remove("LAGFX_RENDER_PIPE_VERIFY_DEP");   // inherited values must not switch the render-cache fixes off
        if (resLookupVerifyRootOff) env.put("LAGFX_RES_LOOKUP_VERIFY_ROOT", "0");
        if (renderPipeVerifyDepOff) env.put("LAGFX_RENDER_PIPE_VERIFY_DEP", "0");
        env.remove("LAGFX_DROP_TASK_OPERAND");   // an inherited value must not switch the experiment on
        if (dropTaskOperandTask) env.put("LAGFX_DROP_TASK_OPERAND", "task");
        if (msLocalReadForce) env.put("LAGFX_VK_FORCE_MS_LOCAL_READ", "1");
        if (mappedRelease) env.put("LAGFX_ARM64_MAPPED_RELEASE", "1");
        if (writeShadow) env.put("LAGFX_ARM64_WRITE_SHADOW", "1");
        env.remove("LAGFX_SPV_SSA"); env.remove("LAGFX_SPV_SSA_MAXPHI");   // an inherited value must not switch the experiment on
        env.remove("LAGFX_ARM64_COMPUTE");   // an inherited value must not switch the experiment on
        if (computeExp && gpuExec) env.put("LAGFX_ARM64_COMPUTE", "1");
        env.remove("LAGFX_ARM64_COMPUTE_TEX");   // texture / sampler / storage-image kernels: without it the S23/S26 VTMTSComputeFunction (2 textures + 1 sampler) is refused (pipe_failed=204 on the 21:27 S26 run)
        if (computeExp && gpuExec) env.put("LAGFX_ARM64_COMPUTE_TEX", "1");
        env.remove("LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ"); env.remove("LAGFX_VK_FORCE_LEGACY_RENDERPASS");   // inherited values must not choose the path
        if (gpuExec && renderPath == 1) env.put("LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ", "0");
        if (gpuExec && renderPath == 2) env.put("LAGFX_VK_FORCE_LEGACY_RENDERPASS", "1");
        note.append("render_path=" + (!gpuExec ? "n/a (GPU off)" : renderPath == 1 ? "DYNAMIC kept (LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ=0)" : renderPath == 2 ? "LEGACY forced (LAGFX_VK_FORCE_LEGACY_RENDERPASS=1)" : "AUTO (library default: Legacy only without local read)") + "; ");
        env.remove("LAGFX_422F_RGB541");
        env.remove("LAGFX_FMT53_UINTVIEW"); env.remove("LAGFX_FMT53_RAWHALF");   // an inherited value must not choose the view: the start dialog alone decides
        final int f53m = fmt53Mode;
        if (f53m == FMT53_FORCE && gpuExec) { env.put("LAGFX_FMT53_UINTVIEW", "1"); note.append("fmt53_uintview=ON (LAGFX_FMT53_UINTVIEW=1, forced R32_UINT view); "); }
        else if (f53m == FMT53_AUTO && gpuExec) { env.put("LAGFX_FMT53_UINTVIEW", "auto"); note.append("fmt53_uintview=AUTO (LAGFX_FMT53_UINTVIEW=auto; view chosen from the shader's number type, needs lagfx 7256378 or newer, see the build line for the lagfx in use; raw-half ignored); "); }
        if (fmt53RawHalf && gpuExec && f53m == FMT53_OFF) { env.put("LAGFX_FMT53_RAWHALF", "1"); note.append("fmt53_rawhalf=ON (LAGFX_FMT53_RAWHALF=1, experiment); "); }
        if (rgb541Mode == 1 && gpuExec) env.put("LAGFX_422F_RGB541", "raw");
        else if (rgb541Mode == 2 && gpuExec) env.put("LAGFX_422F_RGB541", "1");
        note.append("rgb541=" + (gpuExec ? (rgb541Mode == 1 ? "RAW (LAGFX_422F_RGB541=raw; app default; meaning of the raw values is assumed, no comparison with Apple output)" : rgb541Mode == 2 ? "RGB (LAGFX_422F_RGB541=1; double conversion possible)" : "OFF") : "OFF (no GPU exec)") + "; ");
        note.append("compute=" + (computeExp && gpuExec ? "ON (LAGFX_ARM64_COMPUTE=1 + LAGFX_ARM64_COMPUTE_TEX=1; executes on S26 device runs (153-204 dispatches, none refused); some record layouts are assumed and there is no pixel comparison with Apple output)" : computeExp ? "OFF (requested, but GPU exec is OFF: compute needs it)" : "OFF (unset)") + "; ");
        env.remove("LAGFX_DISPATCH_ACYCLIC"); if (oldDispatch) env.put("LAGFX_DISPATCH_ACYCLIC", "0");
        note.append("shader_lowering=" + (oldDispatch ? "OLD state machine (LAGFX_DISPATCH_ACYCLIC=0)" : "default (acyclic functions as structured branches)") + "; ");
        env.remove("LAGFX_VK_NO_RASTER_ORDER");   // an inherited value must not switch the experiment on
        if (noRasterOrder) env.put("LAGFX_VK_NO_RASTER_ORDER", "1");
        note.append("raster_order=" + (noRasterOrder ? "OFF (LAGFX_VK_NO_RASTER_ORDER=1; experiment: framebuffer fetch without rasterization-order access, overlapping fragments may read stale values)" : "default (device decides)") + "; ");
        env.remove("LAGFX_PIPE_ASYNC");   // an inherited value must not switch the experiment on
        if (pipeAsync) env.put("LAGFX_PIPE_ASYNC", "1");
        env.remove("LAGFX_PIPE_CHAN_HOLD");   // an inherited value must not switch the experiment on
        if (pipeAsync && pipeChanHold) env.put("LAGFX_PIPE_CHAN_HOLD", "1");   // meaningless without async: not set then
        env.remove("LAGFX_QUARANTINE_FILE"); env.remove("LAGFX_QUARANTINE_MODE"); env.remove("LAGFX_QUARANTINE_RESET");   // inherited values must not switch it on
        { String qf = quarantineFile; boolean qon = qf != null && !qf.isEmpty();
          if (qon) { env.put("LAGFX_QUARANTINE_FILE", qf); env.put("LAGFX_QUARANTINE_MODE", quarantineApply ? "apply" : "record"); if (quarantineReset) env.put("LAGFX_QUARANTINE_RESET", "1"); }
          env.remove("LAGFX_UNWRITTEN_OUTPUT_MASK"); if (unwrittenMaskOff) env.put("LAGFX_UNWRITTEN_OUTPUT_MASK", "0"); note.append("unwritten_output_mask=" + (unwrittenMaskOff ? "OFF(before 29a63d6)" : "ON") + "; "); env.remove("LAGFX_COLOR_DONTCARE_LOAD"); if (dontCareMode >= 1) env.put("LAGFX_COLOR_DONTCARE_LOAD", String.valueOf(dontCareMode)); note.append("dontcare_mode=" + (dontCareMode == 0 ? "OFF" : dontCareMode == 1 ? "LOAD" : "CLEAR(0)") + "; "); env.remove("LAGFX_PIPE_RETRY"); env.remove("LAGFX_PIPE_RETRY_APPROX"); if (pipeRetry >= 1) env.put("LAGFX_PIPE_RETRY", "1"); if (pipeRetry >= 2) env.put("LAGFX_PIPE_RETRY_APPROX", "1");
          note.append("pipe_retry=" + (pipeRetry == 0 ? "OFF" : pipeRetry == 1 ? "exact rungs" : "exact + APPROXIMATE rungs") + "; ");
          note.append("pipeline_quarantine=" + (!qon ? "OFF" : quarantineApply ? "APPLY (recorded pipelines are skipped by the evidence policy; experimental fault avoidance, counted in g7-quarantine)" : "RECORD-ONLY (nothing is skipped)") + (qon && quarantineReset ? " list emptied at start" : "") + "; "); }
        env.remove("LAGFX_SKIP_UBER"); env.remove("LAGFX_DISPATCH_MAX_ITERS");   // inherited values must not switch the experiments on
        if (skipUber) env.put("LAGFX_SKIP_UBER", "1");
        if (dispatchCap256) env.put("LAGFX_DISPATCH_MAX_ITERS", "256");
        note.append("skip_uber=" + (skipUber ? "ON (LAGFX_SKIP_UBER=1; TEMPORARY compatibility path, not a fix: Uber draws are skipped and counted in g7-uber-skip)" : "OFF (unset)") + "; dispatch_max_iters=" + (dispatchCap256 ? "256 (LAGFX_DISPATCH_MAX_ITERS=256; diagnostic)" : "default 65536 (unset)") + "; ");
        env.remove("HV_JIT_RELEASE"); env.remove("G7_JIT_RELEASE"); if (jitRelease) env.put("G7_JIT_RELEASE", "1");   // the runner scrubs every HV_* name, so it is passed as G7_*; an inherited value must not switch it on
        env.remove("HV_TLBI_SYNC_SINGLE"); env.remove("G7_TLBI_SYNC_SINGLE"); if (tlbiSyncSingle) env.put("G7_TLBI_SYNC_SINGLE", "1");   // the runner scrubs every HV_* name (2026-12-22 15:25 run: the switch was removed), so it is passed as G7_* and applied by the runner after the scrub
        note.append("tlbi_sync_single=" + (tlbiSyncSingle ? "ON (G7_TLBI_SYNC_SINGLE=1 -> HV_K_TLBISYNC, check g7-hv-knobs applied=1; experiment: single-page TLBI waits for other CPUs; host tests only, device effect not verified)" : "OFF (unset)") + "; ");
        note.append("jit_release=" + (jitRelease ? "ON (G7_JIT_RELEASE=1 -> HV_K_JITREL, check g7-hv-knobs applied=1; device effect not verified)" : "OFF (unset)") + "; ");
        env.remove("LAGFX_PIPELINE_CACHE");   // an inherited value must not switch the experiment on
        { File pc = pipeCacheFile; if (pc != null) env.put("LAGFX_PIPELINE_CACHE", pc.getPath()); note.append("pipeline_cache=" + (pc != null ? "ON (LAGFX_PIPELINE_CACHE=" + pc.getPath() + "; experiment: whether the driver answers a repeat compile from it is not verified on a device; does not shorten the first compile and does not address DEVICE_LOST)" : "OFF (unset)") + "; "); }
        note.append("pipe_async=" + (pipeAsync ? "ON (LAGFX_PIPE_ASYNC=1; experiment, device behaviour not verified" + (captureData && gpuExec ? "; render_replay capture is ON, so the library compiles synchronously: the option has no effect" : "") + ")" : "OFF (unset)") + "; ");
        note.append("pipe_chan_hold=" + (pipeAsync && pipeChanHold ? "ON (LAGFX_PIPE_CHAN_HOLD=1; experiment, not verified on a device)" : pipeChanHold ? "OFF (requested, but pipe_async is OFF: it has no meaning without it)" : "OFF (unset)") + "; ");
        env.remove("LAGFX_ARM64_GPU_PROFILE");   // an inherited value must not choose the profile
        { int gp = gpuProfile; if (gp > 0 && gp < GPU_PROFILE_ENV.length) env.put("LAGFX_ARM64_GPU_PROFILE", GPU_PROFILE_ENV[gp]);
          note.append("gpu_profile=" + (gp > 0 && gp < GPU_PROFILE_ENV.length ? GPU_PROFILE_ENV[gp] + " (LAGFX_ARM64_GPU_PROFILE; experiment: only what the guest is told about key 0x17 / 0x18 changes; the effect on the guest's rendering path is not verified; the values the library really sent are in the lagfx log line 'CmdGetDeviceInfo2: gpu_profile=')" : "default (unset)") + "; "); }
        if (spvSsa) { env.put("LAGFX_SPV_SSA", "3"); env.put("LAGFX_SPV_SSA_MAXPHI", "8"); }
        note.append("mapped_release=" + (mappedRelease ? "ON (LAGFX_ARM64_MAPPED_RELEASE=1; experiment: the guest's IOSurface unmap stops the write-back of that surface; not verified on a device)" : "OFF (unset)") + "; write_shadow=" + (writeShadow ? "ON (LAGFX_ARM64_WRITE_SHADOW=1; read-only ledger, g7-wshadow lines)" : "OFF (unset)") + "; ");
        note.append("spv_ssa=" + (spvSsa ? "ON (LAGFX_SPV_SSA=3 LAGFX_SPV_SSA_MAXPHI=8; experiment, equivalence not proven for the large shader)" : "OFF (unset)") + "; ");
        note.append("render_cache_fix_a=" + (resLookupVerifyRootOff ? "OFF (LAGFX_RES_LOOKUP_VERIFY_ROOT=0; regression-test switch)" : "ON (library default)") + "; render_cache_fix_b=" + (renderPipeVerifyDepOff ? "OFF (LAGFX_RENDER_PIPE_VERIFY_DEP=0; regression-test switch)" : "ON (library default)") + "; ");
        note.append("drop_task_operand=" + (dropTaskOperandTask ? "task" : "slot_shr1(default)") + "; ");
        note.append("gamma_apply=" + (gammaApply ? "ON (LAGFX_GAMMA_APPLY=1; plane order R,G,B and colour space ASSUMED)" : "OFF (unset)") + "; ms_local_read_force=" + (msLocalReadForce ? "ON (LAGFX_VK_FORCE_MS_LOCAL_READ=1; outside the Vulkan spec when the device reports 0)" : "OFF (unset)") + "; ");
        note.append("gpu_readback=" + (gpuReadback ? "ON (LAGFX_GPU_READBACK=1)" : "OFF (unset)") + "; " + WBV_MARK + "; ");   // the effective value is filled in at the end from the environment actually built (the write-back mode also sets it)
        if (fb0) env.put("G7_FB0", "1"); note.append("fb0=" + (fb0 ? "ON (G7_FB0=1" : "OFF (G7_FB0 unset") + ", early framebuffer observation, g7-fb0: lines; default OFF: enable only in the dedicated F0 run, keep OFF in J0/J1 timing comparisons); ");
        env.remove("LAGFX_VERTEX_FMT9");   // an inherited value must not switch the experiment on
        if (fmt9Rgba) { env.put("LAGFX_VERTEX_FMT9", "rgba"); note.append("vertex format 9 in Metal order (LAGFX_VERTEX_FMT9=rgba); "); }
        if (displayEvents) { env.put("G7_PVG_DISPLAY_EVENTS", "1"); note.append("display events experiment ON (G7_PVG_DISPLAY_EVENTS=1, read by the runner after its HV_* scrub); "); } if (gpuExec) { env.put("LAGFX_ARM64_EXEC", "1"); env.put("LAGFX_VK_LEGACY_RENDERPASS_GPU", "1"); note.append("GPU execution ON (LAGFX_ARM64_EXEC=1; LAGFX_VK_LEGACY_RENDERPASS_GPU=1: a GPU without dynamic rendering, e.g. the Tab S8, tries the legacy render-pass path instead of the built-in graphics; no effect on a GPU that has it); "); if (gpuWritebackMode == 1) { env.put("LAGFX_ARM64_MAPPED_WRITEBACK", "1"); note.append("write-back experiment ON, immediate (LAGFX_ARM64_MAPPED_WRITEBACK=1: a rendered display surface is written to the guest after each exec); "); } else if (gpuWritebackMode == 2) { env.put("LAGFX_ARM64_MAPPED_WRITEBACK", "swap"); note.append("write-back experiment ON, deferred (LAGFX_ARM64_MAPPED_WRITEBACK=swap: owed surfaces are written before each display command); "); } else note.append("write-back experiment off; "); /* the write-back verify is its own checkbox now: a write-back mode no longer switches it on behind the user's back (it used to be forced for modes 1 and 2) */ } else note.append("GPU execution off; ");
        File cap = airCaptureBase;
        if (gpuExec && cap != null && gpuDumpDir == null) {   // selective capture without the full dump: the dump folder (if any) already receives the same files
            File capRun = new File(cap, rid != null ? rid.dumpFolderName() : "run-" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss-SSS", java.util.Locale.US).format(new java.util.Date()));
            try { java.nio.file.Files.createDirectories(capRun.toPath()); env.put("LAGFX_AIR_CAPTURE_DIR", capRun.getPath());
                  try { java.nio.file.Files.write(new File(capRun, G7ExecDumpExport.INFO).toPath(), ("run_id=" + capRun.getName().substring(4) + "\nlagfx_log=" + lagfxLog.getName() + "\nvm_log=" + vmLogName + "\n" + (rid != null ? rid.infoLines().substring(rid.infoLines().indexOf('\n') + 1) : "")).getBytes(java.nio.charset.StandardCharsets.UTF_8), java.nio.file.StandardOpenOption.CREATE_NEW); }   // the exact link of this capture folder to its two logs: the export needs no time guess for new runs
                  catch (java.io.IOException | RuntimeException e) { note.append("(capture run-info.txt not written: ").append(e.getClass().getSimpleName()).append(") "); } note.append("air_capture=ON (LAGFX_AIR_CAPTURE_DIR=").append(capRun.getPath()).append("); "); }
            catch (java.io.IOException | RuntimeException e) { note.append("air_capture=off (").append(e.getClass().getSimpleName()).append("); "); }
        }
        File dd = gpuDumpDir;
        if (dd == null) note.append("GPU data dump off");
        else {
            File runDir = new File(dd, rid != null ? rid.dumpFolderName() : "run-" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss-SSS", java.util.Locale.US).format(new java.util.Date()));   // one folder per run: no mixing, no name clashes
            try {
                java.nio.file.Files.createDirectories(runDir.getParentFile().toPath());
                java.nio.file.Files.createDirectory(runDir.toPath());   // must be NEW: an existing folder is an error, never reused
                env.put("LAGFX_ARM64_DUMP", "1");
                env.put("LAGFX_ARM64_DUMP_DIR", runDir.getPath());
                if (captureFinal && gpuExec) { env.put("LAGFX_ARM64_DUMP_FINAL", "1"); note.append("capture_final=ON (final-composite dump); "); }
                if (nanAttr && gpuExec) { env.put("LAGFX_ARM64_NAN_ATTR", "1"); note.append("nan_attr=ON (NaN first-occurrence attribution, observation only); "); }
                if (nanAttr && nanAttrDraws && gpuExec) { env.put("LAGFX_ARM64_NAN_ATTR_DRAWS", "1"); note.append("nan_attr_draws=ON (per-draw NaN state, observation only, splits passes); "); }
                if (gapWatch) { env.put("LAGFX_GAPWATCH", "1"); note.append("gapwatch=ON (host-side state sampling during long guest silence, observation only); "); }
                if (vtmtsCapture && gpuExec) { env.put("LAGFX_ARM64_DUMP_COMPUTE", "vtmts"); env.put("LAGFX_ARM64_DUMP_EXEC_SPV", "1"); note.append("vtmts_capture=ON (LAGFX_ARM64_DUMP_COMPUTE=vtmts, executed SPIR-V stored, observation only); "); }
                if (vtmtsCapture && vtmtsMargin && gpuExec) { env.put("LAGFX_ARM64_DUMP_COMPUTE_MARGIN", "1"); note.append("vtmts_margin=ON (LAGFX_ARM64_DUMP_COMPUTE_MARGIN=1: over-budget destinations stored as bottom rows + right columns, source keeps the image budget; only with vtmts_capture); "); }
                if (vtmtsSkip && gpuExec) { env.put("LAGFX_ARM64_COMPUTE_SKIP_KERNEL", "VTMTS"); note.append("skip_kernel=VTMTS (LAGFX_ARM64_COMPUTE_SKIP_KERNEL=VTMTS, diagnostic: VTMTS dispatches are skipped on purpose); "); }
                if (captureData && gpuExec) { env.put("LAGFX_ARM64_DUMP_DATA", "1");
                    // ledger 374 diagnostics, only with this same checkbox (fixed values, no free input): resource history in <dump dir>/res_history.txt with the 800x600 BGRA8/RGBA16F window backings watched, the three passes whose RGBA16F slot 1 was non-finite, and the raw RGhA margin probe (the runner scrubs HV_*, so the G7_* spelling)
                    env.put("LAGFX_RES_HISTORY", "1"); env.put("LAGFX_RES_HISTORY_WATCH_SIG", "97:800x600,44:800x600"); env.put("LAGFX_ARM64_DUMP_PASS", "p36,p48,p53"); env.put("G7_MARGIN_PROBE", "1"); note.append("diag=res_history+named_passes p36,p48,p53+margin_probe (with render_replay); "); note.append("render_replay=ON (LAGFX_ARM64_DUMP_DATA=1, library caps: 256 draws / 128 MiB); ");
                    String capPass = capturePassValue(capturePassPreset);
                    if (!captureOnGap(capturePassPreset)) {   // presets 0 / 1 / 2: the library sets aside 64 MiB of the ordinary total for the passes after a task redefinition (0x38, 0x44) + idle gap, so that stall's first passes are captured without choosing preset 3 (off switch LAGFX_GAPCAP_RESERVE=0, not offered here; observation only, the total is not raised)
                        env.put("LAGFX_GAPCAP_RESERVE", "1"); env.put("LAGFX_GAPCAP_RESERVE_MB", "64");
                        note.append("capture_gap_reserve=ON (LAGFX_GAPCAP_RESERVE=1, 64 MiB carved out of the capture total: the passes right after a 0x38/0x44 + idle-gap window are captured whatever the ordinary budgets; lagfx log g7-gap-capture ARMED/CLOSED ... N passes taken, g7-capture-gap-reserve); ");
                    } else note.append("capture_gap_reserve=n/a (preset 3 already gives the whole named budget to that window); ");
                    { int mi = cmd.indexOf("--mode"); String mv = mi >= 0 && mi + 1 < cmd.size() ? cmd.get(mi + 1) : null;   // the composite pass is the one at the size the display offers: it follows the advertised mode (the library default is 1920x1080)
                      boolean known = false; for (String v : DISPLAY_MODE_VALUES) if (v != null && v.equals(mv)) known = true;
                      if (known) { env.put("LAGFX_ARM64_DUMP_COMPOSITE", mv); note.append("capture_composite=").append(mv).append(" (follows --mode; ").append(" advertised size, not the guest's own choice); "); } }
                    if (captureAsync) {   // per-exec queue limit must cover the exec budget (256 MiB + 32 MiB key reserve + up to 64 MiB focus = 352 -> 384); without the window preset the library's 64 MiB exec budget (+64 focus) -> 128
                        final boolean heavyCap = capPass != null || captureOnGap(capturePassPreset); final long execMb = heavyCap ? 384 : 128, queueMb = heavyCap ? 768 : 256;
                        env.put("LAGFX_CAPTURE_ASYNC", "1"); env.put("LAGFX_CAPTURE_ASYNC_MAX_EXEC_MB", Long.toString(execMb)); env.put("LAGFX_CAPTURE_ASYNC_MAX_MB", Long.toString(queueMb));
                        note.append("capture_async=ON (LAGFX_CAPTURE_ASYNC=1, per-exec queue ").append(execMb).append(" MiB, queue ").append(queueMb).append(" MiB; a full queue drops that exec's capture and the library counts it; performance experiment, not verified on a device); ");
                    }
                    if (capPass != null) {   // the pass window wins over the draw-start choice (the library ANDs the two, which would hide the window)
                        long totalMib = CAPTURE_PASS_TOTAL_MIB[capturePassPreset];
                        env.put("LAGFX_ARM64_DUMP_DATA_PASSES", capPass); env.put("LAGFX_ARM64_DUMP_DATA_MAX_DRAWS", "2048");
                        env.put("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL", Long.toString(totalMib << 20)); env.put("LAGFX_ARM64_DUMP_DATA_MAX_EXEC", Long.toString(256L << 20)); env.put("LAGFX_ARM64_DUMP_SMALL_RESERVE", Long.toString(64L << 20)); env.put("LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE", Long.toString(32L << 20));
                        note.append("capture_pass_window=").append(capPass).append(" (LAGFX_ARM64_DUMP_DATA_PASSES=").append(capPass).append(", process-wide pass numbers; draws<=2048, total ").append(totalMib).append(" MiB, per-exec 256 MiB + key-buffer reserve 32 MiB, small reserve 64 MiB)").append(captureDrawFrom > 0 ? "; capture_draw_from IGNORED (the library would AND it with the window)" : "").append("; ");
                    } else if (captureOnGap(capturePassPreset)) {   // diagnostic trigger: only the window after a gap that follows a task redefinition; named-pass budget (bypasses the draw range / caps), so nothing earlier can use it up
                        long totalMib = CAPTURE_PASS_TOTAL_MIB[capturePassPreset];
                        env.put("LAGFX_ARM64_DUMP_DATA_ON_GAP", "1"); env.put("LAGFX_ARM64_DUMP_PASS_BYTES", Long.toString(384L << 20));
                        env.put("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL", Long.toString(totalMib << 20)); env.put("LAGFX_ARM64_DUMP_DATA_MAX_EXEC", Long.toString(256L << 20)); env.put("LAGFX_ARM64_DUMP_SMALL_RESERVE", Long.toString(64L << 20)); env.put("LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE", Long.toString(32L << 20));
                        note.append("capture_on_gap=ON (LAGFX_ARM64_DUMP_DATA_ON_GAP=1: passes of the window after a gap that follows op 0x38 + 0x44, 8 passes / 3 swaps / 2 events; named-pass budget 384 MiB, total ").append(totalMib).append(" MiB, per-exec 256 MiB)").append(captureDrawFrom > 0 ? "; capture_draw_from IGNORED" : "").append("; ");
                    } else if (captureDrawFrom > 0) { env.put("LAGFX_ARM64_DUMP_DATA_DRAWS", captureDrawFrom + "-"); env.put("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL", "268435456"); note.append("capture_draw_from=").append(captureDrawFrom).append(" (LAGFX_ARM64_DUMP_DATA_DRAWS=").append(captureDrawFrom).append("-, total cap 256 MiB); "); } }
                try {   // ties this dump to its lagfx log and to the build (the export reads it; older dumps have none and are matched by time)
                    String info = "run_id=" + runDir.getName().substring(4) + "\nlagfx_log=" + lagfxLog.getName() + "\nvm_log=" + vmLogName + "\ngpu_exec=" + gpuExec + "\njit_mb=" + jitArg + "\njit_exact=" + (exact ? "ON" : "OFF") + "\njit_exact_peak_mib=" + (exact ? statsExactPeakName(statsExactPeakMib) : "n/a") + "\nhenge_commit=" + G7ExecLauncher.HENGE_SHA + "\nlagfx_commit=" + G7ExecLauncher.LAGFX_SHA + "\n" + (rid != null ? rid.infoLines().substring(rid.infoLines().indexOf('\n') + 1) : "");
                    java.nio.file.Files.write(new File(runDir, G7ExecDumpExport.INFO).toPath(), info.getBytes(java.nio.charset.StandardCharsets.UTF_8), java.nio.file.StandardOpenOption.CREATE_NEW);
                } catch (java.io.IOException | RuntimeException e) { note.append("(run-info.txt not written: ").append(e.getClass().getSimpleName()).append(") "); }
                note.append("GPU data dump ON, folder ").append(runDir.getPath()).append(" (limits: the library's own defaults, set by LAGFX_ARM64_DUMP_MAX_FILE / _MAX_TOTAL)");
            } catch (java.io.IOException | RuntimeException e) {
                note.append("GPU data dump REQUESTED BUT NOT POSSIBLE: cannot create ").append(runDir.getPath()).append(" (").append(e.getClass().getSimpleName()).append(")");
            }
        }
        if (!env.containsKey("LAGFX_ARM64_DUMP_DATA")) note.append(captureData ? "; render_replay=REQUESTED BUT NOT ACTIVE (needs gpu_exec=ON and the shader/pipeline dump folder)" : "; render_replay=OFF");
        lastGpuNote = note.toString().replace(WBV_MARK, wbVerifyText(env.get("LAGFX_WB_VERIFY"), wbVerify, gpuExec ? gpuWritebackMode : 0));
    }

    private static final String WBV_MARK = "@WBV@";
    /** wb_verify for the g7-gpu-options note: what the checkbox requested, what the environment actually got (LAGFX_WB_VERIFY) and why. Text only. */
    static String wbVerifyText(String envValue, boolean checkbox, int wbMode) {
        boolean eff = "1".equals(envValue);   // the verify is only ever on through its own checkbox; wbMode no longer influences it
        String reason = !eff ? "none" : checkbox ? "checkbox" : "unknown";
        return "wb_verify_requested=" + (checkbox ? "ON(checkbox)" : "OFF") + "; wb_verify_effective=" + (eff ? "ON (LAGFX_WB_VERIFY=1)" : "OFF (unset)") + "; wb_verify_reason=" + reason;
    }

    /** What lagfxEnv decided about the GPU switches, written at the top of the run log so a missing dump can be explained. */
    static volatile String lastGpuNote = "";
    static volatile String lastRunConfig = "";
    /** The values the boot settings applied for this start (G7BootProfile keys; null = the start did not come from them) and what verify() found (null = not checked). Text for the log and the screen only. */
    static volatile java.util.Map<String, String> profileValues; static volatile List<String> profileMismatch;
    /** Android model / SoC line (G7GpuIdentity.deviceTag), set by the activity from android.os.Build; written to g7-run-config as "device=" so a raw VM log alone says which tablet ran it. Empty = not set (a test, or an older caller). */
    static volatile String deviceTag = "";
    static volatile String lastLagfxLogName = "";

    /** The newest lagfx log on disk (g7_lagfx_*.txt), or null. */
    public static File newestLagfxLog(File filesDir) {
        File[] l = filesDir.listFiles((d, n) -> n.matches("g7_lagfx_[0-9]{13}\\.txt"));
        if (l == null || l.length == 0) return null;
        Arrays.sort(l);
        return l[l.length - 1];
    }

    /** The lagfx log that belongs to the newest run log: the file NAMED in that run log's "g7-lagfx-log:" header line. Never falls back to another lagfx file: returns {file or null, text}
     *  where text describes the run (run log, time, config) or says why there is no file. */
    public static Object[] lagfxLogOfNewestRun(File filesDir) {
        File cb = newestCloneLog(filesDir);
        if (cb == null) return new Object[] { null, "복제본 부팅 로그가 없어 어느 실행의 GPU 로그인지 알 수 없습니다." };
        String named = null, cfg = "", opts = "";
        try (BufferedReader r = new BufferedReader(new java.io.FileReader(cb))) {
            String ln;
            for (int i = 0; i < 40 && (ln = r.readLine()) != null; i++) {
                if (ln.startsWith("g7-lagfx-log: ")) { String v = ln.substring(14); int sp = v.indexOf(' '); named = sp < 0 ? v : v.substring(0, sp); }
                else if (ln.startsWith("g7-run-config: ")) cfg = ln.substring(15);
                else if (ln.startsWith("g7-gpu-options: ")) opts = ln.substring(16);
            }
        } catch (java.io.IOException e) { return new Object[] { null, "실행 로그 " + cb.getName() + "을 읽지 못했습니다: " + e.getMessage() }; }
        String head = "실행 로그 " + cb.getName() + " (" + new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date(cb.lastModified())) + ")\n설정: " + cfg + "\n옵션: " + opts;
        if (named == null) return new Object[] { null, head + "\n이 실행 로그에는 GPU 로그 이름(g7-lagfx-log:)이 없습니다(이 기능이 들어가기 전의 실행). 다른 GPU 로그로 대신하지 않습니다." };
        if (!named.matches("g7_lagfx_[0-9]{13}\\.txt")) return new Object[] { null, head + "\n이 실행은 GPU 로그를 만들지 않는 러너였습니다(" + named + "). 다른 GPU 로그로 대신하지 않습니다." };
        File f = new File(filesDir, named);
        if (!f.isFile() || f.length() == 0) return new Object[] { null, head + "\n이 실행의 GPU 로그 " + named + "이(가) 없거나 비어 있습니다. 다른 GPU 로그로 대신하지 않습니다." };
        return new Object[] { f, head + "\nGPU 로그: " + named + " (" + f.length() + " 바이트)" };
    }

    public static final class Start {
        public final boolean started; public final String message; public final Run run;
        /** Set only for a refusal that happened before any VM log existed: the pop-up text, the record file (null = could not be written) and the COW clones that depend on the chosen one. */
        String popup; File refusalFile; List<String> dependents;
        Start(boolean s, String m, Run r) { started = s; message = m; run = r; }
    }

    static volatile Run CURRENT;
    static boolean hasLive() { Run c = CURRENT; return c != null && !c.finished(); }

    /** The clone folders under vm/clones/ that pass G7Clone.validate() for this ECID (the list the person picks from). Looks only. */
    public static List<File> listValid(File privIn) {
        List<File> out = new ArrayList<>();
        File priv; try { priv = privIn.getCanonicalFile(); } catch (IOException e) { return out; }   // the app's folder is reached through a link on Android: validate() wants plain paths
        long ecid = G7ProbeLauncher.readEcid(priv);
        File[] k = new File(priv, "clones").listFiles();
        if (k == null || ecid <= 0) return out;
        Arrays.sort(k);
        for (File d : k) if (G7Clone.validate(d, priv, ecid) == null) out.add(d);
        return out;
    }

    /** What the boot picker lists: the verified sparse clones plus the finished COW clones (the copy-source picker keeps using listValid: a COW clone has no disk image to copy). */
    public static List<File> listBootable(File privIn) {
        List<File> out = new ArrayList<>(listValid(privIn));
        out.addAll(G7CowClone.listValid(privIn));
        java.util.Collections.sort(out);
        return out;
    }

    /** One line per folder under vm/clones/: usable, or why it cannot be booted (so a clone that cannot boot is shown as such, not hidden). */
    public static List<String> describeAll(File privIn) {
        List<String> out = new ArrayList<>();
        File priv; try { priv = privIn.getCanonicalFile(); } catch (IOException e) { out.add("앱 폴더 경로를 확인하지 못했습니다"); return out; }
        long ecid = G7ProbeLauncher.readEcid(priv);
        File[] k = new File(priv, "clones").listFiles();
        if (k == null) return out;
        Arrays.sort(k);
        for (File d : k) { boolean cw = G7Storage.isCowDir(d); String bad = cw ? G7CowClone.validate(d, priv, ecid) : G7Clone.validate(d, priv, ecid); out.add(d.getName() + (cw ? "(COW)" : "") + ": " + (bad == null ? "부팅 가능(검증됨)" : "부팅 불가 - " + bad)); }
        return out;
    }

    public static Run current() { return CURRENT; }

    /** The newest clone-boot log on disk (g7_cboot_*.txt), or null. Independent of any Run object, so it still works after the app was restarted. */
    public static File newestCloneLog(File filesDir) {
        File[] l = filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        if (l == null || l.length == 0) return null;
        Arrays.sort(l);
        return l[l.length - 1];
    }

    /** The saved clone-boot log text (up to the log limit), "" if none. */
    public static String readSavedCloneLog(File filesDir) {
        File f = newestCloneLog(filesDir);
        return f == null ? "" : G7ExecLauncher.readTail(f, MAX_LOG_BYTES + 8192);
    }

    /** Status text from the newest saved clone-boot log (no Run needed): ended with an exit line, or no exit record (process ended unseen). */
    public static String describeSaved(File filesDir) {
        File f = newestCloneLog(filesDir);
        if (f == null) return "";
        String t = readSavedCloneLog(filesDir);
        int exit = Integer.MIN_VALUE;
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("(?m)^g7-cboot-exit: (-?\\d+)").matcher(t);
        if (m.find()) exit = Integer.parseInt(m.group(1));
        String verdict = null;
        m = java.util.regex.Pattern.compile("(?m)^g7-cboot-verdict: (.*)$").matcher(t);
        if (m.find()) verdict = m.group(1);
        return "[저장된 복제본 부팅 로그: " + f.getName() + "]\n" + G7CloneMonitor.replay(t).render(0, false, exit, "저장 로그의 g7-stage 줄 참고", verdict, "저장 로그에는 화면 이미지가 없습니다");
    }

    public static boolean isPackaged(File nativeLibDir) { return nativeLibDir != null && new File(nativeLibDir, LIB_NAME).isFile(); }
    /** The Turnip runner AND every file it loads from the same folder (driver, libadrenotools, its hook libraries). Returns the name of the first missing file, or null. */
    static String missingTurnipFile(File nativeLibDir, int vk) { return missingTurnipFile(nativeLibDir, vk, LIB_NAME_TU); }
    static String missingTurnipFile(File nativeLibDir, int vk, String runner) {
        if (vk == VK_EXTERNAL) {
            if (nativeLibDir == null || !G7ExternalDriver.isStoredName(externalDriverName) || externalDriverDir == null || !new File(externalDriverDir, externalDriverName).isFile()) return "외부 드라이버 파일";
            for (String n : new String[] { runner, "libadrenotools.so", "libhook_impl.so", "libmain_hook.so" }) if (!new File(nativeLibDir, n).isFile()) return n;
            return null;
        }
        if (nativeLibDir == null || vk < 1 || vk >= VK_DRIVER_FILES.length) return runner;
        for (String n : new String[] { runner, VK_DRIVER_FILES[vk], "libadrenotools.so", "libhook_impl.so", "libmain_hook.so" }) if (!new File(nativeLibDir, n).isFile()) return n;
        return null;
    }

    /** LOW-RESOLUTION DIAGNOSTIC (T9): the hex FRAME line, at most 96x64 RGB. It feeds the class/statistics text only; the picture the screen shows comes from the full-resolution file (G7FrameFile). One picture the runner printed (a downsampled copy of what the machine shows, at most 96x64, RGB) and its pixel-statistics class. The class is an ESTIMATE, not a decision about what is on the screen. */
    public static final class Frame {
        public final int w, h; public final byte[] rgb; public final String cls; public final int nonblackPct, colors;
        /** The size of the picture the runner copied from (before it made the small copy): the machine's own width x height. */
        public int srcW, srcH;
        Frame(int w, int h, byte[] rgb, String cls, int pct, int colors) { this.w = w; this.h = h; this.rgb = rgb; this.cls = cls; this.nonblackPct = pct; this.colors = colors; }
    }
    private static final java.util.regex.Pattern FRAME = java.util.regex.Pattern.compile("^ui_runner_vm_clone FRAME src=(\\d{1,5})x(\\d{1,5}) out=(\\d{1,3})x(\\d{1,3}) class=([a-z-]{1,40}) nonblack_pct=(\\d{1,3}) colors=(\\d{1,5}) estimate=pixel-statistics-only data=([0-9a-f]+)$");
    /** The frame in a runner output line, or null (not a frame line, or a malformed one). */
    static Frame parseFrame(String line) {
        java.util.regex.Matcher m = FRAME.matcher(line);
        if (!m.matches()) return null;
        int w = Integer.parseInt(m.group(3)), h = Integer.parseInt(m.group(4));
        String hex = m.group(8);
        if (w < 1 || w > 96 || h < 1 || h > 64 || hex.length() != w * h * 6) return null;
        byte[] rgb = new byte[w * h * 3];
        for (int i = 0; i < rgb.length; i++) rgb[i] = (byte) Integer.parseInt(hex.substring(2 * i, 2 * i + 2), 16);
        Frame fr = new Frame(w, h, rgb, m.group(5), Integer.parseInt(m.group(6)), Integer.parseInt(m.group(7)));
        fr.srcW = Integer.parseInt(m.group(1)); fr.srcH = Integer.parseInt(m.group(2));
        return fr;
    }
    private static final java.util.regex.Pattern VERDICT = java.util.regex.Pattern.compile("^ui_runner_vm_clone VERDICT: vm_stop_confirmed=([01]) stop_kind=([a-z-]{1,24}) disk_flush=(ok|FAILED|not-attempted) macos_boot=not-determined.*$");

    public static final class Run {
        volatile G7FrameFile.Info frameFile;   // newest FRAMEFILE answer (T9); a new object per answer
        public G7FrameFile.Info frameFile() { return frameFile; }
        volatile Frame frame; volatile String verdictLine, resultLine, frameNote = "아직 러너에 화면을 요청하지 않았습니다."; volatile long frameAnsweredMs;
        final G7CloneMonitor mon = new G7CloneMonitor();
        public G7CloneMonitor monitor() { return mon; }
        final Process proc; final String logName; final G7BootStage.Tracker stages = new G7BootStage.Tracker();
        private final StringBuilder tail = new StringBuilder();
        private volatile boolean finished; private volatile int exitCode = Integer.MIN_VALUE; private volatile boolean cancelled;
        private final long t0 = System.currentTimeMillis();
        volatile G7BootEnvAuto bootEnv;   // non-null only when --boot-env-auto was passed: sorts the runner's before/after export lines into files
        OutputStream log; private int written;   // log: package-visible only so the test can plug in a blocking stream
        Run(Process p, String logName) { this.proc = p; this.logName = logName; }
        /** Milliseconds since this run was started (the same clock origin for the whole run, so closing and reopening the live screen does not restart it). */
        public long elapsedMs() { return Math.max(0, System.currentTimeMillis() - t0); }
        public boolean finished() { return finished; }
        /** True once the runner reported that the Vulkan device was lost (the library latches this; no GPU work follows, the guest keeps running with a frozen picture). */
        public boolean gpuLost() { return gpuLost; }
        private volatile boolean gpuLost;
        public boolean wasCancelled() { return cancelled; }
        /** The parsed VERDICT line, or null (no line, or one that does not parse). */
        public G7RunVerdict parsedVerdict() { return G7RunVerdict.parse(verdictLine); }
        public int exitCode() { return exitCode; }
        public String logName() { return logName; }
        public synchronized String tail() { return tail.toString(); }
        public String stageSummary() { return stages.summary(); }
        public Frame frame() { return frame; }
        /** What the runner last said about a picture: 'no picture yet' with the reason, or the class of the last one. */
        public String frameNote() { return frameNote; }
        /** Asks the runner for a picture now (it answers with one FRAME line). */
        /** TEMPORARY guest-input test (research/g7-input): the last lines of the injection trail, newest last. Both the app's own steps ("app: ...") and the runner's INJECT lines. */
        private final java.util.ArrayDeque<String> injectLog = new java.util.ArrayDeque<>();
        public synchronized void injectNote(String s) { injectLog.addLast(s); while (injectLog.size() > 80) injectLog.removeFirst(); }
        /** The runner's last "INJECT-CMD ... -> REJECTED: ..." answer (null = none yet): the input could not reach the guest. */
        public volatile String injectRejected;
        /** How many such answers there were in this run (the newest line above replaces the older ones when several come within one UI poll, so the count is what shows that none was lost). */
        public volatile int injectRejectedCount;
        public synchronized String injectTail() { StringBuilder b = new StringBuilder(); for (String l : injectLog) b.append(l).append('\n'); return b.toString(); }
        /** Sends one injection command (only the lines G7InputMap.allowed accepts) to the runner's stdin. Returns null when it was written, else why not. The runner's own answer comes back as an INJECT-CMD line. */
        public String sendInject(String line) {
            if (!G7InputMap.allowed(line)) { injectNote("app: refused (not an injection command): " + line); return "허용되지 않는 명령"; }
            if (finished) { injectNote("app: refused, the run has ended: " + line); return "실행이 끝났습니다"; }
            try { OutputStream o = proc.getOutputStream(); o.write((line + "\n").getBytes(StandardCharsets.US_ASCII)); o.flush(); }
            catch (IOException e) { injectNote("app: write to the runner failed: " + e.getMessage()); return "러너에 쓰지 못했습니다"; }
            injectNote("app: sent to the runner's input: '" + line + "' (written to its stdin only, NOT a delivery claim; the runner answers with INJECT-CMD queued/REJECTED/refused, then INJECT lines)");
            return null;
        }
        /** The capture button: writes the word "capture" to the runner's stdin. The runner answers with a FRAME-CAPTURE line (accepted / ignored because the option was off / refused at the caps). Returns null when written, else why not. */
        public String requestCapture() {
            if (finished) return "실행이 끝났습니다";
            try { OutputStream o = proc.getOutputStream(); o.write("capture\n".getBytes(StandardCharsets.US_ASCII)); o.flush(); } catch (IOException e) { return "러너에 쓰지 못했습니다"; }
            return null;
        }
        public void requestFrame() {
            if (finished) return;
            try { OutputStream o = proc.getOutputStream(); o.write("frame\n".getBytes(StandardCharsets.US_ASCII)); o.flush(); } catch (IOException ignored) { }
        }
        /** What the end of the run says, with the two things kept apart: whether the machine's stop was confirmed (and who ended it), and macOS booting (never decided here). */
        public String verdict() {
            String v = verdictLine;
            if (v == null && resultLine != null && resultLine.startsWith("ui_runner_vm_clone RESULT: OK, boot environment exported") && exitCode != 0) return "내보내기 성공 줄을 남긴 뒤 비정상 종료했습니다(종료 코드 " + exitCode + "). 결과를 신뢰할 수 없습니다: 정상 종료로 보지 않습니다. 가상 머신은 만들지 않았습니다.";
            if (v == null && resultLine != null && resultLine.startsWith("ui_runner_vm_clone RESULT: OK, boot environment exported")) return "읽기 전용 내보내기가 정상 종료했습니다(종료 코드 " + exitCode + "). ①프로세스 정상 종료 ②내보내기 성공 줄 확인. ③분석 결과가 맞는지는 판정하지 않았습니다(출력의 end 줄·검사합 확인 필요). 가상 머신을 만들지 않았고 아무것도 쓰지 않았습니다. macOS 부팅 여부는 해당 없음.";
            if (v == null && resultLine != null && resultLine.startsWith("ui_runner_vm_clone RESULT: FAILED")) return "러너가 시작 전에 거부/실패로 끝났습니다(종료 코드 " + exitCode + "): " + (resultLine.length() > 200 ? resultLine.substring(0, 200) : resultLine) + ". 가상 머신은 시작되지 않았습니다.";
            if (v == null && exitCode == 0 && resultLine == null) return "러너가 종료 코드 0으로 끝났지만 결과 줄이 없습니다. 결과 확인 불가(정상으로 보지 않음, 원인 미확인). macOS 부팅 성공 여부는 판정하지 않았습니다.";
            if (v == null) return "러너가 결과 줄을 남기지 않고 끝났습니다(종료 코드 " + exitCode + "). VM 종료 확인 없음, 원인 미확인(비정상 종료 가능). macOS 부팅 성공 여부는 판정하지 않았습니다.";
            java.util.regex.Matcher m = VERDICT.matcher(v);
            if (!m.matches()) return "러너의 결과 줄을 해석하지 못했습니다. macOS 부팅 성공 여부는 판정하지 않았습니다.";
            String kind = m.group(2), who = kind.equals("guest-initiated") ? "게스트가 스스로 멈춤" : kind.equals("time-limit") ? "시험 시간 제한" : kind.equals("requested-quit") ? "사용자 취소/종료 요청" : kind.equals("signal") ? "신호로 종료" : kind.equals("app-closed") ? "앱이 닫음" : kind.equals("engine-fatal") ? "엔진 치명 오류(번역할 수 없는 블록, VM 전체를 멈춤)" : "입력 오류";
            String fl = m.group(3).equals("ok") ? "성공" : m.group(3).equals("FAILED") ? "실패(디스크에 모두 반영됐다고 볼 수 없음)" : "시도하지 않음";
            G7RunVerdict rv = G7RunVerdict.parse(v);
            String more = "";
            if (rv != null && rv.structured) {
                String oc = rv.isRestart() ? "게스트가 재시작을 요청함(SYSTEM_RESET)" : rv.outcome.equals("shutdown") ? "게스트가 종료를 요청함(SYSTEM_OFF)" : rv.outcome.equals("halt-other") ? "PSCI 기록 없는 정지(정지 주소 등, 원인 미확인)" : rv.outcome.equals("host-stop") ? "호스트가 멈춤" : rv.outcome.equals("guest-panic") ? "게스트 커널 패닉(pvpanic 보고, 재시작이 아님. 로그의 panic 줄 참조)" : rv.outcome.equals("engine-fatal") ? "엔진 치명 오류(번역 실패로 엔진이 VM 전체를 멈춤, 로그의 ENGINE FATAL 줄 참조, 종료 코드 4)" : "종료 미확인";
                more = " 결과: " + oc + ", 가동 " + rv.uptimeS + "초, CPU 스레드·디스크 작업자 정리: " + (rv.quiesced == 1 ? "완료" : rv.quiesced == 0 ? "일부 미종료" : "미보고") + ", 디스크 쓰기 " + rv.diskWrites + "건 중 거부 " + rv.diskWriteRefused + "건.";
            }
            if (rv != null && rv.structured && !rv.diskSplitText().isEmpty()) more += " " + rv.diskSplitText();   // root and AUX counted apart (new runners only); counts, not a persistence claim
            return "VM 종료 확인: " + (m.group(1).equals("1") ? "예" : "아니오(강제 종료)") + ", 디스크 flush: " + fl + "(종료 확인과 별개), 종료 계기: " + who + "." + more + " macOS 부팅 성공 여부는 판정하지 않았습니다(추정 단계: " + stages.summary() + ").";
        }
        private static final java.util.regex.Pattern PID = java.util.regex.Pattern.compile("g7-process: runner_pid=(\\d{1,10})");
        /** The runner's own pid (from its "g7-process: runner_pid=" line), 0 until that line has been seen. */
        volatile int runnerPid;
        /** One line of the app side (G7RunService) into the same log, so one file shows what the app did next to what the runner did. */
        public void note(String text) { put("g7-service: " + text + "\n", true); }
        private final Object logLock = new Object();   // serialises the FILE writes only; the Run lock (tail(), injectNote ...) is held for the in-memory append and never across a disk write
        /** An app-side stall record from the UI watchdog (always written). */
        public void uiStall(String text) { put("g7-ui-stall: " + text + "\n", true); }
        private boolean capNoted, inputCapNoted;
        /** Input budgets (INPUT_KEY_EXTRA_BYTES / INPUT_POINTER_EXTRA_BYTES), bytes used and lines / bytes left out, per kind (index 1 = key, 2 = pointer). Touched only under logLock. */
        final int[] inputUsed = new int[3], inputLeftOut = new int[3]; final long[] inputLeftOutBytes = new long[3];
        int deviceStateSkipped; private final java.util.Map<String, String> lastDeviceState = new java.util.HashMap<>();
        /** Writes an input record past the ordinary cap into its own budget (never counted in `written`). The first record that no longer fits writes one g7-log-input-capped line. Caller holds logLock. */
        private void writeInputExtra(int kind, byte[] b) {
            int limit = kind == 1 ? INPUT_KEY_EXTRA_BYTES : INPUT_POINTER_EXTRA_BYTES;
            if (inputUsed[kind] + b.length > limit) {
                inputLeftOut[kind]++; inputLeftOutBytes[kind] += b.length;
                if (!inputCapNoted) { inputCapNoted = true; byte[] m = ("g7-log-input-capped: " + (kind == 1 ? "key" : "pointer") + " input budget " + limit + " bytes used up (key " + INPUT_KEY_EXTRA_BYTES + " + pointer " + INPUT_POINTER_EXTRA_BYTES + "); further input records are left out of this file; counters are in the 30 s status lines and the closing g7-log-input-final line\n").getBytes(StandardCharsets.UTF_8); try { log.write(m); log.flush(); } catch (IOException ignored) { } }
                return;
            }
            try { log.write(b); inputUsed[kind] += b.length; log.flush(); } catch (IOException ignored) { }
        }
        /** The closing line about the input budgets (written once, only when something was left out or an unchanged state line was skipped). */
        String inputFinalLine() {
            synchronized (logLock) {
                if (!inputCapNoted && deviceStateSkipped == 0) return null;
                return "g7-log-input-final: key_used=" + inputUsed[1] + " key_left_out_lines=" + inputLeftOut[1] + " key_left_out_bytes=" + inputLeftOutBytes[1] + " pointer_used=" + inputUsed[2] + " pointer_left_out_lines=" + inputLeftOut[2] + " pointer_left_out_bytes=" + inputLeftOutBytes[2] + " unchanged_device_state_lines_skipped=" + deviceStateSkipped + "\n";
            }
        }
        void put(String text, boolean always) {
            synchronized (logLock) {
                synchronized (this) {   // short: PID parse and the screen tail (what the UI thread reads under the same lock)
                    java.util.regex.Matcher pm = PID.matcher(text);
                    if (pm.find()) { try { runnerPid = Integer.parseInt(pm.group(1)); } catch (NumberFormatException ignored) { } }
                    if (isGpuLostLine(text)) gpuLost = true;
                    tail.append(text); if (tail.length() > 6000) tail.replace(0, tail.length() - 6000, "");
                }
                if (log == null) return;
                byte[] b = text.getBytes(StandardCharsets.UTF_8);
                String dk = always ? null : deviceStateKey(text);
                if (dk != null) {   // remember the text of a whole-device state line; past the cap an unchanged one is not written again (counted)
                    String prev = lastDeviceState.put(dk, text);
                    if (written + b.length > MAX_LOG_BYTES && text.equals(prev)) { deviceStateSkipped++; return; }
                }
                if (!always && written + b.length > MAX_LOG_BYTES) {
                    int ik = periodicLine(text) ? 0 : inputBudgetKind(text);
                    if (ik != 0) { writeInputExtra(ik, b); return; }
                    if (!periodicLine(text) || written + b.length > MAX_LOG_BYTES + PERIODIC_EXTRA_BYTES) return;
                    if (!capNoted) { capNoted = true; byte[] m = ("g7-log-capped: ordinary lines stop at " + MAX_LOG_BYTES + " bytes; only periodic statistics and VERDICT/RESULT continue (up to +" + PERIODIC_EXTRA_BYTES + " bytes)\n").getBytes(StandardCharsets.UTF_8); try { log.write(m); written += m.length; } catch (IOException ignored) { } }
                }
                try { log.write(b); written += b.length; log.flush(); } catch (IOException ignored) { /* the screen tail still has it */ }   // a slow disk now delays only this writer thread, not tail()
            }
        }
        /** Asks the runner to stop on its own ("quit" on its input); if it is still there after STOP_WAIT_MS it is ended. */
        public void cancel() {
            cancelled = true;
            new Thread(() -> {
                try { OutputStream o = proc.getOutputStream(); o.write("quit\n".getBytes(StandardCharsets.US_ASCII)); o.flush(); } catch (IOException ignored) { }
                try { if (!proc.waitFor(STOP_WAIT_MS, TimeUnit.MILLISECONDS)) proc.destroy(); } catch (InterruptedException ignored) { }
            }, "g7-cboot-cancel").start();
        }
    }

    /** USB test modes of the runner's --usb-mode: 0 = A none (default), 1 = B virtual USB device port only, 2 = C port + non-destructive enumeration, 3 = D = C plus a read-only getenv of five recovery variables, 4 = E = D plus the fixed auto-boot true + saveenv sequence (clone-001 only). installer stays 0 in all of them. */
    /** Boot-mode choice of the dialog (G7BootMode.NORMAL/RECOVERY/AUTO); only NORMAL is confirmed, any other value stops the start before anything is spawned. Set by the dialog for each start; not remembered. */
    public static volatile int bootMode = G7BootMode.NORMAL;
    public static final int USB_NONE = 0, USB_PORT = 1, USB_PORT_PROBE = 2, USB_PORT_GETENV = 3, USB_AUTOBOOT_FIX = 4;

    public static Start start(File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean consent, IntSupplier runnerStatus) {
        return start(nativeLibDir, extVmDir, priv, filesDir, cloneDir, consent, runnerStatus, USB_NONE);
    }

    public static Start start(File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean consent, IntSupplier runnerStatus, int usbMode) {
        return start(nativeLibDir, extVmDir, priv, filesDir, cloneDir, consent, runnerStatus, usbMode, RUN_SECONDS);
    }

    public static Start start(File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean consent, IntSupplier runnerStatus, int usbMode, int seconds) {
        return startWith(REAL, G7ProbeLauncher::usableRomFile, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, nativeLibDir, extVmDir, priv, filesDir, cloneDir, consent, runnerStatus, usbMode, seconds);
    }

    static Start startWith(Spawner sp, G7ExecLauncher.RomFinder roms, boolean enabled, BooleanSupplier g7Live, File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean consent, IntSupplier runnerStatus) {
        return startWith(sp, roms, enabled, g7Live, nativeLibDir, extVmDir, priv, filesDir, cloneDir, consent, runnerStatus, USB_NONE);
    }

    static Start startWith(Spawner sp, G7ExecLauncher.RomFinder roms, boolean enabled, BooleanSupplier g7Live, File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean consent, IntSupplier runnerStatus, int usbMode) {
        return startWith(sp, roms, enabled, g7Live, nativeLibDir, extVmDir, priv, filesDir, cloneDir, consent, runnerStatus, usbMode, RUN_SECONDS);
    }

    static Start startWith(Spawner sp, G7ExecLauncher.RomFinder roms, boolean enabled, BooleanSupplier g7Live, File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean consent, IntSupplier runnerStatus, int usbMode, int seconds) {
        if (cloneDir == null) return new Start(false, "복제본 폴더가 지정되지 않아 시작하지 않았습니다. (원본 직접 부팅은 별도 버튼과 별도 동의가 필요합니다.)", null);
        return startCore(sp, roms, enabled, g7Live, nativeLibDir, extVmDir, priv, filesDir, cloneDir, false, consent, runnerStatus, usbMode, seconds);
    }

    /** Boots the RESTORED ORIGINAL install pair (state=done) itself, with no copy: for a device whose free space cannot hold one. It writes the original disk and AUX, so it has its own typed consent
     *  (the caller passes true only after the person confirmed that this run changes the original and that there is no clean copy to go back to), is refused while anything else is running, and never uses USB mode E. */
    public static Start startDirect(File nativeLibDir, File extVmDir, File priv, File filesDir, boolean directConsent, IntSupplier runnerStatus, int usbMode, int seconds) {
        return startDirectWith(REAL, G7ProbeLauncher::usableRomFile, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, nativeLibDir, extVmDir, priv, filesDir, directConsent, runnerStatus, usbMode, seconds);
    }
    static Start startDirectWith(Spawner sp, G7ExecLauncher.RomFinder roms, boolean enabled, BooleanSupplier g7Live, File nativeLibDir, File extVmDir, File priv, File filesDir, boolean directConsent, IntSupplier runnerStatus, int usbMode, int seconds) {
        if (usbMode == USB_AUTOBOOT_FIX) return new Start(false, "E 모드(auto-boot 켜기)는 원본 직접 부팅에서 허용되지 않습니다. 시작하지 않았습니다.", null);
        Start st = startCore(sp, roms, enabled, g7Live, nativeLibDir, extVmDir, priv, filesDir, null, true, directConsent, runnerStatus, usbMode, seconds);
        if (st.started) {   // the original may now be modified: leave a side note (never affects validity, never blocks the start)
            String info;
            try { info = G7ExecLauncher.buildLine(); } catch (RuntimeException | Error e) { info = "?"; }
            G7Clone.writeDirectBootMarker(priv, info);
        }
        return st;
    }

    private static Start startCore(Spawner sp, G7ExecLauncher.RomFinder roms, boolean enabled, BooleanSupplier g7Live, File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean direct, boolean consent, IntSupplier runnerStatus, int usbMode, int seconds) {
        final File[] before = filesDir == null ? null : filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        final int nBefore = before == null ? 0 : before.length;
        final long nowMs = System.currentTimeMillis();
        Start st = startCore0(sp, roms, enabled, g7Live, nativeLibDir, extVmDir, priv, filesDir, cloneDir, direct, consent, runnerStatus, usbMode, seconds);
        if (st.started || st.run != null || filesDir == null) return st;
        final File[] after = filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        if ((after == null ? 0 : after.length) > nBefore) return st;   // a VM log was created: that failure is in that log, not a pre-start refusal
        return withRefusal(st, filesDir, priv, cloneDir, direct, consent, usbMode, seconds, nowMs);
    }

    /** Records a refusal that happened before any VM log existed (its own file per attempt) and gives the Start the pop-up text. Never changes whether the start was refused. */
    private static Start withRefusal(Start st, File filesDir, File priv, File cloneDir, boolean direct, boolean consent, int usbMode, int seconds, long nowMs) {
        List<String> deps = new ArrayList<>();
        try {
            if (priv != null && cloneDir != null && !direct) deps = G7Storage.cowDependents(new File(priv, "clones"), cloneDir.getName());
            else if (priv != null && direct) deps = G7Storage.cowDependents(new File(priv, "clones"), G7Storage.ORIGINAL_BASE);
        } catch (RuntimeException e) { deps = new ArrayList<>(); }
        if (deps.size() == 1 && "?".equals(deps.get(0)) && priv != null && !new File(priv, "clones").exists()) deps = new ArrayList<>();
        String sel = direct ? "(원본 직접 부팅)" : cloneDir == null ? "(지정 없음)" : cloneDir.getName();
        String kind = direct ? "original" : cloneDir == null ? "none" : G7Storage.isCowDir(cloneDir) ? "cow" : "sparse";
        String text = G7StartRefusal.text(nowMs, "att-" + nowMs, sel, direct ? "original pair" : sel, kind, G7BootMode.LABELS[Math.max(0, Math.min(G7BootMode.LABELS.length - 1, bootMode))], seconds, usbMode, consent, st.message, deps,
                G7ExecLauncher.buildLine());
        File f = G7StartRefusal.write(filesDir, nowMs, text);
        st.popup = G7StartRefusal.popup(sel, st.message, deps, f != null);
        st.refusalFile = f;
        st.dependents = deps;
        return st;
    }

        private static Start startCore0(Spawner sp, G7ExecLauncher.RomFinder roms, boolean enabled, BooleanSupplier g7Live, File nativeLibDir, File extVmDir, File priv, File filesDir, File cloneDir, boolean direct, boolean consent, IntSupplier runnerStatus, int usbMode, int seconds) {
        if (!validSeconds(seconds)) return new Start(false, "허용되지 않은 실행 시간 제한이라 시작하지 않았습니다.", null);
        final boolean exactNow = statsExact;   // the log header; lagfxEnv reads the same switch when the process is spawned
        final int peakNow = statsExactPeakMib;   // same: the log header and the environment use this value
        if (exactNow && !validStatsExactPeak(peakNow)) return new Start(false, "허용되지 않은 정확 통계 메모리 한도(" + peakNow + " MiB)라 시작하지 않았습니다.", null);
        final int jit = jitMb;   // one read: the check, the command line and the log header all use this value
        if (!validJitMb(jit)) return new Start(false, "허용되지 않은 JIT 크기(" + jit + " MiB)라 시작하지 않았습니다.", null);
        if (usbMode < USB_NONE || usbMode > USB_AUTOBOOT_FIX) return new Start(false, "알 수 없는 USB 모드라 시작하지 않았습니다.", null);
        if (usbMode == USB_AUTOBOOT_FIX && (direct || cloneDir == null || !"clone-001".equals(cloneDir.getName()))) return new Start(false, "E 모드(auto-boot 켜기)는 clone-001에서만 허용됩니다. 시작하지 않았습니다.", null);
        final boolean exportNow = bootEnvExport;   // one read: the check, the command line and the log use this value
        if (exportNow) usbMode = USB_NONE;   // an export-only run starts no guest, so no usb mode that edits the NVRAM (E) is passed on (checked above, then dropped to 0)
        if (exportNow && direct) return new Start(false, "부팅 환경 내보내기는 복제본 전용입니다(원본 직접 부팅에서는 허용되지 않음). 시작하지 않았습니다.", null);
        final boolean cow = !direct && cloneDir != null && G7Storage.isCowDir(cloneDir);   // a copy-on-write clone: its disk is a finished base clone (read-only) plus its own overlay (host/cow_clone.h)
        if (exportNow && cow) return new Start(false, "COW 복제본은 아직 부팅 환경 내보내기를 지원하지 않습니다(논리 디스크 읽기 미구현). 시작하지 않았습니다.", null);
        final boolean autoNow = bootEnvAuto && !direct && !cow && !exportNow;   // one read; skipped (not refused) for the original, a COW clone and the export-only run
        final int bm = bootMode;   // one read: the check, the command line and the log use this value
        { String bmWhy = G7BootMode.refuse(bm, direct, cloneDir, priv, filesDir); if (bmWhy != null) return new Start(false, bmWhy, null); }
        synchronized (G7ExecLauncher.START_LOCK) {
            String g = G7Isolation.gate(enabled, g7Live, runnerStatus);
            if (g != null) return new Start(false, g.replace("격리하지", "부팅하지").replace("아무것도 옮기지", "아무것도 시작하지"), null);
            if (!consent) return new Start(false, direct ? "원본 직접 부팅 동의가 체크되지 않아 시작하지 않았습니다." : "동의가 체크되지 않아 복제본 부팅을 시작하지 않았습니다.", null);
            if (G7Isolation.pending(priv)) return new Start(false, "끝나지 않은 격리가 있어 부팅하지 않았습니다.", null);
            if (!isPackaged(nativeLibDir)) return new Start(false, "복제본 부팅 실행 파일(" + LIB_NAME + ")이 이 빌드에 없어 시작하지 않았습니다.", null);
            final int vkd = vkDriver;   // one read: the check, the command line and the log use this value
            if (vkd < 0 || (vkd >= VK_DRIVER_FILES.length && vkd != VK_EXTERNAL)) return new Start(false, "알 수 없는 Vulkan 드라이버 선택이라 시작하지 않았습니다.", null);
            final boolean tu = vkd != 0;
            final int ram = G7GuestRam.load(priv, G7GuestRam.keyFor(cloneDir, direct));   // this VM's remembered guest RAM (default 2048; nothing valid stored = 2048), read once per start
            { String ramWhy = G7GuestRam.refusal(ram, jit, tu, G7GuestRam.mem); if (ramWhy != null) return new Start(false, ramWhy, null); }   // 3072/4096 only when this device can hold it; 2048 is never checked
            final boolean net = guestNet;   // one read
            final String exeName = runnerName(tu, net);
            if (net && !new File(nativeLibDir, net && tu ? LIB_NAME_NET_TU : LIB_NAME_NET).isFile()) return new Start(false, "게스트 인터넷 실행 파일(" + LIB_NAME_NET + ")이 이 빌드에 없어 시작하지 않았습니다. 인터넷 없이 시작하지 않았습니다.", null);
            if (tu) { String mf = missingTurnipFile(nativeLibDir, vkd, net ? LIB_NAME_NET_TU : LIB_NAME_TU); if (mf != null) return new Start(false, "Mesa Turnip 실행에 필요한 파일(" + mf + ")이 이 빌드에 없어 시작하지 않았습니다. 기본 드라이버로 바꿔 시작하지 않았습니다.", null); }
            File rom = roms.find(extVmDir, priv);
            long ecid = G7ProbeLauncher.readEcid(priv);
            if (rom == null || ecid <= 0) return new Start(false, "ROM 또는 ECID를 확인하지 못해 시작하지 않았습니다.", null);
            File cdir = null, pdir;
            try { cdir = direct ? null : cloneDir.getCanonicalFile(); pdir = priv.getCanonicalFile(); } catch (IOException e) { return new Start(false, "경로를 확인하지 못해 시작하지 않았습니다.", null); }
            String bad = direct ? G7Clone.validateOriginal(pdir, ecid) : cow ? G7CowClone.validate(cdir, pdir, ecid) : G7Clone.validate(cdir, pdir, ecid);
            G7CrashLog.step("BOOT-STEP-03", "disk/AUX/COW validation " + (bad == null ? "passed" : "refused"));
            if (bad != null) return new Start(false, (direct ? "원본 설치 쌍으로 부팅하지 않았습니다: " : "이 복제본으로 부팅하지 않았습니다: ") + bad, null);
            if (direct && !exportNow) {   // the same protection for the ORIGINAL pair: COW clones that use it as their base need it unchanged
                List<String> odeps = G7Storage.cowDependents(new File(pdir, "clones"), G7Storage.ORIGINAL_BASE);
                if (!odeps.isEmpty() && !(odeps.size() == 1 && odeps.get(0).equals("?") && !new File(pdir, "clones").exists())) return new Start(false, "복원 완료 원본은 COW 복제본 " + odeps + "의 기준이라 원본 직접 부팅하지 않았습니다(원본이 바뀌면 그 COW 복제본이 깨집니다). COW 복제본으로 부팅하세요.", null);
            }
            if (!direct && !cow && !exportNow) {   // (the read-only boot-environment export opens nothing for writing and creates no machine, so it is allowed) a base that COW clones depend on is read-only for as long as one exists: a normal (writing) boot would change the disk under them
                List<String> deps = G7Storage.cowDependents(new File(pdir, "clones"), cdir.getName());
                if (!deps.isEmpty()) return new Start(false, cdir.getName() + "은(는) COW 복제본 " + deps + "의 기준이라 일반 부팅하지 않았습니다(디스크가 바뀌면 그 COW 복제본이 깨집니다). COW 복제본으로 부팅하거나, 그 COW 복제본을 먼저 삭제하세요.", null);
            }
            final G7RunId rid = G7RunId.begin(filesDir, System.currentTimeMillis(), direct ? "original" : cdir.getName(), direct ? "n/a" : originAtStart(pdir, cdir.getName()));   // the ONE clock read of this run: VM log, GPU log, dump folder and export all carry it
            File log = new File(filesDir, rid.cbootName());
            vmLogName = log.getName();
            OutputStream logOut;
            try { logOut = Files.newOutputStream(log.toPath(), StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE); }
            catch (IOException e) { return new Start(false, "로그 파일을 열지 못해 시작하지 않았습니다.", null); }
            List<String> cmd = new ArrayList<>();
            cmd.add(new File(nativeLibDir, exeName).getPath());
            cmd.add("--shm"); cmd.add(new File(filesDir, "g7_cloneboot.shm").getPath());
            cmd.add("--rom"); cmd.add(rom.getPath());
            if (direct) cmd.add("--direct"); else { cmd.add(cow ? "--cow-clone-dir" : "--clone-dir"); cmd.add(cdir.getPath()); }
            cmd.add("--ecid-dir"); cmd.add(pdir.getPath());   // plain canonical paths: the runner refuses anything else
            cmd.add("--seconds"); cmd.add(String.valueOf(seconds));   // 0 = no limit (the runner then waits for the stop request, a guest end or a fatal error)
            cmd.addAll(java.util.Arrays.asList(G7GuestRam.runnerArgs(ram))); cmd.add("--cpus"); cmd.add(String.valueOf(validCpus(cpus) ? cpus : CPUS)); cmd.add("--disk-vectored"); cmd.add(validDiskVectored(diskVectored) ? diskVectored : "0"); cmd.add("--jit-mb"); cmd.add(String.valueOf(jit));   // validated against JIT_MB_CHOICES above; default 256
            cmd.add("--usb-mode"); cmd.add(String.valueOf(usbMode));
            { final String dm = displayModeArg(displayModeIdx); if (dm != null) { cmd.add("--mode"); cmd.add(dm); } }   // experimental, default OFF: the size the display offers the guest
            cmd.add("--perf-dir"); cmd.add(new File(filesDir, rid.perfDirName()).getPath());   // g7_perf.csv + g7_perf_summary.json of this run (host/g7_perf.h): small, independent of the 2+6 MiB log cap, put into the crash export
            cmd.add("--stop-wait-ms"); cmd.add(String.valueOf(RUNNER_STOP_WAIT_MS));   // the runner waits for quiesce and the final flush this long (bounded, <= 600000 by the runner)
            if (holdLastSurface) cmd.add("--hold-last-surface");
            if (screenHistory) { cmd.add("--screen-history-dir"); cmd.add(new File(filesDir, "g7_screen_history_" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.US).format(new java.util.Date())).getPath()); }
            if (frameCapture) { cmd.add("--frame-capture-dir"); cmd.add(new File(filesDir, "g7_frame_capture_" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.US).format(new java.util.Date())).getPath()); }
            if (shmFrameMs >= 16 && shmFrameMs <= 1000) { cmd.add("--shm-frame-ms"); cmd.add(Integer.toString(shmFrameMs)); }
            if (frameFileAutoMs > 0) { cmd.add("--frame-file-auto-ms"); cmd.add(Integer.toString(frameFileAutoMs)); }
            if (pointerOverlay) cmd.add("--pointer-overlay");
            if (nvramCapture) cmd.add("--nvram-capture");
            if (exportNow) cmd.add("--boot-env-export");
            if (autoNow) cmd.add("--boot-env-auto");
            if (xhciIntrZero) cmd.add("--xhci-intr-zero");
            if (usbTablet) cmd.add("--usb-tablet");
            cmd.add("--boot-mode"); cmd.add(G7BootMode.runnerName(bm));   // only "normal" can get here (G7BootMode.refuse above); the runner refuses the others as well
            lastRunConfig = (direct ? "direct=original" : "clone=" + cloneDir.getName()) + "; " + rid.configText() + "; usb_mode=" + usbMode + (exportNow ? "; boot_env_export=ON(read-only export, no machine)" : "") + "; boot_env_auto=" + (autoNow ? "ON(read-only record before and after the run)" : bootEnvAuto ? "skipped(" + (direct ? "original boot" : cow ? "COW clone" : "export-only run") + ")" : "OFF") + "; xhci_intr_zero=" + (xhciIntrZero ? "on" : "off") + "; usb_tablet=" + (usbTablet ? "on" : "off") + "; boot_mode=" + G7BootMode.runnerName(bm) + "; vk_driver=" + vkDriverName(vkd) + "; rom_sha256=" + sha256Of(rom) + "; rom_bytes=" + rom.length() + (deviceTag.isEmpty() ? "" : "; device=" + deviceTag);   // log text only: lets the export read the run's own options
            Process p;
            profileMismatch = null; if (direct) profileValues = null;
            spawningRun = rid;
            G7CrashLog.step("BOOT-STEP-04", "command and environment built, spawning the runner");
            try { p = sp.spawn(cmd); }
            catch (IOException | RuntimeException e) { try { logOut.close(); } catch (IOException ignored) { } G7CrashLog.record(Thread.currentThread().getName(), e); return new Start(false, "실행 파일을 시작하지 못했습니다: " + G7ExecLauncher.mask(String.valueOf(e.getMessage()), ecid), null); }
            finally { spawningRun = null; }
            G7CrashLog.step("BOOT-STEP-06", "runner process created (VM, Vulkan and iBoot steps are in the run log)");
            final Run run = new Run(p, log.getName());
            if (autoNow) { String ln = log.getName(); run.bootEnv = new G7BootEnvAuto(new File(filesDir, G7BootEnvAuto.PREFIX + ln.substring("g7_cboot_".length(), ln.length() - ".txt".length()))); }
            synchronized (run.logLock) { run.log = logOut; }
            run.put(rid.headerLine(), true);   // FIRST line of the VM log: the run id, the clone and where the clone came from at the start
            G7ExecLauncher.OTHER_LIVE = G7CloneBoot::hasLive;
            CURRENT = run;
            watch(run, p, ecid, jit, exactNow, peakNow);
            return new Start(true, direct ? "원본 설치 쌍을 직접 부팅하기 시작했습니다. 이 실행은 원본 디스크와 AUX에 기록합니다." : "복제본(" + cloneDir.getName() + ") 부팅을 시작했습니다. 원본 설치 쌍은 사용하지 않습니다.", run);
        }
    }

    /** Where the clone came from, as recorded when the run starts: "install-pair/done", "clone-001/in_progress", or "no record". Read only. */
    static String originAtStart(File priv, String cloneName) {
        String[] oi = G7Clone.originInfoOf(priv, cloneName);
        if (oi == null || oi[0] == null) return "no record";
        return oi[0] + (oi[1] == null ? "" : "/" + oi[1]);
    }

    private static void watch(final Run run, final Process p, final long ecid, final int jit, final boolean exact, final int peakNow) {
        final Thread reader = new Thread(() -> {
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8))) {
                run.put("g7-cboot-start: " + System.currentTimeMillis() + "\n", true);
                run.put("g7-gpu-options: " + lastGpuNote + "\n", true);
                run.put("g7-run-config: " + lastRunConfig + "\n", true);
                for (String pl : G7BootProfile.logLines(profileValues, profileMismatch)) run.put(pl + "\n", true);
                run.put("g7-lagfx-log: " + (lastLagfxLogName.isEmpty() ? "(none: this runner build gets no LAGFX_LOG_FILE)" : lastLagfxLogName) + " (the GPU log of this run)\n", true);
                run.put("g7-perf-config: vcpus=" + (validCpus(cpus) ? cpus : CPUS) + " lagfx_log_level=" + (validLogLevel(logLevel) ? logLevel : "info") + " wb_dirty=" + (validWbDirty(wbDirty) ? wbDirty : "0") + " disk_vectored=" + (validDiskVectored(diskVectored) ? diskVectored : "0") + " lock_narrow=" + (validLockNarrow(lockNarrow) ? lockNarrow : "0") + " wb_audit=" + (validWbAudit(wbAudit) ? wbAudit : "0") + "\n", true);
                run.put("g7-jit-config: jit_mb=" + jit + (jit == JIT_MB_DEFAULT ? " (default)" : " (chosen on the start dialog; runner --jit-mb " + jit + ")") + " jit_exact=" + (exact ? "ON" : "OFF") + " jit_exact_peak_mib=" + (exact ? statsExactPeakName(peakNow) : "n/a") + "\n", true);
                run.put(engineDiagLine(exact), true);
                String line;
                while ((line = r.readLine()) != null) {
                    line = G7ExecLauncher.mask(line, ecid);
                    { G7BootEnvAuto be = run.bootEnv; if (be != null && be.feed(line)) continue; }   // the record's own lines go to its files, not into the VM log
                    G7BootStage.Stage s = run.stages.feed(line, System.currentTimeMillis() - run.t0);
                    if (line.startsWith("ui_runner_vm_clone FRAMEFILE ")) {   // integ7b T9: the full-resolution picture is a FILE in the app's files folder (host/g7_frame_file.h); this short line only says it is there. Not the hex path.
                        G7FrameFile.Info fi = G7FrameFile.parseLine(line);
                        if (fi != null) { run.put("g7-frame-file: " + fi.w + "x" + fi.h + " seq=" + fi.seq + " (" + G7FrameFile.NAME + ", full resolution, BGRA)\n", false); run.frameFile = fi; }
                        else run.put("g7-frame-file: runner answer not usable: " + (line.length() > 160 ? line.substring(0, 160) : line) + "\n", false);
                        continue;
                    }
                    if (line.startsWith("ui_runner_vm_clone FRAME ")) {   // the picture is kept in memory for the screen, never written; the log gets a short line without the pixels
                        Frame f = parseFrame(line);
                        run.frameAnsweredMs = System.currentTimeMillis();
                        if (f != null) { run.frameNote = "마지막 응답: 화면 있음(" + f.cls + ")"; run.frame = f; run.put("g7-frame: src=" + f.srcW + "x" + f.srcH + " out=" + f.w + "x" + f.h + " class=" + f.cls + " nonblack_pct=" + f.nonblackPct + " colors=" + f.colors + " (estimate from pixel statistics only)\n", false); }
                        else { String rest = line.substring("ui_runner_vm_clone FRAME ".length()); run.frameNote = "러너 응답: 아직 보낼 화면이 없습니다(" + (rest.length() > 120 ? rest.substring(0, 120) : rest) + "). 게스트가 화면을 아직 내지 않았거나 프레임이 0개일 수 있습니다."; run.put("g7-frame: " + run.frameNote + "\n", false); }
                        continue;
                    }
                    if (line.startsWith("ui_runner_vm_clone VERDICT:")) run.verdictLine = line;
                    if (line.startsWith("ui_runner_vm_clone RESULT:")) run.resultLine = line;
                    if (line.startsWith("ui_runner_vm_clone INJECT") || line.startsWith("ui_runner_vm_clone g7-input:")) run.injectNote(line.substring("ui_runner_vm_clone ".length()));
                    { String rj = rejectedInject(line); if (rj != null) { run.injectRejected = rj; run.injectRejectedCount++; } }   // REJECTED, refused (queue full too) and stale: all one "rejected" path
                    run.mon.feed(line, System.currentTimeMillis());
                    run.put(line + "\n", false);
                    if (s != null) run.put("g7-stage: " + s.name().toLowerCase() + " first seen at " + (System.currentTimeMillis() - run.t0) / 1000 + "s (estimate)\n", true);
                }
            } catch (IOException ignored) { }
        }, "g7-cboot-out");
        reader.start();
        final Thread poller = new Thread(() -> {   // one status line from the runner every STATUS_EVERY_MS (its frame and disk-write counters; the screen stage comes from it)
            try {
                while (!run.finished) {
                    Thread.sleep(STATUS_EVERY_MS);
                    if (run.finished) break;
                    try { OutputStream o = p.getOutputStream(); o.write("status\nframe\n".getBytes(StandardCharsets.US_ASCII)); o.flush(); } catch (IOException e) { break; }
                }
            } catch (InterruptedException ignored) { }
        }, "g7-cboot-status");
        poller.setDaemon(true); poller.start();
        new Thread(() -> {
            int code;
            try { code = p.waitFor(); } catch (InterruptedException e) { code = -1; }
            try { reader.join(5000); } catch (InterruptedException ignored) { }
            run.exitCode = code;
            { G7BootEnvAuto be = run.bootEnv; if (be != null) { be.finish(code, run.cancelled); run.put("g7-bootenv-record: folder=" + be.dir().getName() + " (before.txt, after.txt, diff.txt, info.txt; read-only, no raw NVRAM bytes)\n", true); } }
            { String il = run.inputFinalLine(); if (il != null) run.put(il, true); }
            run.put("g7-cboot-exit: " + code + (run.cancelled ? " (cancelled)" : "") + "\n" + run.stages.summary() + "\ng7-cboot-verdict: " + run.verdict() + "\n", true);
            synchronized (run.logLock) { try { if (run.log != null) run.log.close(); } catch (IOException ignored) { } run.log = null; }
            run.finished = true;
            poller.interrupt();
        }, "g7-cboot-wait").start();
    }
}
