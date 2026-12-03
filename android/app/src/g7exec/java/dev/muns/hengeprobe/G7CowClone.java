package dev.muns.hengeprobe;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import java.util.function.IntSupplier;

/**
 * [G7-EXEC] Only in the g7exec source set. Creates and resets COPY-ON-WRITE clones (vm/clones/clone-NNN holding only macos_aux.img, macos_disk.cow, macos_disk.cow.lock and cow_state.txt; its disk is a finished
 * base clone, read-only). Java never writes that format: it starts the small program libg7cowtool.so (host/cow_tool.c: --make NAME --base BASE, or --reset NAME; no machine, no ROM) and shows the result. The program
 * (host/cow_make.h) verifies the base exactly as for a boot, locks it, copies the ~32 MiB AUX, makes the empty overlay and writes cow_state.txt LAST; a failure removes what it made.
 * Same gate as every other start/delete: inside G7ExecLauncher.START_LOCK, no live install run, no live clone boot or copy, no runner process (or unknown), no unfinished isolation.
 * No Android classes: tests/java/G7CowCloneTest.java runs on a plain JVM with a fake process.
 */
public final class G7CowClone {
    private G7CowClone() {}

    /** The small program that makes and resets COW clone folders (host/cow_tool.c). Not the boot runner: that binary never creates, renames or removes a file. */
    static final String LIB_NAME = "libg7cowtool.so";
    static boolean isPackaged(File nativeLibDir) { return nativeLibDir != null && new File(nativeLibDir, LIB_NAME).isFile(); }

    public interface Spawner { Process spawn(List<String> command) throws IOException; }
    static final Spawner REAL = c -> new ProcessBuilder(c).redirectErrorStream(true).start();
    /** Room that must stay free besides the AUX copy (the overlay starts at ~260 KiB; it grows with what the guest writes). */
    public static final long RESERVE_BYTES = 512L << 20;
    static long TIMEOUT_S = 120;   // not final: the test shortens it
    /** A tool process that did not end after destroyForcibly: nothing else (make, reset, delete) may touch clones until it is really gone. */
    private static volatile Process stuck = null;
    public static boolean hasLive() { Process p = stuck; if (p == null) return false; if (p.isAlive()) return true; stuck = null; return false; }

    public static final class Result {
        public final boolean ok; public final String message; public final String name;
        Result(boolean ok, String message, String name) { this.ok = ok; this.message = message; this.name = name; }
    }

    private static final java.util.regex.Pattern NAME = java.util.regex.Pattern.compile("clone-[0-9]{3}");

    /** The next free clone-NNN (highest existing number + 1, at least 001), or null when 999 is taken. */
    static String nextName(File clones) {
        int max = 0;
        File[] k = clones.listFiles();
        if (k != null) for (File d : k) if (NAME.matcher(d.getName()).matches()) max = Math.max(max, Integer.parseInt(d.getName().substring(6)));
        return max >= 999 ? null : String.format(java.util.Locale.US, "clone-%03d", max + 1);
    }

    public static Result create(File nativeLibDir, File priv, String base, IntSupplier runnerStatus, BooleanSupplier otherLive) {
        return run(REAL, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, otherLive, nativeLibDir, priv, base, null, runnerStatus, priv::getUsableSpace);
    }
    public static Result reset(File nativeLibDir, File priv, String name, IntSupplier runnerStatus, BooleanSupplier otherLive) {
        return run(REAL, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, otherLive, nativeLibDir, priv, null, name, runnerStatus, priv::getUsableSpace);
    }

