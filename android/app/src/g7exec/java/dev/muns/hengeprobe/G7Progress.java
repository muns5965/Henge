package dev.muns.hengeprobe;

import java.util.ArrayList;
import java.util.List;

/** The live progress banner of a G7 run, built only from the runner's own "g7-step:", "g7-phase:" and "g7-steptimes:" lines (host/g7_phase.h). Pure Java (no Android classes) so a plain JVM test covers it.
 *  The restore tool reports a percent of the CURRENT step only; there is no overall percent here and none is invented. */
final class G7Progress {
    private long startMs = -1, stepStartMs;
    private String step = "";
    private int pct = -1;
    private final List<String> phases = new ArrayList<>();
    private final java.util.Map<String, Long> spentMs = new java.util.HashMap<>();   // time spent in each step, summed over re-entries
    private static final class Visit { final String name; long ms; String img = ""; Visit(String n) { name = n; } }
    private final List<Visit> visits = new ArrayList<>();   // ONE entry per time a step was entered, in report order: a step the restore tool uses again is a new row, not an update of the first one
    private final List<String> seen = new ArrayList<>();   // steps in the order the runner REPORTED them (nothing is assumed about steps not reported yet)
    private String stepTimes = "";

    synchronized void begin(long nowMs) { imgBytes.clear(); imgs.clear(); sendSeen.clear(); imgPct = ""; startMs = nowMs; step = ""; pct = -1; phases.clear(); seen.clear(); visits.clear(); spentMs.clear(); stepTimes = ""; failReason = ""; failDetail = ""; usbNote = ""; imageName = ""; xferName = ""; xferDone = xferTotal = -1; xferFirstDone = 0; xferFirstMs = xferLastMs = 0; }

    static String stepLabel(String n) {
        switch (n) {
            case "DETECT": return "기기 감지";
            case "PREPARE": return "준비";
            case "UPLOAD_FS": return "파일시스템 전송";
            case "VERIFY_FS": return "파일시스템 검증";
            case "FLASH_FW": return "펌웨어 기록";
            case "FLASH_BB": return "베이스밴드";
            case "FUD": return "FUD";
            case "UPLOAD_IMG": return "이미지 전송";
            default: return n;
        }
    }

    private static String field(String line, String key) {
        int i = line.indexOf(" " + key + "=");
        if (i < 0) return null;
        int s = i + key.length() + 2, e = line.indexOf(' ', s);
        return line.substring(s, e < 0 ? line.length() : e).trim();
    }

    private String xferName = ""; private long xferDone = -1, xferTotal = -1, xferFirstDone, xferFirstMs, xferLastMs;   // the newest "(sent a/b)" report of the restore tool and the first one of the same file (for the average rate)
    private void clearXfer() { xferName = ""; xferDone = xferTotal = -1; xferFirstDone = 0; xferFirstMs = xferLastMs = 0; }
    /* the restore tool's own lines for one image: "Sending NAME now (N bytes)..." / "Sending NAME (N bytes)..." (before the step line), then "NAME:  50.1%" while it is sent */
    private static final java.util.regex.Pattern IMG_SIZE = java.util.regex.Pattern.compile("Sending (\\S+?)(?: now)? \\((\\d+) bytes\\)");
    private static final java.util.regex.Pattern IMG_PCT = java.util.regex.Pattern.compile("^(\\S+?):\\s+(\\d{1,3}(?:\\.\\d)?)%\\s*$");
    /** One transfer of one image: its own start, last report, percent and state. A name that is sent again (or whose percent falls back) is a NEW record marked as a resend. */
    private static final class ImgRec { final String name; final long bytes; final long t0; long t1; double pct; boolean resend; ImgRec(String n, long b, long t, boolean r) { name = n; bytes = b; t0 = t; t1 = t; resend = r; } }
    private final List<ImgRec> imgs = new ArrayList<>();
    private final java.util.Set<String> sendSeen = new java.util.HashSet<>();   // names whose "Sending NAME (N bytes)" line came after their last record started
    private final java.util.Map<String, Long> imgBytes = new java.util.HashMap<>();
    private String imgPct = "";
    private static final java.util.regex.Pattern SENT = java.util.regex.Pattern.compile("\\(sent (\\d+)/(\\d+)\\)");

    private String failReason = "", failDetail = "", usbNote = "", imageName = "";   // imageName: the file the restore tool is sending now (its own "Sending <kind> for <name>..." line)
    /** Why the run ended as a failure, from the runner's "g7-fail:" line and the restore tool's own failed-transfer line; empty when none was reported. */
    synchronized String failure() { return failReason.isEmpty() && failDetail.isEmpty() ? "" : (failReason.isEmpty() ? "복원 실패" : "복원 실패: " + failReason) + (failDetail.isEmpty() ? "" : " — 전송 중단: " + failDetail) + (usbNote.isEmpty() ? "" : " · " + usbNote); }

