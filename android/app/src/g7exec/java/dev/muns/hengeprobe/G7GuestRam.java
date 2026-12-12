package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.StandardCopyOption;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Guest RAM size of a boot: the choice (2048 / 3072 / 4096 MiB), where it is remembered per VM, and the check that refuses a size this device cannot hold.
 * Pure Java (no Android classes) so a plain JVM tests it; the device memory numbers come through {@link MemProvider}.
 *
 * Stored per clone in one small file "guest_ram_mb.txt" next to vm_ecid.txt (lines "name=MiB"); a missing, unreadable, oversized or invalid entry means the default 2048.
 * The value is read again at every start (also a restart after a stop or a crash), so the command line never depends on what a dialog held last.
 * Only the --ram-mb argument of a clone boot changes; no disk, AUX, NVRAM or clone file is touched by choosing or changing it.
 */
final class G7GuestRam {
    private G7GuestRam() { }

    static final int DEFAULT_MB = 2048;
    static final int[] CHOICES = {2048, 3072, 4096};
    /** The runner itself accepts 64..4096 (host/runner_vm_core.c); nothing here may pass more. */
    static final int RUNNER_MAX_MB = 4096;
    /** Key of the original install pair booted directly (not a valid clone name, so it cannot collide). */
    static final String KEY_ORIGINAL = "@original";
    static final String FILE_NAME = "guest_ram_mb.txt";
    private static final int MAX_FILE_BYTES = 4096, MAX_LINES = 64;

    /** Heuristic limits (not measured on a device): MiB of device RAM the Android system reports (ActivityManager totalMem is below the printed size: an 8 GB phone shows about 7400, a 12 GB phone about 11000). */
    static final long MIN_TOTAL_3072_MIB = 7000, MIN_TOTAL_4096_MIB = 10500;
    /** MiB that must stay free besides guest RAM and the JIT region: the runner and the app, the Vulkan driver and GPU buffers, the shared frame memory. Turnip adds its own driver memory. */
    static final long RESERVE_MIB = 1024, RESERVE_TURNIP_EXTRA_MIB = 256;

    static boolean validMb(int mb) { for (int c : CHOICES) if (c == mb) return true; return false; }
    static int indexOf(int mb) { for (int i = 0; i < CHOICES.length; i++) if (CHOICES[i] == mb) return i; return 0; }
    static boolean validKey(String k) { return k != null && (KEY_ORIGINAL.equals(k) || k.matches("[A-Za-z0-9][A-Za-z0-9._-]{0,63}")); }

    /** Total and currently available device memory in MiB; a value below 0 = not known. */
    interface MemProvider { long totalMib(); long availMib(); }

    /** Reads /proc/meminfo (MemTotal, MemAvailable); the app replaces it with ActivityManager.MemoryInfo (totalMem, availMem) when it has a Context. Unknown = -1. */
    static final MemProvider PROC = new MemProvider() {
        private long kb(String key) {
            try {
                for (String l : Files.readAllLines(new File("/proc/meminfo").toPath(), StandardCharsets.US_ASCII)) {
                    if (l.startsWith(key + ":")) { String n = l.substring(key.length() + 1).replaceAll("[^0-9]", ""); return n.isEmpty() ? -1 : Long.parseLong(n) / 1024; }
                }
            } catch (IOException | RuntimeException e) { /* unknown */ }
            return -1;
        }
        @Override public long totalMib() { return kb("MemTotal"); }
        @Override public long availMib() { return kb("MemAvailable"); }
    };
    static volatile MemProvider mem = PROC;

    /** The refusal text for starting with ramMb on this device, or null when it may start. 2048 is never checked (that is what every earlier build ran). */
    static String refusal(int ramMb, int jitMb, boolean turnip, MemProvider mp) {
        if (!validMb(ramMb)) return "허용되지 않은 게스트 RAM 크기(" + ramMb + " MiB)라 시작하지 않았습니다. 2048, 3072, 4096 MiB만 고를 수 있습니다.";
        if (ramMb == DEFAULT_MB) return null;
        long total, avail;
        try { total = mp == null ? -1 : mp.totalMib(); avail = mp == null ? -1 : mp.availMib(); } catch (RuntimeException e) { total = -1; avail = -1; }
        if (total < 0 || avail < 0) return "이 기기의 메모리 크기를 확인하지 못해 게스트 RAM " + ramMb + " MiB로 시작하지 않았습니다. 2048 MiB를 고르세요.";
        long minTotal = ramMb >= 4096 ? MIN_TOTAL_4096_MIB : MIN_TOTAL_3072_MIB;
        if (total < minTotal) return "이 기기의 전체 메모리(" + total + " MiB)로는 게스트 RAM " + ramMb + " MiB를 쓰기에 부족해 시작하지 않았습니다(필요 " + minTotal + " MiB 이상). 2048 MiB로 시작하세요.";
        long need = ramMb + Math.max(0, jitMb) + RESERVE_MIB + (turnip ? RESERVE_TURNIP_EXTRA_MIB : 0);
        if (avail < need) return "지금 쓸 수 있는 메모리(" + avail + " MiB)가 게스트 RAM " + ramMb + " MiB에 필요한 양(약 " + need + " MiB: RAM + JIT " + jitMb + " MiB + 예비)보다 적어 시작하지 않았습니다. 다른 앱을 닫고 다시 시도하거나 2048 MiB를 고르세요.";
        return null;
    }

