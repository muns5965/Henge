package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.function.BooleanSupplier;
import java.util.function.IntSupplier;

/**
 * [G7-EXEC] Only in the g7exec source set. Storage of the install pairs: what is there (free space, the isolated pairs in vm/archives/ with the space they REALLY occupy) and the DELETION of failed pairs,
 * only after the person confirmed it on the screen (this class never decides to delete by itself; nothing calls it automatically).
 *
 * What may be deleted: the members of an install pair (macos_disk.img, macos_aux.img, macos_aux.initial, g7_state.txt) and the isolation's own notes (ISOLATION_DONE.txt, ISOLATION_RECOVERED.txt, ROLLED_BACK.txt),
 * of a pair whose g7_state.txt says "state=in_progress" (a failed or unfinished installation). Never: a pair that is "done" (a finished installation), a pair whose state cannot be read, anything else found in an
 * archive folder (one unknown entry keeps the whole folder), the ROM, the IPSW, the ECID file and the logs (they are not in the pair or in archives/ at all).
 *
 * Preconditions of every deletion (the same as the isolation's: G7Isolation.gate): the build's start switch is on, no run of this app is live, the read-only runner check found no runner process, all inside
 * G7ExecLauncher.START_LOCK so that no start can come in between. An isolation that was not finished (journal) blocks every deletion: the pair named in it is half moved.
 *
 * Order of deletion inside one pair: disk, AUX, AUX copy, notes, and the state file LAST, then the (empty) folder. An app end or an error in the middle leaves a pair that still says "in_progress" (so it can be
 * deleted again and the deletion simply continues) and never a disk without its state file. A failure stops that pair, is reported with what was and what was not deleted, and nothing else is touched.
 * No Android classes: tests/java/G7ExecStorageTest.java runs on a plain JVM.
 */
public final class G7Storage {
    private G7Storage() {}

    /** The pair's own files, in the order they are deleted (the state file is the last). */
    static final String[] DELETE_ORDER = {"macos_disk.img", "macos_aux.img", "macos_aux.initial", "ISOLATION_DONE.txt", "ISOLATION_RECOVERED.txt", "ROLLED_BACK.txt", "g7_state.txt"};
    /** An estimate, not a measured need: the least free space the person must have before a new restore is started (the sparse disk grows while it installs; a failed run was seen at ~12 GB). */
    public static final long MIN_FREE_BYTES = 32L << 30;   // the same floor as the runner's own start check (a lower number here lets a start through that the runner then refuses); the storage test compares the two
    private static final java.util.regex.Pattern ARCHIVE_NAME = java.util.regex.Pattern.compile("g7-archive-[0-9]{3,}");

    /** The space a file really occupies on the storage (allocated blocks), not its logical size: the 128 GiB disk is sparse. The app gives android.system.Os.stat(..).st_blocks * 512. */
    public interface Sizer { long allocated(File f) throws IOException; }
    interface Deleter { void remove(Path p) throws IOException; }
    private static final Deleter REAL = Files::delete;

    public static final class Item {
        public final String name; public final long createdMs; public final long allocated; public final String state; public final boolean deletable; public final String note;
        /** The folder's files, one per line: name, logical size, really allocated size ("측정 불가" when the size query failed: never shown as 0). */
        public final String detail;
        /** false when at least one size could not be measured: `allocated` is then a lower bound. */
        public final boolean measured;
        /** Not deletable the normal way, but the person may delete it after seeing `detail` (state unknown while real disk data is there). Never for "done", never with foreign files. */
        public final boolean forceable;
        /** Why the list says what it says (machine readable, for the screen and the tests): ok, done, unknown_state_no_data, unknown_state_with_data, foreign_entry, not_dir, unreadable, clone. */
        public final String reason;
        /** Identity of what was inspected: per file the modification time and the file key (device/inode) plus the folder's own. A replaced file of the same size, or a folder re-made under the same name, changes it. */
        public final String ident;
        Item(String name, long createdMs, long allocated, String state, boolean deletable, String note) { this(name, createdMs, allocated, state, deletable, note, "", true, false, deletable ? "ok" : "other", ""); }
        Item(String name, long createdMs, long allocated, String state, boolean deletable, String note, String detail, boolean measured, boolean forceable, String reason, String ident) {
            this.name = name; this.createdMs = createdMs; this.allocated = allocated; this.state = state; this.deletable = deletable; this.note = note;
            this.detail = detail; this.measured = measured; this.forceable = forceable; this.reason = reason; this.ident = ident;
        }
        /** What the person confirms for a forced deletion: changes when any file, size, modification time, file identity or the state changes, so a folder that changed after the dialog is refused. */
        public String forceToken() { return name + "|" + state + "|" + detail + "|" + ident; }
    }

