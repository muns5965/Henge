package dev.muns.hengeprobe;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Keeps the reason of an app crash across the restart. Android's own "keeps stopping" dialog says nothing; this writes the uncaught Java exception
 * (thread, stack, the last breadcrumb) to g7_app_crash.txt in the app's private files BEFORE the process dies, and hands the exception on to the
 * previous handler so the system behaviour does not change. Native crashes (SIGSEGV in the app process) cannot be caught here: they are only visible
 * as the CRASH_NATIVE record of the exit-info screen. No Android classes: runs on a plain JVM.
 */
public final class G7CrashLog {
    private G7CrashLog() {}
    static final String FILE = "g7_app_crash.txt";
    static final long MAX = 64 * 1024;
    private static volatile String lastMark = "";
    private static volatile File dir;

    /** What the app was about to do (e.g. "boot start pressed clone=clone-005"). Kept in memory and written with a crash. */
    public static void mark(String what) { lastMark = new SimpleDateFormat("HH:mm:ss", Locale.US).format(new Date()) + " " + what; }

    /** Installs the handler once; later calls do nothing. */
    public static synchronized void install(File filesDir) {
        if (dir != null) return;
        dir = filesDir;
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            record(t == null ? "?" : t.getName(), e);
            if (prev != null) prev.uncaughtException(t, e);
        });
    }

    /** Writes one entry (also used for exceptions the app caught and shows on screen). Never throws. */
    public static void record(String thread, Throwable e) {
        try {
            File d = dir; if (d == null) return;
            File f = new File(d, FILE);
            StringWriter sw = new StringWriter(); e.printStackTrace(new PrintWriter(sw));
            String entry = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date()) + " thread=" + thread + " last=" + lastMark + "\n" + sw + "\n";
            byte[] b = entry.getBytes(StandardCharsets.UTF_8);
            boolean fresh = f.length() + b.length > MAX;   // a full file starts over: the newest entries matter
            try (FileOutputStream o = new FileOutputStream(f, !fresh)) { o.write(b); o.getFD().sync(); }
        } catch (IOException | RuntimeException ignored) { }
    }

    static final String STEPS = "g7_boot_steps.txt";
    /** Boot-start breadcrumb that survives the process: one line per step, written and synced BEFORE the step runs, so after a crash the last line is the last step entered. BOOT-STEP-01 starts a new file. Never throws. */
    public static void step(String id, String what) {
        mark(id + " " + what);
        try {
            File d = dir; if (d == null) return;
            File f = new File(d, STEPS);
            String line = new SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(new Date()) + " " + id + " " + what + "\n";
            try (FileOutputStream o = new FileOutputStream(f, !id.endsWith("-01"))) { o.write(line.getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
        } catch (IOException | RuntimeException ignored) { }
    }

    /** The step file's text for the screen, or "". */
    public static String steps(File filesDir) {
        try { File f = new File(filesDir, STEPS); return f.isFile() ? new String(java.nio.file.Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8) : ""; }
        catch (IOException | RuntimeException e) { return ""; }
    }

    /** The newest entry's first lines for the screen, or "" when there is none. */
    public static String lastEntry(File filesDir, int maxChars) {
        try {
            File f = new File(filesDir, FILE); if (!f.isFile()) return "";
            String all = new String(java.nio.file.Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
            int at = all.lastIndexOf("\n20"); String last = at < 0 ? all : all.substring(at + 1);
            return last.length() > maxChars ? last.substring(0, maxChars) + "…" : last;
        } catch (IOException | RuntimeException e) { return ""; }
    }
}