    /** One line for the dialog: what the device reports and whether ramMb would be accepted now. */
    static String describe(int ramMb, int jitMb, boolean turnip, MemProvider mp) {
        String why = refusal(ramMb, jitMb, turnip, mp);
        long t = -1, a = -1; try { if (mp != null) { t = mp.totalMib(); a = mp.availMib(); } } catch (RuntimeException e) { /* unknown */ }
        String dev = t < 0 || a < 0 ? "기기 메모리: 확인 못함" : "기기 메모리: 전체 " + t + " MiB, 사용 가능 " + a + " MiB";
        return dev + (why == null ? (ramMb == DEFAULT_MB ? " · 기본값(변경 없음)" : " · " + ramMb + " MiB 가능(기기 검증 전)") : " · 지금은 " + ramMb + " MiB로 시작할 수 없음");
    }

    private static File file(File priv) { return new File(priv, FILE_NAME); }

    private static Map<String, Integer> readAll(File priv) {
        Map<String, Integer> m = new LinkedHashMap<>();
        try {
            java.nio.file.Path p = file(priv).toPath();
            if (!Files.isRegularFile(p, LinkOption.NOFOLLOW_LINKS) || Files.size(p) > MAX_FILE_BYTES) return m;
            int n = 0;
            for (String l : new String(Files.readAllBytes(p), StandardCharsets.US_ASCII).split("\n")) {
                if (++n > MAX_LINES) break;
                int eq = l.indexOf('=');
                if (eq <= 0) continue;
                String k = l.substring(0, eq).trim(), v = l.substring(eq + 1).trim();
                if (!validKey(k) || !v.matches("[0-9]{1,5}")) continue;
                int mb = Integer.parseInt(v);
                if (validMb(mb)) m.put(k, mb);
            }
        } catch (IOException | RuntimeException e) { m.clear(); }
        return m;
    }

    /** The remembered RAM size of this VM; the default when nothing valid is stored (also for a null priv or key). */
    static int load(File priv, String key) {
        if (priv == null || !validKey(key)) return DEFAULT_MB;
        Integer v = readAll(priv).get(key);
        return v == null ? DEFAULT_MB : v;
    }

    /** Remembers the size for this VM (atomic replace; other VMs' entries are kept). False when the value or key is invalid or the file cannot be written. */
    static boolean save(File priv, String key, int mb) {
        if (priv == null || !validKey(key) || !validMb(mb)) return false;
        Map<String, Integer> m = readAll(priv);
        if (mb == DEFAULT_MB) m.remove(key); else m.put(key, mb);   // the default is stored as "no entry": the file never grows for people who do not use this
        try {
            File f = file(priv), tmp = new File(priv, FILE_NAME + ".tmp");
            if (m.isEmpty()) { Files.deleteIfExists(f.toPath()); return true; }
            StringBuilder sb = new StringBuilder();
            for (Map.Entry<String, Integer> e : m.entrySet()) sb.append(e.getKey()).append('=').append(e.getValue()).append('\n');
            Files.write(tmp.toPath(), sb.toString().getBytes(StandardCharsets.US_ASCII));
            Files.move(tmp.toPath(), f.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            return true;
        } catch (IOException | RuntimeException e) { return false; }
    }

    /** The key of the VM a start belongs to: the clone folder's name, or KEY_ORIGINAL for the direct boot of the original pair. */
    static String keyFor(File cloneDir, boolean direct) { return direct ? KEY_ORIGINAL : cloneDir == null ? null : cloneDir.getName(); }

    /** The runner arguments for this size (always the same two tokens). */
    static String[] runnerArgs(int ramMb) { return new String[] {"--ram-mb", String.valueOf(validMb(ramMb) ? ramMb : DEFAULT_MB)}; }
}
