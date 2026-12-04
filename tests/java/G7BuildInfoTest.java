package dev.muns.hengeprobe;

/** G7BuildInfo: the line under the title and the detail text, for a CI build and for a local one. */
public class G7BuildInfoTest {
    static int fail = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fail++; }
    public static void main(String[] a) {
        String sha = "28792403b58374f9aaaaaaaaaaaaaaaaaaaaaaaa", lag = "de87c092df08f36bca6a145eed93f1e64d504384";
        String l = G7BuildInfo.line(sha, "2026-12-04 05:12", 123456, lag);
        check("CI line: 7-char commit, UTC time, versionCode, lagfx commit", l.equals("APK: 2879240 · 2026-12-04 05:12 UTC · code 123456 · lagfx de87c09"));
        String lo = G7BuildInfo.line("unknown", "unknown", 1, "unknown");
        check("local build says so instead of inventing values", lo.equals("APK: unknown · 빌드 시각 미상(로컬 빌드) · code 1 · lagfx unknown"));
        check("a short or missing sha does not crash", G7BuildInfo.sha7("abc").equals("abc") && G7BuildInfo.sha7(null).equals("unknown") && G7BuildInfo.sha7("").equals("unknown"));
        String d = G7BuildInfo.detail(sha, lag, "2026-12-04 05:12", "47142281487", "G7-BUILD-KIND:START-ON", "0.2+2879240", 123456, "dev.muns.hengeprobe");
        check("detail has the full commits, run number with its URL, kind, versions, package", d.contains(sha) && d.contains(lag) && d.contains("47142281487 (github.com/muns5965/Henge/actions/runs/47142281487)") && d.contains("START-ON") && d.contains("0.2+2879240") && d.contains("versionCode: 123456") && d.contains("dev.muns.hengeprobe"));
        check("no run number: no URL is made up", !G7BuildInfo.detail("unknown", "unknown", "unknown", "unknown", "k", "v", 1, "p").contains("github.com"));
        System.out.println(fail == 0 ? "ALL PASS" : fail + " FAILED");
        System.exit(fail == 0 ? 0 : 1);
    }
}
