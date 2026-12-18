package dev.muns.hengeprobe;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.util.ArrayList;
import java.util.List;

/**
 * Runs libipswdl.so (host/ipsw_dl.c) as a separate process. All the download logic (Range, ETag, resume, SHA-256, free space, locking) is in that program; this class
 * only starts it, forwards its "dl: " lines and sends it SIGTERM on cancel. It holds no reference to an Activity, so a foreground service can run the same class later.
 */
final class IpswDownload {
    interface Listener {
        void onProgress(long done, long total);
        void onLine(String line);
    }

    /** Result of a run: the program's exit code (0 done, 2 refused, 3 state, 4 server, 5 interrupted, 6 hash mismatch, 7 paused, 8 stopped on request) and its last RESULT text. */
    static final class Result {
        int code = -1;
        String text = "";
        String detail = "";   // the "dl: STATUS ..." line of status()
        File log;             // this run's error log (g7_ipsw_dl_*.txt, see IpswRunLog); null when none could be made
    }

    private final File exe;
    private final File dir;
    private volatile Process proc;
    private volatile boolean cancelRequested;   // a cancel() that arrives before the process exists is kept and applied as soon as it starts
    private int parallel = 1;   // connections for --full runs (1, 2, 4 or 8; the program refuses anything else)

    void setParallel(int n) { parallel = (n == 2 || n == 4 || n == 8) ? n : 1; }

    private int recvBuffer = 0;   // 0 = the program's default (off), 1 = receive read-ahead buffer on (--recv-buffer 1), for comparing runs
    void setRecvBuffer(boolean on) { recvBuffer = on ? 1 : 0; }
    private int keepAlive = 0;    // 0 = the program's default (off: one connection per request), 1 = connection reuse on (--keepalive 1), for comparing runs
    void setKeepAlive(boolean on) { keepAlive = on ? 1 : 0; }

    private File logDir;       // where the per-run error log goes (the app's files directory); null = no log
    private String logCtx = "";   // one line about this device and build, given by the app; also handed to the program (HENGE_IPSW_CTX) for its start line
    /** Turns the per-run error log on for run(): one g7_ipsw_dl_<stamp>.txt in dir per run (IpswRunLog). ctx: model, SoC, SDK, ABI, build; no secrets. */
    void setLog(File dir, String ctx) { logDir = dir; logCtx = ctx == null ? "" : ctx; }

    IpswDownload(File exe, File dir) {
        this.exe = exe;
        this.dir = dir;
    }

    /** Blocking; call from a worker thread. stopAfter = 0: download to the end (--full); otherwise pause at that many bytes. */
    Result run(long stopAfter, Listener l) {
        List<String> cmd = new ArrayList<>();
        cmd.add(exe.getAbsolutePath());
        cmd.add("--dir"); cmd.add(dir.getAbsolutePath());
        if (stopAfter > 0) { cmd.add("--stop-after"); cmd.add(Long.toString(stopAfter)); }
        else {
            cmd.add("--full");   // to the end; the program then checks the SHA-256 and installs the file only if it matches
            cmd.add("--parallel"); cmd.add(Integer.toString(parallel));
            if (recvBuffer == 1) { cmd.add("--recv-buffer"); cmd.add("1"); }
            if (keepAlive == 1) { cmd.add("--keepalive"); cmd.add("1"); }
        }
        return exec(cmd, l, true);
    }

    /** DL-002: installs an IPSW that is already on the device, no network. The program copies src to its own temporary file in the IPSW folder while computing the SHA-256 and renames it to the
     *  final name only when size and SHA-256 are the expected ones (an existing good file stays until then; a failed or cancelled import removes its temporary copy and changes nothing else).
     *  src is a path the program (a separate process of the same app) can open: a file in the app's own folders, or "/proc/<this process id>/fd/<n>" of a document this process holds open
     *  (see docs/research/dl002-saf-import-patch.md). Blocking; call from a worker thread. Same result codes as run() (0 done, 2 refused, 3 state, 5 interrupted, 6 hash mismatch, 8 stopped). */
    Result importFrom(String src, Listener l) {
        List<String> cmd = new ArrayList<>();
        cmd.add(exe.getAbsolutePath());
        cmd.add("--dir"); cmd.add(dir.getAbsolutePath());
        cmd.add("--import-from"); cmd.add(src);
        return exec(cmd, l, true);
    }

