package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * [G7-EXEC] What is KNOWN about a clone, for the pick lists: when it was made, from what, how much real space it uses, and what the saved boot logs (files/g7_cboot_NNNN.txt) say about boots of THAT clone.
 * Read only, derived from files that already exist; nothing new is stored and the marker format is unchanged. A clone with no saved log is shown as "boot history unknown", never as good.
 * "Kernel" is the CPU-sample ESTIMATE of G7BootStage, said so in the text. Passing the structure check (validate()) is NOT a successful boot and is not shown as one. No Android classes.
 */
public final class G7CloneHistory {
    private G7CloneHistory() {}
    static final Pattern CLONE = Pattern.compile("clones/(clone-[0-9]{3}) verified");
    static final Pattern FRAMES = Pattern.compile("frames published ([0-9]+)");
    static final Pattern POPPED = Pattern.compile("cmds popped ([0-9]+)");
    static final Pattern RECOVERY = Pattern.compile("iBoot[A-Za-z0-9]* recovery mode");
    static final Pattern EXIT = Pattern.compile("g7-cboot-exit: (\\S+)");
    static final Pattern FLUSH = Pattern.compile("disk_flush=(\\S+)");
    static final Pattern STOP = Pattern.compile("stop_kind=(\\S+)");
    static final Pattern MACOS = Pattern.compile("macos_boot=(\\S+)");
    static final Pattern CMDLEN = Pattern.compile("g7-boot-fb: boot_args tail .*?cmdline_len=([0-9]+)");
    static final Pattern CMDLINE = Pattern.compile("g7-boot-fb: boot_args tail .*? cmdline=\"([^\"]*)\"");
    static final long MAX_LOG = 8L << 20;

    /** Facts from the saved boot logs of one clone. runs = 0 means there is no log at all. */
    public static final class Boots {
        public int runs; public long lastMs; public boolean stage2, kernelEstimate, recoveryEver, recoveryLast;
        public int cmdlineLen = -1; public boolean baseSystemBoot;   // the LAST log's kernel command line: its length (-1 = not logged) and whether it names a BaseSystem.dmg root (rp0=...BaseSystem.dmg)
        public long maxFrames, maxGpuCmds; public String lastExit = "?", lastFlush = "?", lastStop = "?", macosBoot = "?";
    }

