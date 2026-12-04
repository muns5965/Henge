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
        check("popup: names clone, reason, dependents and the record", G7StartRefusal.popup("clone-004", "r", Arrays.asList("clone-005"), true).contains("clone-005") && G7StartRefusal.popup("clone-004", "r", new ArrayList<String>(), false).contains("쓰지 못했습니다"));
        check("bootNote: unknown dependents (\"?\") says it may be refused", G7StartRefusal.bootNote(false, Arrays.asList("?")).contains("확인하지 못해"));
        System.out.println(fails == 0 ? "G7 STARTREFUSAL OK" : "G7 STARTREFUSAL FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
