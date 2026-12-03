package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;

/** G7CrashLog on a plain JVM: the uncaught handler writes before the old handler runs, a failing write never throws, the last entry and the step file survive a "restart". */
public class G7CrashLogTest {
    static int fail = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fail++; }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("g7crash").toFile();
        final boolean[] prevRan = {false};
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> prevRan[0] = true);   // stands in for the system handler
        check("nothing recorded before install: no entry, no steps", G7CrashLog.lastEntry(d, 1000).isEmpty() && G7CrashLog.steps(d).isEmpty());
        G7CrashLog.record("x", new RuntimeException("before install"));   // dir not set yet: silently nothing
        check("record before install writes nothing and does not throw", !new File(d, G7CrashLog.FILE).exists());
        G7CrashLog.install(d);
        G7CrashLog.install(new File(d, "other"));   // second call ignored
        G7CrashLog.step("BOOT-STEP-01", "pressed");
        G7CrashLog.step("BOOT-STEP-02", "settings");
        G7CrashLog.step("BOOT-STEP-03", "validated");
        check("step file keeps the order, one line per step", G7CrashLog.steps(d).split("\n").length == 3 && G7CrashLog.steps(d).contains("BOOT-STEP-03 validated"));
        G7CrashLog.step("BOOT-STEP-01", "second start");
        check("BOOT-STEP-01 starts a new file (the old run's steps are gone)", G7CrashLog.steps(d).split("\n").length == 1 && G7CrashLog.steps(d).contains("second start"));
        Thread t = new Thread(() -> { throw new IllegalStateException("boom in worker"); }, "g7-test-worker");
        t.start(); t.join();
        check("an uncaught thread exception reaches the previous handler (system behaviour unchanged)", prevRan[0]);
        String last = G7CrashLog.lastEntry(d, 4000);
        check("the entry names the thread, the exception and the last step", last.contains("g7-test-worker") && last.contains("boom in worker") && last.contains("IllegalStateException") && last.contains("BOOT-STEP-01"));
        G7CrashLog.record("main", new RuntimeException("second"));
        String l2 = G7CrashLog.lastEntry(d, 4000);
        check("a later entry replaces the shown one, the earlier stays in the file", l2.contains("second") && !l2.contains("boom in worker") && new String(Files.readAllBytes(new File(d, G7CrashLog.FILE).toPath())).contains("boom in worker"));
        check("a long entry is cut to the asked length", G7CrashLog.lastEntry(d, 20).length() <= 21);
        // size cap: the file starts over instead of growing without limit
        for (int i = 0; i < 400; i++) G7CrashLog.record("fill", new RuntimeException("fill " + i + " " + "x".repeat(200)));
        check("the file stays within about the cap", new File(d, G7CrashLog.FILE).length() <= G7CrashLog.MAX + 8192);
        // write failure: the directory disappears, nothing throws
        for (File f : d.listFiles()) f.delete(); d.delete();
        boolean threw = false;
        try { G7CrashLog.record("x", new RuntimeException("no dir")); G7CrashLog.step("BOOT-STEP-01", "no dir"); G7CrashLog.mark("m"); } catch (Throwable e) { threw = true; }
        check("writing into a missing directory never throws", !threw);
        check("reading from a missing directory gives empty text", G7CrashLog.lastEntry(d, 100).isEmpty() && G7CrashLog.steps(d).isEmpty());
        System.out.println(fail == 0 ? "G7 CRASHLOG OK (0 failed)" : "G7 CRASHLOG FAILED " + fail);
        System.exit(fail == 0 ? 0 : 1);
    }
}