    static Result run(Spawner sp, boolean enabled, BooleanSupplier live, BooleanSupplier otherLive, File nativeLibDir, File privIn, String base, String resetName, IntSupplier runnerStatus, java.util.function.LongSupplier free) {
        final boolean make = resetName == null;
        final String verb = make ? "COW 복제본을 만들지" : "COW 복제본을 초기화하지";
        synchronized (G7ExecLauncher.START_LOCK) {
            String g = G7Isolation.gate(enabled, live, runnerStatus);
            if (g != null) return new Result(false, g.replace("격리하지", verb).replace("아무것도 옮기지", "아무것도 바꾸지"), null);
            if (hasLive()) return new Result(false, "이전 COW 작업의 프로세스가 아직 끝나지 않아 " + verb + " 않았습니다. 잠시 후 다시 시도하세요.", null);
            if (otherLive != null && otherLive.getAsBoolean()) return new Result(false, "복제본 부팅 또는 복제가 진행 중이라 " + verb + " 않았습니다. 아무것도 바꾸지 않았습니다.", null);
            if (!isPackaged(nativeLibDir)) return new Result(false, "실행 파일(" + LIB_NAME + ")이 이 빌드에 없어 " + verb + " 않았습니다.", null);
            final File priv;
            try { priv = privIn.getCanonicalFile(); } catch (IOException e) { return new Result(false, "경로를 확인하지 못해 " + verb + " 않았습니다.", null); }
            long ecid = G7ProbeLauncher.readEcid(priv);
            if (ecid <= 0) return new Result(false, "ECID를 확인하지 못해 " + verb + " 않았습니다.", null);
            if (G7Isolation.pending(priv)) return new Result(false, "끝나지 않은 격리가 있어 " + verb + " 않았습니다.", null);
            File clones = new File(priv, "clones");
            String name;
            if (make) {
                final boolean orig = G7Storage.ORIGINAL_BASE.equals(base);
                if (base == null || (!orig && !NAME.matcher(base).matches())) return new Result(false, "올바른 기준 복제본 이름이 아닙니다.", null);
                String bad = orig ? G7Clone.validateOriginal(priv, ecid) : G7Clone.validate(new File(clones, base), priv, ecid);
                if (bad != null) return new Result(false, orig ? "복원 완료 원본을 기준으로 쓸 수 없습니다: " + bad : "기준으로 쓸 수 없는 복제본입니다(" + base + "): " + bad + ". 기준은 검증된 일반(희소) 복제본이어야 합니다.", null);
                if (!orig && G7Storage.isCowDir(new File(clones, base))) return new Result(false, "COW 복제본은 기준이 될 수 없습니다.", null);
                long auxLen = (orig ? new File(priv, "macos_aux.img") : new File(new File(clones, base), "macos_aux.img")).length();
                long need = Math.max(auxLen, 0) * 2 + RESERVE_BYTES;   // the AUX copy (+ its temporary .new while it is renamed) and room for the overlay to grow
                if (free.getAsLong() < need) return new Result(false, "여유 공간이 필요한 " + G7Storage.fmt(need) + "(AUX 복사 " + G7Storage.fmt(auxLen) + " x2 + 여유 " + G7Storage.fmt(RESERVE_BYTES) + ") 미만이라 " + verb + " 않았습니다.", null);
                name = nextName(clones);
                if (name == null) return new Result(false, "더 만들 수 있는 복제본 번호가 없습니다.", null);
            } else {
                if (resetName == null || !NAME.matcher(resetName).matches()) return new Result(false, "올바른 복제본 이름이 아닙니다.", null);
                if (!G7Storage.isCowDir(new File(clones, resetName))) return new Result(false, resetName + "은(는) COW 복제본이 아닙니다. 아무것도 바꾸지 않았습니다.", null);
                name = resetName;
                String rb = G7Storage.cowBase(new File(clones, resetName));
                long auxLen = rb == null ? 0 : (G7Storage.ORIGINAL_BASE.equals(rb) ? new File(priv, "macos_aux.img") : new File(new File(clones, rb), "macos_aux.img")).length();
                long need = auxLen * 2 + RESERVE_BYTES;   // the restored AUX is written next to the old one before it replaces it
                if (free.getAsLong() < need) return new Result(false, "여유 공간이 필요한 " + G7Storage.fmt(need) + " 미만이라 " + verb + " 않았습니다.", null);
            }
            List<String> cmd = new ArrayList<>();
            cmd.add(new File(nativeLibDir, LIB_NAME).getPath());
            if (make) { cmd.add("--make"); cmd.add(name); cmd.add("--base"); cmd.add(base); } else { cmd.add("--reset"); cmd.add(name); }
            cmd.add("--ecid-dir"); cmd.add(priv.getPath());   // plain canonical path; the ECID itself never travels on a command line
            final StringBuilder out = new StringBuilder();
            Process p;
            try { p = sp.spawn(cmd); }
            catch (IOException e) { return new Result(false, "COW 도구를 시작하지 못했습니다: " + G7ExecLauncher.mask(String.valueOf(e.getMessage()), ecid), null); }
            Thread rd = new Thread(() -> {
                try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8))) {
                    String l; while ((l = r.readLine()) != null) { synchronized (out) { if (out.length() < 8192) out.append(l).append('\n'); } }
                } catch (IOException ignored) { }
            }, "g7-cow-make");
            rd.setDaemon(true); rd.start();
            boolean done; int rc = -1;
            try { done = p.waitFor(TIMEOUT_S, TimeUnit.SECONDS); if (done) rc = p.exitValue(); }
            catch (InterruptedException e) { Thread.currentThread().interrupt(); done = false; }
            if (!done) {
                p.destroyForcibly();
                boolean gone = false;
                try { gone = p.waitFor(10, TimeUnit.SECONDS); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
                if (!gone) stuck = p;
                return new Result(false, name + " 작업이 " + TIMEOUT_S + "초 안에 끝나지 않아 중단했습니다." + (gone ? " 프로세스 종료를 확인했습니다." : " 프로세스가 아직 끝나지 않아 종료될 때까지 다른 복제본 작업을 막습니다.") + " 완성되지 않은 폴더는 삭제 목록에서 지울 수 있고, 초기화는 다시 실행하면 이어서 고칩니다.", name);
            }
            try { rd.join(2000); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
            String text; synchronized (out) { text = out.toString(); }
            boolean ok = rc == 0 && text.contains("cow_tool RESULT: OK");
            String line = "";
            for (String l : text.split("\n")) if (l.startsWith("cow_tool COW-")) line = l.substring("cow_tool ".length());
            String m = G7ExecLauncher.mask(line, ecid);
            if (ok) return new Result(true, name + (make ? "을(를) 만들었습니다(기준 " + base + ", 디스크 복사 없음)." : "을(를) 초기화했습니다(변경분 삭제, AUX 복원).") + " " + m, name);
            return new Result(false, name + (make ? " 생성" : " 초기화") + " 실패: " + (m.isEmpty() ? "COW 도구가 결과를 알리지 않았습니다(종료 코드 " + rc + ")" : m), name);
        }
    }

    /** The COW clones that can be booted: folder shape and marker checked (the runner checks everything again, including the base, when it starts). Looks only. */
    public static List<File> listValid(File privIn) {
        List<File> out = new ArrayList<>();
        File priv; try { priv = privIn.getCanonicalFile(); } catch (IOException e) { return out; }
        long ecid = G7ProbeLauncher.readEcid(priv);
        File[] k = new File(priv, "clones").listFiles();
        if (k == null || ecid <= 0) return out;
        java.util.Arrays.sort(k);
        for (File d : k) if (validate(d, priv, ecid) == null) out.add(d);
        return out;
    }

    private static boolean regular(File f) { return Files.isRegularFile(f.toPath(), LinkOption.NOFOLLOW_LINKS); }

    /** null = looks like a finished COW clone of this app's clones folder; else why not. */
    public static String validate(File dir, File priv, long ecid) {
        try {
            if (dir == null || !NAME.matcher(dir.getName()).matches()) return "복제 폴더 이름이 아닙니다";
            File want = new File(new File(priv.getCanonicalFile(), "clones"), dir.getName());
            if (!dir.getCanonicalFile().equals(want) || !dir.getAbsoluteFile().equals(dir.getCanonicalFile())) return "복제 폴더 경로가 이 앱의 clones 폴더가 아닙니다";
            if (Files.isSymbolicLink(dir.toPath()) || !Files.isDirectory(dir.toPath(), LinkOption.NOFOLLOW_LINKS)) return "복제 폴더가 일반 폴더가 아닙니다";
            File[] have = dir.listFiles(); if (have == null) return "복제 폴더를 읽을 수 없습니다";
            java.util.Set<String> known = new java.util.HashSet<>(java.util.Arrays.asList("macos_aux.img", "macos_disk.cow", "macos_disk.cow.lock", "cow_state.txt"));
            for (File f : have) { if (!known.contains(f.getName())) return "COW 복제본에 속하지 않는 파일이 있습니다(" + f.getName() + ")"; if (!regular(f)) return f.getName() + "이(가) 일반 파일이 아닙니다"; }
            for (String need : new String[] {"macos_aux.img", "macos_disk.cow", "cow_state.txt"}) if (!regular(new File(dir, need))) return need + "이(가) 없습니다(만들다 만 복제본이거나 초기화가 끝나지 않았습니다)";
            String st = new String(Files.readAllBytes(new File(dir, "cow_state.txt").toPath()), StandardCharsets.US_ASCII);
            String[] ln = st.split("\n", -1);
            if (ln.length != 6 || !ln[5].isEmpty()) return "cow_state.txt가 다섯 줄이 아닙니다";
            if (!ln[0].equals("state=cow_clone_complete")) return ln[0].equals("state=cow_reset_in_progress") ? "초기화가 끝나지 않았습니다(다시 초기화하세요)" : "cow_state.txt가 완성 상태가 아닙니다";
            final String bn = ln[1].startsWith("base=") ? ln[1].substring(5) : "";
            final boolean orig = G7Storage.ORIGINAL_BASE.equals(bn);
            if (!ln[1].startsWith("base=") || (!orig && !NAME.matcher(bn).matches()) || bn.equals(dir.getName())) return "기준 복제본 이름이 올바르지 않습니다";
            String bad = orig ? G7Clone.validateOriginal(priv.getCanonicalFile(), ecid) : G7Clone.validate(new File(new File(priv.getCanonicalFile(), "clones"), bn), priv.getCanonicalFile(), ecid);
            if (bad != null) return "기준 " + (orig ? "복원 완료 원본" : bn) + " 을(를) 쓸 수 없습니다: " + bad;
            return null;
        } catch (IOException | RuntimeException e) { return "COW 복제본을 확인하지 못했습니다"; }
    }
}
