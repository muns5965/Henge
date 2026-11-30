package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.List;

/** Synthetic fixtures only (builders from G7BootEnvCompareTest): the NVRAM variable editor (copy only), the boot-mode guard and the Recovery-candidate list. Never touches a real clone. */
public class G7NvramWriteTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static final int HIDDEN = 16384; static final int GUEST = 0xA00000;
    static byte[] b(String s) { return s.getBytes(StandardCharsets.ISO_8859_1); }
    static byte[] regionOf(byte[] aux) { return Arrays.copyOfRange(aux, HIDDEN + GUEST, HIDDEN + GUEST + 0x100000); }
    static String valueOf(G7BootEnvCompare.Part p, String sec, String name) {
        for (G7BootEnvCompare.Section s : p.sections) if (s.name.equals(sec)) for (G7BootEnvCompare.Entry e : s.entries) if (e.key().equals(name)) return new String(e.value, StandardCharsets.ISO_8859_1);
        return null;
    }

    public static void main(String[] args) throws Exception {
        Path dir = Files.createTempDirectory("nvwrite");
        try {
            byte[] p5 = G7BootEnvCompareTest.part(5, new String[][] {{"fixture-common-var", "c1"}}, new String[][] {{"auto-boot", "true"}, {"fixture-sys-a", "xyz"}}, true, false);
            byte[] p6 = G7BootEnvCompareTest.part(6, new String[][] {{"fixture-common-var", "c2"}}, new String[][] {{"auto-boot", "false"}, {"fixture-esc", "aÿ\u0083b"}, {"fixture-sys-a", "xyz"}}, true, false);
            byte[] two = G7BootEnvCompareTest.aux(p5, p6), one = G7BootEnvCompareTest.aux(p6, null);
            File src = dir.resolve("aux2.img").toFile(); Files.write(src.toPath(), two);
            String sha0 = G7BootEnvCompareTest.sha(two);

            // replace an existing variable (two partitions: bank flip onto the generation-5 slot)
            G7NvramWrite.Result r = G7NvramWrite.edit(regionOf(two), "system", "auto-boot", b("true"));
            List<G7BootEnvCompare.Part> ps = G7BootEnvCompare.findPartitions(r.region);
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(ps);
            check("two partitions: bank flip to the other slot (0x0), generation 7, both valid, Adler ok", !r.inPlace && r.fromOffset == 0x10000 && r.toOffset == 0 && r.generation == 7 && ps.size() == 2 && ps.get(0).ok && ps.get(1).ok && act != null && act.offset == 0 && act.generation == 7 && act.adlerOk);
            check("the replaced variable has the new value", "true".equals(valueOf(act, "system", "auto-boot")));
            check("other variables preserved (common, escape entry, sys-a)", "c2".equals(valueOf(act, "common", "fixture-common-var")) && "xyz".equals(valueOf(act, "system", "fixture-sys-a")) && "aÿÿÿb".equals(valueOf(act, "system", "fixture-esc")));
            check("old active partition untouched (still generation 6, bytes equal)", Arrays.equals(Arrays.copyOfRange(r.region, 0x10000, 0x10000 + p6.length), p6));
            check("entry order and section sizes kept", act.sections.get(1).bytes == 0x800 && act.sections.get(1).entries.get(0).key().equals("auto-boot") && act.sections.get(1).entries.get(2).key().equals("fixture-sys-a"));

            // add a new variable, in place (single partition)
            G7NvramWrite.Result r1 = G7NvramWrite.edit(regionOf(one), "system", "new-var", b("v1"));
            G7BootEnvCompare.Part a1 = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(r1.region));
            check("single partition: written in place, generation 7, new variable appended, others kept", r1.inPlace && r1.toOffset == 0 && a1 != null && a1.generation == 7 && a1.adlerOk && "v1".equals(valueOf(a1, "system", "new-var")) && "false".equals(valueOf(a1, "system", "auto-boot")) && a1.sections.get(1).entries.size() == 4);
            // delete
            G7NvramWrite.Result rd = G7NvramWrite.edit(regionOf(one), "system", "fixture-sys-a", null);
            G7BootEnvCompare.Part ad = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(rd.region));
            check("delete removes only that variable", ad != null && ad.adlerOk && valueOf(ad, "system", "fixture-sys-a") == null && "false".equals(valueOf(ad, "system", "auto-boot")) && ad.sections.get(1).entries.size() == 2);
            // escape of 0x00 and 0xFF runs, round trip
            byte[] val = {1, 0, 0, 0, (byte) 0xff, (byte) 0xff, 2};
            G7NvramWrite.Result re = G7NvramWrite.edit(regionOf(one), "common", "bin", val);
            G7BootEnvCompare.Part ae = G7BootEnvCompare.active(G7BootEnvCompare.findPartitions(re.region));
            byte[] got = null; for (G7BootEnvCompare.Entry e : ae.sections.get(0).entries) if (e.key().equals("bin")) got = e.value;
            check("binary value escaped and read back identically (zero run, 0xFF run)", got != null && Arrays.equals(got, val) && ae.adlerOk);
            // refusals
            boolean full = false; try { byte[] fat = new byte[3000]; Arrays.fill(fat, (byte) 0x78); G7NvramWrite.edit(regionOf(one), "system", "big", fat); } catch (java.io.IOException e) { full = e.getMessage().contains("is full"); }
            check("a value that does not fit its section is refused", full);
            boolean nf = false; try { G7NvramWrite.edit(regionOf(one), "system", "absent", null); } catch (java.io.IOException e) { nf = e.getMessage().contains("not found"); }
            boolean bs = false; try { G7NvramWrite.edit(regionOf(one), "other", "x", b("1")); } catch (java.io.IOException e) { bs = true; }
            boolean bn = false; try { G7NvramWrite.edit(regionOf(one), "system", "a=b", b("1")); } catch (java.io.IOException e) { bn = true; }
            check("delete of an absent variable, unknown section and a name with '=' are refused", nf && bs && bn);
            boolean nov = false; try { G7NvramWrite.edit(new byte[0x100000], "system", "x", b("1")); } catch (java.io.IOException e) { nov = e.getMessage().contains("no valid"); }
            byte[] bigr = new byte[0x100000]; byte[] bq = G7BootEnvCompareTest.part(3, new String[0][], new String[][] {{"be-var", "1"}}, false, false); System.arraycopy(bq, 0, bigr, 0, bq.length);
            boolean be = false; try { G7NvramWrite.edit(bigr, "system", "x", b("1")); } catch (java.io.IOException e) { be = e.getMessage().contains("big-endian"); }
            check("no valid partition and a big-endian-only partition are refused", nov && be);

            // file level: a copy only
            File out = dir.resolve("out.img").toFile();
            G7NvramWrite.Result rf = G7NvramWrite.writeCopy(src, out, "system", "auto-boot", b("true"));
            byte[] outb = Files.readAllBytes(out.toPath());
            check("copy written: same length, only the NVRAM region differs, source unchanged", outb.length == two.length && Arrays.equals(Arrays.copyOfRange(outb, 0, HIDDEN + GUEST), Arrays.copyOfRange(two, 0, HIDDEN + GUEST)) && Arrays.equals(Arrays.copyOfRange(outb, HIDDEN + GUEST + 0x100000, outb.length), Arrays.copyOfRange(two, HIDDEN + GUEST + 0x100000, two.length)) && G7BootEnvCompareTest.sha(Files.readAllBytes(src.toPath())).equals(sha0) && rf.generation == 7);
            boolean ex = false; try { G7NvramWrite.writeCopy(src, out, "system", "x", b("1")); } catch (java.io.IOException e) { ex = e.getMessage().contains("exists"); }
            boolean same = false; try { G7NvramWrite.writeCopy(src, src, "system", "x", b("1")); } catch (java.io.IOException e) { same = true; }
            check("an existing output (and the source itself) is never overwritten", ex && same && G7BootEnvCompareTest.sha(Files.readAllBytes(src.toPath())).equals(sha0));
            File lnk = dir.resolve("lnk.img").toFile(); Files.createSymbolicLink(lnk.toPath(), src.toPath());
            boolean sl = false; try { G7NvramWrite.writeCopy(lnk, dir.resolve("o2.img").toFile(), "system", "x", b("1")); } catch (java.io.IOException e) { sl = true; }
            check("a symlinked source is refused", sl && !dir.resolve("o2.img").toFile().exists());

            // Recovery candidates between the original and the edited copy (two fake clones)
            Path cl = Files.createDirectories(dir.resolve("clones")); Path c1 = Files.createDirectory(cl.resolve("clone-001")), c2 = Files.createDirectory(cl.resolve("clone-002"));
            Files.write(c1.resolve("macos_aux.img"), two); Files.write(c2.resolve("macos_aux.img"), outb);
            List<String> cand = G7BootEnvCompare.bootDiffCandidates(G7BootEnvCompare.describe(c1.toFile()), G7BootEnvCompare.describe(c2.toFile()));
            check("candidates: the changed variable listed with the public-name hint, nothing else", cand.size() == 1 && cand.get(0).startsWith("system/auto-boot | 값이 다름 | ") && cand.get(0).contains("미확인"));
            Files.write(c2.resolve("macos_aux.img"), two);
            check("identical NVRAM: no candidates", G7BootEnvCompare.bootDiffCandidates(G7BootEnvCompare.describe(c1.toFile()), G7BootEnvCompare.describe(c2.toFile())).isEmpty());
            String rep = G7BootEnvCompare.report(dir.toFile(), "clone-001", "clone-002", null, null, false);
            check("report has the candidate section", rep.contains("[Recovery 선택 후보") && rep.contains("차이 나는 변수가 없습니다"));
            check("report names the exact log lines the next device run must capture (nvram capture option)", rep.contains("NVRAM 변수 이름·길이 캡처") && rep.contains("chrp W|R var section=") && rep.contains("chrp-summary") && rep.contains("boot_args tail"));

            // boot mode
            check("boot mode: only NORMAL is confirmed", G7BootMode.confirmed(G7BootMode.NORMAL) && !G7BootMode.confirmed(G7BootMode.RECOVERY) && !G7BootMode.confirmed(G7BootMode.AUTO) && !G7BootMode.confirmed(7) && G7BootMode.LABELS.length == 3);
            check("NORMAL allowed everywhere, RECOVERY/AUTO/unknown refused with a reason", G7BootMode.refuse(0, true, null, dir.toFile(), dir.toFile()) == null && G7BootMode.refuse(1, false, c1.toFile(), dir.toFile(), dir.toFile()).contains("확인된 변수") && G7BootMode.refuse(2, false, c1.toFile(), dir.toFile(), dir.toFile()) != null && G7BootMode.refuse(9, false, c1.toFile(), dir.toFile(), dir.toFile()).contains("알 수 없는"));
            // the guards a future confirmed mode would use (test-only confirmed table)
            boolean[] yes = {true, true, true};
            File files = Files.createDirectory(dir.resolve("files")).toFile();
            // BootModeProvider plans
            G7BootModePlan.Plan pn = G7BootModePlan.plan("normal", null, null), pr = G7BootModePlan.plan("recovery", null, null), pa = G7BootModePlan.plan("auto", null, null);
            check("plan normal = no-op, recovery/auto = UNSUPPORTED with the missing datum named, no steps", !pn.unsupported() && pn.steps.isEmpty() && pr.unsupported() && pr.steps.isEmpty() && pa.unsupported() && pa.steps.isEmpty() && pr.render().contains("missing datum: NVRAM variable") && pa.render().contains("missing datum: rule that decides"));
            G7BootModePlan.Plan pc = G7BootModePlan.plan("recovery", "intel-recovery-boot-mode", null);
            check("plan candidate = EXPERIMENTAL-UNCONFIRMED with one set step, never printing the value", pc.status.equals("EXPERIMENTAL-UNCONFIRMED") && pc.steps.size() == 1 && pc.steps.get(0).name.equals("recovery-boot-mode") && !pc.render().contains("unused") && pc.render().contains("launcher still REFUSES"));
            boolean e1 = false, e2 = false, e3 = false, e4 = false;
            try { G7BootModePlan.plan("recovery", "boot-volume", null); } catch (IllegalArgumentException e) { e1 = true; }
            try { G7BootModePlan.plan("auto", "autoboot-off", null); } catch (IllegalArgumentException e) { e2 = true; }
            try { G7BootModePlan.plan("normal", "x", null); } catch (IllegalArgumentException e) { e3 = true; }
            try { G7BootModePlan.plan("bogus", null, null); } catch (IllegalArgumentException e) { e4 = true; }
            check("plan: boot-volume needs a value, auto/normal take no candidate, unknown mode rejected", e1 && e2 && e3 && e4);
            check("refused RECOVERY/AUTO message names the missing datum; the launcher flags stay unconfirmed", G7BootMode.refuse(1, false, c1.toFile(), dir.toFile(), dir.toFile()).contains("없는 자료: NVRAM variable") && G7BootMode.refuse(2, false, c1.toFile(), dir.toFile(), dir.toFile()).contains("없는 자료: rule that decides") && !G7BootMode.confirmed(1) && !G7BootMode.confirmed(2));
            byte[] dr = regionOf(two); G7NvramWrite.Result dres = G7NvramWrite.edit(dr, "system", "auto-boot", b("true"));
            java.util.List<String> dl = G7NvramWrite.diffLines(dr, dres.region, 0xA00000L);
            check("byte diff: header + generation/Adler range and section bytes listed, only differing bytes counted", dl.get(0).startsWith("byte diff (3 range(s), ") && dl.get(1).contains("[0xa00010]") && dl.size() == 4);
            check("byte diff of identical regions is empty", G7NvramWrite.diffLines(dr, dr.clone(), 0xA00000L).size() == 1);
            check("confirmed mode, original direct boot refused", G7BootMode.refuse(1, true, null, dir.toFile(), files, yes).contains("원본"));
            check("confirmed mode, clone without origin record refused", G7BootMode.refuse(1, false, c1.toFile(), dir.toFile(), files, yes).contains("출처 기록"));
            Files.write(dir.resolve("clone_origins.txt"), "clone-001 from=install-pair source_state=done t=1\n".getBytes());
            check("confirmed mode, new clone with origin and no boot log allowed", G7BootMode.refuse(1, false, c1.toFile(), dir.toFile(), files, yes) == null);
            Files.write(files.toPath().resolve("g7_cboot_1795000000000.txt"), "g7 clones/clone-001 verified\n".getBytes());
            check("confirmed mode, clone with a boot log refused (not new)", G7BootMode.refuse(1, false, c1.toFile(), dir.toFile(), files, yes).contains("부팅"));
        } finally {
            Files.walk(dir).sorted(java.util.Comparator.reverseOrder()).forEach(p -> { p.toFile().setWritable(true); p.toFile().delete(); });
        }
        System.out.println(failed == 0 ? "G7NVRAMWRITE OK" : "G7NVRAMWRITE FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }
}
