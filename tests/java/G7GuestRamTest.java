package dev.muns.hengeprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

/** Guest RAM choice (2048 / 3072 / 4096 MiB): default, validation, per-clone persistence, the runner argument and the low-memory refusal, on a plain JVM with a fake process and a fake memory provider. */
public class G7GuestRamTest {
    static int fails;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fails++; }
    static G7GuestRam.MemProvider fake(final long total, final long avail) { return new G7GuestRam.MemProvider() { @Override public long totalMib() { return total; } @Override public long availMib() { return avail; } }; }
    static int count(String s, String sub) { int n = 0, i = 0; while ((i = s.indexOf(sub, i)) >= 0) { n++; i += sub.length(); } return n; }

    public static void main(String[] x) throws Exception {
        // constants and validation
        check("default is 2048 and the old constant equals it", G7GuestRam.DEFAULT_MB == 2048 && G7CloneBoot.RAM_MB == 2048);
        check("choices are exactly 2048, 3072, 4096 (the runner's own limit is 4096)", Arrays.equals(G7GuestRam.CHOICES, new int[]{2048, 3072, 4096}) && G7GuestRam.RUNNER_MAX_MB == 4096);
        for (int ok : new int[]{2048, 3072, 4096}) check("valid " + ok, G7GuestRam.validMb(ok));
        for (int bad : new int[]{-1, 0, 1, 512, 1024, 2047, 2049, 2560, 3071, 4095, 4097, 6144, 8192, 100000, Integer.MAX_VALUE}) check("invalid " + bad + " rejected", !G7GuestRam.validMb(bad));
        check("indexOf maps the three values and falls back to the default entry", G7GuestRam.indexOf(2048) == 0 && G7GuestRam.indexOf(3072) == 1 && G7GuestRam.indexOf(4096) == 2 && G7GuestRam.indexOf(1234) == 0);
        check("runner args: each value gives --ram-mb N, an invalid value gives the default (never a bad number)",
                String.join(" ", G7GuestRam.runnerArgs(2048)).equals("--ram-mb 2048") && String.join(" ", G7GuestRam.runnerArgs(3072)).equals("--ram-mb 3072") && String.join(" ", G7GuestRam.runnerArgs(4096)).equals("--ram-mb 4096")
                && String.join(" ", G7GuestRam.runnerArgs(5000)).equals("--ram-mb 2048") && String.join(" ", G7GuestRam.runnerArgs(0)).equals("--ram-mb 2048"));
        check("keys: clone names and the original are valid; paths, empty and null are not", G7GuestRam.validKey("clone-001") && G7GuestRam.validKey("cow-002") && G7GuestRam.validKey(G7GuestRam.KEY_ORIGINAL) && !G7GuestRam.validKey("../x") && !G7GuestRam.validKey("a=b") && !G7GuestRam.validKey("") && !G7GuestRam.validKey(null) && !G7GuestRam.validKey("a\nb"));

        // low-memory refusal (fake provider)
        check("2048 is never checked: even a provider that knows nothing or has no memory left accepts it", G7GuestRam.refusal(2048, 256, true, fake(-1, -1)) == null && G7GuestRam.refusal(2048, 768, false, fake(100, 1)) == null && G7GuestRam.refusal(2048, 256, false, null) == null);
        check("3072 accepted on an 8 GB class phone with room", G7GuestRam.refusal(3072, 256, false, fake(7500, 5000)) == null);
        check("3072 refused when the total memory is below the limit", G7GuestRam.refusal(3072, 256, false, fake(5800, 5000)) != null);
        check("3072 refused when too little is available now (RAM + JIT + reserve)", G7GuestRam.refusal(3072, 256, false, fake(7500, 3072 + 256 + 1023)) != null && G7GuestRam.refusal(3072, 256, false, fake(7500, 3072 + 256 + 1024)) == null);
        check("a bigger JIT region raises the need", G7GuestRam.refusal(3072, 768, false, fake(7500, 3072 + 256 + 1024)) != null && G7GuestRam.refusal(3072, 768, false, fake(7500, 3072 + 768 + 1024)) == null);
        check("Turnip needs its extra reserve", G7GuestRam.refusal(3072, 256, true, fake(7500, 3072 + 256 + 1024)) != null && G7GuestRam.refusal(3072, 256, true, fake(7500, 3072 + 256 + 1024 + 256)) == null);
        check("4096 refused on an 8 GB class phone, accepted on a 12 GB class phone with room", G7GuestRam.refusal(4096, 256, false, fake(7500, 6000)) != null && G7GuestRam.refusal(4096, 256, false, fake(11000, 4096 + 256 + 1024)) == null);
        check("4096 refused on a 12 GB phone that has little free memory", G7GuestRam.refusal(4096, 256, false, fake(11000, 3000)) != null);
        check("unknown memory refuses 3072 and 4096 (never guesses)", G7GuestRam.refusal(3072, 256, false, fake(-1, 9000)) != null && G7GuestRam.refusal(4096, 256, false, fake(11000, -1)) != null && G7GuestRam.refusal(4096, 256, false, null) != null);
        check("a provider that throws counts as unknown", G7GuestRam.refusal(3072, 256, false, new G7GuestRam.MemProvider() { public long totalMib() { throw new IllegalStateException(); } public long availMib() { return 9000; } }) != null);
        check("an invalid size is refused with its number in the text", G7GuestRam.refusal(5000, 256, false, fake(20000, 20000)) != null && G7GuestRam.refusal(5000, 256, false, fake(20000, 20000)).contains("5000"));
        check("the refusal says what to do (2048 MiB)", G7GuestRam.refusal(4096, 256, false, fake(7500, 6000)).contains("2048"));
        check("describe: shows device memory and whether the size is possible", G7GuestRam.describe(3072, 256, false, fake(7500, 5000)).contains("7500") && G7GuestRam.describe(4096, 256, false, fake(7500, 5000)).contains("시작할 수 없음") && G7GuestRam.describe(3072, 256, false, fake(-1, -1)).contains("확인 못함"));

        // persistence per clone
        File priv = Files.createTempDirectory("gram").toFile();
        check("nothing stored: every VM gets 2048", G7GuestRam.load(priv, "clone-001") == 2048 && G7GuestRam.load(priv, G7GuestRam.KEY_ORIGINAL) == 2048 && G7GuestRam.load(null, "clone-001") == 2048 && G7GuestRam.load(priv, null) == 2048);
        check("save 3072 for clone-001 and 4096 for clone-002: each is read back for its own VM only", G7GuestRam.save(priv, "clone-001", 3072) && G7GuestRam.save(priv, "clone-002", 4096) && G7GuestRam.load(priv, "clone-001") == 3072 && G7GuestRam.load(priv, "clone-002") == 4096 && G7GuestRam.load(priv, "clone-003") == 2048);
        check("the original pair has its own entry", G7GuestRam.save(priv, G7GuestRam.KEY_ORIGINAL, 3072) && G7GuestRam.load(priv, G7GuestRam.KEY_ORIGINAL) == 3072 && G7GuestRam.load(priv, "clone-001") == 3072);
        check("changing one entry keeps the others", G7GuestRam.save(priv, "clone-001", 4096) && G7GuestRam.load(priv, "clone-001") == 4096 && G7GuestRam.load(priv, "clone-002") == 4096 && G7GuestRam.load(priv, G7GuestRam.KEY_ORIGINAL) == 3072);
        check("saving the default removes the entry (back to 2048), the others stay", G7GuestRam.save(priv, "clone-001", 2048) && G7GuestRam.load(priv, "clone-001") == 2048 && G7GuestRam.load(priv, "clone-002") == 4096);
        check("invalid save is refused and changes nothing", !G7GuestRam.save(priv, "clone-002", 5000) && !G7GuestRam.save(priv, "../evil", 3072) && !G7GuestRam.save(priv, null, 3072) && G7GuestRam.load(priv, "clone-002") == 4096);
        check("no temporary file is left behind", !new File(priv, G7GuestRam.FILE_NAME + ".tmp").exists());
        File store = new File(priv, G7GuestRam.FILE_NAME);
        Files.write(store.toPath(), "clone-001=3072\nclone-002=9999\nclone-003=abc\n../x=3072\nclone-004=4096 junk\nbroken\n=3072\nclone-005=04096\n".getBytes());
        check("a damaged file: valid lines are kept, invalid values and keys fall back to 2048", G7GuestRam.load(priv, "clone-001") == 3072 && G7GuestRam.load(priv, "clone-002") == 2048 && G7GuestRam.load(priv, "clone-003") == 2048 && G7GuestRam.load(priv, "clone-004") == 2048);
        Files.write(store.toPath(), new byte[5000]);
        check("a file over 4 KiB is ignored (all 2048)", G7GuestRam.load(priv, "clone-001") == 2048);
        Files.delete(store.toPath());
        Files.createDirectory(store.toPath());
        check("a directory in place of the file is ignored", G7GuestRam.load(priv, "clone-001") == 2048);
        Files.delete(store.toPath());

        // command line through the real start, fake process
        File lib = Files.createTempDirectory("lib").toFile(), ext = Files.createTempDirectory("ext").toFile(), files = Files.createTempDirectory("files").toFile();
        File pv = G7CloneTest.pair("in_progress");
        G7CloneBootTest.rom = new File(pv, "AVPBooter.vmapple2.bin"); Files.write(G7CloneBootTest.rom.toPath(), new byte[]{1, 2, 3});
        Files.write(new File(pv, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
        Files.write(new File(lib, G7CloneBoot.LIB_NAME).toPath(), new byte[]{1});
        G7Clone.Result cr = G7CloneTest.run(true, false, pv, 0, G7CloneTest.SCAN, 1L << 40, () -> false);
        File clone = cr.dir; check("setup: a verified clone exists", cr.ok && clone != null);
        java.util.function.IntSupplier none = () -> 0;
        String diskBefore = G7CloneTest.snapshot(pv);
        byte[] cloneDiskBefore = G7CloneTest.sha(new File(clone, "macos_disk.img")), cloneAuxBefore = G7CloneTest.sha(new File(clone, "macos_aux.img"));
        String stateBefore = new String(Files.readAllBytes(new File(clone, "clone_state.txt").toPath()), StandardCharsets.UTF_8);

        G7CloneBootTest.Fake f1 = new G7CloneBootTest.Fake("", 0, false);
        G7GuestRam.mem = fake(7500, 6000);
        G7CloneBoot.Start s0 = G7CloneBoot.startWith(G7CloneBootTest.sp(f1), G7CloneBootTest.ROMS, true, () -> false, lib, ext, pv, files, clone, true, none, 0, 0);
        String c0 = String.join(" ", G7CloneBootTest.lastCmd);
        check("default: nothing chosen gives --ram-mb 2048, once, and the earlier command line unchanged", s0.started && count(c0, "--ram-mb") == 1 && c0.contains("--ram-mb 2048 --cpus 2 --disk-vectored 0 --jit-mb 256 --usb-mode 0"));
        G7CloneBootTest.waitDone(s0.run);

        for (int mb : new int[]{3072, 4096}) {
            G7GuestRam.save(pv, clone.getName(), mb);
            G7GuestRam.mem = fake(11500, 9000);
            G7CloneBootTest.Fake f = new G7CloneBootTest.Fake("", 0, false);
            G7CloneBoot.Start s = G7CloneBoot.startWith(G7CloneBootTest.sp(f), G7CloneBootTest.ROMS, true, () -> false, lib, ext, pv, files, clone, true, none, 0, 0);
            String c = String.join(" ", G7CloneBootTest.lastCmd);
            check("chosen " + mb + ": command has --ram-mb " + mb + " exactly once and the rest unchanged (" + s.message + ")", s.started && count(c, "--ram-mb") == 1 && c.contains("--ram-mb " + mb + " --cpus 2 --disk-vectored 0 --jit-mb 256 --usb-mode 0"));
            if (s.run != null) G7CloneBootTest.waitDone(s.run);
        }

        // refusals at the real start: nothing is spawned, the text says why, the stored choice is kept
        int spawnedBefore = G7CloneBootTest.spawned;
        G7GuestRam.save(pv, clone.getName(), 4096);
        G7GuestRam.mem = fake(7500, 6000);
        G7CloneBoot.Start low = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, pv, files, clone, true, none, 0, 0);
        check("4096 on a device that cannot hold it: not started, nothing spawned, reason in the message", !low.started && low.run == null && G7CloneBootTest.spawned == spawnedBefore && low.message.contains("4096"));
        G7GuestRam.mem = fake(11500, 1500);
        G7CloneBoot.Start low2 = G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, pv, files, clone, true, none, 0, 0);
        check("4096 with too little free memory right now: not started, nothing spawned", !low2.started && G7CloneBootTest.spawned == spawnedBefore && low2.message.contains("4096"));
        G7GuestRam.mem = fake(-1, -1);
        check("memory unknown: not started", !G7CloneBoot.startWith(G7CloneBootTest.sp(new G7CloneBootTest.Fake("", 0, false)), G7CloneBootTest.ROMS, true, () -> false, lib, ext, pv, files, clone, true, none, 0, 0).started && G7CloneBootTest.spawned == spawnedBefore);
        check("the stored choice is not changed by a refusal", G7GuestRam.load(pv, clone.getName()) == 4096);
        G7GuestRam.save(pv, clone.getName(), 2048);
        G7GuestRam.mem = fake(-1, -1);
        G7CloneBootTest.Fake f2 = new G7CloneBootTest.Fake("", 0, false);
        G7CloneBoot.Start back = G7CloneBoot.startWith(G7CloneBootTest.sp(f2), G7CloneBootTest.ROMS, true, () -> false, lib, ext, pv, files, clone, true, none, 0, 0);
        check("back to 2048: starts even with unknown memory (no behaviour change for the default)", back.started && String.join(" ", G7CloneBootTest.lastCmd).contains("--ram-mb 2048 "));
        if (back.run != null) G7CloneBootTest.waitDone(back.run);

        // changing RAM never touches the disk files: the chosen value lives only in guest_ram_mb.txt
        check("the install pair, the clone's disk and AUX and its state marker are unchanged by choosing / changing RAM and by starting with it (the fake runner writes nothing)",
                diskBefore.equals(G7CloneTest.snapshot(pv)) && Arrays.equals(cloneDiskBefore, G7CloneTest.sha(new File(clone, "macos_disk.img"))) && Arrays.equals(cloneAuxBefore, G7CloneTest.sha(new File(clone, "macos_aux.img")))
                && stateBefore.equals(new String(Files.readAllBytes(new File(clone, "clone_state.txt").toPath()), StandardCharsets.UTF_8)));

        System.out.println(fails == 0 ? "G7GUESTRAM OK" : "G7GUESTRAM FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
