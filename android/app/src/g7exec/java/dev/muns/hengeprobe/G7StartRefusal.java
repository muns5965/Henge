package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * A boot request the app REFUSED before any VM log existed (for example: the chosen clone is the base of a COW clone). Every refused attempt gets its own
 * file g7_start_refused_&lt;13-digit ms&gt;[-n].txt, never an overwrite, so repeated refusals stay apart. It is NOT a g7_cboot_* file: the boot-log readers
 * (newestCloneLog, describeSaved) keep meaning "a VM was started". No Android classes; host-tested.
 */
final class G7StartRefusal {
    private G7StartRefusal() {}

    static final String PREFIX = "g7_start_refused_";
    static final String REGEX = "g7_start_refused_[0-9]{13}(-[0-9]{1,2})?\\.txt";
    static final int MAX_KEEP_NEW = 60;   // after this many records no further file is written (nothing is deleted); the status text still says why

    /** The text of one record. deps may be empty; every field is plain text. */
    static String text(long nowMs, String attemptId, String selectedClone, String target, String kind, String bootMode, int seconds, int usbMode, boolean consent, String reason, List<String> dependents, String buildLine) {
        StringBuilder b = new StringBuilder("g7-start-refused v1\n");
        b.append("attempt_id=").append(attemptId).append('\n');
        b.append("requested_at_ms=").append(nowMs).append('\n');
        b.append("selected_clone=").append(selectedClone).append('\n');
        b.append("actual_target=").append(target).append('\n');
        b.append("target_kind=").append(kind).append('\n');
        b.append("boot_mode=").append(bootMode).append('\n');
        b.append("requested_seconds=").append(seconds).append('\n');
        b.append("usb_mode=").append(usbMode).append('\n');
        b.append("consent_checked=").append(consent).append('\n');
        b.append("cow_dependents=").append(dependents == null || dependents.isEmpty() ? "none" : dependents.toString()).append('\n');
        b.append("runner_spawned=false\n");
        b.append("vm_log_created=false\n");
        b.append("started=false\n");
        b.append("reason=").append(reason == null ? "" : reason.replace('\n', ' ')).append('\n');
        b.append("build=").append(buildLine).append('\n');
        return b.toString();
    }

    /** Writes the record as a NEW file (CREATE_NEW); returns it, or null when it could not be written or the limit is reached. Never throws. */
    static File write(File filesDir, long nowMs, String text) {
        try {
            if (all(filesDir).size() >= MAX_KEEP_NEW) return null;
            for (int n = 0; n < 100; n++) {
                File f = new File(filesDir, PREFIX + nowMs + (n == 0 ? "" : "-" + n) + ".txt");
                try { Files.write(f.toPath(), text.getBytes(StandardCharsets.UTF_8), StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE); return f; }
                catch (java.nio.file.FileAlreadyExistsException e) { /* same millisecond: next suffix */ }
            }
        } catch (IOException | RuntimeException e) { /* the status text still carries the reason */ }
        return null;
    }

    /** Oldest first. */
    static List<File> all(File filesDir) {
        File[] l = filesDir.listFiles((d, n) -> n.matches(REGEX));
        if (l == null) return new ArrayList<>();
        Arrays.sort(l, (a, b) -> Long.compare(msOf(a.getName()), msOf(b.getName())) != 0 ? Long.compare(msOf(a.getName()), msOf(b.getName())) : a.getName().compareTo(b.getName()));
        return new ArrayList<>(Arrays.asList(l));
    }

    static File newest(File filesDir) { List<File> l = all(filesDir); return l.isEmpty() ? null : l.get(l.size() - 1); }

    static long msOf(String name) {
        try { return Long.parseLong(name.substring(PREFIX.length(), PREFIX.length() + 13)); } catch (RuntimeException e) { return -1; }
    }

    static long cbootMsOf(String name) {
        try { return Long.parseLong(name.substring("g7_cboot_".length(), "g7_cboot_".length() + 13)); } catch (RuntimeException e) { return -1; }
    }

    /** What the NEWEST start attempt was, judged by the times in the file names (not by file modification time). */
    enum Latest { NONE, BOOT, REFUSED }

    static Latest latest(long newestBootMs, long newestRefusedMs) {
        if (newestBootMs < 0 && newestRefusedMs < 0) return Latest.NONE;
        return newestRefusedMs > newestBootMs ? Latest.REFUSED : Latest.BOOT;
    }

    static Latest latest(File filesDir) {
        long boot = -1; File[] l = filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        if (l != null) for (File f : l) boot = Math.max(boot, cbootMsOf(f.getName()));
        File r = newest(filesDir);
        return latest(boot, r == null ? -1 : msOf(r.getName()));
    }

    /** One line saying which attempt a shared/copied log belongs to, so an old boot log is never taken for today's attempt. */
    static String label(String fileName, Latest latest, String fmtTime) {
        boolean refused = fileName.matches(REGEX);
        String what = refused ? "부팅 거부 기록(VM 시작 안 함)" : "VM 부팅 로그";
        String warn = "";
        if (!refused && latest == Latest.REFUSED) warn = " — 주의: 이 로그가 마지막 시도가 아닙니다. 마지막 시도는 부팅 거부였습니다.";
        return what + " " + fileName + (fmtTime == null ? "" : " (" + fmtTime + ")") + warn;
    }

    /** The picker's warning for a clone that a normal boot would be refused for: it is the base of COW clones. "" when nothing blocks. A COW clone itself is never blocked by this rule. */
    static String bootNote(boolean cow, List<String> deps) {
        if (cow || deps == null || deps.isEmpty()) return "";
        if (deps.size() == 1 && "?".equals(deps.get(0))) return "⚠ COW 의존 여부 확인 불가";
        return "⚠ 직접 부팅 불가 (" + String.join(", ", deps) + " 사용 중)";
    }

    static boolean isBaseCase(List<String> deps) { return deps != null && !deps.isEmpty() && !deps.contains("?"); }

    /** Pop-up title: short, and not repeated in the body. */
    static String title(String clone, List<String> deps) { return isBaseCase(deps) ? clone + " 직접 부팅 불가" : "부팅을 시작하지 않았습니다"; }

    /** Pop-up body for the person: why (1-2 sentences) and that nothing changed. No file names, no log talk. */
    static String popup(String clone, String reason, List<String> deps, boolean recorded) {
        if (isBaseCase(deps)) return String.join(", ", deps) + "이(가) 이 복제본을 사용 중이라 데이터 보호를 위해 직접 부팅할 수 없습니다.\n기존 데이터는 변경되지 않았습니다.";
        return (reason == null || reason.isEmpty() ? "시작 조건을 만족하지 못했습니다." : reason) + "\n기존 데이터는 변경되지 않았습니다.";
    }

    /** The collapsed 'details' part: the technical reason and where the record is. */
    static String detail(String clone, String reason, List<String> deps, String recordName) {
        StringBuilder b = new StringBuilder("선택: ").append(clone).append("\n사유: ").append(reason == null ? "" : reason);
        if (deps != null && !deps.isEmpty()) b.append("\nCOW 의존: ").append(deps);
        b.append("\n기록: ").append(recordName == null ? "쓰지 못함" : recordName + " (크래시 ZIP에 포함)");
        return b.toString();
    }
}