    public static final class Result {
        public final boolean ok; public final String message;
        Result(boolean ok, String message) { this.ok = ok; this.message = message; }
    }

    private static boolean regular(Path p) { return Files.isRegularFile(p, LinkOption.NOFOLLOW_LINKS); }
    private static boolean exists(Path p) { return Files.exists(p, LinkOption.NOFOLLOW_LINKS); }

    /** "in_progress", "done", or "unknown" (missing, unreadable, anything else). Only the first line of the state file is looked at. */
    static String stateOf(File stateFile) {
        try {
            if (!regular(stateFile.toPath())) return "unknown";
            byte[] b = Files.readAllBytes(stateFile.toPath());
            String first = new String(b, 0, Math.min(b.length, 200), StandardCharsets.UTF_8).split("\n", 2)[0].trim();
            return first.equals("state=in_progress") ? "in_progress" : first.equals("state=done") ? "done" : "unknown";
        } catch (IOException | RuntimeException e) { return "unknown"; }
    }

    private static boolean known(String n) { for (String k : DELETE_ORDER) if (k.equals(n)) return true; return false; }

    /** Free space for the screen and for the check before a start. */
    public static String fmt(long bytes) {
        if (bytes < 0) return "?";
        double g = bytes / (double) (1L << 30);
        return g >= 0.1 ? String.format(java.util.Locale.US, "%.1f GB", g) : String.format(java.util.Locale.US, "%.1f MB", bytes / (double) (1L << 20));
    }

    /** "" when there is enough, else the reason (free space is read at the moment of the call). */
    public static String enoughFor(long freeBytes) {
        if (freeBytes >= MIN_FREE_BYTES) return "";
        return "저장공간이 부족해 시작하지 않았습니다: 사용 가능 " + fmt(freeBytes) + ", 필요 최소 " + fmt(MIN_FREE_BYTES) + "(추정값). 실패한 설치 파일을 삭제해 공간을 확보하세요.";
    }

    /** The space the CURRENT install pair (vm/) really occupies, file by file, with its state; "" when no pair file exists. Reads only; sizes are allocated blocks (the disk is sparse). */
    public static String currentPairUsage(File priv, Sizer sizer) {
        StringBuilder b = new StringBuilder(); long total = 0;
        for (String n : G7Isolation.NAMES) {
            File f = new File(priv, n);
            if (!regular(f.toPath())) continue;
            long a = 0; boolean known = true;
            try { a = sizer.allocated(f); } catch (IOException | RuntimeException e) { known = false; }
            total += a;
            if (!n.equals("g7_state.txt")) b.append("\n  ").append(n).append(": ").append(known ? fmt(a) : "크기 확인 불가");
        }
        if (b.length() == 0 && !exists(new File(priv, "g7_state.txt").toPath())) return "";
        return "합계 " + fmt(total) + " · 상태 " + stateOf(new File(priv, "g7_state.txt")) + b;
    }

    /** One measured file of vm/: logical size (st_size) next to the physical allocated bytes (st_blocks*512). allocated < 0: could not be measured (never shown as 0). */
    public static final class UsageRow {
        public final String kind, label; public final boolean exists, symlink; public final long logical, allocated;
        UsageRow(String kind, String label, boolean exists, boolean symlink, long logical, long allocated) { this.kind = kind; this.label = label; this.exists = exists; this.symlink = symlink; this.logical = logical; this.allocated = allocated; }
        /** true for a sparse file: it occupies less than its logical size. */
        public boolean sparse() { return exists && allocated >= 0 && allocated < logical; }
    }

    /** Pure-JVM stand-in for the Android sizer (host tests): allocated bytes as `du` reports them (du -s -B1 -P, no symlink followed). Throws IOException when du is not available: the caller shows "not measurable". */
    public static final Sizer HOST_SIZER = f -> {
        try {
            Process pr = new ProcessBuilder("du", "-s", "-B1", "-P", f.getPath()).redirectErrorStream(true).start();
            String out = new String(pr.getInputStream().readAllBytes(), StandardCharsets.UTF_8).trim();
            if (pr.waitFor() != 0) throw new IOException("du: " + out);
            return Long.parseLong(out.split("\\s+", 2)[0]);
        } catch (InterruptedException | NumberFormatException e) { throw new IOException(e.getMessage()); }
    };

