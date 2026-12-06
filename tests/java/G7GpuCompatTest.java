package dev.muns.hengeprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;

/** G7GpuCompat on a plain JVM against FAKE runners (shell scripts): verdict parsing, never-PASS-without-RESULT, timeout kill, missing file, saved report. No Android classes. */
public class G7GpuCompatTest {
    static int fails;
    static void check(String name, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + name); if (!ok) fails++; }
    static File fake(Path dir, String body) throws IOException {
        File f = new File(dir.toFile(), G7GpuCompat.LIB_NAME);
        Files.write(f.toPath(), ("#!/bin/sh\n" + body).getBytes(StandardCharsets.UTF_8));
        if (!f.setExecutable(true)) throw new IOException("chmod");
        return f;
    }
    public static void main(String[] a) throws Exception {
        Path d = Files.createTempDirectory("g7gc"); File out = Files.createTempDirectory("g7gcout").toFile();
        check("not packaged -> no run", !G7GpuCompat.run(d.toFile(), 0, out, "dev", "sha").ran);
        check("exeName system/turnip", G7GpuCompat.exeName(0).equals("libg7gpucompat.so") && G7GpuCompat.exeName(1).equals("libg7gpucompat_tu.so") && G7GpuCompat.exeName(2).equals("libg7gpucompat_tu.so"));
        check("turnip not packaged without driver files", !G7GpuCompat.isPackaged(d.toFile(), 1));

        fake(d, "echo 'device 0: fake'\necho 'basic          PASS          px'\necho 'fbfetch_rp     FAIL          px(7,9)=1 expect 2'\necho 'fbfetch_lr     UNSUPPORTED   x'\necho 'sg_fs          FENCE_TIMEOUT no readback'\necho 'RESULT FAIL (2 failing)'\nexit 1\n");
        G7GpuCompat.Result r = G7GpuCompat.run(d.toFile(), 0, out, "S26", "abc");
        check("ran, exit 1", r.ran && r.exitCode == 1);
        check("verdict lists every case in order", r.verdict.startsWith("basic=PASS, fbfetch_rp=FAIL, fbfetch_lr=UNSUPPORTED, sg_fs=FENCE_TIMEOUT"));
        check("verdict carries RESULT line", r.verdict.contains("RESULT FAIL (2 failing)"));
        check("report has device, lagfx, raw output", r.text.contains("S26") && r.text.contains("lagfx abc") && r.text.contains("fbfetch_rp     FAIL"));
        check("report saved", r.file != null && r.file.getName().startsWith(G7GpuCompat.LOG_PREFIX) && r.file.length() > 50);

        fake(d, "echo 'basic          PASS          px'\nexit 0\n");   // child ends without RESULT: never reported as a clean run
        r = G7GpuCompat.run(d.toFile(), 0, out, "x", "y");
        check("no RESULT line is stated, not hidden", r.verdict.contains("RESULT 줄 없음"));

        fake(d, "echo 'basic          PASS          px'\nexec sleep 30\n");
        int old = G7GpuCompat.timeoutS; G7GpuCompat.timeoutS = 2;
        long t0 = System.currentTimeMillis(); r = G7GpuCompat.run(d.toFile(), 0, out, "x", "y"); long dt = System.currentTimeMillis() - t0;
        G7GpuCompat.timeoutS = old;
        check("timeout kills the child (" + dt + " ms)", dt < 15000 && r.exitCode == -2 && r.verdict.contains("시간 초과") && r.text.contains("g7-gpucompat-kill:"));

        fake(d, "echo 'g7-turnip: GPUCOMPAT TURNIP INIT FAILED (-3): no driver'\nexit 2\n");
        r = G7GpuCompat.run(d.toFile(), 0, out, "x", "y");
        check("driver init failure is named", r.verdict.contains("Turnip 초기화 실패"));

        { String L = G7GpuCompat.LITMUS_LIB, X = G7GpuCompat.EXTMEM_LIB;
          String arm = "==== summary: 14 PASS, 0 VIOLATION, 2 EXPECTED-FAIL-SEEN, 4 NOT-OBSERVED, 0 SKIPPED, 0 ERROR; overall PASS ====\ndetection ability of the negative controls: yes\n";
          check("litmus ARM64 overall PASS with a seen negative control -> PASS (not a proof)", G7GpuCompat.toolVerdict(L, arm, 0, false).startsWith("PASS"));
          check("litmus x86 run is INCONCLUSIVE, never PASS", G7GpuCompat.toolVerdict(L, "########## THIS IS NOT AN ARM64 RUN\n" + arm, 0, false).startsWith("INCONCLUSIVE"));
          check("litmus ARM64 run whose negative controls never fired is INCONCLUSIVE", G7GpuCompat.toolVerdict(L, arm.replace("controls: yes", "controls: no-reordering-observed"), 0, false).startsWith("INCONCLUSIVE"));
          check("litmus violation is FAIL", G7GpuCompat.toolVerdict(L, arm.replace("0 VIOLATION", "3 VIOLATION").replace("overall PASS", "overall VIOLATION"), 1, false).startsWith("FAIL"));
          check("litmus with gaps is INCONCLUSIVE", G7GpuCompat.toolVerdict(L, arm.replace("overall PASS", "overall PASS-WITH-GAPS"), 0, false).startsWith("INCONCLUSIVE"));
          check("litmus without a summary line is ERROR", G7GpuCompat.toolVerdict(L, "garbage\n", 139, false).startsWith("ERROR"));
          check("timeout is ERROR", G7GpuCompat.toolVerdict(L, arm, 0, true).startsWith("ERROR"));
          check("extmem summary is reported as a RESULT, not PASS/FAIL", G7GpuCompat.toolVerdict(X, "extmem-summary: dev0[x ext_host=1]\n", 0, false).startsWith("결과"));
          check("extmem without a summary is ERROR", G7GpuCompat.toolVerdict(X, "", 0, false).startsWith("ERROR")); }
        check("verdict() on empty output", G7GpuCompat.verdict("", 0, false).contains("케이스 결과 없음"));

        // batch: system driver packaged only -> turnip entries are "not packaged", zip holds summary + one report
        Path d2 = Files.createTempDirectory("g7gcb"); File out2 = Files.createTempDirectory("g7gcbo").toFile();
        fake(d2, "echo 'msaa4_resolve_rp PASS px'\necho 'RESULT PASS (1 cases)'\nexit 0\n");
        G7GpuCompatBatch.Result br = G7GpuCompatBatch.runAll(d2.toFile(), out2, "S26", "abc", null);
        check("batch ran 1, 2 not packaged", br.ran == 1 && br.notPackaged == 2);
        check("batch summary names every driver", br.summary.contains("system: msaa4_resolve_rp=PASS") && br.summary.contains("turnip: 이 APK에 없음") && br.summary.contains("turnip-a8xx: 이 APK에 없음"));
        java.util.Set<String> names = new java.util.TreeSet<>();
        try (java.util.zip.ZipFile zf = new java.util.zip.ZipFile(br.zip)) { for (java.util.Enumeration<? extends java.util.zip.ZipEntry> en = zf.entries(); en.hasMoreElements();) names.add(en.nextElement().getName()); }
        check("batch zip = summary + 1 report", names.size() == 2 && names.contains("summary.txt"));
        G7GpuCompatBatch.Result none = G7GpuCompatBatch.runAll(Files.createTempDirectory("g7gcn").toFile(), out2, "x", "y", null);
        check("batch with nothing packaged runs nothing", none.ran == 0 && none.notPackaged == 3);
        System.out.println(fails == 0 ? "ALL OK" : fails + " FAILED");
        System.exit(fails == 0 ? 0 : 1);
    }
}
