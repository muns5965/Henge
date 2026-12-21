package dev.muns.hengeprobe;

import java.io.File;

/**
 * [G7-EXEC] Boot-mode choice of the clone-boot dialog (normal / Recovery / automatic) as CODE STRUCTURE. Only what is confirmed is connected: NORMAL (what every run does today, nothing is changed).
 * RECOVERY and AUTO are listed but UNCONFIRMED: no boot-mode variable or option has been confirmed for this guest (docs/research/recovery-boot-selection.md section 4), so a start with one of them is
 * refused before anything is spawned or written. When a variable is confirmed later, flip {@link #CONFIRMED} for that mode and add the single write; the guards in {@link #refuse} already require
 * a NEW clone (a recorded copy, no earlier boot, not the original) and the clone-write consent. No Android classes, nothing is written here.
 */
public final class G7BootMode {
    private G7BootMode() { }

    public static final int NORMAL = 0, RECOVERY = 1, AUTO = 2;
    public static final String[] LABELS = {"일반 부팅 (현재 동작, 기본)", "Recovery 부팅 (미확정 - 사용 불가)", "자동 선택 (미확정 - 사용 불가)"};
    static final String[] RUNNER_NAMES = {"normal", "recovery", "auto"};
    /** true = a variable/option for this mode is confirmed AND wired. Only NORMAL is. */
    static final boolean[] CONFIRMED = {true, false, false};

    public static boolean valid(int mode) { return mode >= NORMAL && mode <= AUTO; }
    public static boolean confirmed(int mode) { return valid(mode) && CONFIRMED[mode]; }
    public static String runnerName(int mode) { return valid(mode) ? RUNNER_NAMES[mode] : "?"; }

    /** The boot dialog's own choice values (spinner position): 0 normal (clears leftover Recovery variables when present), 1 Recovery (writes them), 2 NVRAM as it is. */
    public static final int CHOICE_NORMAL = 0, CHOICE_RECOVERY = 1, CHOICE_AS_IS = 2;

    /** An export-only run (--boot-env-export: the runner opens the clone read-only and creates no machine) never changes the clone's NVRAM: whatever the dialog says, it behaves as "NVRAM as it is". */
    public static int effectiveDialogChoice(int choice, boolean exportOnly) { return exportOnly ? CHOICE_AS_IS : choice; }

    /** true when applying this dialog choice would write the clone's NVRAM (backup + G7RecoveryExp edit). Always false for an export-only run; mirrors what the dialog does for the other runs. */
    public static boolean writesNvram(int choice, boolean hasRecoverySettings, boolean exportOnly) {
        if (exportOnly) return false;
        return choice == CHOICE_RECOVERY || (choice == CHOICE_NORMAL && hasRecoverySettings);
    }

    /** The opt-in NVRAM pre-seed marker (G7Storage.setPreseedMarker) is only touched by runs that boot a machine; an export-only run leaves it exactly as it is. */
    public static boolean mayTouchPreseedMarker(boolean exportOnly) { return !exportOnly; }

    /** One line for the dialog under the spinner. */
    public static String note(int mode) {
        if (!valid(mode)) return "알 수 없는 부팅 모드";
        if (mode == NORMAL) return "일반 부팅: 부팅 모드를 바꾸지 않습니다(지금까지와 같음).";
        return "미확정: 이 게스트에서 Recovery/정상을 가르는 NVRAM 변수나 옵션이 확인되지 않아 시작하지 않습니다. 공개 자료의 변수명(예: recovery-boot-mode)은 Apple silicon에서 확인된 바 없습니다.";
    }

    /** null = allowed; otherwise the Korean reason shown instead of starting. */
    public static String refuse(int mode, boolean direct, File cloneDir, File priv, File filesDir) { return refuse(mode, direct, cloneDir, priv, filesDir, CONFIRMED); }

    static String refuse(int mode, boolean direct, File cloneDir, File priv, File filesDir, boolean[] confirmed) {
        if (!valid(mode)) return "알 수 없는 부팅 모드라 시작하지 않았습니다.";
        if (mode == NORMAL) return null;
        if (!confirmed[mode]) return (mode == RECOVERY
                ? "러너 옵션 --boot-mode recovery는 의도적으로 거부합니다(러너는 NVRAM을 쓰지 않으며, 이 옵션으로 Recovery를 고르는 변수는 확인된 변수가 없음). Recovery는 앱이 COW 복제본의 NVRAM(R3: boot-command, recovery-boot-mode)을 먼저 고친 뒤 '일반 부팅'(--boot-mode normal)으로 시작하는 경로로만 가능합니다. 원본·기준 복제본은 건드리지 않았고 VM도 시작하지 않았습니다. "
                : "자동 선택(--boot-mode auto)은 규칙이 없어 거부합니다. 일반 부팅으로 대신 시작하지 않았고 VM도 시작하지 않았습니다. ")
                + "부팅 모드 '" + LABELS[mode] + "'는 확인된 변수·옵션이 없어 시작하지 않았습니다. (없는 자료: " + G7BootModePlan.missingDatum(mode) + ")";
        if (direct || cloneDir == null) return "일반 부팅이 아닌 모드는 원본 직접 부팅에서 허용되지 않습니다. 시작하지 않았습니다.";
        String fresh = freshCloneProblem(priv, filesDir, cloneDir.getName());
        return fresh == null ? null : "부팅 모드를 바꾸려면 새 복제본이어야 합니다: " + fresh + " 시작하지 않았습니다.";
    }

    /** A clone is NEW when clone_origins.txt records where it was copied from and no saved boot log mentions it. null = new. Read only. */
    static String freshCloneProblem(File priv, File filesDir, String cloneName) {
        if (cloneName == null || !cloneName.matches("clone-[0-9]{3}")) return "복제본 이름이 올바르지 않습니다.";
        if (G7Clone.originOf(priv, cloneName) == null) return "복제본 출처 기록(clone_origins.txt)이 없습니다.";
        G7CloneHistory.Boots b = G7CloneHistory.bootsOf(filesDir, cloneName);
        if (b.runs > 0) return "이미 " + b.runs + "번 부팅한 복제본입니다(부팅 기록 있음).";
        return null;
    }
}
