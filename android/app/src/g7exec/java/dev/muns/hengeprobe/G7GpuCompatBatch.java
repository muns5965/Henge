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
 * [G7-EXEC] ONE action for the independent GPU test (#9 draw, #11 framebuffer fetch / removal reference, #32 MSAA resolve all live in the same probe): runs the probe on EVERY driver this APK packages
 * (system, then Turnip, then Turnip a8xx), one after the other (never in parallel: they share the GPU), and writes ONE zip with every report plus a summary.txt that states, per driver, the case outcomes
 * and how the child ended. A driver that is not packaged is listed as "not packaged", never skipped silently. Touches no clone, ROM or disk image. The summary is a record of what ran, not a verdict.
 */
final class G7GpuCompatBatch {
    static final String ZIP_PREFIX = "g7_gpucompat_all_";
    private G7GpuCompatBatch() {}

    static final class Result { final File zip; final String summary; final int ran, notPackaged; Result(File zip, String summary, int ran, int np) { this.zip = zip; this.summary = summary; this.ran = ran; this.notPackaged = np; } }

    interface Progress { void step(String text); }

    static Result runAll(File nativeLibDir, File outDir, String deviceId, String libId, Progress pr) throws IOException, InterruptedException {
        StringBuilder sum = new StringBuilder("g7-gpucompat-batch: " + new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date()) + " | 기기: " + deviceId + " | lagfx " + libId + "\n");
        List<File> reports = new ArrayList<>(); int ran = 0, np = 0;
        for (int vk = 0; vk < G7CloneBoot.VK_DRIVER_FILES.length; vk++) {
            String name = G7CloneBoot.vkDriverName(vk);
            if (!G7GpuCompat.isPackaged(nativeLibDir, vk)) { sum.append(name).append(": 이 APK에 없음(실행하지 않음)\n"); np++; continue; }
            if (pr != null) pr.step("GPU 호환 검사 중: " + name + " (" + (ran + 1) + "번째)…");
            G7GpuCompat.Result r = G7GpuCompat.run(nativeLibDir, vk, outDir, deviceId, libId);
            ran++;
            sum.append(name).append(": ").append(r.verdict).append(" | 종료코드 ").append(r.exitCode).append(r.file != null ? " | " + r.file.getName() : " | 보고 파일 저장 실패").append('\n');
            if (r.file != null) reports.add(r.file);
        }
        sum.append("(한 번씩 실행한 기록입니다. 판정이 아니며, 재현성은 같은 시험을 반복해야 알 수 있습니다.)\n");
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
