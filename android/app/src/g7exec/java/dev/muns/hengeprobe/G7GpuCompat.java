package dev.muns.hengeprobe;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

/**
 * [G7-EXEC] GPU compat probe WITHOUT a virtual machine and without any lagfx translation: libg7gpucompat.so (tools/gpu-compat/gpucompat.c of libapplegfx-vulkan) renders a known pattern,
 * waits for the fence with a bounded timeout, reads the image back and compares pixels, for: a plain draw, framebuffer fetch through a render-pass input attachment, framebuffer fetch through
 * dynamic-rendering local read, and fragment-stage subgroup ops (also pinned to 32). Because no translated shader is involved, a FAIL / FENCE_TIMEOUT / DEVICE_LOST here is the driver, not our code.
 * vkDriver 0 = the system driver (libg7gpucompat.so), 1 / 2 = the two Turnip builds (libg7gpucompat_tu.so through libadrenotools). One child process, bounded output, report saved to
 * g7_gpucompat_<ms>.txt in the app's files folder. Touches no clone, no ROM, no disk image.
 */
final class G7GpuCompat {
    static final String LIB_NAME = "libg7gpucompat.so";
    static final String LIB_NAME_TU = "libg7gpucompat_tu.so";
    static final String LOG_PREFIX = "g7_gpucompat_";
    static final int MAX_OUT = 256 * 1024;
    static int timeoutS = 120;   // whole child; every case inside it has its own 5 s fence wait. Not final only so the JVM test can use a short one
    private G7GpuCompat() {}

    static String exeName(int vk) { return vk >= 1 && vk < G7CloneBoot.VK_DRIVER_FILES.length ? LIB_NAME_TU : LIB_NAME; }
    static boolean isPackaged(File nativeLibDir, int vk) {
        return nativeLibDir != null && new File(nativeLibDir, exeName(vk)).isFile() && (vk < 1 || G7CloneBoot.missingTurnipFile(nativeLibDir, vk, LIB_NAME_TU) == null);
    }

    static final class Result {
        final boolean ran; final int exitCode; final String text; final File file; final String verdict;
        Result(boolean ran, int exitCode, String text, File file, String verdict) { this.ran = ran; this.exitCode = exitCode; this.text = text; this.file = file; this.verdict = verdict; }
    }

    /** One line summarising the child's output: the case outcomes in order, then how it ended. Never says PASS for a run that did not reach its RESULT line. */
    static String verdict(String out, int exit, boolean timedOut) {
        List<String> cases = new ArrayList<>(); String result = null;
        for (String ln : out.split("\n")) {
            String[] w = ln.trim().split("\\s+");
            if (w.length >= 2 && ln.startsWith("RESULT")) result = ln.trim();
            else if (w.length >= 2 && w[0].matches("[a-z0-9_]+") && w[1].matches("PASS|FAIL|FENCE_TIMEOUT|DEVICE_LOST|UNSUPPORTED|ERROR")) cases.add(w[0] + "=" + w[1]);
        }
        String ended = timedOut ? "시간 초과로 종료(자식 프로세스 트리 종료)" : result != null ? result : "RESULT 줄 없음(비정상 종료, 코드 " + exit + ")";
        if (out.contains("TURNIP INIT FAILED")) ended = "Turnip 초기화 실패(드라이버를 불러오지 못함): " + ended;
        return (cases.isEmpty() ? "케이스 결과 없음" : String.join(", ", cases)) + " | " + ended;
    }

    /** Runs the probe once on the chosen driver and saves the report. Never throws for a child failure: that is the result. */
    static Result run(File nativeLibDir, int vk, File outDir, String deviceId, String libId) throws IOException, InterruptedException {
        return runTool(nativeLibDir, vk, null, null, LOG_PREFIX, "g7-gpucompat", outDir, deviceId, libId, timeoutS);
    }

