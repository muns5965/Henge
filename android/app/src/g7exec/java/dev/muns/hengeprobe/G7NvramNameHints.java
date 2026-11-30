package dev.muns.hengeprobe;

/**
 * [G7-EXEC] Pointers to variable names that PUBLIC sources mention in a boot context, used only to tag lines of the clone comparison report. This is NOT knowledge about this guest: every text says the meaning here is unconfirmed,
 * and nothing reads these names to decide or write anything. Sources: docs/research/recovery-boot-selection.md section 4. No Android classes.
 */
final class G7NvramNameHints {
    private G7NvramNameHints() { }

    /** eclecticlight.co "NVRAM in Apple silicon Macs" 2024-07-30, asahilinux.org/docs/fw/boot, and for recovery-boot-mode only Intel-era forum posts. Listed here says NOTHING about this guest. */
    static final String[][] NAMES = {
        {"auto-boot", "공개 자료(eclecticlight)에 '자동 부팅 여부'로 나옴; 이 게스트에서의 의미는 미확인"},
        {"boot-volume", "공개 자료(eclecticlight, asahilinux)에 '기본 부팅 볼륨'으로 나옴; 이 게스트에서의 의미는 미확인"},
        {"upgrade-boot-volume", "공개 자료(eclecticlight)에 이름만 나옴; 의미 미확인"},
        {"update-volume", "공개 자료(asahilinux)에 이름만 나옴; 의미 미확인"},
        {"boot-args", "공개 자료에 Apple silicon에서 동작한다는 확인 없음"},
        {"recovery-boot-mode", "공개 자료는 Intel 시기 macOS(Mojave~Monterey) 글뿐이고 Apple silicon에서 동작한다는 확인 없음"}};

    static String hintFor(String key) {
        String n = key.substring(key.indexOf('/') + 1);
        for (String[] h : NAMES) if (h[0].equals(n)) return h[1];
        return null;
    }

}