    Result status() {
        List<String> cmd = new ArrayList<>();
        cmd.add(exe.getAbsolutePath()); cmd.add("--status"); cmd.add("--dir"); cmd.add(dir.getAbsolutePath());
        return exec(cmd, null, false);
    }

    Result deletePartial() {
        List<String> cmd = new ArrayList<>();
        cmd.add(exe.getAbsolutePath()); cmd.add("--delete-partial"); cmd.add("--dir"); cmd.add(dir.getAbsolutePath());
        return exec(cmd, null, false);
    }

    /** SIGTERM: the program flushes its state and exits with 5; a kill would also leave a consistent state, but this is the clean way. */
    void cancel() {
        cancelRequested = true;
        Process p = proc;
        if (p != null) terminate(p);
    }

    private static void terminate(Process p) {
        try {
            // Process.pid() exists from API 33 (looked up by name: the build's language level does not see it)
            if (android.os.Build.VERSION.SDK_INT >= 33) {
                long pid = (Long) Process.class.getMethod("pid").invoke(p);
                android.system.Os.kill((int) pid, android.system.OsConstants.SIGTERM);
            } else p.destroy();
        } catch (Throwable t) {
            p.destroy();
        }
    }

    private Result exec(List<String> cmd, Listener l, boolean cancellable) {
        Result r = new Result();
        IpswRunLog log = null;
        try {
            dir.mkdirs();
            if (cancellable && logDir != null) {
                log = IpswRunLog.open(logDir, System.currentTimeMillis(), logCtx, "mode=" + (cmd.contains("--import-from") ? "import" : cmd.contains("--full") ? "full" : "stop_after") + " parallel=" + parallel + " program=" + exe.getName());
                r.log = log == null ? null : log.file();
            }
            ProcessBuilder pb = new ProcessBuilder(cmd).directory(dir).redirectErrorStream(true);
            if (cancellable && !logCtx.isEmpty()) pb.environment().put("HENGE_IPSW_CTX", logCtx);
            Process p = pb.start();
            proc = p;
            if (cancellable && cancelRequested) terminate(p);   // cancel() came before the process existed (or in the gap before proc was set)
            try (BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line;
                while ((line = br.readLine()) != null) {
                    if (log != null) log.line(line);
                    if (line.startsWith("dl: g7-ipsw-")) continue;   // the error log's own lines go to the log file only, not to the screen's line list
                    if (line.startsWith("dl: PROGRESS ")) {
                        String[] f = line.substring(13).trim().split(" ");
                        if (f.length == 2 && l != null) {
                            try { l.onProgress(Long.parseLong(f[0]), Long.parseLong(f[1])); } catch (NumberFormatException ignored) { }
                        }
                    } else if (line.startsWith("dl: RESULT ")) {
                        String rest = line.substring(11);
                        int sp = rest.indexOf(' ');
                        try { r.code = Integer.parseInt(sp < 0 ? rest : rest.substring(0, sp)); } catch (NumberFormatException ignored) { }
                        r.text = sp < 0 ? "" : rest.substring(sp + 1);
                    }
                    if (l != null) l.onLine(line);
                    if (line.startsWith("dl: STATUS")) r.detail = line.substring(4);
                }
            }
            int rc = p.waitFor();
            if (r.code < 0) { r.code = rc; if (r.text.isEmpty()) r.text = "프로그램이 결과 줄 없이 끝났습니다 (종료 코드 " + rc + ")"; }
            if (log != null) { log.finish(rc, cancelRequested, r.text); log = null; }
        } catch (Exception e) {
            if (log != null) { log.failed(e, cancellable && cancelRequested); log = null; }
            if (cancellable && cancelRequested) { r.code = 5; r.text = "중단됨 (사용자 요청)"; }   // below API 33 destroy() also closes the pipe: the read then fails, which is the cancel, not an error
            else { r.code = -1; r.text = "실행 오류: " + e; }
        } finally {
            proc = null;
        }
        return r;
    }
}
