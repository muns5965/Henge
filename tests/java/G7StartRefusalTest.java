package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.ArrayList;

public class G7StartRefusalTest {
    static int fails = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fails++; }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("g7sr").toFile();
        String t = G7StartRefusal.text(1796350000000L, "att-1", "clone-004", "clone-004", "sparse", "normal", 900, 0, true, "기준이라\n거부", Arrays.asList("clone-005"), "APK: abc1234");
        check("record text: one line per field, newline in the reason flattened", t.contains("reason=기준이라 거부\n") && t.contains("requested_seconds=900") && t.contains("cow_dependents=[clone-005]") && t.contains("started=false"));
        File f1 = G7StartRefusal.write(d, 1796350000000L, t), f2 = G7StartRefusal.write(d, 1796350000000L, t), f3 = G7StartRefusal.write(d, 1796350000500L, t);
        check("same millisecond gets a suffix, never overwrites", f1 != null && f2 != null && !f1.equals(f2) && f2.getName().matches(G7StartRefusal.REGEX) && f1.isFile() && f2.isFile());
        check("all() is oldest first, newest() the last", G7StartRefusal.all(d).size() == 3 && G7StartRefusal.newest(d).equals(f3));
        Files.write(new File(d, "g7_cboot_1796340000000.txt").toPath(), "x".getBytes());
        check("a refusal newer than the newest boot log: latest = REFUSED (file-name time, not mtime)", G7StartRefusal.latest(d) == G7StartRefusal.Latest.REFUSED);
        new File(d, "g7_cboot_1796360000000.txt").createNewFile();
        check("a boot log newer than every refusal: latest = BOOT", G7StartRefusal.latest(d) == G7StartRefusal.Latest.BOOT);
        check("nothing at all: NONE", G7StartRefusal.latest(Files.createTempDirectory("g7sr0").toFile()) == G7StartRefusal.Latest.NONE);
        check("an old boot log shown after a refusal carries the warning; a refusal file does not", G7StartRefusal.label("g7_cboot_1796340000000.txt", G7StartRefusal.Latest.REFUSED, "12-03 15:53").contains("마지막 시도는 부팅 거부") && !G7StartRefusal.label(f3.getName(), G7StartRefusal.Latest.REFUSED, null).contains("주의") && G7StartRefusal.label(f3.getName(), G7StartRefusal.Latest.REFUSED, null).contains("VM 시작 안 함"));
        File full = Files.createTempDirectory("g7srf").toFile();
        for (int i = 0; i < G7StartRefusal.MAX_KEEP_NEW; i++) G7StartRefusal.write(full, 1796350000000L + i, t);
        check("at the limit nothing more is written and nothing is deleted", G7StartRefusal.write(full, 1796359999999L, t) == null && G7StartRefusal.all(full).size() == G7StartRefusal.MAX_KEEP_NEW);
        java.util.List<String> d5 = Arrays.asList("clone-005");
        String body = G7StartRefusal.popup("clone-004", "r", d5, true);
        check("popup body: names the dependent, says data is protected and unchanged, once each, no file/log/ZIP words", body.contains("clone-005") && body.contains("데이터 보호") && body.split("기존 데이터는 변경되지 않았습니다", -1).length == 2 && body.split("clone-005", -1).length == 2 && !body.contains("g7_") && !body.contains("ZIP") && !body.contains("로그") && !body.contains("시작하지 않았습니다"));
        check("title for a base clone does not repeat the body; for another refusal it says not started", G7StartRefusal.title("clone-004", d5).equals("clone-004 직접 부팅 불가") && G7StartRefusal.title("clone-004", new ArrayList<String>()).equals("부팅을 시작하지 않았습니다") && G7StartRefusal.title("clone-004", Arrays.asList("?")).equals("부팅을 시작하지 않았습니다"));
        String other = G7StartRefusal.popup("clone-004", "동의가 체크되지 않았습니다.", new ArrayList<String>(), true);
        check("popup body for another refusal: the reason and the unchanged note only", other.startsWith("동의가 체크되지 않았습니다.") && !other.contains("g7_"));
        String det = G7StartRefusal.detail("clone-004", "사유 원문", d5, "g7_start_refused_1796350000000.txt");
        check("details (collapsed part) hold the technical reason, dependents, record name and the ZIP note; a missing record says so", det.contains("사유 원문") && det.contains("[clone-005]") && det.contains("g7_start_refused_1796350000000.txt") && det.contains("크래시 ZIP") && G7StartRefusal.detail("c", "r", d5, null).contains("쓰지 못함"));
        check("picker note is one short line naming the dependent", G7StartRefusal.bootNote(false, d5).equals("⚠ 직접 부팅 불가 (clone-005 사용 중)"));
        check("bootNote: unknown dependents (\"?\") says it may be refused", G7StartRefusal.bootNote(false, Arrays.asList("?")).contains("확인 불가"));
        System.out.println(fails == 0 ? "G7 STARTREFUSAL OK" : "G7 STARTREFUSAL FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
