package dev.muns.hengeprobe;

import java.io.File;
import java.io.RandomAccessFile;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

/** Synthetic fixtures only. The diagnostic clone flow: V1 only on the copy, the source untouched, independence, refusals. */
public class G7DiagCloneTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }

    static File mkSource(Path dir, String name, byte[] aux, String bootArgs) throws Exception {
        File d = dir.resolve("clones").resolve(name).toFile(); d.mkdirs();
        Files.write(new File(d, "macos_aux.img").toPath(), aux);
        try (RandomAccessFile r = new RandomAccessFile(new File(d, "macos_disk.img"), "rw")) { r.setLength(1L << 30); r.seek(5L << 20); r.write("DISKDATA".getBytes()); r.seek((1L << 30) - 100); r.write("TAIL".getBytes()); }   // 1 GiB sparse
        Files.write(new File(d, "g7_state.txt").toPath(), "state\n".getBytes());
        return d;
    }
    /** a fake of the real copy code: a plain copy into the next clone folder */
    static G7DiagClone.Cloner copier(Path dir, boolean hardlink, boolean fail) {
        return src -> {
            if (fail) return new G7Clone.Result(false, "no space", null);
            File d = dir.resolve("clones").resolve("clone-002").toFile(); d.mkdirs();
            try {
                for (String m : G7DiagClone.MEMBERS) {
                    File s = new File(src, m); if (!s.exists()) continue;
                    if (hardlink && m.equals("macos_disk.img")) Files.createLink(new File(d, m).toPath(), s.toPath());
                    else Files.copy(s.toPath(), new File(d, m).toPath(), StandardCopyOption.REPLACE_EXISTING);
                }
            } catch (Exception e) { return new G7Clone.Result(false, e.toString(), null); }
            return new G7Clone.Result(true, "ok", d);
        };
    }
    static final G7DiagClone.Applier APPLY = copy -> { G7RecoveryExp.Outcome ro = G7RecoveryExp.applyToClone(copy, G7DiagClone.LEVEL_V1); return new G7DiagClone.Outcome(ro.ok, ro.message, copy, ro.lines); };
    static void rmrf(File f) { File[] k = f.listFiles(); if (k != null) for (File c : k) rmrf(c); f.delete(); }

    public static void main(String[] args) throws Exception {
        Path root = Files.createTempDirectory("diagclone");
        try {
            byte[] p5 = G7BootEnvCompareTest.part(5, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"boot-volume", "AAA:BBB:CCC"}}, true, false);
            byte[] p6 = G7BootEnvCompareTest.part(6, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"boot-volume", "AAA:BBB:CCC"}}, true, false);
            byte[] aux = G7BootEnvCompareTest.aux(p5, p6);

            // 1. normal flow
            Path t1 = Files.createDirectories(root.resolve("t1"));
            File src = mkSource(t1, "clone-001", aux, null);
            String fp0 = G7DiagClone.fingerprint(src);
            G7DiagClone.Outcome o = G7DiagClone.make(src, copier(t1, false, false), APPLY);
            check("flow ok: " + o.message, o.ok && o.dir != null && o.dir.getName().equals("clone-002"));
            check("copy has boot-args=-v serial=3", "-v serial=3".equals(G7RecoveryExpTest.val(Files.readAllBytes(new File(o.dir, "macos_aux.img").toPath()), "boot-args")));
            check("copy keeps boot-volume and auto-boot", "AAA:BBB:CCC".equals(G7RecoveryExpTest.val(Files.readAllBytes(new File(o.dir, "macos_aux.img").toPath()), "boot-volume")) && "true".equals(G7RecoveryExpTest.val(Files.readAllBytes(new File(o.dir, "macos_aux.img").toPath()), "auto-boot")));
            check("SOURCE untouched: fingerprint identical, aux has no boot-args", fp0.equals(G7DiagClone.fingerprint(src)) && G7RecoveryExpTest.val(Files.readAllBytes(new File(src, "macos_aux.img").toPath()), "boot-args") == null);
            check("copy and source are independent files", G7DiagClone.independence(src, o.dir) == null);
            check("copy disk bytes equal source disk bytes (only the AUX NVRAM differs)", Files.mismatch(new File(src, "macos_disk.img").toPath(), new File(o.dir, "macos_disk.img").toPath()) == -1);

            // 3. cloner failure: no copy, nothing changed
            Path t3 = Files.createDirectories(root.resolve("t3"));
            File s3 = mkSource(t3, "clone-001", aux, null); String f3 = G7DiagClone.fingerprint(s3);
            G7DiagClone.Outcome o3 = G7DiagClone.make(s3, copier(t3, false, true), APPLY);
            check("cloner failure reported, source unchanged", !o3.ok && o3.message.contains("no space") && f3.equals(G7DiagClone.fingerprint(s3)));

            // 4. a shared write area (hard link of the disk) is refused BEFORE any boot setting is written
            Path t4 = Files.createDirectories(root.resolve("t4"));
            File s4 = mkSource(t4, "clone-001", aux, null);
            G7DiagClone.Outcome o4 = G7DiagClone.make(s4, copier(t4, true, false), APPLY);
            check("hard-linked disk refused", !o4.ok && o4.message.contains("독립적이지 않아") && o4.message.contains("하드 링크"));
            check("refusal wrote no boot-args into the copy", G7RecoveryExpTest.val(Files.readAllBytes(new File(o4.dir, "macos_aux.img").toPath()), "boot-args") == null);

            // 5. same folder is refused
            check("same folder refused", G7DiagClone.independence(s4, s4) != null);

            // 6. existing different boot-args: never overwritten
            Path t6 = Files.createDirectories(root.resolve("t6"));
            File s6 = mkSource(t6, "clone-001", aux, null);
            File withArgs = t6.resolve("pre").toFile(); withArgs.mkdirs(); Files.write(new File(withArgs, "macos_aux.img").toPath(), aux);
            G7RecoveryExp.Outcome pre = G7RecoveryExp.applyToClone(withArgs, G7DiagClone.LEVEL_V1);   // gives "-v serial=3"; make it differ by editing through a second source below
            check("fixture: V1 applied to a scratch copy", pre.ok && "-v serial=3".equals(G7DiagClone.bootArgsOf(withArgs)));
            // a source whose NVRAM already carries the wanted value: copy keeps it, nothing rewritten, still ok
            Files.copy(new File(withArgs, "macos_aux.img").toPath(), new File(s6, "macos_aux.img").toPath(), StandardCopyOption.REPLACE_EXISTING);
            G7DiagClone.Outcome o6 = G7DiagClone.make(s6, copier(t6, false, false), APPLY);
            check("same boot-args already there: ok, not rewritten", o6.ok && o6.lines.toString().contains("다시 쓰지 않았습니다"));


            // 8. a DIFFERENT boot-args already in the source NVRAM: the copy keeps it, nothing is written, the flow says so, the source is unchanged
            {
                Path t8 = Files.createDirectories(root.resolve("t8"));
                byte[] q5 = G7BootEnvCompareTest.part(5, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"boot-args", "debug=0x144"}}, true, false);
                byte[] q6 = G7BootEnvCompareTest.part(6, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"boot-args", "debug=0x144"}}, true, false);
                byte[] auxA = G7BootEnvCompareTest.aux(q5, q6);
                File s8 = mkSource(t8, "clone-001", auxA, null); String f8 = G7DiagClone.fingerprint(s8);
                check("fixture: source carries boot-args=debug=0x144", "debug=0x144".equals(G7DiagClone.bootArgsOf(s8)));
                G7DiagClone.Outcome o8 = G7DiagClone.make(s8, copier(t8, false, false), APPLY);
                check("different existing boot-args: refused, reason says not overwritten", !o8.ok && o8.message.contains("덮어쓰지 않았습니다"));
                check("the copy still has the ORIGINAL boot-args (nothing written)", o8.dir != null && "debug=0x144".equals(G7DiagClone.bootArgsOf(o8.dir)));
                check("source unchanged after the refusal", f8.equals(G7DiagClone.fingerprint(s8)));
            }

            // 7. fingerprint tripwires
            String base = G7DiagClone.fingerprint(s6);
            try (RandomAccessFile r = new RandomAccessFile(new File(s6, "macos_aux.img"), "rw")) { r.seek(100); r.write(0x5a); }
            check("aux byte change is seen", !base.equals(G7DiagClone.fingerprint(s6)));
            String base2 = G7DiagClone.fingerprint(s6);
            try (RandomAccessFile r = new RandomAccessFile(new File(s6, "macos_disk.img"), "rw")) { r.seek((1L << 30) - 100); r.write("XXXX".getBytes()); }
            check("disk tail change is seen (sampled)", !base2.equals(G7DiagClone.fingerprint(s6)));
            long t0 = System.nanoTime(); G7DiagClone.fingerprint(s6); long ms = (System.nanoTime() - t0) / 1000000;
            check("fingerprint of a 1 GiB sparse disk is a sample, not a full read (" + ms + " ms)", ms < 3000);
        } finally { rmrf(root.toFile()); }
        System.out.println(failed == 0 ? "ALL PASS" : failed + " FAILED");
        System.exit(failed == 0 ? 0 : 1);
    }
}