    /** Takes one runner line; returns true if it was one of the progress lines. */
    synchronized boolean feed(String line, long nowMs) {
        if (line.startsWith("g7-step:")) {
            String n = field(line, "name"), p = field(line, "pct");
            if (n == null) return true;
            if (!n.equals(step)) {
                if (!step.isEmpty()) { spentMs.merge(step, Math.max(0, nowMs - stepStartMs), Long::sum); if (!visits.isEmpty()) visits.get(visits.size() - 1).ms = Math.max(0, nowMs - stepStartMs); }   // the step left (a step may be entered again later: its time adds up)
                step = n; stepStartMs = nowMs; if (!seen.contains(n)) seen.add(n); visits.add(new Visit(n));
                imageName = ""; imgPct = ""; clearXfer();   // the file name and the byte counters belong to the step they were reported in
            }
            try { pct = p == null ? -1 : Integer.parseInt(p); } catch (NumberFormatException e) { pct = -1; }
            return true;
        }
        if (line.startsWith("g7-phase:")) {
            String n = field(line, "name"), s = field(line, "secs"), m = field(line, "mb_per_s");
            if (n != null && s != null) { phases.add(n + " " + s + "초" + (m != null ? " (" + m + " MB/s)" : "")); if (phases.size() > 6) phases.remove(0); }
            return true;
        }
        if (line.startsWith("g7-usb: at-failure")) { String b = field(line, "data_bad"), d = field(line, "ring_dropped"); usbNote = "가상 USB: 실패 전송 " + (b == null ? "?" : b) + "건, 링 유실 " + (d == null ? "?" : d) + "건"; return true; }
        if (line.startsWith("g7-usb:")) return true;
        if (line.startsWith("g7-fail:")) { String rs = field(line, "reason"); failReason = rs == null ? "restore-failed" : rs; return true; }
        { int a = line.indexOf("Sending file data for "), b = line.indexOf(" failed (sent ");   // the restore tool's own line: which transfer broke and how far it got
          if (a >= 0 && b > a) { String nm = line.substring(a + 22, b).trim(), pr = line.substring(b + 14).replace(")", "").trim(); failDetail = nm + " (" + pr.replace("/", " / ") + " 바이트)"; return false; } }
        if (line.indexOf(" failed (sent ") < 0) {   // a transfer report that is not a failure: "Sending file data for X (sent a/b)"
            java.util.regex.Matcher m = SENT.matcher(line); int a = line.indexOf("Sending file data for ");
            if (a >= 0 && m.find() && m.start() > a + 22) {
                try {
                    String nm = line.substring(a + 22, m.start()).trim(); long d = Long.parseLong(m.group(1)), t = Long.parseLong(m.group(2));
                    if (!nm.equals(xferName) || d < xferDone) { xferName = nm; xferFirstDone = d; xferFirstMs = nowMs; }   // a new file (or a restart of it) starts a new rate window
                    xferDone = d; xferTotal = t; xferLastMs = nowMs;
                } catch (NumberFormatException e) { /* not a usable report: ignored */ }
                return false;
            }
        }
        { int a = line.indexOf("Sending "), f = a < 0 ? -1 : line.indexOf(" for ", a), e = f < 0 ? -1 : line.lastIndexOf("...");
          if (f > a && e > f && line.indexOf("Sending file data for ") < 0) { String nm = line.substring(f + 5, e).trim(); if (!nm.isEmpty() && nm.length() < 120) { imageName = nm; if (!visits.isEmpty()) visits.get(visits.size() - 1).img = nm; } } }
        { java.util.regex.Matcher m = IMG_SIZE.matcher(line);
          if (m.find() && line.indexOf("Sending file data for ") < 0) { try { imgBytes.put(m.group(1), Long.parseLong(m.group(2))); sendSeen.add(m.group(1)); } catch (NumberFormatException e) { /* ignored */ } } }
        { java.util.regex.Matcher m = IMG_PCT.matcher(line.trim());
          if (m.matches() && !"Uploading".equals(m.group(1)) && m.group(1).length() < 120) {
              if (!m.group(1).equals(imageName)) imgPct = "";
              { String nm = m.group(1); double pv; try { pv = Double.parseDouble(m.group(2)); } catch (NumberFormatException e) { pv = 0; }
                ImgRec cur = imgs.isEmpty() ? null : imgs.get(imgs.size() - 1);
                if (cur == null || !cur.name.equals(nm) || pv < cur.pct - 0.05 || sendSeen.contains(nm)) {   // another image, or the same one starting over
                    boolean again = false; for (ImgRec r0 : imgs) if (r0.name.equals(nm)) again = true;
                    sendSeen.remove(nm);   // a new "Sending NAME" line starts a new record exactly once; repeated 100% lines do not
                    Long b = imgBytes.get(nm); cur = new ImgRec(nm, b == null ? -1 : b, nowMs, again); imgs.add(cur); if (imgs.size() > 40) imgs.remove(0);
                }
                cur.pct = pv; cur.t1 = nowMs; }
              imageName = m.group(1); imgPct = m.group(2) + "%"; if (!visits.isEmpty()) visits.get(visits.size() - 1).img = imageName;
              return true; } }
        if (line.startsWith("g7-steptimes:")) { stepTimes = line.substring("g7-steptimes:".length()).trim(); return true; }
        return false;
    }