    private static UsageRow usageRow(String kind, String label, File f, Sizer sizer) {
        Path p = f.toPath();
        if (!exists(p)) return new UsageRow(kind, label, false, false, 0, 0);
        if (Files.isSymbolicLink(p)) return new UsageRow(kind, label, true, true, 0, 0);   // a link is reported, never followed, and counts nothing
        if (!regular(p)) return new UsageRow(kind, label, true, false, 0, -1);
        long a; try { a = sizer.allocated(f); } catch (IOException | RuntimeException e) { a = -1; }
        return new UsageRow(kind, label, true, false, f.length(), a);
    }

    /**
     * Read-only disk usage of the VM files in `dir` (the app's vm/ folder): the IPSW, macos_disk.img, macos_aux.img, every clone folder vm/clones/clone-NNN (its images) and every COW overlay (macos_disk.cow).
     * Each row has the logical size and the physical allocated size; a missing file is a row with exists=false. Symlinks are not followed. Nothing is changed or deleted.
     */
    public static List<UsageRow> diskUsage(File dir, Sizer sizer) {
        List<UsageRow> out = new ArrayList<>();
        out.add(usageRow("ipsw", G7ExecLauncher.IPSW_NAME, new File(dir, G7ExecLauncher.IPSW_NAME), sizer));
        out.add(usageRow("disk", "macos_disk.img", new File(dir, "macos_disk.img"), sizer));
        out.add(usageRow("aux", "macos_aux.img", new File(dir, "macos_aux.img"), sizer));
        File[] k = new File(dir, "clones").listFiles();
        if (k != null) {
            Arrays.sort(k);
            for (File d : k) {
                if (!CLONE_NAME.matcher(d.getName()).matches() || !Files.isDirectory(d.toPath(), LinkOption.NOFOLLOW_LINKS)) continue;
                String pre = "clones/" + d.getName() + "/";
                out.add(usageRow("clone-disk", pre + "macos_disk.img", new File(d, "macos_disk.img"), sizer));
                out.add(usageRow("clone-aux", pre + "macos_aux.img", new File(d, "macos_aux.img"), sizer));
                File cow = new File(d, "macos_disk.cow");
                if (exists(cow.toPath())) out.add(usageRow("cow", pre + "macos_disk.cow", cow, sizer));
            }
        }
        return out;
    }

    /** Short read-only text of diskUsage plus the Android free space (File.getUsableSpace, passed in). Only the files that exist are listed. */
    public static String usageSummary(File dir, Sizer sizer, long freeBytes) {
        StringBuilder b = new StringBuilder("저장공간 실측(논리 크기 / 실제 점유)");
        long phys = 0; boolean exact = true; int n = 0;
        for (UsageRow r : diskUsage(dir, sizer)) {
            if (!r.exists) continue;
            n++;
            b.append("\n  ").append(r.label).append(": ");
            if (r.symlink) { b.append("링크(따라가지 않음)"); continue; }
            b.append(fmt(r.logical)).append(" / ").append(r.allocated < 0 ? "측정 불가" : fmt(r.allocated)).append(r.sparse() ? " (희소 파일)" : "");
            if (r.allocated < 0) exact = false; else phys += r.allocated;
        }
        if (n == 0) b.append("\n  (파일 없음)");
        else b.append("\n  실제 점유 합계: ").append(exact ? "" : "최소 ").append(fmt(phys));
        return b.append("\n  기기 여유 공간: ").append(fmt(freeBytes)).toString();
    }

    /** null when `freeBytes` covers `neededBytes`, else the Korean warning with needed, free and the shortfall. */
    public static String lowSpaceWarning(long neededBytes, long freeBytes) {
        if (freeBytes >= neededBytes) return null;
        return "여유 공간이 부족합니다: 필요 약 " + fmt(neededBytes) + ", 지금 " + fmt(freeBytes) + " (" + fmt(neededBytes - freeBytes) + " 부족).";
    }

    /** Total allocated bytes of the archive folders and the clones (what the person could still free), for the storage line. */
    public static long reclaimable(File priv, Sizer sizer) {
        long t = 0;
        for (Item it : list(priv, sizer)) if (it.deletable) t += it.allocated;   // what the person can really free with the normal deletion; protected / forced-only folders are not counted
        for (Item it : listClones(priv, sizer)) if (it.deletable) t += it.allocated;
        return t;
    }

