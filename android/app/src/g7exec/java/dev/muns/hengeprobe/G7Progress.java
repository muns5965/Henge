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
    private final List<String> seen = new ArrayList<>();   // steps in the order the runner REPORTED them (nothing is assumed about steps not reported yet)
    private String stepTimes = "";

    synchronized void begin(long nowMs) { startMs = nowMs; step = ""; pct = -1; phases.clear(); seen.clear(); spentMs.clear(); stepTimes = ""; failReason = ""; failDetail = ""; usbNote = ""; imageName = ""; }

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

    private String failReason = "", failDetail = "", usbNote = "", imageName = "";   // imageName: the file the restore tool is sending now (its own "Sending <kind> for <name>..." line)
    /** Why the run ended as a failure, from the runner's "g7-fail:" line and the restore tool's own failed-transfer line; empty when none was reported. */
    synchronized String failure() { return failReason.isEmpty() && failDetail.isEmpty() ? "" : (failReason.isEmpty() ? "복원 실패" : "복원 실패: " + failReason) + (failDetail.isEmpty() ? "" : " — 전송 중단: " + failDetail) + (usbNote.isEmpty() ? "" : " · " + usbNote); }

    /** Takes one runner line; returns true if it was one of the progress lines. */
    synchronized boolean feed(String line, long nowMs) {
        if (line.startsWith("g7-step:")) {
            String n = field(line, "name"), p = field(line, "pct");
            if (n == null) return true;
            if (!n.equals(step)) {
                if (!step.isEmpty()) spentMs.merge(step, Math.max(0, nowMs - stepStartMs), Long::sum);   // the step left (a step may be entered again later: its time adds up)
                step = n; stepStartMs = nowMs; if (!seen.contains(n)) seen.add(n);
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
        { int a = line.indexOf("Sending "), f = a < 0 ? -1 : line.indexOf(" for ", a), e = f < 0 ? -1 : line.lastIndexOf("...");
          if (f > a && e > f && line.indexOf("Sending file data for ") < 0) { String nm = line.substring(f + 5, e).trim(); if (!nm.isEmpty() && nm.length() < 120) imageName = nm; } }
        if (line.startsWith("g7-steptimes:")) { stepTimes = line.substring("g7-steptimes:".length()).trim(); return true; }
        return false;
    }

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
        if (!phases.isEmpty()) b.append("\n시작 구간: ").append(String.join(", ", phases));
        if (!stepTimes.isEmpty()) b.append("\n단계별 소요(초): ").append(stepTimes);
        return b.toString();
    }

    /** One row per step the runner has REPORTED so far, in report order: "label|state" where state is "done" (a later step has been reported), "run:N" (current, N = its own percent, -1 = none reported) . Steps not reported yet are not listed and no overall percent exists. Empty before begin() or before the first step line. */
    synchronized List<String> rows() { return rows(0); }

    /** As {@link #rows()} with the time spent: "done:MM:SS" for a step that was left (re-entries summed), and "run:N" for the current one. */
    synchronized List<String> rows(long nowMs) {
        List<String> r = new ArrayList<>();
        for (String n : seen) {
            if (n.equals(step)) r.add(stepLabel(n) + ("UPLOAD_IMG".equals(n) && !imageName.isEmpty() ? " · " + imageName : "") + "|run:" + pct);
            else r.add(stepLabel(n) + "|done:" + clock(spentMs.getOrDefault(n, 0L)));
        }
        return r;
    }

    /** Percent of the CURRENT step (-1 = none reported / no step). */
    synchronized int currentPct() { return step.isEmpty() ? -1 : pct; }
    synchronized boolean hasStep() { return !step.isEmpty(); }
    synchronized boolean started() { return startMs >= 0; }
    synchronized String elapsed(long nowMs) { return startMs < 0 ? "" : clock(nowMs - startMs); }
}