    /** One line per image transfer seen so far (oldest first): name, size (MiB), percent, elapsed, average speed, "완료"/"진행 중", and "재전송" for a name sent before. */
    synchronized List<String> imageHistory() {
        List<String> out = new ArrayList<>();
        for (int i = 0; i < imgs.size(); i++) {
            ImgRec r = imgs.get(i); boolean last = i == imgs.size() - 1;
            boolean done = r.pct >= 100 || !last;   // a later image started: this one is over
            long ms = Math.max(0, r.t1 - r.t0);
            StringBuilder b = new StringBuilder(r.name);
            if (r.bytes >= 0) b.append(String.format(java.util.Locale.ROOT, " (%.1f MiB)", r.bytes / 1048576.0));
            b.append(String.format(java.util.Locale.ROOT, " %.1f%% ", r.pct)).append(clock(ms));
            if (r.bytes >= 0 && ms >= 1000 && r.pct > 0) b.append(String.format(java.util.Locale.ROOT, " ≈%.1f MiB/s(진행률 기준 추정)", r.bytes * (r.pct / 100.0) / 1048576.0 / (ms / 1000.0)));
            b.append(done ? (r.pct >= 100 ? " 완료" : " 중단·다음 이미지로") : " 진행 중");
            if (r.resend) b.append(" · 재전송");
            out.add(b.toString());
        }
        return out;
    }

    /** Megabytes (MiB) per second of the current transfer, averaged over the reports of the same file; -1 when fewer than two reports or no time has passed. */
    synchronized double xferMibPerSec() {
        long dt = xferLastMs - xferFirstMs;
        return xferDone < 0 || dt <= 0 || xferDone < xferFirstDone ? -1 : (xferDone - xferFirstDone) / 1048576.0 / (dt / 1000.0);
    }

    /** "1.2 GB / 4.8 GB (25%) · 38.5 MB/s" for the file the restore tool is sending now, or "" when it has not reported byte counts in this step. */
    synchronized String transferText() {
        if (xferDone < 0 || xferTotal <= 0 || step.isEmpty()) return "";
        StringBuilder b = new StringBuilder(fmtBytes(xferDone)).append(" / ").append(fmtBytes(xferTotal)).append(" (").append((int) Math.min(100, xferDone * 100 / xferTotal)).append("%)");
        double r = xferMibPerSec();
        if (r >= 0) b.append(" · ").append(String.format(java.util.Locale.US, "%.1f MB/s", r));
        return b.toString();
    }

    static String fmtBytes(long n) {
        return n >= (1L << 30) ? String.format(java.util.Locale.US, "%.2f GB", n / (double) (1L << 30)) : String.format(java.util.Locale.US, "%.1f MB", n / (double) (1L << 20));
    }

    static final String[] ORDER = {"DETECT", "PREPARE", "UPLOAD_FS", "VERIFY_FS", "FLASH_FW", "FLASH_BB", "FUD", "UPLOAD_IMG"};   // the runner's step order (host/g7_phase.h)

