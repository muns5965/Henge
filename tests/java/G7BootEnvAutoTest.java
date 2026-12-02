package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.*;

/** G7BootEnvAuto: sorting the runner's before/after export lines, the diff, crash-in-phase handling, folder lookup by VM-log stamp. */
public class G7BootEnvAutoTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static String rd(File f) throws Exception { return new String(Files.readAllBytes(f.toPath()), "UTF-8"); }

    public static void main(String[] a) throws Exception {
        File root = Files.createTempDirectory("g7be").toFile();
        File d = new File(root, "g7_bootenv_20261202-181400");
        G7BootEnvAuto s = new G7BootEnvAuto(d);
        check("ordinary lines are not taken", !s.feed("ui_runner_vm_clone: status") && !s.feed("g7-bootenv: run clone=x"));   // outside a phase
        check("before begin taken", s.feed("g7-bootenv-phase: before begin"));
        check("record line taken", s.feed("g7-bootenv: run clone=clone-003 rom_sha256=aa"));
        s.feed("g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000001");
        s.feed("g7-bootenv: nvram-var bank=0 section=system name=boot-command len=2 raw=2 fnv=00000002");
        check("non-record line inside a phase is not taken", !s.feed("ui_runner_vm_clone: something else"));
        s.feed("g7-bootenv-phase: before end rc=0");
        check("before.txt written at phase end", new File(d, "before.txt").isFile() && rd(new File(d, "before.txt")).split("\n").length == 3);
        s.feed("g7-bootenv-phase: after begin");
        s.feed("g7-bootenv: run clone=clone-003 rom_sha256=aa");
        s.feed("g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000009");
        s.feed("g7-bootenv: nvram-var bank=0 section=system name=boot-command len=2 raw=2 fnv=00000002");
        s.feed("g7-bootenv: nvram-var bank=0 section=system name=recovery-boot-mode len=1 raw=1 fnv=00000003");
        s.feed("g7-bootenv-phase: after end rc=0");
        s.finish(0, false);
        String diff = rd(new File(d, "diff.txt"));
        check("diff: 1 removed (old boot-volume), 2 added (new boot-volume, recovery-boot-mode)", diff.contains("removed=1 added=2") && diff.contains("- g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000001") && diff.contains("+ g7-bootenv: nvram-var bank=0 section=system name=recovery-boot-mode"));
        check("unchanged lines are not in the diff", !diff.contains("name=boot-command") && !diff.contains("rom_sha256"));
        check("info says both ok", rd(new File(d, "info.txt")).contains("before=ok") && rd(new File(d, "info.txt")).contains("after=ok"));
        check("identical records give 'identical'", G7BootEnvAuto.diff(Arrays.asList("g7-bootenv: x 1", "g7-bootenv: x 1"), Arrays.asList("g7-bootenv: x 1", "g7-bootenv: x 1")).contains("(identical)"));
        check("duplicate lines are counted (multiset)", G7BootEnvAuto.diff(Arrays.asList("g7-bootenv: x 1", "g7-bootenv: x 1"), Arrays.asList("g7-bootenv: x 1")).contains("removed=1 added=0"));

        // the process ends inside the after phase (crash / kill): the before record and the partial after survive, no diff is claimed
        File d2 = new File(root, "g7_bootenv_20261202-182000");
        G7BootEnvAuto c = new G7BootEnvAuto(d2);
        c.feed("g7-bootenv-phase: before begin"); c.feed("g7-bootenv: run a"); c.feed("g7-bootenv-phase: before end rc=0");
        c.feed("g7-bootenv-phase: after begin"); c.feed("g7-bootenv: run a");
        c.finish(139, false);
        check("cut-short after: after.txt kept, FAILED, no diff", new File(d2, "after.txt").isFile() && rd(new File(d2, "info.txt")).contains("after=FAILED") && rd(new File(d2, "diff.txt")).startsWith("no diff"));

        // a run that never printed the after phase (stop not confirmed)
        File d3 = new File(root, "g7_bootenv_20261202-183000");
        G7BootEnvAuto k = new G7BootEnvAuto(d3);
        k.feed("g7-bootenv-phase: before begin"); k.feed("g7-bootenv: run a"); k.feed("g7-bootenv-phase: before end rc=0");
        k.feed("g7-bootenv-phase: after skipped (stop confirmed=0 quiesced=0)");
        k.finish(3, false);
        check("skipped after is reported", rd(new File(d3, "info.txt")).contains("after=skipped") && rd(new File(d3, "info.txt")).contains("stop confirmed=0"));
        check("raw NVRAM is stated as not included", rd(new File(d3, "info.txt")).contains("raw_nvram_bytes=not included"));

        // folder lookup by the VM log's stamp
        File log = new File(root, "g7_cboot_20261202-181400.txt");
        check("dirFor finds the folder of this VM log", d.equals(G7BootEnvAuto.dirFor(root, log)));
        check("dirFor: another run has none", G7BootEnvAuto.dirFor(root, new File(root, "g7_cboot_20261202-190000.txt")) == null);
        check("dirFor: odd names and null are refused", G7BootEnvAuto.dirFor(root, new File(root, "x.txt")) == null && G7BootEnvAuto.dirFor(root, null) == null && G7BootEnvAuto.dirFor(null, log) == null);
        check("files() lists the four files, sorted", G7BootEnvAuto.files(d).size() == 4 && G7BootEnvAuto.files(d).get(0).getName().equals("after.txt"));
        System.out.println(failed == 0 ? "ALL PASS" : failed + " FAILED");
        System.exit(failed == 0 ? 0 : 1);
    }
}
