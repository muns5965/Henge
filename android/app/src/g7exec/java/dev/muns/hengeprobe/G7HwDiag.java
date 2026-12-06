package dev.muns.hengeprobe;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/**
 * [G7-EXEC] ONE button for the diagnostics that need no macOS boot: (1) ARM64 memory-order litmus, CPU part (libg7arm64litmus.so --quick --no-gpu), (2) Vulkan GPU-to-CPU write-back visibility
 * (the same program, --quick --gpu-only), (3) host-memory import / AHardwareBuffer probe (libg7extmem.so). They run one after the other (they share the GPU and the CPUs), each through the one bounded
 * child runner of G7GpuCompat, and ONE zip holds every report plus a summary.txt with a PASS / FAIL / INCONCLUSIVE / SKIP / ERROR line per diagnostic. A program that is not packaged is listed as
 * "not packaged", never skipped silently. A PASS means "no error under these conditions in this one run", never a proof. Touches no clone, ROM or disk image.
 */
final class G7HwDiag {
    static final String ZIP_PREFIX = "g7_hwdiag_";
    static final int TIMEOUT_S = 300;
    private G7HwDiag() {}

    static final class Step {
        final String id, label, exe; final String[] args;
        Step(String id, String label, String exe, String... args) { this.id = id; this.label = label; this.exe = exe; this.args = args; }
    }
    static final Step[] STEPS = {
        new Step("litmus_cpu", "ARM64 메모리 순서(litmus, CPU)", G7GpuCompat.LITMUS_LIB, "--quick", "--no-gpu"),
        new Step("litmus_vulkan", "Vulkan GPU→CPU 메모리 가시성", G7GpuCompat.LITMUS_LIB, "--quick", "--gpu-only"),
        new Step("extmem", "외부 메모리·AHardwareBuffer 지원 검사", G7GpuCompat.EXTMEM_LIB),
    };

    static final class Result { final File zip; final String summary; final int ran, notPackaged; Result(File zip, String summary, int ran, int np) { this.zip = zip; this.summary = summary; this.ran = ran; this.notPackaged = np; } }
    interface Progress { void step(String text); }

    static Result runAll(File nativeLibDir, File outDir, String deviceId, String libId, Progress pr) throws IOException, InterruptedException {
        StringBuilder sum = new StringBuilder("g7-hwdiag: " + new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date()) + " | 기기: " + deviceId + " | lagfx " + libId + "\n");
        List<File> reports = new ArrayList<>(); int ran = 0, np = 0;
        for (Step s : STEPS) {
            if (nativeLibDir == null || !new File(nativeLibDir, s.exe).isFile()) { sum.append(s.label).append(": 이 APK에 없음(실행하지 않음) [SKIP]\n"); np++; continue; }
            if (pr != null) pr.step("진단 중: " + s.label + " (" + (ran + 1) + "번째, 최대 " + TIMEOUT_S + "초)…");
            G7GpuCompat.Result r = G7GpuCompat.runTool(nativeLibDir, 0, s.exe, s.args, G7GpuCompat.DIAG_PREFIX + s.id + "_", "g7-hwdiag-" + s.id, outDir, deviceId, libId, TIMEOUT_S);
            ran++;
            sum.append(s.label).append(": ").append(r.verdict).append(" | 종료코드 ").append(r.exitCode).append(r.file != null ? " | " + r.file.getName() : " | 보고 파일 저장 실패").append('\n');
            if (r.file != null) reports.add(r.file);
        }
        sum.append("(한 번씩 실행한 기록입니다. PASS는 이 조건에서 오류가 관측되지 않았다는 뜻이며 증명이 아닙니다. 외부 메모리 검사는 합격/불합격이 아니라 지원 여부 기록입니다.)\n");
        File zip = new File(outDir, ZIP_PREFIX + System.currentTimeMillis() + ".zip");
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(zip))) {
            z.putNextEntry(new ZipEntry("summary.txt")); z.write(sum.toString().getBytes(StandardCharsets.UTF_8)); z.closeEntry();
            for (File f : reports) {
                z.putNextEntry(new ZipEntry(f.getName()));
                try (java.io.FileInputStream in = new java.io.FileInputStream(f)) { byte[] b = new byte[16384]; int n; while ((n = in.read(b)) > 0) z.write(b, 0, n); }
                z.closeEntry();
            }
        }
        return new Result(zip, sum.toString(), ran, np);
    }
}
