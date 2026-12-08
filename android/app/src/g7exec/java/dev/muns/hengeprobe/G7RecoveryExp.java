package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * [G7-EXEC] EXPERIMENT, not a Recovery feature: edits the NVRAM of the AUX image of a COPY-ON-WRITE test clone (never of a base clone, never of a clone that is not a valid COW clone) so one normal boot of that clone
 * shows whether iBoot of this guest then picks the Recovery image. Levels R0..R5 are the order proposed after the 001 vs 004 NVRAM comparison (001 active NVRAM: boot-command=recover, recovery-boot-mode=iboot,
 * iboot-failure-reason=0x65, no boot-volume; 004: none of the first three, boot-volume set). THOSE VALUES COME FROM A REVIEWER'S READING OF THE EXPORT, they are not re-read here; the value TYPE of iboot-failure-reason
 * (text "0x65" vs a number) is an assumption; whether iBoot of vma2ap honours any of them is exactly what the experiment asks. Nothing here marks Recovery as supported (G7BootMode stays NORMAL-only).
 * Safety: the clone must be a valid COW clone (G7CowClone.validate), its AUX must still be byte-identical to its base's AUX (= freshly made or reset; otherwise the start state differs and the run says nothing), the
 * edit goes through G7NvramWrite.editAll (generation + 1, other bank, Adler-32, every other entry kept raw) and is re-read afterwards; a failed check restores the 1 MiB region from memory. Variables that are never
 * touched: boop-storage-*, krn.*, *-breadcrumbs, LocalPolicy, ROM, ECID. No Android classes.
 */
public final class G7RecoveryExp {
    private G7RecoveryExp() { }

    public static final String[] LEVELS = {"R0 기준(변경 없음)", "R1 boot-command=recover", "R2 recovery-boot-mode=iboot", "R3 R1+R2", "R4 R3 + boot-volume 제거", "R5 R4 + iboot-failure-reason=0x65", "V1 일반 부팅 진단: boot-args=-v serial=3 (Recovery 아님)"};
    /** op: set / del. Levels are cumulative only where the name says so (R3 = R1+R2, R4 = R3+del, R5 = R4+set); R2 does NOT include R1. */
    static String[][] ops(int level) {
        switch (level) {
            case 0: return new String[][] {};
            case 1: return new String[][] {{"set", "boot-command", "recover"}};
            case 2: return new String[][] {{"set", "recovery-boot-mode", "iboot"}};
            case 3: return new String[][] {{"set", "boot-command", "recover"}, {"set", "recovery-boot-mode", "iboot"}};
            case 4: return new String[][] {{"set", "boot-command", "recover"}, {"set", "recovery-boot-mode", "iboot"}, {"del", "boot-volume", null}};
            case 5: return new String[][] {{"set", "boot-command", "recover"}, {"set", "recovery-boot-mode", "iboot"}, {"del", "boot-volume", null}, {"set", "iboot-failure-reason", "0x65"}};
            case 6: return new String[][] {{"set", "boot-args", "-v serial=3"}};   // NORMAL boot diagnostics, not Recovery: verbose kernel/boot text and the serial console. Whether the guest firmware honours it (Apple Silicon may filter boot-args by boot policy) is shown by the kernel command line in the run log, not assumed.
            default: throw new IllegalArgumentException("level " + level);
        }
    }

    public static final class Plan {
        public final String[] sections, names; public final byte[][] values; public final List<String> lines = new ArrayList<>();
        Plan(int n) { sections = new String[n]; names = new String[n]; values = new byte[n][]; }
        public String render() { StringBuilder b = new StringBuilder(); for (String l : lines) b.append(l).append('\n'); return b.toString(); }
    }

    /** The section a variable is written to: where it already is; a new one goes to the section that holds auto-boot (the guest's own boot variables), else 'system'. Throws when nothing fits. */
    static String sectionFor(G7BootEnvCompare.Part act, String name, boolean mustExist) throws IOException {
        byte[] nm = name.getBytes(StandardCharsets.ISO_8859_1);
        for (G7BootEnvCompare.Section s : act.sections) for (G7BootEnvCompare.Entry e : s.entries) if (Arrays.equals(e.name, nm)) return s.name;
        if (mustExist) return null;
        byte[] ab = "auto-boot".getBytes(StandardCharsets.ISO_8859_1);
        for (G7BootEnvCompare.Section s : act.sections) for (G7BootEnvCompare.Entry e : s.entries) if (Arrays.equals(e.name, ab)) return s.name;
        for (G7BootEnvCompare.Section s : act.sections) if (s.name.equals("system")) return s.name;
        throw new IOException("no section to put " + name + " in");
    }