    /** false when some size behind reclaimable() could not be measured (the sum is then a minimum). */
    public static boolean reclaimableExact(File priv, Sizer sizer) {
        for (Item it : list(priv, sizer)) if (it.deletable && !it.measured) return false;
        for (Item it : listClones(priv, sizer)) if (it.deletable && !it.measured) return false;
        return true;
    }

    /** The archive folders (newest name last) with their real size and what may be done with them. Reads only. */
    public static List<Item> list(File priv, Sizer sizer) {
        List<Item> out = new ArrayList<>();
        File[] dirs = priv == null ? null : new File(priv, G7Isolation.ARCHIVES).listFiles((d, n) -> ARCHIVE_NAME.matcher(n).matches());
        if (dirs == null) return out;
        java.util.Arrays.sort(dirs);
        for (File d : dirs) out.add(inspect(d, sizer));
        return out;
    }

    private static final String IDENT_FAILED = "?ident-unreadable";

    private static String identOf(File f) {
        try {
            java.nio.file.attribute.BasicFileAttributes a = Files.readAttributes(f.toPath(), java.nio.file.attribute.BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
            return f.getName() + ":" + a.lastModifiedTime().toMillis() + ":" + a.fileKey();
        } catch (IOException | RuntimeException e) { return f.getName() + ":" + IDENT_FAILED; }
    }

    private static Item inspect(File d, Sizer sizer) {
        if (!Files.isDirectory(d.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Item(d.getName(), 0, 0, "unknown", false, "폴더가 아님", "", true, false, "not_dir", "");
        File[] fs = d.listFiles();
        if (fs == null) return new Item(d.getName(), 0, 0, "unknown", false, "읽을 수 없음", "", false, false, "unreadable", "");
        Arrays.sort(fs);
        long alloc = 0, created = d.lastModified(); String unknown = null; boolean payload = false, measured = true; StringBuilder det = new StringBuilder(), idn = new StringBuilder(identOf(d));
        for (File f : fs) {
            idn.append(';').append(identOf(f));
            if (!known(f.getName()) || !regular(f.toPath())) { unknown = f.getName(); measured = false; det.append("\n  ").append(f.getName()).append(": 알 수 없는 항목(지우지 않음, 크기는 합계에 넣지 않음)"); continue; }
            long logical = f.length();
            if (f.getName().startsWith("macos_") && logical > 0) payload = true;   // a zero-length image holds no data: it does not make the folder a data folder
            det.append("\n  ").append(f.getName()).append(": 논리 ").append(fmt(logical)).append(" (").append(logical).append(" B) · 실제 ");
            try { long a = sizer.allocated(f); alloc += a; det.append(fmt(a)).append(" (").append(a).append(" B)"); } catch (IOException | RuntimeException e) { measured = false; det.append("측정 불가"); }
            if (f.getName().equals("ISOLATION_DONE.txt") || f.getName().equals("ISOLATION_RECOVERED.txt")) created = f.lastModified();
        }
        String detail = det.length() == 0 ? "\n  (파일 없음)" : det.toString();
        final boolean identOk = !idn.toString().contains(IDENT_FAILED);   // a file whose identity cannot be read cannot be confirmed: no forced deletion
        File st = new File(d, "g7_state.txt");
        boolean hasState = exists(st.toPath());
        String state = hasState ? stateOf(st) : "unknown";
        if (unknown != null) return new Item(d.getName(), created, alloc, state, false, "알 수 없는 항목(" + unknown + ")이 있어 삭제 대상에서 제외", detail, measured, false, "foreign_entry", idn.toString());
        if (state.equals("done")) return new Item(d.getName(), created, alloc, state, false, "정상 설치가 끝난 디스크라 삭제 대상에서 제외", detail, measured, false, "done", idn.toString());
        if (state.equals("unknown") && payload && !identOk) return new Item(d.getName(), created, alloc, state, false, "파일 식별 정보(수정 시각·파일 키)를 읽지 못해 확인 삭제를 할 수 없음", detail, measured, false, "ident_unreadable", idn.toString());
        if (state.equals("unknown") && payload) return new Item(d.getName(), created, alloc, state, false,
                "상태를 확인할 수 없어(상태 파일 " + (hasState ? "내용이 state=in_progress/done이 아님" : "없음") + ") 디스크 데이터가 남아 있어 일반 삭제에서 제외 — 내역을 확인한 뒤 '내역 확인 후 삭제'로만 지울 수 있음", detail, measured, true, "unknown_state_with_data", idn.toString());
        // in_progress, or unknown state with NO data (only a state file / notes / zero-length images): nothing worth protecting, deletable
        String why = state.equals("unknown") ? "상태 파일만 남은(또는 비어 있는) 폴더" : "";
        return new Item(d.getName(), created, alloc, state.equals("unknown") ? "in_progress" : state, true, why, detail, measured, false, state.equals("unknown") ? "unknown_state_no_data" : "ok", idn.toString());
    }

    /** Deletes the chosen archive folders (after the person confirmed). Names are checked against the folder-name pattern; each folder is judged again here, not by what the list showed earlier. */
    public static Result deleteArchives(File priv, List<String> names, IntSupplier runnerStatus, Sizer sizer) {
        return deleteArchivesWith(REAL, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, priv, names, runnerStatus, sizer);
    }

    static Result deleteArchivesWith(Deleter del, boolean enabled, BooleanSupplier live, File priv, List<String> names, IntSupplier runnerStatus, Sizer sizer) {
        synchronized (G7ExecLauncher.START_LOCK) {
            String g = G7Isolation.gate(enabled, live, runnerStatus);
            if (g != null) return new Result(false, g.replace("격리하지", "삭제하지").replace("아무것도 옮기지", "아무것도 지우지"));
            if (G7Isolation.pending(priv)) return new Result(false, "끝나지 않은 격리가 있어 삭제하지 않았습니다. 먼저 복구를 실행하세요. 아무것도 지우지 않았습니다.");
            if (names == null || names.isEmpty()) return new Result(false, "삭제할 보관 폴더가 선택되지 않았습니다.");
            StringBuilder msg = new StringBuilder(); boolean all = true; int deleted = 0; long freed = 0;
            List<String> sorted = new ArrayList<>(names); Collections.sort(sorted);
            for (String n : sorted) {
                if (n == null || !ARCHIVE_NAME.matcher(n).matches()) { msg.append("\n- ").append(n).append(": 올바른 보관 폴더 이름이 아니라 건너뜀"); all = false; continue; }
                File d = new File(new File(priv, G7Isolation.ARCHIVES), n);
                if (!exists(d.toPath())) { msg.append("\n- ").append(n).append(": 이미 없음"); continue; }
                Item it = inspect(d, sizer);
                if (!it.deletable) { msg.append("\n- ").append(n).append(": 삭제하지 않음 — ").append(it.note); all = false; continue; }
                long before = it.allocated;
                String r = deleteMembers(del, d, true);
                if (r == null) { deleted++; freed += before; msg.append("\n- ").append(n).append(": 삭제함"); }
                else { all = false; msg.append("\n- ").append(n).append(": ").append(r); }
            }
            return new Result(all, (all ? "삭제를 마쳤습니다(" + deleted + "개 폴더)." : "일부만 처리했습니다(삭제한 폴더 " + deleted + "개).") + msg);
        }
    }

    /**
     * Deletes archive folders whose state is unknown while disk data is still there, ONLY after the person saw the file list and confirmed it: `tokens` maps the folder name to the Item.forceToken() the
     * screen showed. A folder that changed since (another file, size or state) is refused. Everything else of the normal deletion stays: gate (start switch, no live run, no runner), the unfinished-isolation block,
     * the name pattern, no foreign entries, never a "done" pair. Only the known members are removed (same order, state file last).
     */
    public static Result deleteArchivesForced(File priv, java.util.Map<String, String> tokens, IntSupplier runnerStatus, Sizer sizer) {
        return deleteArchivesForcedWith(REAL, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, priv, tokens, runnerStatus, sizer);
    }

    static Result deleteArchivesForcedWith(Deleter del, boolean enabled, BooleanSupplier live, File priv, java.util.Map<String, String> tokens, IntSupplier runnerStatus, Sizer sizer) {
        synchronized (G7ExecLauncher.START_LOCK) {
            String g = G7Isolation.gate(enabled, live, runnerStatus);
            if (g != null) return new Result(false, g.replace("격리하지", "삭제하지").replace("아무것도 옮기지", "아무것도 지우지"));
            if (G7Isolation.pending(priv)) return new Result(false, "끝나지 않은 격리가 있어 삭제하지 않았습니다. 먼저 복구를 실행하세요. 아무것도 지우지 않았습니다.");
            if (tokens == null || tokens.isEmpty()) return new Result(false, "삭제할 보관 폴더가 선택되지 않았습니다.");
            StringBuilder msg = new StringBuilder(); boolean all = true; int deleted = 0;
            List<String> sorted = new ArrayList<>(tokens.keySet()); Collections.sort(sorted);
            for (String n : sorted) {
                if (n == null || !ARCHIVE_NAME.matcher(n).matches()) { msg.append("\n- ").append(n).append(": 올바른 보관 폴더 이름이 아니라 건너뜀"); all = false; continue; }
                File d = new File(new File(priv, G7Isolation.ARCHIVES), n);
                if (!exists(d.toPath())) { msg.append("\n- ").append(n).append(": 이미 없음"); continue; }
                Item it = inspect(d, sizer);
                if (!it.forceable && !it.deletable) { msg.append("\n- ").append(n).append(": 삭제하지 않음 — ").append(it.note); all = false; continue; }
                if (!it.forceToken().equals(tokens.get(n))) {   // always, also when the folder became normally deletable after the dialog: what is deleted is what the person saw
                     msg.append("\n- ").append(n).append(": 확인한 뒤 폴더 내용이 바뀌어 삭제하지 않음(목록을 다시 열어 내역을 확인하세요)"); all = false; continue; }
                String r = deleteMembers(del, d, true);
                if (r == null) { deleted++; msg.append("\n- ").append(n).append(": 삭제함"); }
                else { all = false; msg.append("\n- ").append(n).append(": ").append(r); }
            }
            return new Result(all, (all ? "삭제를 마쳤습니다(" + deleted + "개 폴더)." : "일부만 처리했습니다(삭제한 폴더 " + deleted + "개).") + msg);
        }
    }

    /** The install pair that is still in vm/ (a failed run that was not isolated): deleted directly, only when it is "in_progress". A finished ("done") pair is never deleted here. */
    public static Result deleteCurrent(File priv, IntSupplier runnerStatus) {
        return deleteCurrentWith(REAL, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, priv, runnerStatus);
    }

    static Result deleteCurrentWith(Deleter del, boolean enabled, BooleanSupplier live, File priv, IntSupplier runnerStatus) {
        synchronized (G7ExecLauncher.START_LOCK) {
            String g = G7Isolation.gate(enabled, live, runnerStatus);
            if (g != null) return new Result(false, g.replace("격리하지", "삭제하지").replace("아무것도 옮기지", "아무것도 지우지"));
            if (G7Isolation.pending(priv)) return new Result(false, "끝나지 않은 격리가 있어 삭제하지 않았습니다. 먼저 복구를 실행하세요. 아무것도 지우지 않았습니다.");
            boolean any = false;
            for (String n : G7Isolation.NAMES) {
                Path p = new File(priv, n).toPath();
                if (!exists(p)) continue;
                any = true;
                if (!regular(p)) return new Result(false, n + "가 일반 파일이 아니어서(링크 등) 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            }
            if (!any) return new Result(false, "삭제할 설치 쌍 파일이 없습니다.");
            String state = stateOf(new File(priv, "g7_state.txt"));
            if (state.equals("done")) return new Result(false, "정상 설치가 끝난 디스크(state=done)라 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            if (!state.equals("in_progress")) return new Result(false, "설치 쌍의 상태를 확인할 수 없어(state=in_progress가 아님) 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            String r = deleteMembers(del, priv, false);
            return r == null ? new Result(true, "실패한 설치 쌍을 삭제했습니다. 새 복원을 시작할 수 있습니다.") : new Result(false, r);
        }
    }

    /** Diagnostic switch for the display-path test pattern: an empty marker file next to vm_ecid.txt (the runner only checks that it exists). Created or removed here, nowhere else. */
    public static boolean setPatternMarker(File priv, boolean on) {
        Path p = new File(priv, "pvg_test_pattern").toPath();
        try {
            if (exists(p) && !regular(p)) return false;
            Files.write(p, new byte[] { (byte) (on ? '1' : '0') });
            return true;
        } catch (IOException e) { return false; }
    }

    /** Opt-in NVRAM pre-seed switch (default OFF): the marker file nvram_preseed next to vm_ecid.txt. ON writes exactly "auto-boot=true" (the runner, host/g7_nvram.h, writes it only into a valid v3 store it finds in the clone's aux
     *  image, and says so in the g7-nvram: lines); OFF writes "0", which the runner reads as "not requested". boot-volume is never written from here: it needs a string that is not known, so it can only come from the environment. */
    public static boolean setPreseedMarker(File priv, boolean on) {
        Path p = new File(priv, "nvram_preseed").toPath();
        try {
            if (exists(p) && !regular(p)) return false;
            Files.write(p, (on ? "auto-boot=true\n" : "0\n").getBytes(java.nio.charset.StandardCharsets.US_ASCII));
            return true;
        } catch (IOException e) { return false; }
    }

    private static final java.util.regex.Pattern CLONE_NAME = java.util.regex.Pattern.compile("clone-[0-9]{3,}");

    /** One folder under vm/clones/ for the delete list: its name and the space it really occupies. Looks only. */
    public static List<Item> listClones(File priv, Sizer sizer) {
        List<Item> out = new ArrayList<>();
        File[] k = new File(priv, "clones").listFiles();
        if (k == null) return out;
        Arrays.sort(k);
        for (File d : k) {
            if (!CLONE_NAME.matcher(d.getName()).matches() || !Files.isDirectory(d.toPath(), LinkOption.NOFOLLOW_LINKS)) continue;
            long alloc = 0; boolean measured = true; File[] in = d.listFiles();
            if (in == null) measured = false;
            else for (File f : in) { try { alloc += sizer.allocated(f); } catch (IOException | RuntimeException e) { measured = false; /* the sum is then a minimum */ } }
            boolean cow = isCowDir(d);
            List<String> deps = cow ? new ArrayList<>() : cowDependents(new File(priv, "clones"), d.getName());
            String kind = cow ? "cow" : (deps.isEmpty() ? "clone" : "cow-base");
            String note = cow ? "COW 복제본(기준 " + cowBase(d) + ")" : deps.isEmpty() ? "" : "기준 복제본: 의존 COW " + deps + " 때문에 삭제 불가";
            out.add(new Item(d.getName(), d.lastModified(), alloc, kind, deps.isEmpty(), note, "", measured, false, deps.isEmpty() ? "clone" : "cow_base_in_use", ""));
        }
        return out;
    }

    /**
     * Deletes ONE clone folder vm/clones/clone-NNN (after the person confirmed). The install pair in vm/ and every other clone are never touched. Refused while any install run, clone boot or clone copy is live
     * (a boot or a copy may be reading or writing exactly this folder). The marker clone_state.txt goes FIRST: from that moment the folder is no clone (it cannot be booted or picked as a source), so an interruption leaves
     * a harmless leftover that can be deleted again. Only regular files directly inside the folder are removed; anything else (a sub-folder, a link) stops the deletion with the rest untouched.
     */
    public static Result deleteClone(File priv, String name, IntSupplier runnerStatus, BooleanSupplier otherLive) {
        return deleteCloneWith(REAL, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun, otherLive, priv, name, runnerStatus);
    }

    static Result deleteCloneWith(Deleter del, boolean enabled, BooleanSupplier live, BooleanSupplier otherLive, File priv, String name, IntSupplier runnerStatus) {
        synchronized (G7ExecLauncher.START_LOCK) {
            String g = G7Isolation.gate(enabled, live, runnerStatus);
            if (g != null) return new Result(false, g.replace("격리하지", "삭제하지").replace("아무것도 옮기지", "아무것도 지우지"));
            if (otherLive != null && otherLive.getAsBoolean()) return new Result(false, "복제본 부팅 또는 복제가 진행 중이라 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            if (name == null || !CLONE_NAME.matcher(name).matches()) return new Result(false, "올바른 복제본 이름이 아닙니다. 아무것도 지우지 않았습니다.");
            File clones = new File(priv, "clones"), d = new File(clones, name);
            if (!Files.isDirectory(clones.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Result(false, "복제본 폴더가 없습니다.");
            if (!exists(d.toPath())) return new Result(false, name + "은(는) 이미 없습니다.");
            if (!Files.isDirectory(d.toPath(), LinkOption.NOFOLLOW_LINKS)) return new Result(false, name + "이(가) 폴더가 아니어서 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            File[] in = d.listFiles();
            if (in == null) return new Result(false, name + " 안을 읽지 못해 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            if (!isCowDir(d)) {
                List<String> deps = cowDependents(clones, name);
                if (!deps.isEmpty()) return new Result(false, name + "은(는) COW 복제본 " + deps + "의 기준이라 삭제하지 않았습니다. 먼저 그 COW 복제본을 삭제하세요. 아무것도 지우지 않았습니다.");
            }
            for (File f : in) if (!regular(f.toPath())) return new Result(false, name + " 안의 " + f.getName() + "이(가) 일반 파일이 아니어서(폴더·링크 등) 삭제하지 않았습니다. 아무것도 지우지 않았습니다.");
            List<File> order = new ArrayList<>(Arrays.asList(in));
            order.sort((a, b) -> Integer.compare(rank(a.getName()), rank(b.getName())));
            int n = 0;
            for (File f : order) {
                try { del.remove(f.toPath()); n++; }
                catch (IOException e) { return new Result(false, f.getName() + "을(를) 지우지 못해 멈췄습니다(" + n + "개 삭제됨). 이 폴더는 이미 복제본으로 쓸 수 없고, 다시 삭제하면 이어서 지웁니다."); }
            }
            try { del.remove(d.toPath()); }
            catch (IOException e) { return new Result(false, "파일은 지웠지만 빈 폴더를 지우지 못했습니다(다시 삭제하면 정리됩니다)."); }
            return new Result(true, name + "을(를) 삭제했습니다(파일 " + n + "개). 설치 쌍과 다른 복제본은 그대로입니다.");
        }
    }

    /** Marker first (no longer a clone), then the big files, then the rest. */
    private static int rank(String n) { return n.equals("clone_state.txt") || n.equals("cow_state.txt") ? 0 : n.startsWith("macos_disk") ? 1 : n.startsWith("macos_") ? 2 : 3; }

    public static final String COW_MARKER = "cow_state.txt";
    /** The base name of a COW clone whose disk is the restored ORIGINAL install pair itself (no intermediate full copy). */
    public static final String ORIGINAL_BASE = "original";

    /** A COW clone folder has the marker cow_state.txt or an overlay (an unfinished one may have only the overlay). */
    public static boolean isCowDir(File d) { return new File(d, COW_MARKER).exists() || new File(d, "macos_disk.cow").exists() || new File(d, "macos_disk.cow.new").exists(); }

    /** base= line of cow_state.txt, or null (missing/unreadable). */
    public static String cowBase(File d) {
        try {
            File m = new File(d, COW_MARKER);
            if (!regular(m.toPath()) || m.length() > 4096) return null;
            for (String l : new String(Files.readAllBytes(m.toPath()), java.nio.charset.StandardCharsets.US_ASCII).split("\n"))
                if (l.startsWith("base=") && (CLONE_NAME.matcher(l.substring(5).trim()).matches() || l.substring(5).trim().equals(ORIGINAL_BASE))) return l.substring(5).trim();
        } catch (IOException | RuntimeException e) { /* null */ }
        return null;
    }

    /** The COW clones that depend on `base`. A COW folder whose base cannot be read counts as depending on EVERY clone ("?"): fail closed, so a damaged marker never lets a base go. */
    static List<String> cowDependents(File clones, String base) {
        List<String> out = new ArrayList<>();
        File[] all = clones.listFiles();
        if (all == null) { out.add("?"); return out; }
        for (File d : all) {
            if (d.getName().equals(base) || !Files.isDirectory(d.toPath(), LinkOption.NOFOLLOW_LINKS) || !isCowDir(d)) continue;
            String b = cowBase(d);
            if (b == null || b.equals(base)) out.add(d.getName());
        }
        return out;
    }

    /** Deletes the pair's files in DELETE_ORDER (those that exist) and, for an archive folder, the empty folder. Null when everything is gone; else what happened. Never touches an entry outside DELETE_ORDER. */
    private static String deleteMembers(Deleter del, File dir, boolean removeDir) {
        int n = 0;
        for (String name : DELETE_ORDER) {
            Path p = new File(dir, name).toPath();
            if (!exists(p)) continue;
            if (!regular(p)) return name + "가 일반 파일이 아니어서 멈췄습니다(" + n + "개 삭제됨). 나머지는 그대로입니다.";
            if (!removeDir && name.endsWith(".txt") && !name.equals("g7_state.txt")) continue;   // the isolation's notes exist only inside archive folders
            try { del.remove(p); n++; }
            catch (IOException e) { return name + "를 삭제하지 못해 멈췄습니다(" + n + "개 삭제됨, 나머지는 그대로이며 상태 파일이 남아 있으면 다시 삭제할 수 있습니다)."; }
        }
        if (removeDir) {
            try { del.remove(dir.toPath()); }
            catch (IOException e) { return "파일은 지웠지만 빈 폴더를 지우지 못했습니다(다시 삭제하면 정리됩니다)."; }
        }
        return null;
    }
}
