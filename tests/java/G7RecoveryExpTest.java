package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

/** Synthetic fixtures only: the Recovery selection EXPERIMENT (levels R0..R5 and V1 (boot-args)) on a fake COW clone + base. Never a real clone. */
public class G7RecoveryExpTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static String val(byte[] aux, String name) {
        byte[] region = G7NvramWriteTest.regionOf(aux);
        G7BootEnvCompare.Part a = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(region));
        for (G7BootEnvCompare.Section s : a.sections) for (G7BootEnvCompare.Entry e : s.entries) if (e.key().equals(name)) return new String(e.value, StandardCharsets.ISO_8859_1);
        return null;
    }
    static File[] pair(Path dir, String tag, byte[] aux) throws Exception {
        File b = dir.resolve(tag + "-base").toFile(), c = dir.resolve(tag + "-clone").toFile(); b.mkdirs(); c.mkdirs();
        Files.write(new File(b, "macos_aux.img").toPath(), aux); Files.write(new File(c, "macos_aux.img").toPath(), aux);
        return new File[] {b, c};
    }
    public static void main(String[] args) throws Exception {
        Path dir = Files.createTempDirectory("recexp");
        try {
            // 004-like: boot-volume present, no boot-command / recovery-boot-mode; two banks (gen 5 and 6)
            byte[] p5 = G7BootEnvCompareTest.part(5, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"boot-volume", "AAA:BBB:CCC"}}, true, false);
            byte[] p6 = G7BootEnvCompareTest.part(6, new String[][] {{"fixture-common-var", "c2"}}, new String[][] {{"auto-boot", "true"}, {"boot-volume", "AAA:BBB:CCC"}, {"boop-storage-nonces", "keepme"}}, true, false);
            byte[] aux = G7BootEnvCompareTest.aux(p5, p6);
            String sha0 = G7BootEnvCompareTest.sha(aux);

            check("levels: 7 labels, ops count 0/1/1/2/3/4", G7RecoveryExp.LEVELS.length == 7 && G7RecoveryExp.ops(0).length == 0 && G7RecoveryExp.ops(1).length == 1 && G7RecoveryExp.ops(2).length == 1 && G7RecoveryExp.ops(3).length == 2 && G7RecoveryExp.ops(4).length == 3 && G7RecoveryExp.ops(5).length == 4 && G7RecoveryExp.ops(6).length == 1 && G7RecoveryExp.ops(6)[0][1].equals("boot-args") && G7RecoveryExp.ops(6)[0][2].equals("-v serial=3"));
            { byte[] reg = java.util.Arrays.copyOf(aux, aux.length); G7RecoveryExp.Plan v1 = G7RecoveryExp.plan(reg, 6); check("V1 plans one set of boot-args and no boot-command/recovery variable", v1.names.length == 1 && v1.names[0].equals("boot-args") && new String(v1.values[0]).equals("-v serial=3")); }
            check("R2 does not contain boot-command", G7RecoveryExp.ops(2)[0][1].equals("recovery-boot-mode"));

            // R0: baseline changes nothing
            File[] f0 = pair(dir, "r0", aux);
            G7RecoveryExp.Outcome o0 = G7RecoveryExp.apply(f0[1], f0[0], 0);
            check("R0 ok, AUX bytes unchanged", o0.ok && G7BootEnvCompareTest.sha(Files.readAllBytes(new File(f0[1], "macos_aux.img").toPath())).equals(sha0));

            // R1: boot-command=recover added next to auto-boot; everything else kept; base untouched
            File[] f1 = pair(dir, "r1", aux);
            G7RecoveryExp.Outcome o1 = G7RecoveryExp.apply(f1[1], f1[0], 1);
            byte[] a1 = Files.readAllBytes(new File(f1[1], "macos_aux.img").toPath());
            check("R1 ok; boot-command=recover; boot-volume and boop-storage-nonces kept", o1.ok && "recover".equals(val(a1, "boot-command")) && "AAA:BBB:CCC".equals(val(a1, "boot-volume")) && "keepme".equals(val(a1, "boop-storage-nonces")) && "true".equals(val(a1, "auto-boot")));
            check("R1: base AUX untouched", G7BootEnvCompareTest.sha(Files.readAllBytes(new File(f1[0], "macos_aux.img").toPath())).equals(sha0));
            G7BootEnvCompare.Part act1 = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(G7NvramWriteTest.regionOf(a1)));
            check("R1: generation 7, Adler ok, written to the other bank", act1.generation == 7 && act1.adlerOk && o1.lines.toString().contains("written: generation 6 -> 7"));
            check("R1: new variable went to the section that holds auto-boot", o1.lines.toString().contains("set system/boot-command"));
            check("R1: only the NVRAM region changed", Arrays.equals(Arrays.copyOfRange(a1, 0, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST), Arrays.copyOfRange(aux, 0, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST))
                && Arrays.equals(Arrays.copyOfRange(a1, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST + 0x100000, a1.length), Arrays.copyOfRange(aux, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST + 0x100000, aux.length)));

            // a second apply on the same clone is refused: the start state is no longer the base's
            G7RecoveryExp.Outcome again = G7RecoveryExp.apply(f1[1], f1[0], 3);
            check("second apply refused (AUX differs from base: reset first)", !again.ok && again.message.contains("초기화"));

            // repeatable both ways: after the AUX diverged from the base (a first apply, as after any boot), the explicit apply still works, clear works, and Recovery can be set again
            {
                G7RecoveryExp.Outcome clr = G7RecoveryExp.clear(f1[1]);
                byte[] ac = Files.readAllBytes(new File(f1[1], "macos_aux.img").toPath());
                check("normal after Recovery: boot-command and recovery-boot-mode gone, others kept", clr.ok && val(ac, "boot-command") == null && val(ac, "recovery-boot-mode") == null && "AAA:BBB:CCC".equals(val(ac, "boot-volume")));
                check("hasRecoverySettings false after clear", !G7RecoveryExp.hasRecoverySettings(f1[1]));
                G7RecoveryExp.Outcome re = G7RecoveryExp.applyToClone(f1[1], 3);
                byte[] ar = Files.readAllBytes(new File(f1[1], "macos_aux.img").toPath());
                check("Recovery again after normal (AUX differs from base): R3 variables set again, boot-volume kept", re.ok && "recover".equals(val(ar, "boot-command")) && "iboot".equals(val(ar, "recovery-boot-mode")) && "AAA:BBB:CCC".equals(val(ar, "boot-volume")) && G7RecoveryExp.hasRecoverySettings(f1[1]));
                check("base AUX still untouched after the repeated transitions", G7BootEnvCompareTest.sha(Files.readAllBytes(new File(f1[0], "macos_aux.img").toPath())).equals(sha0));
                byte[] ar2 = Arrays.copyOfRange(ar, 0, ar.length);
                check("repeat: normal -> Recovery -> normal -> Recovery all ok, 3 more generations", G7RecoveryExp.clear(f1[1]).ok && G7RecoveryExp.applyToClone(f1[1], 3).ok && G7RecoveryExp.alreadyApplied(f1[1], 3) && val(Files.readAllBytes(new File(f1[1], "macos_aux.img").toPath()), "boot-command") != null);
                check("applyToClone only edits the NVRAM region (rest of the AUX identical)", Arrays.equals(Arrays.copyOfRange(ar2, 0, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST), Arrays.copyOfRange(Files.readAllBytes(new File(f1[1], "macos_aux.img").toPath()), 0, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST)));
                check("applyToClone refuses a missing AUX, a bad level and an invalid NVRAM", !G7RecoveryExp.applyToClone(new File(dir.toFile(), "nowhere"), 3).ok && !G7RecoveryExp.applyToClone(f1[1], 99).ok && !G7RecoveryExp.applyToClone(pair(dir, "bad2", new byte[0x20000])[1], 3).ok);
            }

            // R5: all four, boot-volume removed, failure reason added
            File[] f5 = pair(dir, "r5", aux);
            G7RecoveryExp.Outcome o5 = G7RecoveryExp.apply(f5[1], f5[0], 5);
            byte[] a5 = Files.readAllBytes(new File(f5[1], "macos_aux.img").toPath());
            check("R5: recover + iboot + failure reason set, boot-volume gone, nonces kept", o5.ok && "recover".equals(val(a5, "boot-command")) && "iboot".equals(val(a5, "recovery-boot-mode")) && "0x65".equals(val(a5, "iboot-failure-reason")) && val(a5, "boot-volume") == null && "keepme".equals(val(a5, "boop-storage-nonces")));

            // R4 on an NVRAM without boot-volume: the deletion is skipped and said so
            byte[] q = G7BootEnvCompareTest.part(6, new String[][] {{"fixture-common-var", "c2"}}, new String[][] {{"auto-boot", "true"}}, true, false);
            byte[] auxNo = G7BootEnvCompareTest.aux(q, null);
            File[] f4 = pair(dir, "r4", auxNo);
            G7RecoveryExp.Outcome o4 = G7RecoveryExp.apply(f4[1], f4[0], 4);
            check("R4 without boot-volume: ok, deletion skipped and reported", o4.ok && o4.lines.toString().contains("skip del boot-volume"));

            // refusals
            File[] fs = pair(dir, "same", aux);
            check("same AUX file for clone and base refused", !G7RecoveryExp.apply(fs[0], fs[0], 1).ok);
            File[] fe = pair(dir, "bad", new byte[0x20000]);
            check("AUX without NVRAM refused, file untouched", !G7RecoveryExp.apply(fe[1], fe[0], 1).ok && new File(fe[1], "macos_aux.img").length() == 0x20000);
            check("level out of range refused", !G7RecoveryExp.apply(f0[1], f0[0], 9).ok);
            File[] fm = pair(dir, "miss", aux); new File(fm[0], "macos_aux.img").delete();
            check("base AUX missing refused", !G7RecoveryExp.apply(fm[1], fm[0], 1).ok);
            // backup -> R3 -> restore: the AUX goes back byte for byte; bad backups are refused
            File[] fb = pair(dir, "bk", aux); File files = dir.resolve("files").toFile(); files.mkdirs(); String[] err = {""};
            File bak = G7RecoveryExp.backupRegion(fb[1], files, err);
            check("backup written (1 MiB region only) and found as the newest", bak != null && bak.length() == 0x100000 && bak.equals(G7RecoveryExp.newestBackup(fb[1], files)));
            G7RecoveryExp.Outcome o3 = G7RecoveryExp.apply(fb[1], fb[0], 3);
            byte[] a3 = Files.readAllBytes(new File(fb[1], "macos_aux.img").toPath());
            check("R3 after the backup: boot-command=recover and recovery-boot-mode=iboot, boot-volume kept", o3.ok && "recover".equals(val(a3, "boot-command")) && "iboot".equals(val(a3, "recovery-boot-mode")) && "AAA:BBB:CCC".equals(val(a3, "boot-volume")));
            check("already-applied: R3 is recognised on the edited clone; R1, R2 too (R3 contains them); R4 (needs boot-volume removed) and R0 are not", G7RecoveryExp.alreadyApplied(fb[1], 3) && G7RecoveryExp.alreadyApplied(fb[1], 1) && G7RecoveryExp.alreadyApplied(fb[1], 2) && !G7RecoveryExp.alreadyApplied(fb[1], 4) && !G7RecoveryExp.alreadyApplied(fb[1], 0));
            check("already-applied: the untouched base is not, a missing/short AUX and a bad level are not", !G7RecoveryExp.alreadyApplied(fb[0], 3) && !G7RecoveryExp.alreadyApplied(new File(dir.toFile(), "nowhere"), 3) && !G7RecoveryExp.alreadyApplied(fb[1], 9));
            G7RecoveryExp.Outcome rs = G7RecoveryExp.restoreRegion(fb[1], bak);
            check("restore puts the AUX back byte for byte", rs.ok && G7BootEnvCompareTest.sha(Files.readAllBytes(new File(fb[1], "macos_aux.img").toPath())).equals(sha0));
            check("already-applied: false again after the restore", !G7RecoveryExp.alreadyApplied(fb[1], 3));
            File junk = new File(files, "junk.bin"); Files.write(junk.toPath(), new byte[0x100000]);
            byte[] keep = Files.readAllBytes(new File(fb[1], "macos_aux.img").toPath());
            check("a backup without a valid NVRAM partition is refused, AUX untouched", !G7RecoveryExp.restoreRegion(fb[1], junk).ok && Arrays.equals(keep, Files.readAllBytes(new File(fb[1], "macos_aux.img").toPath())));
            File shortf = new File(files, "short.bin"); Files.write(shortf.toPath(), new byte[100]);
            check("a backup of the wrong size is refused", !G7RecoveryExp.restoreRegion(fb[1], shortf).ok && !G7RecoveryExp.restoreRegion(fb[1], null).ok);
            String[] err2 = {""}; File fsmall = dir.resolve("small").toFile(); fsmall.mkdirs(); Files.write(new File(fsmall, "macos_aux.img").toPath(), new byte[0x20000]);
            check("backup of an AUX that is too short fails with a reason", G7RecoveryExp.backupRegion(fsmall, files, err2) == null && !err2[0].isEmpty());
            // clear: remove the Recovery settings on the same clone; other variables and the disk stay
            File[] fc = pair(dir, "clr", aux);
            check("clear: untouched 004-like NVRAM has no Recovery setting; clear is a no-op", !G7RecoveryExp.hasRecoverySettings(fc[1]) && G7RecoveryExp.clear(fc[1]).ok
                && G7BootEnvCompareTest.sha(Files.readAllBytes(new File(fc[1], "macos_aux.img").toPath())).equals(sha0));
            check("clear: R3 applied -> Recovery settings detected", G7RecoveryExp.apply(fc[1], fc[0], 3).ok && G7RecoveryExp.hasRecoverySettings(fc[1]));
            byte[] aR3 = Files.readAllBytes(new File(fc[1], "macos_aux.img").toPath());
            G7RecoveryExp.Outcome oc = G7RecoveryExp.clear(fc[1]);
            byte[] aC = Files.readAllBytes(new File(fc[1], "macos_aux.img").toPath());
            check("clear ok; boot-command and recovery-boot-mode gone; auto-boot, boot-volume, nonces kept", oc.ok && val(aC, "boot-command") == null && val(aC, "recovery-boot-mode") == null
                && "true".equals(val(aC, "auto-boot")) && "AAA:BBB:CCC".equals(val(aC, "boot-volume")) && "keepme".equals(val(aC, "boop-storage-nonces")));
            G7BootEnvCompare.Part actC = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(G7NvramWriteTest.regionOf(aC)));
            check("clear: generation +1 and Adler ok; Recovery no longer detected; only the NVRAM region changed", actC.generation == 8 && actC.adlerOk && !G7RecoveryExp.hasRecoverySettings(fc[1])
                && Arrays.equals(Arrays.copyOfRange(aC, 0, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST), Arrays.copyOfRange(aR3, 0, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST))
                && Arrays.equals(Arrays.copyOfRange(aC, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST + 0x100000, aC.length), Arrays.copyOfRange(aR3, G7NvramWriteTest.HIDDEN + G7NvramWriteTest.GUEST + 0x100000, aR3.length)));
            byte[] aC2 = Files.readAllBytes(new File(fc[1], "macos_aux.img").toPath());
            check("clear twice: second is a no-op (bytes unchanged)", G7RecoveryExp.clear(fc[1]).ok && Arrays.equals(aC2, Files.readAllBytes(new File(fc[1], "macos_aux.img").toPath())));
            File[] fc5 = pair(dir, "clr5", aux);
            check("clear after R5: Recovery vars gone, boot-volume still deleted (only the backup restore brings it back)", G7RecoveryExp.apply(fc5[1], fc5[0], 5).ok && G7RecoveryExp.clear(fc5[1]).ok
                && val(Files.readAllBytes(new File(fc5[1], "macos_aux.img").toPath()), "iboot-failure-reason") == null && val(Files.readAllBytes(new File(fc5[1], "macos_aux.img").toPath()), "boot-volume") == null);
            File[] fcb = pair(dir, "clrbad", new byte[0x20000]);
            check("clear refuses an AUX without NVRAM, file untouched; missing AUX refused", !G7RecoveryExp.clear(fcb[1]).ok && new File(fcb[1], "macos_aux.img").length() == 0x20000 && !G7RecoveryExp.hasRecoverySettings(fcb[1])
                && !G7RecoveryExp.clear(dir.resolve("nonexistent").toFile()).ok);
            File logf = new File(dir.toFile(), "clear.log"); G7RecoveryExp.logClear(logf, "clone-x", "bak.bin", oc);
            check("logClear writes a recovery-clear line", logf.length() > 0 && new String(Files.readAllBytes(logf.toPath())).contains("recovery-clear:"));
            // Agent G4: a clone that is the BASE of a COW clone must never get its NVRAM edited (Recovery prepare / clear), because the start would be refused afterwards anyway and the base must stay read-only
            File clones = dir.resolve("clones-g4").toFile(); clones.mkdirs();
            File baseC = new File(clones, "clone-004"), cowC = new File(clones, "clone-005"), plainC = new File(clones, "clone-006"); baseC.mkdirs(); cowC.mkdirs(); plainC.mkdirs();
            Files.write(new File(baseC, "macos_aux.img").toPath(), aux); Files.write(new File(cowC, "macos_aux.img").toPath(), aux); Files.write(new File(plainC, "macos_aux.img").toPath(), aux);
            Files.write(new File(cowC, "cow_state.txt").toPath(), "base=clone-004\n".getBytes());
            G7RecoveryExp.Outcome ob = G7RecoveryExp.applyToClone(baseC, 3), obc = G7RecoveryExp.clear(baseC);
            check("G4: applyToClone on a base clone with a COW dependent is refused, reason names the dependent and says nothing was written", !ob.ok && ob.message.contains("clone-005") && ob.message.contains("쓰지 않았습니다"));
            check("G4: clear on that base is refused too, AUX bytes unchanged", !obc.ok && G7BootEnvCompareTest.sha(Files.readAllBytes(new File(baseC, "macos_aux.img").toPath())).equals(sha0));
            check("G4: the COW clone itself and an unrelated clone are still allowed", G7RecoveryExp.applyToClone(cowC, 3).ok && G7RecoveryExp.applyToClone(plainC, 3).ok);
            // boot-mode refusal text: precise, still refuses, still logged by G7CloneBoot.start
            String rr = G7BootMode.refuse(G7BootMode.RECOVERY, false, plainC, dir.toFile(), dir.toFile());
            check("G4: runner --boot-mode recovery refusal says it is the runner flag, that the NVRAM route + normal start exists, and keeps the old datum text", rr != null && rr.contains("--boot-mode recovery") && rr.contains("NVRAM") && rr.contains("일반 부팅") && rr.contains("없는 자료: NVRAM variable") && rr.contains("확인된 변수"));
            check("G4: the refusal no longer claims it switched to a normal boot", rr != null && !rr.contains("일반 부팅으로 바꿔 시작하지 않았습니다"));
        } finally { /* temp only */ }
        System.out.println(failed == 0 ? "ALL PASS" : failed + " FAILED");
        System.exit(failed == 0 ? 0 : 1);
    }
}
