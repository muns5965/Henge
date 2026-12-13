package dev.muns.hengeprobe;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * One text log per IPSW download run (g7_ipsw_dl_<13-digit ms>.txt in the app's files directory, next to the other g7_* logs), written by IpswDownload from what libipswdl.so prints and
 * from what Java itself sees (launch, exit status, signal, the last progress). It is on for every user; it exists so that a download that failed on somebody's tablet can be told
 * apart from every other failure (DNS, connect, TLS, HTTP status, cut connection, no space, disk, Range/ETag, SHA-256, cancel, a native crash) without a debugger.
 * Rules: bounded (MAX_BYTES per file, plus RESERVE for the lines that matter; the newest KEEP files are kept, older ones are deleted when a new run starts); kept after success, failure,
 * cancel and native death; nothing here may change what the download does (every method swallows its own errors); no URL userinfo / query / fragment is ever stored (scrub()).
 * The native program writes "dl: g7-ipsw-start|storage|http|error|end: key=value ..." lines; this class strips the "dl: " and keeps them, drops the once-a-second PROGRESS and SPEED
 * lines (it remembers the last one of each) and adds g7-ipsw-launch and g7-ipsw-java-end. No Android classes: runs on a plain JVM.
 */
final class IpswRunLog {
    static final String PREFIX = "g7_ipsw_dl_";
    static final int KEEP = 5;
    static final long MAX_BYTES = 256L * 1024, RESERVE = 64L * 1024;
    static final int MAX_LINE = 1500;
    private static final Pattern NAME = Pattern.compile("g7_ipsw_dl_[0-9]{13}(-[0-9]{1,2})?\\.txt");
    private static final Pattern KV = Pattern.compile("(\\w+)=(?:\"([^\"]*)\"|(\\S*))");

    private final File file;
    private FileOutputStream out;
    private long bytes;
    private int dropped;
    private boolean nativeEnd;
    private long progressDone = -1, progressTotal = -1, progressAtMs;
    private String lastSpeed = "";
    private final long startMs;

    private IpswRunLog(File f, long startMs) { this.file = f; this.startMs = startMs; }

    /** True for the names this class creates. */
    static boolean isLogName(String n) { return n != null && NAME.matcher(n).matches(); }

    /** Creates the log of a new run and deletes the oldest ones so that at most KEEP remain. Returns null when no file can be made (the download then runs without a log). */
    static IpswRunLog open(File dir, long nowMs, String ctx, String launch) {
        try {
            if (dir == null) return null;
            dir.mkdirs();
            List<File> old = list(dir);   // oldest first
            for (int i = 0; i < old.size() - (KEEP - 1); i++) old.get(i).delete();
            File f = null;
            for (int n = 1; n <= 99 && f == null; n++) {
                File c = new File(dir, PREFIX + nowMs + (n == 1 ? "" : "-" + n) + ".txt");
                if (!c.exists()) f = c;
            }
            if (f == null) return null;
            IpswRunLog l = new IpswRunLog(f, nowMs);
            l.out = new FileOutputStream(f, false);
            l.write("g7-ipsw-launch: v=1 ts_ms=" + nowMs + " " + launch + " ctx=\"" + quote(ctx) + "\"", true);
            return l;
        } catch (Throwable t) {
            return null;
        }
    }

    File file() { return file; }

    /** All run logs in dir, oldest first (by the time stamp in the name). */
    static List<File> list(File dir) {
        List<File> r = new ArrayList<>();
        File[] all = dir == null ? null : dir.listFiles();
        if (all == null) return r;
        for (File f : all) if (f.isFile() && isLogName(f.getName())) r.add(f);
        java.util.Collections.sort(r, (a, b) -> stamp(a.getName()).compareTo(stamp(b.getName())));
        return r;
    }
    private static String stamp(String n) {   // 13 digits, then the collision number: g7_ipsw_dl_1796817826840-2.txt sorts after g7_ipsw_dl_1796817826840.txt
        String s = n.substring(PREFIX.length(), n.length() - 4);
        return s.length() > 13 ? s : s + "-0";
    }
    static File newest(File dir) { List<File> l = list(dir); return l.isEmpty() ? null : l.get(l.size() - 1); }

    /** Removes URL userinfo, query and fragment from every scheme://... in s. */
    static String scrub(String s) {
        if (s == null) return "";
        String r = Pattern.compile("(://)[^/\\s\"']*@").matcher(s).replaceAll("$1");
        r = Pattern.compile("(://[^\\s\"'?#]*)[?#][^\\s\"']*").matcher(r).replaceAll("$1");
        return r;
    }
    private static String quote(String s) { return s == null ? "" : scrub(s).replace('"', '\'').replace('\n', ' ').replace('\r', ' '); }

    /** One line of the program's output (stdout and stderr are merged by IpswDownload). */
    synchronized void line(String raw) {
        try {
            if (raw == null) return;
            if (raw.startsWith("dl: PROGRESS ")) {
                String[] f = raw.substring(13).trim().split(" ");
                if (f.length == 2) { progressDone = Long.parseLong(f[0]); progressTotal = Long.parseLong(f[1]); progressAtMs = System.currentTimeMillis(); }
                return;
            }
            if (raw.startsWith("dl: SPEED ")) { lastSpeed = raw.substring(10).trim(); return; }
            boolean prio;
            String text;
            if (raw.startsWith("dl: g7-ipsw-")) {
                text = raw.substring(4);
                prio = text.startsWith("g7-ipsw-error:") || text.startsWith("g7-ipsw-end:") || text.startsWith("g7-ipsw-start:");
                if (text.startsWith("g7-ipsw-end:")) nativeEnd = true;
            } else if (raw.startsWith("dl: ")) {
                text = raw;
                prio = raw.startsWith("dl: RESULT ");
            } else {
                text = "stderr: " + raw;   // anything the program printed outside its own format (a loader or libc message, for instance)
                prio = true;
            }
            write(text, prio);
        } catch (Throwable ignored) { }
    }

    private void write(String text, boolean prio) {
        if (out == null) return;
        String t = scrub(text);
        if (t.length() > MAX_LINE) t = t.substring(0, MAX_LINE) + "...";
        byte[] b = (t + "\n").getBytes(StandardCharsets.UTF_8);
        if (bytes + b.length > MAX_BYTES + (prio ? RESERVE : 0)) { dropped++; return; }
        try { out.write(b); out.flush(); bytes += b.length; } catch (IOException e) { dropped++; }
    }

    /** The last line. exit = what waitFor() returned (128 + n: killed by signal n). Always written, also after a native crash, where the program could not write its own end line. */
    synchronized void finish(int exit, boolean cancelRequested, String resultText) {
        try {
            long now = System.currentTimeMillis();
            String prog = progressDone < 0 ? "none" : progressDone + "/" + progressTotal + " age_ms=" + Math.max(0, now - progressAtMs);
            write("g7-ipsw-java-end: exit=" + exit + " exit_desc=\"" + describeExit(exit) + "\" native_end_line=" + (nativeEnd ? "seen" : "MISSING")
                    + " cancel_requested=" + (cancelRequested ? "yes" : "no") + " elapsed_ms=" + Math.max(0, now - startMs) + " last_progress=" + prog
                    + " last_speed=\"" + quote(lastSpeed) + "\" lines_dropped=" + dropped + " result=\"" + quote(resultText) + "\"", true);
        } catch (Throwable ignored) { }
        close();
    }

    /** The process could not be started or its output could not be read. */
    synchronized void failed(Throwable e, boolean cancelRequested) {
        try {
            write("g7-ipsw-java-error: exception=\"" + quote(e.toString()) + "\" cancel_requested=" + (cancelRequested ? "yes" : "no")
                    + " last_progress=" + (progressDone < 0 ? "none" : progressDone + "/" + progressTotal), true);
        } catch (Throwable ignored) { }
        close();
    }

    private void close() { try { if (out != null) out.close(); } catch (IOException ignored) { } out = null; }

    /** "5 (interrupted)", "139 = killed by signal 11 (SIGSEGV)". The program's own codes are in host/ipsw_dl.h. */
    static String describeExit(int x) {
        switch (x) {
            case 0: return "done";
            case 2: return "refused, nothing sent";
            case 3: return "files on disk do not match, no automatic resume";
            case 4: return "server answer not trusted";
            case 5: return "interrupted (network or disk), partial kept";
            case 6: return "SHA-256 mismatch";
            case 7: return "paused as planned";
            case 8: return "stopped on request";
            default: break;
        }
        if (x > 128 && x < 128 + 65) {
            int s = x - 128;
            String n = s == 4 ? "SIGILL" : s == 6 ? "SIGABRT" : s == 7 ? "SIGBUS" : s == 8 ? "SIGFPE" : s == 9 ? "SIGKILL" : s == 11 ? "SIGSEGV" : s == 13 ? "SIGPIPE" : s == 15 ? "SIGTERM" : s == 24 ? "SIGXCPU" : s == 31 ? "SIGSYS" : "signal";
            return "killed by signal " + s + " (" + n + ")";
        }
        return x < 0 ? "not started or no exit status" : "unexpected exit code";
    }

    // ---- reading a log back (the failure screen, after the run and after an app restart) ----

    static final class Summary {
        File file;
        boolean hasNativeEnd, ok, cancelled, cancelRequested;
        String exit = "", code = "", stage = "", curlCode = "", curlName = "", curlMsg = "", http = "", errno = "", errnoMsg = "", op = "", detail = "", resume = "", reason = "",
               committed = "", expected = "", javaExit = "", javaExitDesc = "", lastProgress = "", sha256 = "", elapsedMs = "", partial = "";
        int errorLines;
        boolean javaEnd;
    }

    static Summary summarize(File f) {
        Summary s = new Summary();
        s.file = f;
        if (f == null || !f.isFile()) return s;
        try (BufferedReader br = new BufferedReader(new InputStreamReader(new FileInputStream(f), StandardCharsets.UTF_8))) {
            String ln;
            while ((ln = br.readLine()) != null) {
                if (ln.startsWith("g7-ipsw-error:")) {
                    s.errorLines++;
                    java.util.Map<String, String> m = kv(ln);
                    s.stage = g(m, "stage"); s.curlCode = g(m, "curl_code"); s.curlName = g(m, "curl_name"); s.curlMsg = g(m, "curl_msg"); s.http = g(m, "http");
                    s.errno = g(m, "errno"); s.errnoMsg = g(m, "errno_msg"); s.op = g(m, "op"); s.detail = g(m, "detail");
                } else if (ln.startsWith("g7-ipsw-end:")) {
                    java.util.Map<String, String> m = kv(ln);
                    s.hasNativeEnd = true; s.exit = g(m, "exit"); s.code = g(m, "code"); s.resume = g(m, "resume"); s.reason = g(m, "final_reason"); s.committed = g(m, "committed_bytes");
                    s.expected = g(m, "expected_bytes"); s.sha256 = g(m, "sha256"); s.elapsedMs = g(m, "elapsed_ms"); s.partial = g(m, "partial_preserved");
                    if (g(m, "stage").length() > 0 && !"-".equals(g(m, "stage")) && s.stage.isEmpty()) s.stage = g(m, "stage");
                } else if (ln.startsWith("g7-ipsw-java-end:")) {
                    java.util.Map<String, String> m = kv(ln);
                    s.javaEnd = true; s.javaExit = g(m, "exit"); s.javaExitDesc = g(m, "exit_desc"); s.lastProgress = g(m, "last_progress"); s.cancelRequested |= "yes".equals(g(m, "cancel_requested"));
                } else if (ln.startsWith("g7-ipsw-java-error:")) {
                    java.util.Map<String, String> m = kv(ln);
                    s.javaEnd = true; s.javaExit = "-1"; s.javaExitDesc = g(m, "exception"); s.cancelRequested |= "yes".equals(g(m, "cancel_requested")); s.lastProgress = g(m, "last_progress");
                }
            }
        } catch (IOException e) { /* a partial summary is still shown */ }
        s.ok = "0".equals(s.exit) && s.hasNativeEnd;
        s.cancelled = "8".equals(s.exit) || "cancel".equals(s.stage) || s.cancelRequested;   // the person pressed stop (below API 33 the stop closes the pipe, so no end line comes)
        return s;
    }
    private static String g(java.util.Map<String, String> m, String k) { String v = m.get(k); return v == null ? "" : v; }
    static java.util.Map<String, String> kv(String line) {
        java.util.Map<String, String> m = new java.util.HashMap<>();
        Matcher x = KV.matcher(line.substring(Math.max(0, line.indexOf(": ") + 2)));
        while (x.find()) m.put(x.group(1), x.group(2) != null ? x.group(2) : x.group(3));
        return m;
    }

    /** True when the newest log is worth a "show / export the error log" button: the run did not end in success (also a log without an end line: the app or the program died). */
    static boolean isFailure(Summary s) {
        if (s == null || s.file == null) return false;
        if (s.ok || s.cancelled) return false;
        if ("7".equals(s.exit) && s.hasNativeEnd) return false;   // a planned pause is not a failure
        return true;
    }

    /** What the screen says after a failure: the cause, the numbers, and whether the partial file can be resumed. */
    static String describe(Summary s) {
        StringBuilder b = new StringBuilder();
        if (s.cancelled) {
            b.append("사용자가 중단했습니다. 받은 부분은 남아 있으며 다시 누르면 이어받습니다.\n");
            return b.toString();
        }
        if (!s.hasNativeEnd) {
            b.append("원인: 다운로드 프로그램이 마무리 기록 없이 끝났거나 앱이 도중에 종료되었습니다.\n");
            if (s.javaEnd) b.append("종료 상태: ").append(s.javaExit).append(" (").append(s.javaExitDesc).append(")\n");
            else b.append("(앱이 다운로드 도중 종료되었거나, 지금도 받고 있는 중일 수 있습니다.)\n");
            if (!s.lastProgress.isEmpty() && !"none".equals(s.lastProgress)) b.append("마지막으로 본 진행: ").append(s.lastProgress).append('\n');
            b.append("이어받기: 받은 부분이 남아 있으면 다시 누르면 이어받습니다(확인은 상태 보기).\n");
            return b.toString();
        }
        b.append("원인: ").append(stageText(s)).append('\n');
        StringBuilder codes = new StringBuilder("종료 코드 ").append(s.exit);
        if (!s.curlCode.isEmpty() && !"0".equals(s.curlCode)) codes.append(" · curl ").append(s.curlCode).append(' ').append(s.curlName);
        if (!s.http.isEmpty() && !"0".equals(s.http)) codes.append(" · HTTP ").append(s.http);
        if (!s.errno.isEmpty() && !"0".equals(s.errno)) codes.append(" · errno ").append(s.errno).append(' ').append(s.errnoMsg);
        if (!s.op.isEmpty() && !"-".equals(s.op)) codes.append(" · 작업 ").append(s.op);
        b.append(codes).append('\n');
        if (!s.reason.isEmpty()) b.append("사유: ").append(s.reason).append('\n');
        b.append("이어받기: ").append(resumeText(s)).append('\n');
        if (s.javaEnd && !s.javaExit.isEmpty() && !s.javaExit.equals(s.exit)) b.append("앱이 본 종료 상태: ").append(s.javaExit).append(" (").append(s.javaExitDesc).append(")\n");
        return b.toString();
    }

    static String stageText(Summary s) {
        switch (s.stage) {
            case "dns": return "서버 주소를 찾지 못했습니다(DNS). 인터넷 연결, 사설 DNS, VPN·방화벽을 확인하세요.";
            case "tcp_connect": return "서버에 연결하지 못했습니다(연결 거부 또는 시간 초과).";
            case "tls_connect": return "보안 연결(TLS)을 만들지 못했습니다(인증서 검증 실패 또는 핸드셰이크 오류). 기기 날짜·시간, 프록시, 보안 앱을 확인하세요.";
            case "http": return "서버가 오류로 응답했습니다" + (s.http.isEmpty() || "0".equals(s.http) ? "." : "(HTTP " + s.http + ").");
            case "transfer": return "받는 도중 연결이 끊겼습니다.";
            case "disk_write": return "저장 장치에 쓰지 못했습니다(저장 공간 또는 파일 시스템 오류).";
            case "range_etag": return "서버 응답이 이어받기 조건(Range/ETag)과 맞지 않아 멈췄습니다. 받은 부분은 지우지 않았습니다.";
            case "sha256": return "끝까지 받았지만 SHA-256이 기대값과 다릅니다. 최종 파일로 확정하지 않았습니다.";
            case "storage": return "저장 공간이 부족합니다.";
            case "cancel": return "사용자가 중단했습니다.";
            case "state": return "받던 파일과 이어받기 정보가 서로 맞지 않아 자동으로 이어받지 않았습니다.";
            case "lock": return "같은 파일을 받는 다른 다운로드가 이미 실행 중입니다.";
            case "args": return "다운로드 설정이 올바르지 않아 시작하지 않았습니다.";
            default: return "원인을 분류하지 못했습니다(자세한 내용은 로그 참고).";
        }
    }

    static String resumeText(Summary s) {
        switch (s.resume) {
            case "yes": return "가능(받은 부분이 남아 있습니다" + (s.committed.isEmpty() ? "" : ": 확정 " + s.committed + " / " + s.expected + " 바이트") + ")";
            case "from_start": return "받은 부분이 없어 처음부터 받습니다";
            case "no_server_answer_untrusted": return "서버 응답을 믿을 수 없어 자동으로 이어받지 않습니다(받은 부분은 남아 있습니다)";
            case "no_hash_mismatch": return "불가(다 받은 파일의 SHA-256이 다릅니다. 받은 파일은 남겨 두었습니다)";
            case "no_state_mismatch": return "자동 이어받기 불가(받던 파일 삭제 후 처음부터 받아야 합니다)";
            case "n/a": return "해당 없음";
            default: return s.resume.isEmpty() ? "알 수 없음" : s.resume;
        }
    }

    /** The whole log as text for the viewer, at most `max` bytes: the first part and the last part when it is longer (the end line is what matters). */
    static String readForView(File f, int max) {
        try {
            long len = f.length();
            byte[] b;
            try (FileInputStream in = new FileInputStream(f)) {
                if (len <= max) { b = new byte[(int) len]; int n = 0; while (n < b.length) { int r = in.read(b, n, b.length - n); if (r < 0) break; n += r; } if (n < b.length) b = Arrays.copyOf(b, n); return new String(b, StandardCharsets.UTF_8); }
                int half = max / 2;
                byte[] head = new byte[half], tail = new byte[half];
                int n = 0; while (n < half) { int r = in.read(head, n, half - n); if (r < 0) break; n += r; }
                long skip = len - half - n; while (skip > 0) { long k = in.skip(skip); if (k <= 0) break; skip -= k; }
                int m = 0; while (m < half) { int r = in.read(tail, m, half - m); if (r < 0) break; m += r; }
                return new String(head, 0, n, StandardCharsets.UTF_8) + "\n... (" + (len - n - m) + " bytes omitted here; export the log for the whole file) ...\n" + new String(tail, 0, m, StandardCharsets.UTF_8);
            }
        } catch (IOException e) { return "(" + e.getClass().getSimpleName() + ")"; }
    }
}
