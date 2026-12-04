package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

/** COW clone management and boot wiring in Java, on a plain JVM with a fake runner process (no real runner, no device). */
public class G7CowCloneTest {
    static int fails = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fails++; }
    static int spawned; static List<String> last;
    static G7CowClone.Spawner sp(String out, int exit) { return c -> { spawned++; last = c; return new G7CloneBootTest.Fake(out, exit, false); }; }
    static final class Hang extends Process {
        final boolean diesOnKill; volatile boolean dead;
        Hang(boolean d) { diesOnKill = d; }
        public java.io.OutputStream getOutputStream() { return new java.io.ByteArrayOutputStream(); }
        public java.io.InputStream getInputStream() { return new java.io.ByteArrayInputStream(new byte[0]); }
        public java.io.InputStream getErrorStream() { return new java.io.ByteArrayInputStream(new byte[0]); }
        public int waitFor() { return 0; }
        public boolean waitFor(long t, java.util.concurrent.TimeUnit u) throws InterruptedException { long end = System.currentTimeMillis() + Math.min(u.toMillis(t), 1500); while (!dead && System.currentTimeMillis() < end) Thread.sleep(10); return dead; }
        public int exitValue() { if (!dead) throw new IllegalThreadStateException(); return 137; }
        public boolean isAlive() { return !dead; }
        public void destroy() { }
        public Process destroyForcibly() { if (diesOnKill) dead = true; return this; }
    }
    static final String OK_MAKE = "cow_tool COW-MAKE: OK clone-002\ncow_tool RESULT: OK, cow clone ready\n";
    static void cowFolder(File clones, String name, String base, String state) throws Exception {
        File d = new File(clones, name); d.mkdirs();
        Files.write(new File(d, "macos_aux.img").toPath(), new byte[40]); Files.write(new File(d, "macos_disk.cow").toPath(), new byte[20]); Files.write(new File(d, "macos_disk.cow.lock").toPath(), new byte[0]);
        Files.write(new File(d, "cow_state.txt").toPath(), ("state=" + state + "\nbase=" + base + "\nbase_disk_bytes=900\naux_bytes=40\necid_tag=0123456789abcdef\n").getBytes(StandardCharsets.US_ASCII));
    }

    static boolean rewriteState(File priv, String state) throws Exception { Files.write(new File(priv, "g7_state.txt").toPath(), ("state=" + state + "\necid_tag=" + G7Clone.ecidTag(G7CloneTest.ECID) + "\n").getBytes()); return true; }

    public static void main(String[] x) throws Exception {
        File priv = G7CloneTest.pair("in_progress");
        File lib = Files.createTempDirectory("lib").toFile(), ext = Files.createTempDirectory("ext").toFile(), files = Files.createTempDirectory("files").toFile();
        File rom = new File(priv, "AVPBooter.vmapple2.bin"); Files.write(rom.toPath(), new byte[] {1, 2, 3}); G7CloneBootTest.rom = rom;
        Files.write(new File(priv, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
        Files.write(new File(lib, G7CloneBoot.LIB_NAME).toPath(), new byte[] {1}); Files.write(new File(lib, G7CowClone.LIB_NAME).toPath(), new byte[] {1});
        G7Clone.Result cr = G7CloneTest.run(true, false, priv, 0, G7CloneTest.SCAN, 1L << 40, () -> false);
        File base = cr.dir; check("setup: a verified base clone exists", cr.ok && base != null);
        File clones = new File(priv.getCanonicalFile(), "clones");
        java.util.function.IntSupplier none = () -> 0;
        java.util.function.LongSupplier big = () -> 1L << 40;
        String bn = base.getName();

        // ---- create
        spawned = 0;
        G7CowClone.Result r = G7CowClone.run(sp(OK_MAKE.replace("clone-002", "clone-002"), 0), true, () -> false, () -> false, lib, priv, bn, null, none, big);
        check("create: ok, runs --make with the next free number and the base", r.ok && spawned == 1 && last.contains("--make") && last.contains("clone-002") && last.contains("--base") && last.contains(bn) && r.name.equals("clone-002"));
        check("create: the command has the vm folder as --ecid-dir and no ECID value", last.contains("--ecid-dir") && !String.join(" ", last).contains(Long.toHexString(G7CloneTest.ECID)));
        r = G7CowClone.run(sp("cow_tool COW-MAKE: FAILED clone-002: the base clone-001 was refused: x\ncow_tool RESULT: FAILED, see COW line\n", 1), true, () -> false, () -> false, lib, priv, bn, null, none, big);
        check("create: a runner failure is reported with its reason", !r.ok && r.message.contains("실패") && r.message.contains("refused"));
        r = G7CowClone.run(sp("", 0), true, () -> false, () -> false, lib, priv, bn, null, none, big);
        check("create: exit 0 without the RESULT line is NOT a success", !r.ok);
        spawned = 0;
        check("create: switch off / live run / live boot-or-copy / runner busy are refused, nothing spawned",
                !G7CowClone.run(sp(OK_MAKE, 0), false, () -> false, () -> false, lib, priv, bn, null, none, big).ok
                && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> true, () -> false, lib, priv, bn, null, none, big).ok
                && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> true, lib, priv, bn, null, none, big).ok
                && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, bn, null, () -> 1, big).ok && spawned == 0);
        check("create: a bad / missing base name is refused", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, "../x", null, none, big).ok && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, "clone-099", null, none, big).ok && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, null, null, none, big).ok && spawned == 0);
        check("create: too little free space is refused", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, bn, null, none, () -> 1000).ok && spawned == 0);
        check("create: no packaged tool is refused", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, Files.createTempDirectory("nolib").toFile(), priv, bn, null, none, big).ok && spawned == 0);

        // ---- a COW folder: shape check, list, base rule
        cowFolder(clones, "clone-005", bn, "cow_clone_complete");
        check("validate: a finished COW folder of a valid base passes", G7CowClone.validate(new File(clones, "clone-005"), priv, G7CloneTest.ECID) == null && G7CowClone.listValid(priv).size() == 1);
        check("create: a COW clone cannot be a base", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, "clone-005", null, none, big).ok && spawned == 0);
        cowFolder(clones, "clone-006", bn, "cow_reset_in_progress");
        check("validate: an unfinished reset is refused and says so", G7CowClone.validate(new File(clones, "clone-006"), priv, G7CloneTest.ECID).contains("초기화가 끝나지 않았"));
        cowFolder(clones, "clone-007", "clone-099", "cow_clone_complete");
        check("validate: a missing base is refused", G7CowClone.validate(new File(clones, "clone-007"), priv, G7CloneTest.ECID).contains("기준"));
        cowFolder(clones, "clone-008", bn, "cow_clone_complete"); Files.write(new File(clones, "clone-008/stray.bin").toPath(), new byte[1]);
        check("validate: a stray file is refused", G7CowClone.validate(new File(clones, "clone-008"), priv, G7CloneTest.ECID) != null);
        cowFolder(clones, "clone-009", bn, "cow_clone_complete"); Files.delete(new File(clones, "clone-009/macos_disk.cow").toPath());
        check("validate: a missing overlay is refused", G7CowClone.validate(new File(clones, "clone-009"), priv, G7CloneTest.ECID) != null);
        check("list: only the finished COW clone is bootable", G7CowClone.listValid(priv).size() == 1 && G7CloneBoot.listBootable(priv).size() == 2 && G7CloneBoot.listValid(priv).size() == 1);

        // ---- reset
        spawned = 0;
        r = G7CowClone.run(sp("cow_tool COW-RESET: OK clone-005\ncow_tool RESULT: OK, cow clone ready\n", 0), true, () -> false, () -> false, lib, priv, null, "clone-005", none, big);
        check("reset: ok, runs --reset NAME", r.ok && spawned == 1 && last.contains("--reset") && last.contains("clone-005") && !last.contains("--make"));
        spawned = 0;
        check("reset: a plain clone and a bad name are refused", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, null, bn, none, big).ok && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, null, "clone-005/..", none, big).ok && spawned == 0);
        check("reset: an unfinished reset can be reset again", G7CowClone.run(sp("cow_tool COW-RESET: OK clone-006\ncow_tool RESULT: OK, cow clone ready\n", 0), true, () -> false, () -> false, lib, priv, null, "clone-006", none, big).ok);
        check("next number skips every existing folder (also damaged ones)", G7CowClone.nextName(clones).equals("clone-010"));

        // ---- boot wiring: COW folder uses --cow-clone-dir; a base with dependents is not booted normally; export refused for COW
        for (String n : new String[] {"clone-006", "clone-007", "clone-008", "clone-009"}) { new File(clones, n + "/macos_aux.img").delete(); new File(clones, n + "/macos_disk.cow").delete(); new File(clones, n + "/macos_disk.cow.lock").delete(); new File(clones, n + "/cow_state.txt").delete(); new File(clones, n + "/stray.bin").delete(); new File(clones, n).delete(); }
        G7CloneBootTest.spawned = 0;
        G7CloneBoot.Start st = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv, files, new File(clones, "clone-005"), true, none);
        check("boot: a COW clone starts with --cow-clone-dir and not --clone-dir", st.started && G7CloneBootTest.lastCmd.contains("--cow-clone-dir") && !G7CloneBootTest.lastCmd.contains("--clone-dir"));
        if (G7CloneBoot.current() != null) for (int i = 0; i < 600 && !G7CloneBoot.current().finished(); i++) Thread.sleep(10);
        G7CloneBootTest.spawned = 0;
        st = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv, files, base, true, none);
        check("boot: the base of a COW clone is NOT started normally", !st.started && G7CloneBootTest.spawned == 0 && st.message.contains("기준"));
        {   // a refusal BEFORE any VM log: its own record, not a boot log; repeated refusals stay apart; the latest-attempt logic follows the file-name times
            int cb0 = files.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt")).length;
            java.util.List<File> r0 = G7StartRefusal.all(files);
            check("refusal: the pop-up text, the dependents and the record file are on the Start", st.popup != null && st.popup.contains("clone-005") && st.dependents != null && st.dependents.contains("clone-005") && st.refusalFile != null && st.refusalFile.isFile());
            String rt = st.refusalFile == null ? "" : new String(java.nio.file.Files.readAllBytes(st.refusalFile.toPath()), java.nio.charset.StandardCharsets.UTF_8);
            check("refusal record names selected clone, kind, seconds, reason, dependents, no runner, no VM log, build", rt.contains("selected_clone=" + base.getName()) && rt.contains("target_kind=sparse") && rt.contains("requested_seconds=") && rt.contains("reason=") && rt.contains("cow_dependents=[clone-005]") && rt.contains("runner_spawned=false") && rt.contains("vm_log_created=false") && rt.contains("build=APK:") && rt.contains("attempt_id=att-"));
            check("refusal creates NO g7_cboot_* file (newestCloneLog still means a VM was started)", files.listFiles((d, n) -> n.matches("g7_cboot_[0-9]{13}\\.txt")).length == cb0);
            check("the latest attempt is the refusal, judged by the file-name time", G7StartRefusal.latest(files) == G7StartRefusal.Latest.REFUSED);
            G7CloneBoot.Start st2 = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv, files, base, true, none);
            check("a repeated refusal writes a second, separate record (nothing overwritten)", !st2.started && st2.refusalFile != null && !st2.refusalFile.equals(st.refusalFile) && st.refusalFile.isFile() && G7StartRefusal.all(files).size() == r0.size() + 1);
            G7CloneBoot.Start st3 = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, false, () -> false, lib, ext, priv, files, new File(clones, "clone-005"), true, none);
            check("a refusal that is not about the base (switch off) is recorded too, with no dependents named for the COW clone", !st3.started && st3.refusalFile != null && st3.popup != null);
            check("the picker warns for the base and not for the COW clone", G7StartRefusal.bootNote(false, java.util.Arrays.asList("clone-005")).contains("일반 부팅 불가") && G7StartRefusal.bootNote(true, java.util.Arrays.asList("clone-009")).isEmpty() && G7StartRefusal.bootNote(false, new java.util.ArrayList<String>()).isEmpty());
            G7CloneBootTest.spawned = 0;
            G7CloneBoot.Start s900 = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv, files, new File(clones, "clone-005"), true, none, G7CloneBoot.USB_NONE, 900);
            check("the COW clone starts normally with the 900 s limit (900 is a valid choice) and a refusal record is NOT added for a start that began", s900.started && G7CloneBootTest.lastCmd.contains("900") && s900.refusalFile == null && s900.popup == null);
            if (G7CloneBoot.current() != null) for (int i = 0; i < 600 && !G7CloneBoot.current().finished(); i++) Thread.sleep(10);
            check("after a real start the latest attempt is the boot log again", G7StartRefusal.latest(files) == G7StartRefusal.Latest.BOOT);
            G7CloneBootTest.spawned = 0;   // the checks below count spawns from zero
        }
        G7CloneBoot.bootEnvExport = true;
        st = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv, files, new File(clones, "clone-005"), true, none);
        G7CloneBoot.bootEnvExport = false;
        check("boot: boot-environment export of a COW clone is refused (not implemented)", !st.started && G7CloneBootTest.spawned == 0);
        check("describeAll names COW clones", G7CloneBoot.describeAll(priv).toString().contains("clone-005(COW): 부팅 가능"));


        // ---- review follow-ups: export of a base is allowed, free space counts the AUX, a tool that does not end blocks other work
        G7CloneBoot.bootEnvExport = true; G7CloneBootTest.spawned = 0;
        st = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv, files, base, true, none);
        G7CloneBoot.bootEnvExport = false;
        check("boot: a READ-ONLY boot-environment export of a base with COW clones is allowed", st.started && G7CloneBootTest.spawned == 1 && G7CloneBootTest.lastCmd.contains("--boot-env-export"));
        if (G7CloneBoot.current() != null) for (int i = 0; i < 600 && !G7CloneBoot.current().finished(); i++) Thread.sleep(10);
        long auxLen = new File(base, "macos_aux.img").length();
        spawned = 0;
        check("create: free space must cover 2 x AUX + reserve", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, bn, null, none, () -> G7CowClone.RESERVE_BYTES + auxLen).ok && spawned == 0
                && G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, bn, null, none, () -> G7CowClone.RESERVE_BYTES + auxLen * 2).ok);
        G7CowClone.TIMEOUT_S = 1;
        r = G7CowClone.run((c) -> new Hang(true), true, () -> false, () -> false, lib, priv, bn, null, none, big);
        check("timeout: a tool that ends after destroy is reported as ended, nothing stays blocked", !r.ok && r.message.contains("종료를 확인") && !G7CowClone.hasLive());
        Hang stuck = new Hang(false);
        r = G7CowClone.run((c) -> stuck, true, () -> false, () -> false, lib, priv, bn, null, none, big);
        check("timeout: a tool that does NOT end blocks make, reset and live checks", !r.ok && r.message.contains("아직 끝나지 않아") && G7CowClone.hasLive());
        spawned = 0;
        check("timeout: while it lives nothing is spawned", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, bn, null, none, big).ok && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, null, "clone-005", none, big).ok && spawned == 0);
        stuck.dead = true;
        check("timeout: once it is gone, work is allowed again", !G7CowClone.hasLive() && G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, bn, null, none, big).ok);
        G7CowClone.TIMEOUT_S = 120;
        // reset also needs room; a stuck tool is seen by the common live check that every start/copy/delete uses
        spawned = 0;
        check("reset: too little free space is refused", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, null, "clone-005", none, () -> G7CowClone.RESERVE_BYTES + auxLen).ok && spawned == 0
                && G7CowClone.run(sp("cow_tool COW-RESET: OK clone-005\ncow_tool RESULT: OK, cow clone ready\n", 0), true, () -> false, () -> false, lib, priv, null, "clone-005", none, () -> G7CowClone.RESERVE_BYTES + auxLen * 2).ok);
        Hang st2 = new Hang(false); G7CowClone.TIMEOUT_S = 1;
        G7CowClone.run((c) -> st2, true, () -> false, () -> false, lib, priv, bn, null, none, big); G7CowClone.TIMEOUT_S = 120;
        check("common live check (G7ExecLauncher.hasLiveRun) sees a tool that does not end", G7ExecLauncher.hasLiveRun());
        G7CloneBootTest.spawned = 0;
        st = G7CloneBoot.start(lib, ext, priv, files, new File(clones, "clone-005"), true, none);
        check("a boot is refused while it lives", !st.started);
        st2.dead = true;
        check("and allowed again once it is gone", !G7ExecLauncher.hasLiveRun());


        // ---- the restored ORIGINAL install pair as the base of a COW clone (no intermediate full copy)
        {
            File priv2 = G7CloneTest.pair("done");
            Files.write(new File(priv2, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
            File clones2 = new File(priv2.getCanonicalFile(), "clones"); clones2.mkdirs();
            spawned = 0;
            G7CowClone.Result ro = G7CowClone.run(sp("cow_tool COW-MAKE: OK clone-001\ncow_tool RESULT: OK, cow clone ready\n", 0), true, () -> false, () -> false, lib, priv2, "original", null, none, big);
            check("original base: create runs --make with --base original (no clone needed first)", ro.ok && spawned == 1 && last.contains("--base") && last.contains("original") && last.contains("clone-001"));
            check("original base: a bad spelling is refused", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv2, "Original", null, none, big).ok && !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv2, "../original", null, none, big).ok);
            spawned = 0;
            check("original base: an unfinished pair (state=in_progress) is refused, nothing spawned", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv, "original", null, none, big).ok && spawned == 0);
            check("original base: too little free space is refused (AUX x2 + reserve)", !G7CowClone.run(sp(OK_MAKE, 0), true, () -> false, () -> false, lib, priv2, "original", null, none, () -> 1000).ok && spawned == 0);
            cowFolder(clones2, "clone-001", "original", "cow_clone_complete");
            check("original base: a finished COW folder with base=original validates", G7CowClone.validate(new File(clones2, "clone-001"), priv2, G7CloneTest.ECID) == null && G7CowClone.listValid(priv2).size() == 1);
            check("original base: the same folder is refused once the pair is no longer done", rewriteState(priv2, "in_progress") && G7CowClone.validate(new File(clones2, "clone-001"), priv2, G7CloneTest.ECID) != null && rewriteState(priv2, "done"));
            check("original base: cowBase reads 'original' and dependents of 'original' are listed", "original".equals(G7Storage.cowBase(new File(clones2, "clone-001"))) && G7Storage.cowDependents(clones2, "original").equals(java.util.Arrays.asList("clone-001")));
            G7Isolation.Result iso = G7Isolation.isolateWith((a, b) -> { throw new java.io.IOException("must not move"); }, true, () -> false, priv2, 0);
            check("original base: the original pair is NOT isolated while a COW clone depends on it, nothing moved", !iso.ok && iso.message.contains("COW"));
            check("original base: the pair files are still there", new File(priv2, "macos_disk.img").isFile() && new File(priv2, "macos_aux.img").isFile());
            G7CloneBootTest.spawned = 0;
            G7CloneBoot.Start sd = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, priv2, files, null, true, none);
            check("original base: a direct boot of the original is refused while a COW clone depends on it", !sd.started && G7CloneBootTest.spawned == 0);
        }

        System.out.println(fails == 0 ? "G7 COW CLONE OK (0 failed)" : "G7 COW CLONE FAILED (" + fails + ")");
        if (fails != 0) System.exit(1);
    }
}