    /** The display lines of the restore screen: one per stage, "OK|label", "RUN|label" or "WAIT|label", with extra lines ("  ...") under the running image step. Display only; built from what the runner reported.
     *  Stage names are the runner's own steps plus the two stages before the first report and the two after the last; which user-visible stage each runner step really is, is NOT verified on a device. */
    synchronized List<String> stageLines(boolean finishedOk, boolean bootRunning) {
        List<String> r = new ArrayList<>();
        if (startMs < 0) return r;
        boolean anyStep = !seen.isEmpty(), ipswDone = anyStep || phaseSeen("ipsw-sha256");
        r.add((ipswDone ? "OK|" : "RUN|") + "IPSW 무결성 검사");
        r.add((anyStep ? "OK|" : ipswDone ? "RUN|" : "WAIT|") + "설치 디스크·AUX 생성");
        int cur = -1, max = -1;
        for (int i = 0; i < ORDER.length; i++) { if (ORDER[i].equals(step)) cur = i; if (seen.contains(ORDER[i])) max = i; }
        for (int i = 0; i < ORDER.length; i++) {
            String lab = stepLabel(ORDER[i]);
            if (finishedOk) { r.add("OK|" + lab); continue; }
            if (i == cur) {
                r.add("RUN|" + lab + (pct >= 0 ? " " + pct + "%" : ""));
                if ("UPLOAD_IMG".equals(ORDER[i])) {
                    if (!imageName.isEmpty()) { Long ib = imgBytes.get(imageName); r.add("  이미지: " + imageName + (ib != null ? String.format(java.util.Locale.ROOT, " (%.1f MiB)", ib / 1048576.0) : "") + (imgPct.isEmpty() ? "" : " " + imgPct)); }
                    String xt = transferText(); if (!xt.isEmpty()) r.add("  " + xt);
                    for (String h : imageHistory()) r.add("  " + h);
                }
            } else r.add((i <= max ? "OK|" : "WAIT|") + lab);
        }
        r.add((finishedOk ? "OK|" : "WAIT|") + "설치 완료");
        r.add((bootRunning ? "RUN|" : "WAIT|") + "macOS 부팅");
        return r;
    }

    /** "단계 k/N 완료" counted over the stage lines. The runner reports no overall percent, so none is shown or invented. */
    static String overall(List<String> lines) {
        int n = 0, k = 0;
        for (String l : lines) { if (l.startsWith("OK|")) { n++; k++; } else if (l.startsWith("RUN|") || l.startsWith("WAIT|")) n++; }
        return n == 0 ? "" : "전체 단계 " + k + " / " + n + " 완료 (러너가 전체 퍼센트를 주지 않아 단계 수로만 표시)";
    }

    private boolean phaseSeen(String prefix) { for (String s : phases) if (s.startsWith(prefix)) return true; return false; }

    static String clock(long ms) {
        long s = Math.max(0, ms / 1000);
        return s >= 3600 ? String.format("%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60) : String.format("%02d:%02d", s / 60, s % 60);
    }

    /** Empty before begin(). */
    synchronized String banner(long nowMs) {
        if (startMs < 0) return "";
        StringBuilder b = new StringBuilder();
        if (step.isEmpty()) b.append("복원 단계 보고 대기 중 (시작 준비) · 경과 ").append(clock(nowMs - startMs));
        else {
            b.append("복원 진행 — 현재 단계: ").append(stepLabel(step)).append(" (").append(step).append(')');
            if (pct >= 0) b.append(' ').append(pct).append("% (이 단계 기준)");
            b.append(" · 이 단계 ").append(clock(nowMs - stepStartMs)).append(" · 전체 경과 ").append(clock(nowMs - startMs));
        }
        { String xt = transferText(); if (!xt.isEmpty()) b.append("\n전송: ").append(xt); }
        if (!phases.isEmpty()) b.append("\n시작 구간: ").append(String.join(", ", phases));
        if (!stepTimes.isEmpty()) b.append("\n단계별 소요(초): ").append(stepTimes);
        return b.toString();
    }

    /** One row per step the runner has REPORTED so far, in report order: "label|state" where state is "done" (a later step has been reported), "run:N" (current, N = its own percent, -1 = none reported) . Steps not reported yet are not listed and no overall percent exists. Empty before begin() or before the first step line. */
    synchronized List<String> rows() { return rows(0); }

    /** As {@link #rows()} with the time spent: "done:MM:SS" for a step that was left (re-entries summed), and "run:N" for the current one. */
    synchronized List<String> rows(long nowMs) {
        List<String> r = new ArrayList<>();
        for (int i = 0; i < visits.size(); i++) {
            Visit v = visits.get(i);
            int total = 0, ord = 0;
            for (int k = 0; k < visits.size(); k++) if (visits.get(k).name.equals(v.name)) { total++; if (k <= i) ord++; }
            String label = stepLabel(v.name) + (total > 1 ? " " + ord + "차" : "") + (v.img.isEmpty() ? "" : " · " + v.img);
            if (i == visits.size() - 1 && !step.isEmpty()) r.add(label + "|run:" + pct);
            else r.add(label + "|done:" + clock(v.ms));
        }
        return r;
    }

    /** Percent of the CURRENT step (-1 = none reported / no step). */
    synchronized int currentPct() { return step.isEmpty() ? -1 : pct; }
    synchronized boolean hasStep() { return !step.isEmpty(); }
    synchronized boolean started() { return startMs >= 0; }
    synchronized String elapsed(long nowMs) { return startMs < 0 ? "" : clock(nowMs - startMs); }
}
