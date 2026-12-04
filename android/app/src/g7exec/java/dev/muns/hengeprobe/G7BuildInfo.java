package dev.muns.hengeprobe;

/** What the main screen says about the installed APK, so a screenshot tells which build it is. Plain text from the build's own values (CI sets them; nothing is typed by hand); no Android classes. */
final class G7BuildInfo {
    private G7BuildInfo() {}

    static String sha7(String sha) { return sha == null || sha.isEmpty() || sha.equals("unknown") ? "unknown" : sha.substring(0, Math.min(7, sha.length())); }

    /** One line under the title. */
    static String line(String hengeSha, String buildTime, int versionCode, String lagfxSha) {
        return "APK: " + sha7(hengeSha) + " · " + ("unknown".equals(buildTime) || buildTime == null ? "빌드 시각 미상(로컬 빌드)" : buildTime + " UTC") + " · code " + versionCode + " · lagfx " + sha7(lagfxSha);
    }

    /** The detail text (also what the copy button copies). */
    static String detail(String hengeSha, String lagfxSha, String buildTime, String runId, String kind, String versionName, int versionCode, String pkg) {
        return "Henge 커밋: " + hengeSha + "\nlagfx 커밋: " + lagfxSha + "\n빌드 시각(UTC): " + buildTime + "\nGitHub Actions 실행 번호: " + runId
                + (runId != null && !runId.equals("unknown") ? " (github.com/muns5965/Henge/actions/runs/" + runId + ")" : "")
                + "\n앱 종류: " + kind + "\nversionName: " + versionName + "\nversionCode: " + versionCode + "\n패키지: " + pkg + "\n";
    }
}
