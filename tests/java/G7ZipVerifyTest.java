package dev.muns.hengeprobe;

import java.io.File;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;
import java.util.zip.*;

/** G7ZipVerify on synthetic ZIPs (every kind of mismatch) and on ZIPs the real exporter makes from mock run folders. */
public class G7ZipVerifyTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static boolean has(List<String> l, String frag) { for (String s : l) if (s.contains(frag)) return true; return false; }

    static String crcOf(byte[] b) { CRC32 c = new CRC32(); c.update(b); return String.format("%08x", c.getValue()); }

    /** A good ZIP in memory terms: name -> bytes (export-info.txt and export-members.txt are written for the caller when `members` is true). */
    static File zip(File dir, String name, LinkedHashMap<String, byte[]> m, boolean withMembers, boolean stored) throws Exception {
        File f = new File(dir, name);
        try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(f.toPath()))) {
            StringBuilder lst = new StringBuilder();
            for (Map.Entry<String, byte[]> e : m.entrySet()) {
                ZipEntry ze = new ZipEntry(e.getKey());
                if (stored) { ze.setMethod(ZipEntry.STORED); ze.setSize(e.getValue().length); CRC32 c = new CRC32(); c.update(e.getValue()); ze.setCrc(c.getValue()); }
                z.putNextEntry(ze); z.write(e.getValue()); z.closeEntry();
                lst.append("crc32=").append(crcOf(e.getValue())).append(" size=").append(e.getValue().length).append(" name=").append(e.getKey()).append('\n');
            }
            if (withMembers) { z.putNextEntry(new ZipEntry("export-members.txt")); z.write(("export-members v1 count=" + m.size() + "\n" + lst).getBytes(StandardCharsets.UTF_8)); z.closeEntry(); }
        }
        return f;
    }

    static final String ID = "20261126-143512-345";
    static String cb(long ms) { return String.format("g7_cboot_%013d.txt", ms); }
    static String lg(long ms) { return String.format("g7_lagfx_%013d.txt", ms); }

    static String info(String id, String vm, String lagfx, int dumpFiles, long dumpBytes, int frames, String air) {
        return "export_of=CURRENT RUN run_id=" + id + " (latest)\nHenge GPU dump export\nrun_id=" + id + "\nrun_id_consistent=yes\nvm_log=" + vm + " (matched by x)\nlagfx_log=" + lagfx + " (matched by y)\n"
            + "dump_files=" + dumpFiles + " dump_bytes=" + dumpBytes + "\nframe_files=" + frames + " (x)\naircapture_folder=" + air + "\n";
    }

    static LinkedHashMap<String, byte[]> good(long ms) {
        LinkedHashMap<String, byte[]> m = new LinkedHashMap<>();
        m.put("export-info.txt", info(ID, cb(ms), lg(ms), 2, 5, 1, "NONE (x)").getBytes());
        m.put("logs/" + lg(ms), "gpu log\n".getBytes());
        m.put("logs/" + cb(ms), (G7RunId.LINE + ID + " ms=" + ms + " clone=clone-001 clone_origin_at_start=install-pair/done\ng7-cboot-start: 1\n").getBytes());
        m.put("dump/a.bin", new byte[] { 1, 2, 3 });
        m.put("dump/g7_frame_x_1x1.png", new byte[] { 9, 9 });
        return m;
    }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("zv").toFile();
        long ms = parse(ID);
        // ---- synthetic ZIPs ----
        G7ZipVerify.Report r = G7ZipVerify.verify(zip(d, "good.zip", good(ms), true, false));
        check("a consistent ZIP passes: " + r.text(), r.ok() && r.members == 6 && r.warnings.isEmpty());
        r = G7ZipVerify.verify(zip(d, "good-stored.zip", good(ms), true, true));
        check("the same with stored (uncompressed) members passes", r.ok());

        File notzip = new File(d, "no.zip"); Files.write(notzip.toPath(), "this is not a zip".getBytes());
        r = G7ZipVerify.verify(notzip);
        check("not a ZIP: a problem, no exception", !r.ok() && has(r.problems, "cannot open"));
        Files.write(new File(d, "empty.zip").toPath(), new byte[0]);
        check("an empty file is a problem", !G7ZipVerify.verify(new File(d, "empty.zip")).ok());
        { byte[] all = Files.readAllBytes(new File(d, "good.zip").toPath()); Files.write(new File(d, "trunc.zip").toPath(), Arrays.copyOf(all, all.length / 2)); }
        check("a truncated ZIP is a problem", !G7ZipVerify.verify(new File(d, "trunc.zip")).ok());

        LinkedHashMap<String, byte[]> m = good(ms); m.remove("logs/" + lg(ms));
        r = G7ZipVerify.verify(zip(d, "nolagfx.zip", m, true, false));
        check("manifest names a GPU log that is not in the ZIP: problem", !r.ok() && has(r.problems, "logs/" + lg(ms) + " is not in the ZIP"));
        m = good(ms); m.put("logs/g7_cboot_0000000000001.txt", "stray\n".getBytes());
        r = G7ZipVerify.verify(zip(d, "stray.zip", m, true, false));
        check("a log the manifest does not name: problem", !r.ok() && has(r.problems, "not named by vm_log="));
        m = good(ms); m.put("dump/extra.bin", new byte[] { 5 });
        r = G7ZipVerify.verify(zip(d, "extra.zip", m, true, false));
        check("one dump file more than dump_files says: problem (count and bytes)", !r.ok() && has(r.problems, "dump_files=2") && has(r.problems, "dump_bytes=5"));
        m = good(ms); m.remove("dump/a.bin");
        r = G7ZipVerify.verify(zip(d, "less.zip", m, true, false));
        check("one dump file less: problem", !r.ok() && has(r.problems, "dump_files=2"));
        m = good(ms); m.put("export-info.txt", info(ID, cb(ms), lg(ms), 2, 5, 3, "NONE (x)").getBytes());
        check("frame_files that does not match the PNG members: problem", has(G7ZipVerify.verify(zip(d, "fr.zip", m, true, false)).problems, "frame_files=3"));
        m = good(ms); m.put("aircapture/pipefail_1/x", new byte[] { 1 });
        check("aircapture_folder=NONE but aircapture/ members: problem", has(G7ZipVerify.verify(zip(d, "air.zip", m, true, false)).problems, "aircapture_folder=NONE"));
        m = good(ms); m.remove("export-info.txt");
        check("no export-info.txt: problem", has(G7ZipVerify.verify(zip(d, "noinfo.zip", m, true, false)).problems, "export-info.txt is missing"));

        // the listing against the data
        m = good(ms);
        File lie = new File(d, "lie.zip");
        try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(lie.toPath()))) {
            StringBuilder lst = new StringBuilder(); int n = 0;
            for (Map.Entry<String, byte[]> e : m.entrySet()) {
                z.putNextEntry(new ZipEntry(e.getKey())); z.write(e.getValue()); z.closeEntry();
                if (e.getKey().equals("dump/a.bin")) { lst.append("crc32=deadbeef size=3 name=dump/a.bin\n"); n++; continue; }     // wrong CRC
                if (e.getKey().equals("dump/g7_frame_x_1x1.png")) { lst.append("crc32=").append(crcOf(e.getValue())).append(" size=7 name=").append(e.getKey()).append('\n'); n++; continue; }   // wrong size
                lst.append("crc32=").append(crcOf(e.getValue())).append(" size=").append(e.getValue().length).append(" name=").append(e.getKey()).append('\n'); n++;
            }
            lst.append("crc32=00000000 size=1 name=dump/ghost.bin\n"); n++;   // listed, not there
            z.putNextEntry(new ZipEntry("export-members.txt")); z.write(("export-members v1 count=" + n + "\n" + lst).getBytes()); z.closeEntry();
        }
        r = G7ZipVerify.verify(lie);
        check("export-members.txt disagrees: wrong CRC, wrong size and a listed-but-missing member are all found",
            has(r.problems, "dump/a.bin: listed CRC-32 deadbeef") && has(r.problems, "dump/g7_frame_x_1x1.png: listed 7 bytes") && has(r.problems, "dump/ghost.bin is listed") && !has(r.problems, "logs/"));
        m = good(ms);
        File unl = new File(d, "unlisted.zip");
        try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(unl.toPath()))) {
            for (Map.Entry<String, byte[]> e : m.entrySet()) { z.putNextEntry(new ZipEntry(e.getKey())); z.write(e.getValue()); z.closeEntry(); }
            z.putNextEntry(new ZipEntry("export-members.txt")); z.write("export-members v1 count=0\n".getBytes()); z.closeEntry();
        }
        check("members that the listing does not know: problem", has(G7ZipVerify.verify(unl).problems, "is in the ZIP but not in export-members.txt"));
        check("an older ZIP without export-members.txt: a warning, not a problem", has(G7ZipVerify.verify(zip(d, "old.zip", good(ms), false, false)).warnings, "export-members.txt is missing") && G7ZipVerify.verify(zip(d, "old2.zip", good(ms), false, false)).ok());

        // names
        m = good(ms); m.put("../evil.txt", new byte[] { 1 });
        check("a member name with .. : problem", has(G7ZipVerify.verify(zip(d, "dots.zip", m, true, false)).problems, "path segment '..'"));
        m = good(ms); m.put("/abs.txt", new byte[] { 1 });
        check("an absolute member name: problem", !G7ZipVerify.verify(zip(d, "abs.zip", m, true, false)).ok());
        m = good(ms); m.put("other/file.txt", new byte[] { 1 });
        check("a member outside logs/ dump/ aircapture/: problem", has(G7ZipVerify.verify(zip(d, "outside.zip", m, true, false)).problems, "outside export-info.txt"));
        { File dup = new File(d, "dup.zip");   // ZipOutputStream refuses a second entry of one name: write two names of equal length and rename one in the bytes (local header and directory)
          try (ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(dup.toPath()))) { for (String nm : new String[] { "dump/a.bin", "dump/b.bin" }) { z.putNextEntry(new ZipEntry(nm)); z.write(new byte[] { 1 }); z.closeEntry(); } }
          byte[] all = Files.readAllBytes(dup.toPath()); byte[] from = "dump/b.bin".getBytes(), to = "dump/a.bin".getBytes(); int at;
          while ((at = indexOf(all, from)) >= 0) System.arraycopy(to, 0, all, at, to.length);
          Files.write(dup.toPath(), all);
          check("two members of one name: problem", has(G7ZipVerify.verify(dup).problems, "duplicate member name") || !G7ZipVerify.verify(dup).ok()); }

        // flipped bytes inside a stored member: the directory CRC no longer matches the data
        { File good1 = zip(d, "flip-src.zip", good(ms), true, true); byte[] all = Files.readAllBytes(good1.toPath());
          int at = indexOf(all, new byte[] { 9, 9 }); all[at] ^= 0x55; File fl = new File(d, "flip.zip"); Files.write(fl.toPath(), all);
          r = G7ZipVerify.verify(fl);
          check("a byte flipped inside a member: CRC problem found", !r.ok() && has(r.problems, "CRC-32")); }

        // run id
        m = good(ms); m.put("logs/" + cb(ms), (G7RunId.LINE + "20260101-000000-000 ms=" + ms + " clone=c clone_origin_at_start=x\n").getBytes());
        r = G7ZipVerify.verify(zip(d, "idmismatch.zip", m, true, false));
        check("run id of the VM log's first line differs from the manifest: problem", has(r.problems, "first line of the VM log 20260101-000000-000"));
        m = good(ms); m.put("logs/" + cb(ms), ("something first\n" + G7RunId.LINE + ID + " ms=" + ms + "\n").getBytes());
        check("g7-run-id not on the first line: problem", has(G7ZipVerify.verify(zip(d, "notfirst.zip", m, true, false)).problems, "not the first line"));
        m = good(ms); m.put("export-info.txt", info(ID, cb(ms), lg(ms + 7), 2, 5, 1, "NONE (x)").getBytes()); m.put("logs/" + lg(ms + 7), "gpu\n".getBytes()); m.remove("logs/" + lg(ms));
        check("GPU log whose stamp is not the run's (the old four-timestamps situation) is a problem for a run that has a g7-run-id", has(G7ZipVerify.verify(zip(d, "stamp.zip", m, true, false)).problems, "does not carry the run id"));
        m = good(ms); m.put("logs/" + cb(ms), "g7-cboot-start: 1\n".getBytes());
        r = G7ZipVerify.verify(zip(d, "oldlog.zip", m, true, false));
        check("a VM log of an older APK (no g7-run-id): warning only", r.ok() && has(r.warnings, "no g7-run-id line"));
        m = good(ms); m.put("export-info.txt", (info(ID, cb(ms), lg(ms), 2, 5, 1, "NONE (x)").replace("run_id_consistent=yes", "run_id_consistent=NO (x)")).getBytes());
        check("the manifest's own run_id_consistent=NO is a problem", has(G7ZipVerify.verify(zip(d, "cons.zip", m, true, false)).problems, "run_id_consistent=NO"));

        // ---- ZIPs of the real exporter, from mock run folders ----
        File fd = Files.createTempDirectory("zve").toFile(), root = new File(fd, "g7_gpudump");
        G7RunId rid = G7RunId.begin(fd, parse(ID), "clone-001", "install-pair/done");
        File run = new File(root, rid.dumpFolderName()); new File(run, "sub").mkdirs();
        Files.write(new File(run, "sub/a.bin").toPath(), new byte[] { 1, 2, 3 }); Files.write(new File(run, "x.spv").toPath(), new byte[] { 4 });
        Files.write(new File(run, "g7_frame_a_2x2.png").toPath(), new byte[] { 7, 7, 7 });
        Files.write(new File(run, G7ExecDumpExport.INFO).toPath(), (rid.infoLines() + "lagfx_log=" + rid.lagfxName() + "\nvm_log=" + rid.cbootName() + "\n").getBytes());
        Files.write(new File(fd, rid.lagfxName()).toPath(), "L\n".getBytes());
        Files.write(new File(fd, rid.cbootName()).toPath(), (rid.headerLine() + "g7-run-config: clone=clone-001; " + rid.configText() + "\ng7-lagfx-log: " + rid.lagfxName() + " (x)\n").getBytes());
        G7ExecDumpExport.Result er = G7ExecDumpExport.export(fd, G7ExecDumpExport.listRuns(root).get(0), "v", "h", "l", "dev");
        r = G7ZipVerify.verify(er.zip);
        check("member names the exporter really writes are accepted (recovery_exp.txt, recovery_stages.txt, bootenv/, screen_history/); anything else is still refused", G7ZipVerify.badName("recovery_exp.txt") == null && G7ZipVerify.badName("recovery_stages.txt") == null && G7ZipVerify.badName("bootenv/x.txt") == null && G7ZipVerify.badName("screen_history/a.png") == null && G7ZipVerify.badName("other/x.txt") != null && G7ZipVerify.badName("../recovery_exp.txt") != null);
        check("the exporter's own ZIP (run with dump, new-style ids) verifies with no warning: " + r.text(), r.ok() && r.warnings.isEmpty() && r.members == 9);
        check("the ZIP is named by the run id and its manifest carries run_id_logged and the clone origin at the start", er.zip.getName().equals("g7_export_" + rid.id + ".zip") && has(Arrays.asList(read(er.zip, "export-info.txt").split("\n")), "run_id_logged=" + rid.id) && read(er.zip, "export-info.txt").contains("run_clone_origin_at_start=install-pair/done") && read(er.zip, "export-info.txt").contains("run_id_consistent=yes"));
        check("all of the run's artefacts carry the same stamp: VM log, GPU log, dump folder, ZIP, first line", rid.cbootName().substring(9, 22).equals(rid.lagfxName().substring(9, 22)) && run.getName().equals("run-" + rid.id) && G7RunId.nameMatchesId(rid.cbootName(), rid.id) && G7RunId.nameMatchesId(rid.lagfxName(), rid.id) && G7RunId.idOfLine(rid.headerLine().trim()).equals(rid.id));
        // now damage the real ZIP: copy it with one member's bytes changed (re-zipped, so the CRCs are consistent but the LISTING no longer is)
        File dmg = new File(fd, "damaged.zip");
        try (ZipFile zf = new ZipFile(er.zip); ZipOutputStream z = new ZipOutputStream(Files.newOutputStream(dmg.toPath()))) {
            for (Enumeration<? extends ZipEntry> e = zf.entries(); e.hasMoreElements();) {
                ZipEntry ze = e.nextElement(); byte[] b = zf.getInputStream(ze).readAllBytes();
                if (ze.getName().equals("dump/x.spv")) b = new byte[] { 99 };
                if (ze.getName().equals("dump/sub/a.bin")) continue;   // and one member dropped
                z.putNextEntry(new ZipEntry(ze.getName())); z.write(b); z.closeEntry();
            }
        }
        r = G7ZipVerify.verify(dmg);
        check("a real ZIP with one member changed and one dropped: both are found against the listing and the manifest", has(r.problems, "dump/x.spv: listed CRC-32") && has(r.problems, "dump/sub/a.bin is listed") && has(r.problems, "dump_files=4"));
        // logs-only run (no dump) from the exporter
        File fd3 = Files.createTempDirectory("zve3").toFile();
        G7RunId r3 = G7RunId.begin(fd3, parse(ID), "clone-002", "no record");
        Files.write(new File(fd3, r3.lagfxName()).toPath(), "L\n".getBytes());
        Files.write(new File(fd3, r3.cbootName()).toPath(), (r3.headerLine() + "g7-lagfx-log: " + r3.lagfxName() + " (x)\n").getBytes());
        List<G7ExecDumpExport.DumpRun> un = G7ExecDumpExport.unified(fd3, new File(fd3, "g7_gpudump"), new File(fd3, "g7_aircapture"));
        G7ExecDumpExport.Result e3 = G7ExecDumpExport.export(fd3, un.get(0), "v", "h", "l", "dev");
        r = G7ZipVerify.verify(e3.zip);
        check("a logs-only run exported by the exporter verifies: " + r.text(), r.ok() && r.members == 5 && has(Arrays.asList(read(e3.zip, "export-info.txt").split("\n")), "run_clone_origin_at_start=no_record"));
        // the command line tool
        File outTxt = new File(d, "cli.txt");
        int rc = cli(er.zip), rc2 = cli(dmg), rc3 = cli(new File(d, "missing.zip"));
        check("command line: exit 0 for a good ZIP, 1 for a damaged one, 2 for a file that is not there", rc == 0 && rc2 == 1 && rc3 == 2);
        System.out.println(failed == 0 ? "ALL PASS" : "FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }

    static int cli(File z) throws Exception {
        Process p = new ProcessBuilder(System.getProperty("java.home") + "/bin/java", "-cp", System.getProperty("java.class.path"), "dev.muns.hengeprobe.G7ZipVerify", z.getPath()).redirectErrorStream(true).start();
        p.getInputStream().readAllBytes(); return p.waitFor();
    }
    static String read(File z, String n) throws Exception { try (ZipFile zf = new ZipFile(z)) { return new String(zf.getInputStream(zf.getEntry(n)).readAllBytes(), StandardCharsets.UTF_8); } }
    static long parse(String id) { return G7ExecDumpExport.parseId(id); }
    static int indexOf(byte[] h, byte[] n) { outer: for (int i = 0; i + n.length <= h.length; i++) { for (int j = 0; j < n.length; j++) if (h[i + j] != n[j]) continue outer; return i; } return -1; }
}