    /** The same bounded child runner for the other VM-free diagnostics (ARM64 litmus, external-memory probe): exeOverride = the packaged program name, args = its fixed arguments (never user text). */
    static Result runTool(File nativeLibDir, int vk, String exeOverride, String[] args, String logPrefix, String tag, File outDir, String deviceId, String libId, int tmo) throws IOException, InterruptedException {
        final int timeoutS = tmo;
        if (exeOverride != null ? !(nativeLibDir != null && new File(nativeLibDir, exeOverride).isFile()) : !isPackaged(nativeLibDir, vk)) return new Result(false, -5, "이 APK에는 선택한 드라이버용 GPU 호환 검사 실행 파일(" + exeName(vk) + ") 또는 드라이버 파일이 없습니다.", null, "없음");
        File exe = new File(nativeLibDir, exeOverride != null ? exeOverride : exeName(vk));
        java.util.List<String> cmd = new ArrayList<>(); cmd.add(exe.getPath()); if (args != null) for (String a : args) cmd.add(a);
        ProcessBuilder pb = new ProcessBuilder(cmd).redirectErrorStream(true);
        if (vk >= 1) {   // its libraries are in its own folder (exec does not search the app's native library directory); the driver name is one of two fixed names, validated again by the runner
            pb.environment().put("LD_LIBRARY_PATH", nativeLibDir.getPath());
            pb.environment().put("G7_TURNIP_DRIVER", G7CloneBoot.VK_DRIVER_FILES[vk]);
        }
        Process p = pb.start();
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        Thread rd = new Thread(() -> { try (InputStream in = p.getInputStream()) { byte[] t = new byte[8192]; int n; while ((n = in.read(t)) > 0) if (b.size() < MAX_OUT) b.write(t, 0, Math.min(n, MAX_OUT - b.size())); } catch (IOException ignored) {} }, "g7-gpucompat-rd");
        rd.start();
        int ec; boolean timedOut = false; String kill = "";
        try {
            if (p.waitFor(timeoutS, TimeUnit.SECONDS)) ec = p.exitValue(); else { timedOut = true; ec = -2; kill = G7PipeRepro.killTree(p); }
        } catch (InterruptedException e) { G7PipeRepro.killTree(p); throw e; }
        rd.join(2000);
        String out = new String(b.toByteArray(), StandardCharsets.UTF_8);
        String v = exeOverride == null ? verdict(out, ec, timedOut) : toolVerdict(exeOverride, out, ec, timedOut);
        String stamp = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date());
        String text = tag + ": " + stamp + " | 드라이버 선택: " + G7CloneBoot.vkDriverName(vk) + " | lagfx " + libId + " | 기기: " + deviceId + "\n"
            + tag + "-verdict: " + v + "\n" + (kill.isEmpty() ? "" : tag + "-kill: " + kill + "\n") + "---- 실행 파일 출력 ----\n" + out
            + (out.endsWith("\n") || out.isEmpty() ? "" : "\n") + "(이 결과는 기기에서 실제로 실행한 값이며, VM·번역 코드는 관여하지 않음. 한 번의 실행이라 재현성은 별도 확인 필요)\n";
        File f = new File(outDir, logPrefix + System.currentTimeMillis() + ".txt");
        try (java.io.FileOutputStream fo = new java.io.FileOutputStream(f)) { fo.write(text.getBytes(StandardCharsets.UTF_8)); } catch (IOException e) { f = null; }
        return new Result(true, ec, text, f, v);
    }

    static final String LITMUS_LIB = "libg7arm64litmus.so", EXTMEM_LIB = "libg7extmem.so";
    static final String DIAG_PREFIX = "g7_diag_";

    /** Verdict line for the VM-free diagnostics. Litmus: PASS only with "overall PASS" AND on ARM64; an x86 run, a relaxed control that never showed anything, a missing Vulkan or a missing summary is INCONCLUSIVE / SKIP, a violation or error is FAIL.
     *  Extmem: its own extmem-summary line is the result (a refused import is a RESULT, not a failure); no summary = ERROR. */
    static String toolVerdict(String exe, String out, int exit, boolean timedOut) {
        if (timedOut) return "ERROR: 시간 초과로 종료(자식 프로세스 트리 종료)";
        if (EXTMEM_LIB.equals(exe)) {
            String sum = null; for (String ln : out.split("\n")) if (ln.startsWith("extmem-summary:")) sum = ln.trim();
            return sum != null && exit == 0 ? "결과(합격/불합격 아님): " + sum : "ERROR: extmem-summary 줄 없음(비정상 종료, 코드 " + exit + ")";
        }
        String summary = null, detect = null; boolean gpuSkipped = out.contains("GPU part SKIPPED");
        for (String ln : out.split("\n")) { if (ln.startsWith("==== summary:")) summary = ln.trim(); else if (ln.startsWith("detection ability")) detect = ln.trim(); }
        if (summary == null) return "ERROR: summary 줄 없음(비정상 종료, 코드 " + exit + ")";
        if (summary.contains("overall VIOLATION") || exit != 0) return "FAIL: " + summary;
        boolean arm = !out.contains("THIS IS NOT AN ARM64 RUN");
        if (!arm) return "INCONCLUSIVE: ARM64 실행이 아님 | " + summary;
        if (detect != null && detect.contains("no-reordering-observed")) return "INCONCLUSIVE: 순서 위반 검출 능력 불충분(완화 대조군에서 위반이 관측되지 않음, 통과가 곧 증명은 아님) | " + summary;
        if (summary.contains("overall PASS-WITH-GAPS")) return "INCONCLUSIVE: 일부 시험이 SKIP/오류 | " + summary;
        return (gpuSkipped ? "PASS(GPU 부분 SKIP): " : "PASS(이 실행 조건에서 오류 없음, 증명 아님): ") + summary + (detect != null ? " | " + detect : "");
    }
}