    public static Boots bootsOf(File filesDir, String cloneName) {
        Boots b = new Boots();
        File[] l = filesDir == null ? null : filesDir.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt"));
        if (l == null) return b;
        Arrays.sort(l);
        for (File f : l) {
            String t;
            try { if (f.length() > MAX_LOG) continue; t = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); } catch (IOException | RuntimeException e) { continue; }
            Matcher c = CLONE.matcher(t);
            if (!c.find() || !c.group(1).equals(cloneName)) continue;
            b.runs++;
            try { b.lastMs = Long.parseLong(f.getName().substring(9, 22)); } catch (NumberFormatException ignored) { }
            if (t.contains("iBootStage2")) b.stage2 = true;
            if (t.contains("g7-stage: kernel first seen")) b.kernelEstimate = true;
            boolean rec = RECOVERY.matcher(t).find();
            b.recoveryLast = rec; if (rec) b.recoveryEver = true;
            Matcher cl = CMDLEN.matcher(t);
            if (cl.find()) { b.cmdlineLen = (int) parse(cl.group(1)); Matcher cm = CMDLINE.matcher(t); b.baseSystemBoot = cm.find() && cm.group(1).contains("BaseSystem.dmg"); }
            else { b.cmdlineLen = -1; b.baseSystemBoot = false; }
            Matcher m = FRAMES.matcher(t); while (m.find()) b.maxFrames = Math.max(b.maxFrames, parse(m.group(1)));
            m = POPPED.matcher(t); while (m.find()) b.maxGpuCmds = Math.max(b.maxGpuCmds, parse(m.group(1)));
            b.lastExit = last(EXIT, t, b.lastExit); b.lastFlush = last(FLUSH, t, "?"); b.lastStop = last(STOP, t, "?"); b.macosBoot = last(MACOS, t, "?");
        }
        return b;
    }

    private static long parse(String s) { try { return Long.parseLong(s); } catch (NumberFormatException e) { return 0; } }
    private static String last(Pattern p, String t, String dflt) { Matcher m = p.matcher(t); String r = dflt; while (m.find()) r = m.group(1); return r; }

    /** The text for a pick list: line 1 = name, made when, from what, real size; line 2 = what is known of its boots. */
    public static String label(File filesDir, File priv, File cloneDir) {
        String name = cloneDir.getName();
        StringBuilder sb = new StringBuilder(name);
        if (G7Storage.isCowDir(cloneDir)) {   // a COW clone has no disk image or clone_state.txt: its own marker and sizes
            File cm = new File(cloneDir, G7Storage.COW_MARKER);
            sb.append(" · COW(기준 ").append(G7Storage.cowBase(cloneDir)).append(")\n  ").append(cm.lastModified() > 0 ? fmtDate(cm.lastModified()) + " 기록" : "기록 시각 모름");
            long a = allocatedDir(cloneDir);
            sb.append(", 실제 ").append(a >= 0 ? G7Storage.fmt(a) : "측정 불가").append("\n  ").append(summary(bootsOf(filesDir, name)));
            return sb.toString();
        }
        File mk = new File(cloneDir, G7Clone.MARKER);
        long made = mk.lastModified();
        String from = G7Clone.originOf(priv, name);
        long alloc = allocatedOf(mk);
        sb.append("\n  ").append(made > 0 ? fmtDate(made) + " 생성" : "생성 시각 모름");
        sb.append(", 출처 ").append(from == null ? "기록 없음" : from.equals("install-pair") ? "설치 쌍" : from);
        if (alloc >= 0) sb.append(", 실제 ").append(G7Storage.fmt(alloc));
        sb.append("\n  ").append(G7DiskLayout.summary(G7DiskLayout.read(new File(cloneDir, "macos_disk.img"))));
        sb.append("\n  ").append(originText(G7Clone.originInfoOf(priv, name), G7Clone.markerSourceState(cloneDir), G7Storage.stateOf(new File(cloneDir, "g7_state.txt"))));
        sb.append("\n  ").append(summary(bootsOf(filesDir, name)));
        return sb.toString();
    }

    /** What is recorded about how the clone came to be: the copy time, the state the source was in when copied (source_state: in_progress = its restore was not finished), and the state file the clone carries now (g7_state). All of it is read from files, nothing is guessed. */
    static String originText(String[] oi, String markerState, String g7State) {
        String a = oi[1], b = markerState;   // a: clone_origins.txt, b: the clone's own clone_state.txt
        long t = oi[2] == null ? 0 : parse(oi[2]);
        StringBuilder sb = new StringBuilder("복제 기록: ");
        sb.append(t > 0 ? fmtDate(t) + " 복제" : "복제 시각 기록 없음");
        if (a != null && b != null && !a.equals(b)) sb.append(", 복제 당시 원본 상태 두 기록이 서로 다름(clone_origins.txt ").append(a).append(" / clone_state.txt ").append(b).append(")");
        else { String ss = a != null ? a : b; sb.append(", 복제 당시 원본 상태 ").append(ss == null ? "기록 없음" : ss.equals("in_progress") ? "in_progress(복원 미완료)" : "done(복원 완료)"); }
        sb.append(", 이 복제본의 g7_state ").append(g7State);
        return sb.toString();
    }

    /** The same facts as manifest lines (one fact per line, key=value) for the clone a run used; read only, nothing guessed. */
    static String manifestLines(File priv, String cloneName) {
        if (cloneName == null || !cloneName.matches("clone-[0-9]{3}")) return "run_clone_origin=UNKNOWN (the run's clone is not known)\n";
        String[] oi = G7Clone.originInfoOf(priv, cloneName);
        File cd = new File(new File(priv, "clones"), cloneName);
        String mk = G7Clone.markerSourceState(cd);
        StringBuilder sb = new StringBuilder();
        sb.append("run_clone_origin=").append(oi[0] == null ? "no record" : oi[0]).append('\n');
        sb.append("run_clone_copied_at_ms=").append(oi[2] == null ? "no record" : oi[2]).append('\n');
        sb.append("run_clone_source_state_origins_txt=").append(oi[1] == null ? "no record" : oi[1]).append('\n');
        sb.append("run_clone_source_state_clone_state_txt=").append(mk == null ? "no record" : mk).append('\n');
        sb.append("run_clone_source_state_agree=").append(oi[1] == null || mk == null ? "not comparable" : oi[1].equals(mk) ? "yes" : "NO").append('\n');
        sb.append(G7DiskLayout.manifest(G7DiskLayout.read(new File(cd, "macos_disk.img")), cloneName));
        sb.append("run_clone_g7_state_now=").append(G7Storage.stateOf(new File(cd, "g7_state.txt"))).append("   (the state file of the clone folder as it is at export time)\n");
        return sb.toString();
    }

    public static String summary(Boots b) {
        if (b.runs == 0) return "부팅 기록 없음(이 앱에 저장된 로그 기준) — 정상 여부 미확인";
        StringBuilder sb = new StringBuilder("저장된 부팅 로그 " + b.runs + "회(마지막 " + fmtDate(b.lastMs) + "): ");
        sb.append(b.recoveryLast ? "마지막 부팅에서 iBoot 복구 모드 문구 관측" : "마지막 부팅에서 iBoot 복구 모드 문구 미관측");
        if (b.recoveryEver && !b.recoveryLast) sb.append("(이전에 복구 모드 있음)");
        sb.append(b.stage2 ? ", iBootStage2 도달" : ", iBootStage2 미관측");
        sb.append(b.kernelEstimate ? ", 커널 진입(CPU 샘플 추정)" : ", 커널 진입 미관측");
        sb.append(b.cmdlineLen < 0 ? ", 커널 인자 기록 없음" : b.baseSystemBoot ? ", 마지막 부팅의 커널 인자에 BaseSystem.dmg 루트(복구 환경 계열로 보이나 로그만으로는 확정 못 함)" : b.cmdlineLen == 0 ? ", 마지막 부팅의 커널 인자 없음(BaseSystem 루트 아님)" : ", 커널 인자 " + b.cmdlineLen + "바이트(BaseSystem 루트 아님)");
        sb.append(", 화면 프레임 최대 ").append(b.maxFrames).append(", GPU 명령 최대 ").append(b.maxGpuCmds);
        sb.append(", 마지막 종료 ").append(b.lastStop).append("/디스크 flush ").append(b.lastFlush);
        sb.append(" — macOS 정상 부팅: ").append("not-determined".equals(b.macosBoot) || "?".equals(b.macosBoot) ? "확인 안 됨" : b.macosBoot);
        return sb.toString();
    }

    /** Pure text of the brief line: "복원 완료 · 실제 18.3 GB · 11-29 20:15 생성". Unknown parts are said as unknown, never hidden. */
    static String briefLine(boolean cow, String baseName, String sourceState, String made, long allocated) {
        StringBuilder sb = new StringBuilder();
        if (cow) sb.append("COW · 기준 ").append(baseName == null ? "?" : baseName);
        else sb.append(sourceState == null ? "복원 출처 미확인" : sourceState.equals("in_progress") ? "복제 당시 원본: 복원 미완료(현재 상태 아님)" : "복제 당시 원본: 복원 완료");
        sb.append(" · 실제 ").append(allocated >= 0 ? G7Storage.fmt(allocated) : "측정 불가");
        sb.append(" · ").append(made == null ? "생성 시각 모름" : made);
        return sb.toString();
    }

    /** Pure text of the compact row of a pick list: the last-run state and the really allocated size, nothing else ("마지막 부팅 12-03 15:40 · 종료 timeout · 실제 18.3 GB"). Everything more is behind the row's detail. Unknown parts are said as unknown. */
    static String compactLine(Boots b, long allocated, boolean hasWarning) {
        StringBuilder sb = new StringBuilder();
        if (b == null || b.runs == 0) sb.append("부팅 기록 없음");
        else { sb.append("마지막 부팅 ").append(fmtDate(b.lastMs)); if (b.lastStop != null && !b.lastStop.equals("?")) sb.append(" · 종료 ").append(b.lastStop); }
        sb.append(" · 실제 ").append(allocated >= 0 ? G7Storage.fmt(allocated) : "측정 불가");
        if (hasWarning) sb.append(" · 주의 있음(자세히)");
        return sb.toString();
    }

    /** A marker is a few lines of text. Callers also pass EVERY file of a COW clone folder (disk images of many GiB), so anything that is not a small regular file is "unknown" and never read:
     *  reading it whole ran the app out of memory ("Required array size too large") when the clone list was opened. */
    static final long MARKER_MAX = 64 * 1024;
    /** Set once by the app (android.system.Os.stat(..).st_blocks * 512). Without it (plain JVM) a folder's size is "unknown", never 0. */
    static volatile G7Storage.Sizer sizer;

    /** Really allocated bytes of the regular files directly in a clone folder, from file-system metadata only: NO file content is read, whatever the size (a COW folder holds multi-GiB images).
     *  -1 = could not be measured (no sizer, or one file failed): shown as "측정 불가", never as 0. */
    static long allocatedDir(File dir) {
        G7Storage.Sizer sz = sizer;
        if (sz == null) return -1;
        File[] in = dir.listFiles();
        if (in == null) return -1;
        long sum = 0;
        for (File f : in) {
            if (!f.isFile()) continue;
            try { long x = sz.allocated(f); if (x < 0) return -1; sum += x; } catch (IOException | RuntimeException e) { return -1; }
        }
        return sum;
    }

    static long allocatedOf(File marker) {
        if (!marker.isFile() || marker.length() > MARKER_MAX) return -1;
        try {
            for (String l : new String(Files.readAllBytes(marker.toPath()), StandardCharsets.UTF_8).split("\n")) if (l.startsWith("allocated_bytes=")) return Long.parseLong(l.substring(16));
        } catch (IOException | RuntimeException e) { /* unknown */ }
        return -1;
    }

    static String fmtDate(long ms) { return new SimpleDateFormat("MM-dd HH:mm", Locale.KOREA).format(new Date(ms)); }
}