    /** Pure: what level would do to this NVRAM region. A deletion of a variable that is not there is reported and skipped (not an error: the state is what it is). */
    public static Plan plan(byte[] region, int level) throws IOException {
        String[][] o = ops(level);
        G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(region));
        if (act == null) throw new IOException("no valid 'nvram' partition in the region");
        List<String[]> keep = new ArrayList<>(); List<String> note = new ArrayList<>();
        for (String[] op : o) {
            String sec = sectionFor(act, op[1], op[0].equals("del"));
            if (sec == null) { note.add("  skip del " + op[1] + " (not present in the active partition)"); continue; }
            keep.add(new String[] {sec, op[1], op[0].equals("del") ? null : op[2]});
        }
        Plan p = new Plan(keep.size());
        p.lines.add("recovery-exp plan: level=" + LEVELS[level] + " active_generation=" + act.generation + " steps=" + keep.size());
        for (int i = 0; i < keep.size(); i++) {
            String[] k = keep.get(i); p.sections[i] = k[0]; p.names[i] = k[1]; p.values[i] = k[2] == null ? null : k[2].getBytes(StandardCharsets.ISO_8859_1);
            p.lines.add("  " + (k[2] == null ? "del " : "set ") + k[0] + "/" + k[1] + (k[2] == null ? "" : " len=" + k[2].length()));
        }
        p.lines.addAll(note);
        return p;
    }

    public static final class Outcome { public final boolean ok; public final String message; public final List<String> lines;
        Outcome(boolean ok, String m, List<String> l) { this.ok = ok; message = m; lines = l; } }

    /** Same bytes in both files (read only, bounded buffers). */
    static boolean sameBytes(File a, File b) throws IOException {
        if (a.length() != b.length()) return false;
        try (InputStream x = Files.newInputStream(a.toPath(), LinkOption.NOFOLLOW_LINKS); InputStream y = Files.newInputStream(b.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            byte[] p = new byte[1 << 16], q = new byte[1 << 16];
            for (;;) {
                int n = readFully(x, p); int m = readFully(y, q);
                if (n != m) return false;
                if (n <= 0) return true;
                if (!Arrays.equals(Arrays.copyOf(p, n), Arrays.copyOf(q, n))) return false;
            }
        }
    }
    private static int readFully(InputStream in, byte[] b) throws IOException { int o = 0; while (o < b.length) { int n = in.read(b, o, b.length - o); if (n <= 0) break; o += n; } return o; }

    /**
     * Applies level to the AUX of the COW clone cloneDir whose base is baseDir. Both must already have been validated by the caller (G7CowClone.validate); this checks the start state itself.
     * Level 0 changes nothing (the baseline still passes the start-state check, so a baseline run is comparable). Returns what happened; the clone is unchanged unless ok.
     */
    /** True when this clone's active NVRAM already holds exactly what `level` would write (every set value equal, every deleted variable absent) and level > 0. Read only; an unreadable region is "no". Used so a second press does not back up the edited state over the good backup or ask for a reset. */
    public static boolean alreadyApplied(File cloneDir, int level) {
        if (level <= 0 || level >= LEVELS.length) return false;
        try {
            File aux = new File(cloneDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS)) return false;
            return alreadyApplied(G7BootEnvCompare.readRegion(aux), level);
        } catch (IOException | RuntimeException e) { return false; }
    }

    /** Pure form of the same check on a region image. */
    public static boolean alreadyApplied(byte[] region, int level) {
        if (level <= 0 || level >= LEVELS.length) return false;
        try {
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(region));
            if (act == null || !act.adlerOk) return false;
            for (String[] op : ops(level)) {
                byte[] nm = op[1].getBytes(StandardCharsets.ISO_8859_1); String v = null;
                for (G7BootEnvCompare.Section sec : act.sections) for (G7BootEnvCompare.Entry e : sec.entries) if (Arrays.equals(e.name, nm)) v = new String(e.value, StandardCharsets.ISO_8859_1);
                if (op[0].equals("del") ? v != null : !op[2].equals(v)) return false;
            }
            return true;
        } catch (RuntimeException e) { return false; }
    }

    public static Outcome apply(File cloneDir, File baseDir, int level) {
        List<String> out = new ArrayList<>();
        try {
            if (level < 0 || level >= LEVELS.length) return new Outcome(false, "알 수 없는 단계", out);
            File aux = new File(cloneDir, "macos_aux.img"), baseAux = new File(baseDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS) || !Files.isRegularFile(baseAux.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Outcome(false, "AUX 파일이 일반 파일이 아닙니다", out);
            if (aux.getCanonicalFile().equals(baseAux.getCanonicalFile())) return new Outcome(false, "복제본과 기준의 AUX가 같은 파일입니다. 시험하지 않았습니다.", out);
            if (!sameBytes(aux, baseAux)) return new Outcome(false, "이 복제본의 AUX가 기준과 다릅니다(이미 부팅했거나 편집됨). 먼저 'COW 복제본 초기화'를 하세요. 시작 상태가 같아야 결과를 비교할 수 있습니다.", out);
            return applyCore(aux, level, out);
        } catch (IOException | RuntimeException e) {
            return new Outcome(false, "준비하지 못했습니다: " + e.getMessage(), out);
        }
    }

    /** Shared edit of the clone's active NVRAM region: plan -> edit -> re-read check -> write (rolled back on error). Callers have already checked the AUX file; nothing but the NVRAM region is written. */
    private static Outcome applyCore(File aux, int level, List<String> out) throws IOException {
        byte[] before = G7BootEnvCompare.readRegion(aux);
        Plan p = plan(before, level);
        out.addAll(p.lines);
        if (p.names.length == 0) { out.add("변경 없음(기준선): 이 복제본의 NVRAM은 기준과 같습니다."); return new Outcome(true, LEVELS[level] + ": 변경 없이 기준선으로 준비했습니다.", out); }
        G7NvramWrite.Result r = G7NvramWrite.editAll(before, p.sections, p.names, p.values);
        // re-read what would be written, BEFORE writing it
        G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(r.region));
        if (act == null || !act.adlerOk || act.generation != r.generation) return new Outcome(false, "편집 결과를 다시 읽어 확인하지 못해 쓰지 않았습니다.", out);
        for (int i = 0; i < p.names.length; i++) {
            String v = null; byte[] nm = p.names[i].getBytes(StandardCharsets.ISO_8859_1);
            for (G7BootEnvCompare.Section s : act.sections) for (G7BootEnvCompare.Entry e : s.entries) if (Arrays.equals(e.name, nm)) v = new String(e.value, StandardCharsets.ISO_8859_1);
            if (p.values[i] == null ? v != null : !new String(p.values[i], StandardCharsets.ISO_8859_1).equals(v)) return new Outcome(false, "편집 결과에서 " + p.names[i] + " 값이 의도와 달라 쓰지 않았습니다.", out);
        }
        out.addAll(G7NvramWrite.diffLines(before, r.region, G7BootEnvCompare.GUEST_START));
        try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) {
            f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(r.region);
        } catch (IOException e) {
            try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(before); } catch (IOException ignored) { }
            return new Outcome(false, "쓰는 중 오류: " + e.getMessage() + " (원래 NVRAM 영역을 되돌렸습니다)", out);
        }
        out.add("written: generation " + (r.generation - 1) + " -> " + r.generation + ", bank 0x" + Integer.toHexString(r.fromOffset) + " -> 0x" + Integer.toHexString(r.toOffset));
        return new Outcome(true, LEVELS[level] + ": 이 복제본의 AUX NVRAM을 편집했습니다. 이제 이 복제본을 '일반 부팅'으로 시작하세요.", out);
    }

    /** Explicit, repeatable apply: puts the level's NVRAM variables into THIS clone's AUX NVRAM region without requiring its AUX to equal the base's. After a first boot macOS has written the AUX, so apply() refuses (reset first); this lets a clone go normal -> Recovery -> normal -> Recovery any number of times. Only the clone's 1 MiB NVRAM region is written (callers back it up first); the base is never opened. */
    /**
     * Protection of a BASE: null = this clone may have its NVRAM edited; otherwise the Korean reason. A clone that other COW clones are built on (or whose dependents cannot be read: "?", fail closed) is read-only by the project rule,
     * and G7CloneBoot.start refuses to boot it anyway, so an edit would change a protected base and then not even start. A COW clone itself and a plain copy are allowed. Read only.
     */
    static String guardBase(File cloneDir) {
        File parent = cloneDir == null ? null : cloneDir.getAbsoluteFile().getParentFile();
        if (parent == null) return "복제본 위치를 확인하지 못해 NVRAM을 쓰지 않았습니다.";
        if (G7Storage.isCowDir(cloneDir)) return null;
        List<String> deps = G7Storage.cowDependents(parent, cloneDir.getName());
        if (deps.isEmpty()) return null;
        if (deps.size() == 1 && "?".equals(deps.get(0))) return "이 복제본에 COW 복제본이 딸려 있는지 확인하지 못해(fail closed) NVRAM을 쓰지 않았습니다.";
        return cloneDir.getName() + "은(는) " + String.join(", ", deps) + "의 기준(base)이라 읽기 전용입니다. 데이터 보호를 위해 NVRAM을 쓰지 않았습니다. 딸린 COW 복제본에서 Recovery 설정을 하세요.";
    }

    public static Outcome applyToClone(File cloneDir, int level) {
        List<String> out = new ArrayList<>();
        try {
            String gb = guardBase(cloneDir); if (gb != null) return new Outcome(false, gb, out);
            if (level < 0 || level >= LEVELS.length) return new Outcome(false, "알 수 없는 단계", out);
            File aux = new File(cloneDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Outcome(false, "AUX 파일이 일반 파일이 아닙니다", out);
            byte[] cur = G7BootEnvCompare.readRegion(aux);
            G7BootEnvCompare.Part act0 = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(cur));
            if (act0 == null || !act0.adlerOk) return new Outcome(false, "NVRAM이 유효하지 않아 건드리지 않았습니다.", out);
            return applyCore(aux, level, out);
        } catch (IOException | RuntimeException e) { return new Outcome(false, "준비하지 못했습니다: " + e.getMessage(), out); }
    }

    /** The variables a Recovery preparation (R1..R5) sets: removing them makes the clone start the installed macOS again. boot-volume (deleted by R4/R5) cannot be put back by this: the backup restore does that. */
    static final String[] CLEAR_NAMES = {"boot-command", "recovery-boot-mode", "iboot-failure-reason"};

    private static String valueOf(G7BootEnvCompare.Part act, String name) {
        byte[] nm = name.getBytes(StandardCharsets.ISO_8859_1);
        for (G7BootEnvCompare.Section sec : act.sections) for (G7BootEnvCompare.Entry e : sec.entries) if (Arrays.equals(e.name, nm)) return new String(e.value, StandardCharsets.ISO_8859_1);
        return null;
    }

    /** Pure: does this NVRAM region still tell the guest to start Recovery (boot-command=recover, or any recovery-boot-mode)? An unreadable region is "no". */
    public static boolean hasRecoverySettings(byte[] region) {
        try {
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(region));
            if (act == null || !act.adlerOk) return false;
            String bc = valueOf(act, "boot-command");
            return (bc != null && bc.startsWith("recover")) || valueOf(act, "recovery-boot-mode") != null;
        } catch (RuntimeException e) { return false; }
    }

    /** Read only: does this clone's AUX still hold a Recovery setting? */
    public static boolean hasRecoverySettings(File cloneDir) {
        try {
            File aux = new File(cloneDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS)) return false;
            return hasRecoverySettings(G7BootEnvCompare.readRegion(aux));
        } catch (IOException | RuntimeException e) { return false; }
    }

    /**
     * Removes the Recovery variables (boot-command, recovery-boot-mode, iboot-failure-reason) from this clone's NVRAM so a NORMAL start boots the installed macOS again. Same safe edit as apply():
     * generation + 1 in the other bank, checksum, re-read BEFORE writing, rolled back when the write fails. Only those variables change; the disk and every other variable stay. Unlike apply() it
     * does not need the AUX to equal the base (the clone may have booted since). The caller backs up the region first (backupRegion) and has validated the clone. Nothing to remove = ok, unchanged.
     */
    public static Outcome clear(File cloneDir) {
        List<String> out = new ArrayList<>();
        try {
            String gb = guardBase(cloneDir); if (gb != null) return new Outcome(false, gb, out);
            File aux = new File(cloneDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Outcome(false, "AUX 파일이 일반 파일이 아닙니다", out);
            byte[] before = G7BootEnvCompare.readRegion(aux);
            G7BootEnvCompare.Part act0 = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(before));
            if (act0 == null || !act0.adlerOk) return new Outcome(false, "NVRAM이 유효하지 않아 건드리지 않았습니다.", out);
            List<String> secs = new ArrayList<>(), names = new ArrayList<>();
            for (String n : CLEAR_NAMES) { String sec = sectionFor(act0, n, true); if (sec != null) { secs.add(sec); names.add(n); out.add("  del " + sec + "/" + n); } }
            if (names.isEmpty()) return new Outcome(true, "Recovery 설정이 없습니다. 바꾸지 않았습니다.", out);
            byte[][] vals = new byte[names.size()][];
            G7NvramWrite.Result r = G7NvramWrite.editAll(before, secs.toArray(new String[0]), names.toArray(new String[0]), vals);
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(r.region));
            if (act == null || !act.adlerOk || act.generation != r.generation) return new Outcome(false, "편집 결과를 다시 읽어 확인하지 못해 쓰지 않았습니다.", out);
            for (String n : names) if (valueOf(act, n) != null) return new Outcome(false, "편집 결과에 " + n + " 이(가) 남아 있어 쓰지 않았습니다.", out);
            out.addAll(G7NvramWrite.diffLines(before, r.region, G7BootEnvCompare.GUEST_START));
            try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(r.region); f.getFD().sync(); }
            catch (IOException e) {
                try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(before); } catch (IOException ignored) { }
                return new Outcome(false, "쓰는 중 오류: " + e.getMessage() + " (원래 NVRAM 영역을 되돌렸습니다)", out);
            }
            byte[] after = G7BootEnvCompare.readRegion(aux);
            if (!Arrays.equals(after, r.region)) {
                try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(before); } catch (IOException ignored) { }
                return new Outcome(false, "쓴 뒤 다시 읽은 값이 달라 원래 상태로 되돌렸습니다.", out);
            }
            out.add("written: generation " + (r.generation - 1) + " -> " + r.generation);
            return new Outcome(true, "Recovery 설정(" + String.join(", ", names) + ")을 해제했습니다. 이제 일반 부팅하면 설치된 macOS로 시작합니다.", out);
        } catch (IOException | RuntimeException e) { return new Outcome(false, "해제하지 못했습니다: " + e.getMessage(), out); }
    }

    /** Appends a Recovery-setting removal to the experiment log (best effort). */
    public static void logClear(File logFile, String clone, String backup, Outcome o) {
        try (java.io.FileWriter fw = new java.io.FileWriter(logFile, true)) {
            fw.write("recovery-clear: " + new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date()) + " clone=" + clone + " backup=" + backup + " ok=" + o.ok + " | " + o.message + "\n");
            for (String l : o.lines) fw.write("  " + l + "\n");
        } catch (IOException ignored) { }
    }

    /** The backup of a clone's NVRAM region BEFORE an edit (1 MiB file, ~33 MB AUX is NOT copied): written next to the experiment log, named after the clone and the time. Returns the file, or null with why in err[0]. */
    public static File backupRegion(File cloneDir, File filesDir, String[] err) {
        try {
            File aux = new File(cloneDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS)) { err[0] = "AUX 파일이 일반 파일이 아닙니다"; return null; }
            byte[] region = G7BootEnvCompare.readRegion(aux);
            if (region.length != (int) (G7BootEnvCompare.GUEST_END - G7BootEnvCompare.GUEST_START)) { err[0] = "NVRAM 영역을 끝까지 읽지 못했습니다(AUX가 짧음)"; return null; }
            File out = new File(filesDir, "g7_recovery_nvram_backup_" + cloneDir.getName().replaceAll("[^A-Za-z0-9._-]", "_") + "_" + System.currentTimeMillis() + ".bin");
            try (java.io.FileOutputStream fo = new java.io.FileOutputStream(out)) { fo.write(region); fo.getFD().sync(); }
            if (out.length() != region.length) { out.delete(); err[0] = "백업 파일 크기가 맞지 않습니다"; return null; }
            return out;
        } catch (IOException | RuntimeException e) { err[0] = "백업하지 못했습니다: " + e.getMessage(); return null; }
    }

    /** Newest backup of this clone in filesDir, or null. */
    public static File newestBackup(File cloneDir, File filesDir) {
        final String pre = "g7_recovery_nvram_backup_" + cloneDir.getName().replaceAll("[^A-Za-z0-9._-]", "_") + "_";
        File[] fs = filesDir.listFiles((d, n) -> n.startsWith(pre) && n.endsWith(".bin"));
        File best = null; if (fs != null) for (File f : fs) if (best == null || f.getName().compareTo(best.getName()) > 0) best = f;
        return best;
    }

    /**
     * Puts a backed-up NVRAM region back into the AUX of this COW clone (only the 1 MiB region, nothing else). The backup must be exactly the region size and hold a valid active NVRAM partition
     * (Adler ok); the result is re-read and compared. The caller has validated the clone (G7CowClone.validate). Guest disk changes are NOT touched: for those use the COW reset.
     */
    public static Outcome restoreRegion(File cloneDir, File backup) {
        List<String> out = new ArrayList<>();
        try {
            File aux = new File(cloneDir, "macos_aux.img");
            if (!Files.isRegularFile(aux.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Outcome(false, "AUX 파일이 일반 파일이 아닙니다", out);
            long want = G7BootEnvCompare.GUEST_END - G7BootEnvCompare.GUEST_START;
            if (backup == null || !backup.isFile() || backup.length() != want) return new Outcome(false, "백업 파일이 없거나 크기가 맞지 않아 되돌리지 않았습니다.", out);
            byte[] saved = Files.readAllBytes(backup.toPath());
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(saved));
            if (act == null || !act.adlerOk) return new Outcome(false, "백업의 NVRAM이 유효하지 않아(검사합) 되돌리지 않았습니다.", out);
            byte[] before = G7BootEnvCompare.readRegion(aux);
            out.add("restore: backup generation " + act.generation + " ; current region " + (Arrays.equals(before, saved) ? "already equals the backup" : "differs from the backup"));
            try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(saved); f.getFD().sync(); }
            byte[] after = G7BootEnvCompare.readRegion(aux);
            if (!Arrays.equals(after, saved)) {
                try (RandomAccessFile f = new RandomAccessFile(aux, "rw")) { f.seek(G7BootEnvCompare.HIDDEN + G7BootEnvCompare.GUEST_START); f.write(before); } catch (IOException ignored) { }
                return new Outcome(false, "되돌린 뒤 다시 읽은 값이 백업과 달라 원래 상태로 복구했습니다.", out);
            }
            return new Outcome(true, "NVRAM 영역을 백업(세대 " + act.generation + ")으로 되돌렸습니다. 게스트 디스크 변경은 그대로입니다(디스크까지 되돌리려면 COW 복제본 초기화).", out);
        } catch (IOException | RuntimeException e) { return new Outcome(false, "되돌리지 못했습니다: " + e.getMessage(), out); }
    }

    /** Appends a restore to the experiment log (best effort). */
    public static void logRestore(File logFile, String clone, String backup, Outcome o) {
        try (java.io.FileWriter fw = new java.io.FileWriter(logFile, true)) {
            fw.write("recovery-restore: " + new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date()) + " clone=" + clone + " backup=" + backup + " ok=" + o.ok + " | " + o.message + "\n");
            for (String l : o.lines) fw.write("  " + l + "\n");
        } catch (IOException ignored) { }
    }

    /** Appends what happened to the experiment log (best effort; a log failure never changes the outcome). One header line per call, the plan and diff lines indented. */
    public static void log(File logFile, String clone, String base, int level, Outcome o) {
        try (java.io.FileWriter fw = new java.io.FileWriter(logFile, true)) {
            fw.write("recovery-exp: " + new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date()) + " clone=" + clone + " base=" + base + " level=" + LEVELS[level] + " ok=" + o.ok + " | " + o.message + "\n");
            for (String l : o.lines) fw.write("  " + l + "\n");
        } catch (IOException ignored) { }
    }
}
