package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.*;

/** G7BootEnvAuto: sorting the runner's before/after export lines, the diff, completeness, save failure, flush state, timing, crash-in-phase handling, folder lookup by VM-log stamp. */
public class G7BootEnvAutoTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static String rd(File f) throws Exception { return new String(Files.readAllBytes(f.toPath()), "UTF-8"); }
    static final String END_OK = "g7-bootenv: end lines=5 io_bytes=1000 io_cap_hit=no line_cap_hit=no bad_checksums=0 read_failures=0 raw_bytes=0";

    static void phase(G7BootEnvAuto s, String ph, String begin, String end, String... lines) {
        s.feed("g7-bootenv-phase: " + ph + " begin" + begin);
        for (String l : lines) s.feed(l);
        s.feed("g7-bootenv-phase: " + ph + " end " + end);
    }

    public static void main(String[] a) throws Exception {
        File root = Files.createTempDirectory("g7be").toFile();
        File d = new File(root, "g7_bootenv_20261202-181400");
        G7BootEnvAuto s = new G7BootEnvAuto(d);
        check("lines outside a phase are not taken", !s.feed("ui_runner_vm_clone: status") && !s.feed("g7-bootenv: run clone=x"));
        phase(s, "before", "", "rc=0 ms=420",
            "g7-bootenv: run clone=clone-003 rom_sha256=aa",
            "g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000001",
            "g7-bootenv: nvram-var bank=0 section=system name=boot-command len=2 raw=2 fnv=00000002", END_OK);
        check("before.txt written at phase end", new File(d, "before.txt").isFile() && rd(new File(d, "before.txt")).split("\n").length == 4);
        phase(s, "after", " flush=ok", "rc=0 ms=390",
            "g7-bootenv: run clone=clone-003 rom_sha256=aa",
            "g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000009",
            "g7-bootenv: nvram-var bank=0 section=system name=boot-command len=2 raw=2 fnv=00000002",
            "g7-bootenv: nvram-var bank=0 section=system name=recovery-boot-mode len=1 raw=1 fnv=00000003", END_OK);
        s.finish(0, false);
        String diff = rd(new File(d, "diff.txt")), info = rd(new File(d, "info.txt"));
        check("diff: 1 removed, 2 added", diff.contains("removed=1 added=2") && diff.contains("- g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000001") && diff.contains("+ g7-bootenv: nvram-var bank=0 section=system name=recovery-boot-mode"));
        check("unchanged lines are not in the diff", !diff.contains("name=boot-command") && !diff.contains("rom_sha256"));
        check("info: ok, saved, complete, comparable, timings, flush", info.contains("before=ok saved=yes complete=yes") && info.contains("after=ok saved=yes complete=yes") && info.contains("export_ms=420") && info.contains("export_ms=390") && info.contains("stop_final_flush=ok") && info.contains("comparison=possible"));
        check("identical records give 'identical'", G7BootEnvAuto.diff(Arrays.asList("g7-bootenv: x 1", "g7-bootenv: x 1"), Arrays.asList("g7-bootenv: x 1", "g7-bootenv: x 1")).contains("(identical)"));
        check("duplicate lines are counted (multiset)", G7BootEnvAuto.diff(Arrays.asList("g7-bootenv: x 1", "g7-bootenv: x 1"), Arrays.asList("g7-bootenv: x 1")).contains("removed=1 added=0"));

        // an incomplete record is never compared ("identical" would be a lie)
        String[][] bad = {
            {"io cap", "g7-bootenv: end lines=5 io_bytes=1 io_cap_hit=yes line_cap_hit=no bad_checksums=0 read_failures=0 raw_bytes=0", "I/O byte cap hit"},
            {"line cap", "g7-bootenv: end lines=5 io_bytes=1 io_cap_hit=no line_cap_hit=yes bad_checksums=0 read_failures=0 raw_bytes=0", "runner line cap hit"},
            {"bad checksum", "g7-bootenv: end lines=5 io_bytes=1 io_cap_hit=no line_cap_hit=no bad_checksums=2 read_failures=0 raw_bytes=0", "bad_checksums=2"},
            {"read failure", "g7-bootenv: end lines=5 io_bytes=1 io_cap_hit=no line_cap_hit=no bad_checksums=0 read_failures=3 raw_bytes=0", "read_failures=3"},
        };
        int n = 0;
        for (String[] b : bad) {
            File dd = new File(root, "g7_bootenv_bad" + (n++)); G7BootEnvAuto c = new G7BootEnvAuto(dd);
            phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", b[1]);
            phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
            c.finish(0, false);
            check("incomplete (" + b[0] + "): comparison NOT POSSIBLE, diff.txt says so, never 'identical'", rd(new File(dd, "info.txt")).contains("comparison=NOT POSSIBLE") && rd(new File(dd, "info.txt")).contains(b[2]) && rd(new File(dd, "diff.txt")).startsWith("COMPARISON NOT POSSIBLE") && !rd(new File(dd, "diff.txt")).contains("identical"));
        }
        { File dd = new File(root, "g7_bootenv_trunc"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: apfs-dir vol=1 truncated=yes", END_OK);
          phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: apfs-dir vol=1 truncated=yes", END_OK);
          c.finish(0, false);
          check("a truncated walk makes the record not comparable", rd(new File(dd, "info.txt")).contains("a walk was truncated") && rd(new File(dd, "diff.txt")).startsWith("COMPARISON NOT POSSIBLE")); }
        { File dd = new File(root, "g7_bootenv_noend"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a");
          phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          c.finish(0, false);
          check("no end line: not comparable", rd(new File(dd, "info.txt")).contains("no end line") && rd(new File(dd, "diff.txt")).startsWith("COMPARISON NOT POSSIBLE")); }

        // saving failed although the runner said rc=0: the record must NOT say ok+saved, and no diff is claimed
        { File blocked = new File(root, "g7_bootenv_blocked"); Files.write(blocked.toPath(), new byte[]{1});   // a FILE where the folder should be: every write fails
          G7BootEnvAuto c = new G7BootEnvAuto(blocked);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          c.finish(0, false);
          check("save failure is tracked apart from rc=0 (no file appears, nothing crashes)", blocked.isFile() && !new File(blocked, "before.txt").exists()); }
        { File ro = new File(root, "g7_bootenv_ro"); ro.mkdirs();
          File fakeBefore = new File(ro, "before.txt"); fakeBefore.mkdirs(); new File(fakeBefore, "x").createNewFile();   // a non-empty DIRECTORY named before.txt: it cannot be replaced
          G7BootEnvAuto c = new G7BootEnvAuto(ro);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          c.finish(0, false);
          String inf = rd(new File(ro, "info.txt"));
          check("before not saved: info says saved=no, not comparable because of it, write_error present, diff refused", inf.contains("before=ok saved=no") && inf.contains("not_comparable_because=before: file not saved") && inf.contains("write_error=") && rd(new File(ro, "diff.txt")).startsWith("COMPARISON NOT POSSIBLE")); }

        // flush state is carried into info
        { File dd = new File(root, "g7_bootenv_flush"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          phase(c, "after", " flush=FAILED", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          c.finish(0, false);
          check("flush=FAILED is written to info.txt", rd(new File(dd, "info.txt")).contains("stop_final_flush=FAILED")); }

        // the process ends inside the after phase
        File d2 = new File(root, "g7_bootenv_20261202-182000");
        G7BootEnvAuto c2 = new G7BootEnvAuto(d2);
        phase(c2, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
        c2.feed("g7-bootenv-phase: after begin flush=ok"); c2.feed("g7-bootenv: run a");
        c2.finish(139, false);
        check("cut-short after: after.txt kept, FAILED, comparison not possible", new File(d2, "after.txt").isFile() && rd(new File(d2, "info.txt")).contains("after=FAILED") && rd(new File(d2, "diff.txt")).startsWith("COMPARISON NOT POSSIBLE"));

        // the after phase was skipped (stop not confirmed)
        File d3 = new File(root, "g7_bootenv_20261202-183000");
        G7BootEnvAuto k = new G7BootEnvAuto(d3);
        phase(k, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
        k.feed("g7-bootenv-phase: after skipped (stop confirmed=0 quiesced=0) flush=not-attempted");
        k.finish(3, false);
        String i3 = rd(new File(d3, "info.txt"));
        check("skipped after is reported with the flush state", i3.contains("after=skipped") && i3.contains("stop confirmed=0") && i3.contains("stop_final_flush=not-attempted") && i3.contains("comparison=NOT POSSIBLE"));
        check("raw NVRAM is stated as not included", i3.contains("raw_nvram_bytes=not included"));

        // complete is never "yes" for a failed / cut-short phase
        check("cut-short after: complete=no (never FAILED + complete=yes)", rd(new File(d2, "info.txt")).contains("after=FAILED saved=yes complete=no"));
        // flush failed: still comparable as READ data, but the final saved state is declared uncertain
        { File dd = new File(root, "g7_bootenv_flush2"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          phase(c, "after", " flush=FAILED", "rc=0 ms=1", "g7-bootenv: run a", END_OK);
          c.finish(0, false);
          String i = rd(new File(dd, "info.txt")), df = rd(new File(dd, "diff.txt"));
          check("flush FAILED: comparison=possible (as read) but guest_changes_saved=UNCERTAIN and the diff says it is not proof", i.contains("comparison=possible") && i.contains("guest_changes_saved=UNCERTAIN") && df.startsWith("NOTE: final flush was FAILED") && df.contains("identical")); }
        { File dd = new File(root, "g7_bootenv_flush3"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK); phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK); c.finish(0, false);
          check("flush ok: guest_changes_saved=confirmed", rd(new File(dd, "info.txt")).contains("guest_changes_saved=confirmed")); }
        // info.txt / diff.txt save failures
        { File dd = new File(root, "g7_bootenv_diffblock"); dd.mkdirs(); File blk = new File(dd, "diff.txt"); blk.mkdirs(); new File(blk, "x").createNewFile();
          G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK); phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK); c.finish(0, false);
          check("diff.txt cannot be written: info says diff_saved=NO and carries the write_error", rd(new File(dd, "info.txt")).contains("diff_saved=NO") && rd(new File(dd, "info.txt")).contains("write_error=") && c.infoSaved()); }
        { File dd = new File(root, "g7_bootenv_infoblock"); dd.mkdirs(); File blk = new File(dd, "info.txt"); blk.mkdirs(); new File(blk, "x").createNewFile();
          G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run a", END_OK); phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run a", END_OK); c.finish(0, false);
          check("info.txt cannot be written: infoSaved() is false (the launcher logs it)", !c.infoSaved()); }
        // limited evidence: not comparable as a whole (truncated walk), but the NVRAM lines of both phases are intact -> limited diff, never 'identical' as a whole claim
        { File dd = new File(root, "g7_bootenv_limited"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: run clone=x rom_sha256=aa", "g7-bootenv: nvram-bank part=0 generation=1 adler=ok", "g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000001", "g7-bootenv: apfs-dir vol=1 truncated=yes", END_OK);
          phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: run clone=x rom_sha256=aa", "g7-bootenv: nvram-bank part=0 generation=2 adler=ok", "g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000009", "g7-bootenv: apfs-dir vol=1 truncated=yes", END_OK);
          c.finish(0, false);
          String df = rd(new File(dd, "diff.txt"));
          check("limited evidence: header says NOT POSSIBLE, then a LIMITED ROM+NVRAM diff that shows the boot-volume change", df.startsWith("COMPARISON NOT POSSIBLE") && df.contains("LIMITED EVIDENCE") && df.contains("+ g7-bootenv: nvram-var bank=0 section=system name=boot-volume len=3 raw=3 fnv=00000009") && !df.contains("apfs-dir vol=1 truncated=yes\n+")); }
        { File dd = new File(root, "g7_bootenv_nolimited"); G7BootEnvAuto c = new G7BootEnvAuto(dd);
          String capEnd = "g7-bootenv: end lines=5 io_bytes=1 io_cap_hit=yes line_cap_hit=no bad_checksums=0 read_failures=0 raw_bytes=0";
          phase(c, "before", "", "rc=0 ms=1", "g7-bootenv: nvram-bank part=0 generation=1 adler=ok", capEnd);
          phase(c, "after", " flush=ok", "rc=0 ms=1", "g7-bootenv: nvram-bank part=0 generation=2 adler=ok", END_OK); c.finish(0, false);
          check("an I/O cap hit gives NO limited evidence (the NVRAM lines may be cut)", !rd(new File(dd, "diff.txt")).contains("LIMITED EVIDENCE")); }
        File log = new File(root, "g7_cboot_20261202-181400.txt");
        check("dirFor finds the folder of this VM log", d.equals(G7BootEnvAuto.dirFor(root, log)));
        check("dirFor: another run has none", G7BootEnvAuto.dirFor(root, new File(root, "g7_cboot_20261202-190000.txt")) == null);
        check("dirFor: odd names and null are refused", G7BootEnvAuto.dirFor(root, new File(root, "x.txt")) == null && G7BootEnvAuto.dirFor(root, null) == null && G7BootEnvAuto.dirFor(null, log) == null);
        check("files() lists the four files, sorted", G7BootEnvAuto.files(d).size() == 4 && G7BootEnvAuto.files(d).get(0).getName().equals("after.txt"));
        System.out.println(failed == 0 ? "ALL PASS" : failed + " FAILED");
        System.exit(failed == 0 ? 0 : 1);
    }
}
