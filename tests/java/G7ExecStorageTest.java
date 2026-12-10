package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** G7Storage (storage list and deletion of failed install pairs) on a plain JVM with mock files in temp directories: nothing real is touched. */
public class G7ExecStorageTest {
    static int fails = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fails++; }
    static final java.util.function.BooleanSupplier NOT_LIVE = () -> false;
    static final G7Storage.Sizer SZ = f -> f.length();              // stand-in for "allocated blocks"
    static final G7Storage.Deleter OK = Files::delete;

    static void put(File d, String n, int len) throws IOException { Files.write(new File(d, n).toPath(), new byte[len]); }
    static void state(File d, String s) throws IOException { Files.write(new File(d, "g7_state.txt").toPath(), (s + "\necid_tag=ab\n").getBytes()); }
    static File vm() throws IOException {
        File d = Files.createTempDirectory("vm").toFile();
        Files.write(new File(d, "vm_ecid.txt").toPath(), "ecid=0x1\n".getBytes());
        Files.write(new File(d, "UniversalMac_15.6.1_24G90_Restore.ipsw").toPath(), new byte[] {9, 9});
        return d;
    }
    static File archive(File vm, String name, String st, int disk) throws IOException {
        File a = new File(new File(vm, "archives"), name); a.mkdirs();
        put(a, "macos_disk.img", disk); put(a, "macos_aux.img", 50); put(a, "macos_aux.initial", 3);
        if (st != null) state(a, st);
        Files.write(new File(a, "ISOLATION_DONE.txt").toPath(), "done".getBytes());
        return a;
    }
    static String snap(File d) throws IOException {
        List<String> l = new ArrayList<>();
        try (java.util.stream.Stream<Path> w = Files.walk(d.toPath())) { w.forEach(p -> { try { l.add(d.toPath().relativize(p) + (Files.isRegularFile(p) ? ":" + Files.size(p) : "/")); } catch (IOException e) { l.add("ERR"); } }); }
        java.util.Collections.sort(l); return l.toString();
    }
    static List<String> names(String... n) { return new ArrayList<>(Arrays.asList(n)); }

    public static void main(String[] x) throws Exception {
        // ---- list: real size, state, protection
        File vm = vm();
        archive(vm, "g7-archive-001", "state=in_progress", 4000);
        archive(vm, "g7-archive-002", "state=done", 900);
        File a3 = archive(vm, "g7-archive-003", "state=in_progress", 100); put(a3, "notes.bin", 1);   // an entry we do not know
        File a4 = archive(vm, "g7-archive-004", null, 100);                                           // no state file but a disk
        List<G7Storage.Item> li = G7Storage.list(vm, SZ);
        check("list: 4 archives, sizes are the allocated sizes (disk+aux+aux.initial+note+state)", li.size() == 4 && li.get(0).allocated == 4000 + 50 + 3 + 4 + new File(vm, "archives/g7-archive-001/g7_state.txt").length());
        check("list: in_progress is deletable, done is not, unknown entry is not, missing state with a disk is not",
                li.get(0).deletable && !li.get(1).deletable && li.get(1).note.contains("정상 설치") && !li.get(2).deletable && !li.get(3).deletable);
        check("list: a date is shown (from ISOLATION_DONE.txt)", li.get(0).createdMs > 0);
        check("fmt: GB and MB", G7Storage.fmt(12L << 30).equals("12.0 GB") && G7Storage.fmt(5L << 20).equals("5.0 MB"));
        {   // the app-side floor must equal the runner start check's floor (read from the C header; the macro name is split so the test-flag check does not take this read for a build flag)
            long cFloor = -1;
            try {
                for (String ln : Files.readAllLines(new File("host/" + "g7_" + "preflight.h").toPath())) {
                    java.util.regex.Matcher m = java.util.regex.Pattern.compile("^#define HV_G7_MIN_" + "FREE_BYTES \\((\\d+)ULL << (\\d+)\\)").matcher(ln);
                    if (m.find()) cFloor = Long.parseLong(m.group(1)) << Integer.parseInt(m.group(2));
                }
            } catch (IOException e) { cFloor = -2; }
            check("free space floor equals the native preflight floor (app " + G7Storage.MIN_FREE_BYTES + ", native " + cFloor + ")", cFloor == G7Storage.MIN_FREE_BYTES);
        }
        check("free space: below the minimum is refused with the numbers, enough passes", !G7Storage.enoughFor(1L << 30).isEmpty() && G7Storage.enoughFor(G7Storage.MIN_FREE_BYTES).isEmpty());

        // ---- delete one archive: only its own members, the folder goes, everything else stays
        String keep = snap(new File(vm, "archives/g7-archive-002")) + snap(a3) + snap(a4);
        G7Isolation.Result dummy = null;
        G7Storage.Result r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vm, names("g7-archive-001"), () -> 0, SZ);
        check("delete: ok, archive 001 is gone completely", r.ok && !new File(vm, "archives/g7-archive-001").exists());
        check("delete: the other archives, the ECID file and the IPSW are untouched", (snap(new File(vm, "archives/g7-archive-002")) + snap(a3) + snap(a4)).equals(keep) && new File(vm, "vm_ecid.txt").isFile() && new File(vm, "UniversalMac_15.6.1_24G90_Restore.ipsw").length() == 2);

        // ---- refusals: done, unknown entry, no state; bad names; traversal; symlink
        String before = snap(vm);
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vm, names("g7-archive-002", "g7-archive-003", "g7-archive-004"), () -> 0, SZ);
        check("refused: done / unknown entry / no state file are not deleted and the result says so", !r.ok && snap(vm).equals(before) && r.message.contains("정상 설치") && r.message.contains("notes.bin") && r.message.contains("상태를 확인할 수 없어"));
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vm, names("../vm", "g7-archive-001/../g7-archive-002", "archives", ""), () -> 0, SZ);
        check("refused: names that are not archive folder names (traversal) do nothing", !r.ok && snap(vm).equals(before));
        File outside = Files.createTempDirectory("outside").toFile(); put(outside, "macos_disk.img", 77); state(outside, "state=in_progress");
        Files.createSymbolicLink(new File(vm, "archives/g7-archive-009").toPath(), outside.toPath());
        String outBefore = snap(outside);
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vm, names("g7-archive-009"), () -> 0, SZ);
        check("symlinked archive folder is not followed: the target is untouched", !r.ok && snap(outside).equals(outBefore));
        Files.delete(new File(vm, "archives/g7-archive-009").toPath());
        File a5 = archive(vm, "g7-archive-005", "state=in_progress", 10);
        File sl = new File(a5, "macos_aux.initial"); Files.delete(sl.toPath()); Files.createSymbolicLink(sl.toPath(), new File(outside, "macos_disk.img").toPath());
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vm, names("g7-archive-005"), () -> 0, SZ);
        check("a symlink member stops the archive; the link target is untouched", !r.ok && snap(outside).equals(outBefore) && a5.exists());

        // ---- gates: nothing is deleted
        File vg = vm(); File ag = archive(vg, "g7-archive-001", "state=in_progress", 100); String sg = snap(vg);
        check("gate: a live run blocks", !G7Storage.deleteArchivesWith(OK, true, () -> true, vg, names("g7-archive-001"), () -> 0, SZ).ok && snap(vg).equals(sg));
        check("gate: runner found blocks", !G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vg, names("g7-archive-001"), () -> 1, SZ).ok && snap(vg).equals(sg));
        check("gate: runner status unknown blocks", !G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vg, names("g7-archive-001"), () -> -1, SZ).ok && snap(vg).equals(sg));
        check("gate: start switch off blocks", !G7Storage.deleteArchivesWith(OK, false, NOT_LIVE, vg, names("g7-archive-001"), () -> 0, SZ).ok && snap(vg).equals(sg));
        Files.write(new File(vg, "archives/isolating.txt").toPath(), "archive=g7-archive-001\n".getBytes());
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vg, names("g7-archive-001"), () -> 0, SZ);
        check("gate: an unfinished isolation (journal) blocks every deletion", !r.ok && r.message.contains("끝나지 않은 격리") && new File(ag, "macos_disk.img").exists());
        File vc0 = vm(); put(vc0, "macos_disk.img", 10); state(vc0, "state=in_progress"); Files.write(new File(vc0, "archives").toPath().resolve("x").getParent().toFile().mkdirs() ? new File(vc0, "archives/isolating.txt").toPath() : null, "a".getBytes());
        check("gate: the same for the pair in vm/", !G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vc0, () -> 0).ok && new File(vc0, "macos_disk.img").exists());

        // ---- partial deletion: the deleter fails on the 2nd file; the state file stays; running again finishes
        File vp = vm(); File ap = archive(vp, "g7-archive-001", "state=in_progress", 300);
        AtomicInteger calls = new AtomicInteger();
        G7Storage.Deleter failSecond = p -> { if (calls.incrementAndGet() == 2) throw new IOException("disk error"); Files.delete(p); };
        r = G7Storage.deleteArchivesWith(failSecond, true, NOT_LIVE, vp, names("g7-archive-001"), () -> 0, SZ);
        check("partial: the failure is reported, disk is gone, the state file is still there (the pair still says in_progress)", !r.ok && !new File(ap, "macos_disk.img").exists() && new File(ap, "macos_aux.img").exists() && new File(ap, "g7_state.txt").exists());
        check("partial: the list still offers it for deletion", G7Storage.list(vp, SZ).get(0).deletable);
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vp, names("g7-archive-001"), () -> 0, SZ);
        check("partial: deleting again finishes it", r.ok && !ap.exists());
        // an app that ended between two files: only the disk was deleted, nothing else changed
        File ap2 = archive(vp, "g7-archive-002", "state=in_progress", 300); Files.delete(new File(ap2, "macos_disk.img").toPath());
        check("killed in the middle: the rest can be deleted afterwards", G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vp, names("g7-archive-002"), () -> 0, SZ).ok && !ap2.exists());
        // the folder itself cannot be removed: files are gone, the next call cleans up
        File ap3 = archive(vp, "g7-archive-003", "state=in_progress", 20);
        G7Storage.Deleter failDir = p -> { if (Files.isDirectory(p)) throw new IOException("busy"); Files.delete(p); };
        r = G7Storage.deleteArchivesWith(failDir, true, NOT_LIVE, vp, names("g7-archive-003"), () -> 0, SZ);
        check("partial: files deleted, folder not: reported, and only an empty folder is left", !r.ok && ap3.isDirectory() && ap3.list().length == 0);
        check("partial: the empty leftover is still offered and is cleaned by the next deletion", G7Storage.list(vp, SZ).get(0).deletable && G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vp, names("g7-archive-003"), () -> 0, SZ).ok && !ap3.exists());
        // the state file is deleted LAST
        File vo = vm(); archive(vo, "g7-archive-001", "state=in_progress", 10); List<String> order = new ArrayList<>();
        G7Storage.deleteArchivesWith(p -> { order.add(p.getFileName().toString()); Files.delete(p); }, true, NOT_LIVE, vo, names("g7-archive-001"), () -> 0, SZ);
        check("order: disk first, state file last before the folder", order.get(0).equals("macos_disk.img") && order.get(order.size() - 2).equals("g7_state.txt") && order.get(order.size() - 1).equals("g7-archive-001"));

        // ---- delete all deletable (the caller passes what the list marks deletable); done stays
        File vall = vm(); archive(vall, "g7-archive-001", "state=in_progress", 10); archive(vall, "g7-archive-002", "state=done", 10); archive(vall, "g7-archive-003", "state=in_progress", 10);
        List<String> del = new ArrayList<>(); for (G7Storage.Item it : G7Storage.list(vall, SZ)) if (it.deletable) del.add(it.name);
        r = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vall, del, () -> 0, SZ);
        check("delete all: both failed pairs go, the finished one stays", r.ok && !new File(vall, "archives/g7-archive-001").exists() && !new File(vall, "archives/g7-archive-003").exists() && new File(vall, "archives/g7-archive-002/macos_disk.img").exists());

        // ---- delete current (no isolation)
        File vc = vm(); put(vc, "macos_disk.img", 500); put(vc, "macos_aux.img", 40); put(vc, "macos_aux.initial", 3); state(vc, "state=in_progress"); archive(vc, "g7-archive-001", "state=done", 5);
        List<String> ord2 = new ArrayList<>();
        r = G7Storage.deleteCurrentWith(p -> { ord2.add(p.getFileName().toString()); Files.delete(p); }, true, NOT_LIVE, vc, () -> 0);
        check("current: the four pair files are deleted, state file last", r.ok && ord2.equals(Arrays.asList("macos_disk.img", "macos_aux.img", "macos_aux.initial", "g7_state.txt")));
        check("current: ECID file, IPSW and the archives are untouched; the preflight sees a clean state", new File(vc, "vm_ecid.txt").isFile() && new File(vc, "UniversalMac_15.6.1_24G90_Restore.ipsw").isFile() && new File(vc, "archives/g7-archive-001/macos_disk.img").isFile() && !new File(vc, "macos_disk.img").exists() && !new File(vc, "g7_state.txt").exists());
        check("current: nothing left to delete is said plainly", !G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vc, () -> 0).ok);
        File vd = vm(); put(vd, "macos_disk.img", 5); put(vd, "macos_aux.img", 5); state(vd, "state=done");
        r = G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vd, () -> 0);
        check("current: a finished (done) pair is never deleted", !r.ok && new File(vd, "macos_disk.img").exists() && new File(vd, "g7_state.txt").exists());
        File vu = vm(); put(vu, "macos_disk.img", 5);
        check("current: a disk without a readable state is not deleted", !G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vu, () -> 0).ok && new File(vu, "macos_disk.img").exists());
        File vl = vm(); put(vl, "macos_disk.img", 5); state(vl, "state=in_progress");
        check("current: live run blocks", !G7Storage.deleteCurrentWith(OK, true, () -> true, vl, () -> 0).ok && new File(vl, "macos_disk.img").exists());
        check("current: runner found blocks", !G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vl, () -> 1).ok && new File(vl, "macos_disk.img").exists());
        File vs = vm(); File real = new File(vs, "real.bin"); put(vs, "real.bin", 5); state(vs, "state=in_progress");
        Files.createSymbolicLink(new File(vs, "macos_disk.img").toPath(), real.toPath());
        check("current: a symlinked disk is refused and its target is untouched", !G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vs, () -> 0).ok && real.exists() && new File(vs, "g7_state.txt").exists());
        File vf = vm(); put(vf, "macos_disk.img", 5); put(vf, "macos_aux.img", 5); state(vf, "state=in_progress");
        r = G7Storage.deleteCurrentWith(p -> { if (p.getFileName().toString().equals("macos_aux.img")) throw new IOException("io"); Files.delete(p); }, true, NOT_LIVE, vf, () -> 0);
        check("current: a failure stops, says what happened, the state file stays so it can be deleted again", !r.ok && new File(vf, "g7_state.txt").exists() && G7Storage.deleteCurrentWith(OK, true, NOT_LIVE, vf, () -> 0).ok);

        // ---- race with a start: deletion waits for the start lock; two deletions of the same archive at once
        File vr = vm(); archive(vr, "g7-archive-001", "state=in_progress", 200);
        final Object lock = G7ExecLauncher.START_LOCK; final boolean[] done = {false}; final G7Storage.Result[] res = new G7Storage.Result[2];
        Thread holder; final java.util.concurrent.CountDownLatch locked = new java.util.concurrent.CountDownLatch(1), release = new java.util.concurrent.CountDownLatch(1);
        holder = new Thread(() -> { synchronized (lock) { locked.countDown(); try { release.await(); } catch (InterruptedException e) { } } }); holder.start(); locked.await();
        Thread t1 = new Thread(() -> res[0] = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, vr, names("g7-archive-001"), () -> 0, SZ));
        t1.start(); Thread.sleep(300);
        check("race: while a start holds the lock nothing is deleted", t1.isAlive() && new File(vr, "archives/g7-archive-001/macos_disk.img").exists());
        release.countDown(); t1.join(5000); holder.join();
        check("race: after the lock is free the deletion runs", res[0] != null && res[0].ok && !new File(vr, "archives/g7-archive-001").exists());
        File v2 = vm(); archive(v2, "g7-archive-001", "state=in_progress", 200);
        Thread ta = new Thread(() -> res[0] = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, v2, names("g7-archive-001"), () -> 0, SZ)), tb = new Thread(() -> res[1] = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, v2, names("g7-archive-001"), () -> 0, SZ));
        ta.start(); tb.start(); ta.join(); tb.join();
        check("race: two deletions of the same folder at once: no error, folder gone, ECID/IPSW intact", res[0] != null && res[1] != null && !new File(v2, "archives/g7-archive-001").exists() && new File(v2, "vm_ecid.txt").isFile());

        // ---- the check before a start (low space): once the preflight passes (sparse IPSW stand-in of the right size, ROM stand-in), too little space refuses before anything is created
        File lib = Files.createTempDirectory("lib").toFile(), ext = Files.createTempDirectory("ext").toFile(), files = Files.createTempDirectory("files").toFile(), pv = vm();
        Files.write(new File(lib, "libg7runner.so").toPath(), new byte[] {1});
        Files.write(new File(pv, "vm_ecid.txt").toPath(), "ecid=0x123456789ab\n".getBytes());   // a stand-in inside the valid range (>= 2^40)
        Files.delete(new File(pv, G7ExecLauncher.IPSW_NAME).toPath());
        try (java.io.RandomAccessFile f = new java.io.RandomAccessFile(new File(pv, G7ExecLauncher.IPSW_NAME), "rw")) { f.setLength(G7ExecLauncher.IPSW_BYTES); }   // sparse: no real space
        final File romFile = new File(ext, "rom.bin"); Files.write(romFile.toPath(), new byte[] {1});
        G7ExecLauncher.Start st = G7ExecLauncher.startWith(c -> { throw new IOException("must not be started"); }, (e, p) -> romFile, true, lib, ext, pv, files, true, "0".repeat(64), () -> 2L << 30);
        check("start: too little free space -> refused with the numbers, nothing created, no process", !st.started && st.message.contains("저장공간이 부족") && files.list().length == 0 && !new File(pv, "macos_disk.img").exists());
        st = G7ExecLauncher.startWith(c -> { throw new IOException("must not be started"); }, (e, p) -> romFile, true, lib, ext, pv, files, true, "0".repeat(64), () -> G7Storage.MIN_FREE_BYTES);
        check("start: enough space -> it goes on past the space check (here it stops at the stand-in spawner)", !st.started && !st.message.contains("저장공간이 부족"));

        // ---- delete ONE clone: only that folder; the install pair and the other clones stay; live boot/copy/run block it
        File vcl = vm(); put(vcl, "macos_disk.img", 500); put(vcl, "g7_state.txt", 3);
        File cl = new File(vcl, "clones"); File c1 = new File(cl, "clone-001"), c2 = new File(cl, "clone-002"); c1.mkdirs(); c2.mkdirs();
        for (File c : new File[] {c1, c2}) { put(c, "macos_disk.img", 900); put(c, "macos_aux.img", 40); put(c, "macos_aux.initial", 4); put(c, "g7_state.txt", 3); put(c, "clone_state.txt", 5); }
        List<G7Storage.Item> cli = G7Storage.listClones(vcl, SZ);
        check("clones: list shows both with real size", cli.size() == 2 && cli.get(1).name.equals("clone-002") && cli.get(1).allocated == 900 + 40 + 4 + 3 + 5);

        String c1snap = snap(c1);
        check("clones: a live boot/copy blocks it", !G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> true, vcl, "clone-002", () -> 0).ok && c2.exists());
        check("clones: a live install run blocks it", !G7Storage.deleteCloneWith(OK, true, () -> true, () -> false, vcl, "clone-002", () -> 0).ok && c2.exists());
        check("clones: bad names are refused (path tricks)", !G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, vcl, "../vm", () -> 0).ok && !G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, vcl, "clone-002/..", () -> 0).ok && c2.exists());
        List<String> ordc = new ArrayList<>();
        r = G7Storage.deleteCloneWith(p -> { ordc.add(p.getFileName().toString()); Files.delete(p); }, true, NOT_LIVE, () -> false, vcl, "clone-002", () -> 0);
        check("clones: deleted, marker first, folder gone", r.ok && !c2.exists() && ordc.get(0).equals("clone_state.txt") && ordc.get(ordc.size() - 1).equals("clone-002"));
        check("clones: clone-001 and the install pair untouched", snap(c1).equals(c1snap) && new File(vcl, "macos_disk.img").length() == 500 && new File(vcl, "g7_state.txt").exists());
        File c3 = new File(cl, "clone-003"); c3.mkdirs(); put(c3, "macos_disk.img", 5); new File(c3, "sub").mkdirs();
        check("clones: a sub-folder inside stops it with nothing deleted", !G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, vcl, "clone-003", () -> 0).ok && new File(c3, "macos_disk.img").exists());
        File c4 = new File(cl, "clone-004"); c4.mkdirs(); put(c4, "clone_state.txt", 1); put(c4, "macos_disk.img", 5);
        r = G7Storage.deleteCloneWith(p -> { if (p.getFileName().toString().equals("macos_disk.img")) throw new IOException("x"); Files.delete(p); }, true, NOT_LIVE, () -> false, vcl, "clone-004", () -> 0);
        check("clones: an error in the middle leaves a folder without marker (no longer a clone) and says so", !r.ok && !new File(c4, "clone_state.txt").exists() && new File(c4, "macos_disk.img").exists() && G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, vcl, "clone-004", () -> 0).ok);

        // ---- COW clones: a base with dependents cannot be deleted; a COW clone can; marker (cow_state.txt) goes first; damaged marker fails closed
        {
            File v = vm(); File cw = new File(v, "clones"); File b1 = new File(cw, "clone-001"), w5 = new File(cw, "clone-005"), w6 = new File(cw, "clone-006"); b1.mkdirs(); w5.mkdirs(); w6.mkdirs();
            put(b1, "macos_disk.img", 900); put(b1, "macos_aux.img", 40); put(b1, "clone_state.txt", 5);
            for (File w : new File[] {w5, w6}) { put(w, "macos_aux.img", 40); put(w, "macos_disk.cow", 20); put(w, "macos_disk.cow.lock", 0); }
            Files.write(new File(w5, "cow_state.txt").toPath(), "state=cow_clone_complete\nbase=clone-001\nbase_disk_bytes=900\naux_bytes=40\necid_tag=x\n".getBytes());
            Files.write(new File(w6, "cow_state.txt").toPath(), "state=cow_clone_complete\nbase=clone-001\nbase_disk_bytes=900\naux_bytes=40\necid_tag=x\n".getBytes());
            List<G7Storage.Item> lic = G7Storage.listClones(v, SZ);
            check("cow: list marks base and cow", lic.get(0).state.equals("cow-base") && !lic.get(0).deletable && lic.get(1).state.equals("cow") && lic.get(1).deletable);
            check("cow: the cow clone shows only its own small size", lic.get(1).allocated == 40 + 20 + 0 + new File(w5, "cow_state.txt").length());
            String b1s = snap(b1);
            r = G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, v, "clone-001", () -> 0);
            check("cow: base with dependents is refused and untouched", !r.ok && snap(b1).equals(b1s));
            List<String> oc = new ArrayList<>();
            r = G7Storage.deleteCloneWith(p -> { oc.add(p.getFileName().toString()); Files.delete(p); }, true, NOT_LIVE, () -> false, v, "clone-005", () -> 0);
            check("cow: cow clone deleted, cow_state.txt first, folder last", r.ok && !w5.exists() && oc.get(0).equals("cow_state.txt") && oc.get(oc.size() - 1).equals("clone-005"));
            check("cow: base still refused with one dependent left, base untouched", !G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, v, "clone-001", () -> 0).ok && snap(b1).equals(b1s));
            Files.write(new File(w6, "cow_state.txt").toPath(), "garbage\n".getBytes());
            check("cow: unreadable marker fails closed (base kept)", !G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, v, "clone-001", () -> 0).ok && snap(b1).equals(b1s));
            check("cow: the damaged cow clone itself can be deleted, then the base", G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, v, "clone-006", () -> 0).ok && G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, v, "clone-001", () -> 0).ok && !b1.exists());
            File w7 = new File(cw, "clone-007"); w7.mkdirs(); put(w7, "macos_disk.cow.new", 7); put(w7, "macos_aux.img", 3);
            check("cow: an unfinished cow leftover (only .new) is cleaned", G7Storage.deleteCloneWith(OK, true, NOT_LIVE, () -> false, v, "clone-007", () -> 0).ok && !w7.exists());
        }

        // ---- the opt-in NVRAM pre-seed marker: ON writes exactly auto-boot=true, OFF writes 0 (never deletes), a non-regular marker is refused
        {
            File pq = Files.createTempDirectory("pre").toFile();
            check("preseed marker: ON", G7Storage.setPreseedMarker(pq, true) && new String(Files.readAllBytes(new File(pq, "nvram_preseed").toPath())).equals("auto-boot=true\n"));
            check("preseed marker: OFF writes 0 (file stays, request says off)", G7Storage.setPreseedMarker(pq, false) && new String(Files.readAllBytes(new File(pq, "nvram_preseed").toPath())).equals("0\n"));
            File pv2 = Files.createTempDirectory("pre2").toFile(); new File(pv2, "nvram_preseed").mkdir();
            check("preseed marker: a folder in its place is refused", !G7Storage.setPreseedMarker(pv2, true));
        }
        {   // real per-install storage use
            File v = vm();
            check("usage: no pair, no text", G7Storage.currentPairUsage(v, SZ).isEmpty());
            put(v, "macos_disk.img", 4000); put(v, "macos_aux.img", 50); state(v, "state=in_progress");
            String u = G7Storage.currentPairUsage(v, SZ);
            check("usage: per file, total and state: " + u.replace("\n", "|"), u.contains("macos_disk.img: ") && u.contains("macos_aux.img: ") && u.contains("상태 in_progress") && u.contains("합계 ") && !u.contains("g7_state.txt:"));
            check("usage: a file the sizer cannot read is said so", G7Storage.currentPairUsage(v, f -> { throw new IOException("x"); }).contains("크기 확인 불가"));
            archive(v, "g7-archive-001", "state=in_progress", 1000);
            check("reclaimable counts archives", G7Storage.reclaimable(v, SZ) >= 1000);
        }
        {   // archive with unknown state (the reported g7-archive-002: shown 0.0 MB, "unknown", not deletable)
            File v = vm();
            File e1 = new File(new File(v, "archives"), "g7-archive-001"); e1.mkdirs(); state(e1, "garbage");            // state file with unreadable content, nothing else
            File e2 = new File(new File(v, "archives"), "g7-archive-002"); e2.mkdirs(); put(e2, "macos_disk.img", 0); put(e2, "g7_state.txt", 0);   // zero-length image + empty state file
            File e3 = archive(v, "g7-archive-003", "garbage", 700);                                                      // bad state, real disk data
            File e4 = archive(v, "g7-archive-004", "state=done", 700);
            File e5 = archive(v, "g7-archive-005", "garbage", 700); put(e5, "stranger.bin", 1);
            List<G7Storage.Item> ul = G7Storage.list(v, SZ);
            check("unknown state, no data (state file only): deletable, reason says so", ul.get(0).deletable && ul.get(0).reason.equals("unknown_state_no_data") && !ul.get(0).forceable);
            check("zero-length image + empty state file: no data, deletable", ul.get(1).deletable && ul.get(1).reason.equals("unknown_state_no_data"));
            check("unknown state with real data: not deletable normally, but forceable, reason + file list shown", !ul.get(2).deletable && ul.get(2).forceable && ul.get(2).reason.equals("unknown_state_with_data") && ul.get(2).detail.contains("macos_disk.img: 논리") && ul.get(2).note.contains("내역을 확인"));
            check("done: neither deletable nor forceable", !ul.get(3).deletable && !ul.get(3).forceable && ul.get(3).reason.equals("done"));
            check("foreign file: neither deletable nor forceable", !ul.get(4).deletable && !ul.get(4).forceable && ul.get(4).reason.equals("foreign_entry") && ul.get(4).detail.contains("stranger.bin: 알 수 없는 항목"));
            check("reclaimable counts only what the normal deletion can free", G7Storage.reclaimable(v, SZ) == ul.get(0).allocated + ul.get(1).allocated);
            G7Storage.Result ur = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, v, names("g7-archive-001", "g7-archive-002"), () -> 0, SZ);
            check("normal deletion removes the no-data folders", ur.ok && !e1.exists() && !e2.exists());
            ur = G7Storage.deleteArchivesWith(OK, true, NOT_LIVE, v, names("g7-archive-003"), () -> 0, SZ);
            check("normal deletion refuses the folder with data", !ur.ok && e3.exists());
            java.util.Map<String, String> tk = new java.util.HashMap<>(); tk.put("g7-archive-003", ul.get(2).forceToken());
            ur = G7Storage.deleteArchivesForcedWith(OK, true, () -> true, v, tk, () -> 0, SZ);
            check("forced: a live run blocks it", !ur.ok && e3.exists());
            java.util.Map<String, String> stale = new java.util.HashMap<>(); stale.put("g7-archive-003", "g7-archive-003|unknown|other");
            ur = G7Storage.deleteArchivesForcedWith(OK, true, NOT_LIVE, v, stale, () -> 0, SZ);
            check("forced: a token that is not what the screen showed is refused", !ur.ok && e3.exists() && ur.message.contains("바뀌어"));
            java.util.Map<String, String> bad = new java.util.HashMap<>(); bad.put("g7-archive-004", "x"); bad.put("g7-archive-005", "x"); bad.put("../vm", "x");
            ur = G7Storage.deleteArchivesForcedWith(OK, true, NOT_LIVE, v, bad, () -> 0, SZ);
            check("forced: done, foreign-file folders and bad names are never deleted", !ur.ok && new File(v, "archives/g7-archive-004").exists() && new File(v, "archives/g7-archive-005").exists());
            ur = G7Storage.deleteArchivesForcedWith(OK, true, NOT_LIVE, v, tk, () -> 0, SZ);
            check("forced: with the token the screen showed it deletes the folder", ur.ok && !e3.exists());
            File e6 = archive(v, "g7-archive-006", "garbage", 700); String t6 = G7Storage.list(v, SZ).get(2).forceToken();
            java.util.Map<String, String> t6m = new java.util.HashMap<>(); t6m.put("g7-archive-006", t6);
            put(e6, "macos_aux.initial", 99);   // changed after the dialog
            ur = G7Storage.deleteArchivesForcedWith(OK, true, NOT_LIVE, v, t6m, () -> 0, SZ);
            check("forced: a folder that changed after the dialog is refused", !ur.ok && e6.exists());
            File e7 = archive(v, "g7-archive-007", "garbage", 700); String t7 = null; for (G7Storage.Item it : G7Storage.list(v, SZ)) if (it.name.equals("g7-archive-007")) t7 = it.forceToken();
            java.util.Map<String, String> t7m = new java.util.HashMap<>(); t7m.put("g7-archive-007", t7);
            G7Storage.Deleter failState = p -> { if (p.getFileName().toString().equals("g7_state.txt")) throw new IOException("x"); Files.delete(p); };
            ur = G7Storage.deleteArchivesForcedWith(failState, true, NOT_LIVE, v, t7m, () -> 0, SZ);
            G7Storage.Item left = null; for (G7Storage.Item it : G7Storage.list(v, SZ)) if (it.name.equals("g7-archive-007")) left = it;
            check("forced: if it stops after the data, the leftover (state file only) is then deletable normally", !ur.ok && left != null && left.deletable && left.reason.equals("unknown_state_no_data"));
            // review 96: identity, always-compare, foreign entries, exactness
            File f8 = archive(v, "g7-archive-008", "garbage", 700); String t8 = null; for (G7Storage.Item it : G7Storage.list(v, SZ)) if (it.name.equals("g7-archive-008")) t8 = it.forceToken();
            java.util.Map<String, String> t8m = new java.util.HashMap<>(); t8m.put("g7-archive-008", t8);
            File d8 = new File(f8, "macos_disk.img"); long m8 = d8.lastModified();
            Files.write(d8.toPath(), new byte[700]); d8.setLastModified(m8 + 7000);   // same name, same size, other time
            ur = G7Storage.deleteArchivesForcedWith(OK, true, NOT_LIVE, v, t8m, () -> 0, SZ);
            check("forced: a file replaced by one of the same size (other modification time) is refused", !ur.ok && f8.exists() && ur.message.contains("바뀌어"));
            File f9 = archive(v, "g7-archive-009", "garbage", 700); String t9 = null; for (G7Storage.Item it : G7Storage.list(v, SZ)) if (it.name.equals("g7-archive-009")) t9 = it.forceToken();
            java.util.Map<String, String> t9m = new java.util.HashMap<>(); t9m.put("g7-archive-009", t9);
            Files.write(new File(f9, "g7_state.txt").toPath(), "state=in_progress\n".getBytes());   // became normally deletable after the dialog
            check("that folder is now normally deletable", G7Storage.list(v, SZ).stream().anyMatch(i -> i.name.equals("g7-archive-009") && i.deletable));
            ur = G7Storage.deleteArchivesForcedWith(OK, true, NOT_LIVE, v, t9m, () -> 0, SZ);
            check("forced: the token is compared even when the folder became normally deletable", !ur.ok && f9.exists());
            File f10 = archive(v, "g7-archive-010", "garbage", 700); put(f10, "stranger.bin", 5);
            G7Storage.Item i10 = null; for (G7Storage.Item it : G7Storage.list(v, SZ)) if (it.name.equals("g7-archive-010")) i10 = it;
            check("foreign entry: sizes are not complete (measured=false) and the list says so", i10 != null && !i10.measured && i10.detail.contains("합계에 넣지 않음"));
            File f11 = archive(v, "g7-archive-011", "state=in_progress", 100);
            check("reclaimableExact: true while every deletable folder was measured", G7Storage.reclaimableExact(v, SZ));
            check("reclaimableExact: false when a size query fails (the sum is a minimum)", !G7Storage.reclaimableExact(v, f -> { if (f.getName().equals("macos_aux.img")) throw new IOException("x"); return f.length(); }));
            File cv = vm(); File ck = new File(new File(cv, "clones"), "clone-001"); ck.mkdirs(); put(ck, "x.img", 10);
            check("reclaimableExact covers the clones too: a clone whose size query fails makes it a minimum", !G7Storage.reclaimableExact(cv, f -> { if (f.getName().equals("x.img")) throw new IOException("x"); return f.length(); }) && G7Storage.reclaimableExact(cv, SZ));
            // sizes that cannot be measured are not shown as 0
            List<G7Storage.Item> mi = G7Storage.list(v, f -> { throw new IOException("no stat"); });
            check("size query failure: measured=false and the list says \"측정 불가\"", !mi.isEmpty() && !mi.get(0).measured && mi.get(0).detail.contains("측정 불가"));
        }
        System.out.println(fails == 0 ? "G7EXEC STORAGE OK (0 failed)" : "G7EXEC STORAGE FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
