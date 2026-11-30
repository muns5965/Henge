package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.*;

/** One run id for all artefacts of a run: the identity object, the names, the lines, and G7CloneBoot.lagfxEnv with the identity of the run being started. */
public class G7RunIdTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("rid").toFile();
        long ms = 1795760879032L;
        G7RunId r = G7RunId.begin(d, ms, "clone-007", "clone-001/in_progress");
        check("the stamp is the 13-digit start ms; VM log and GPU log share it", r.ms == ms && r.cbootName().equals("g7_cboot_" + ms + ".txt") && r.lagfxName().equals("g7_lagfx_" + ms + ".txt") && r.cbootName().matches("g7_cboot_[0-9]{13}\\.txt"));
        check("the id text is the one the dump folder and the export use", r.id.equals(G7ExecDumpExport.newId(ms)) && r.dumpFolderName().equals("run-" + r.id) && G7ExecDumpExport.parseId(r.id) == ms);
        String h = r.headerLine();
        check("header line: run id, ms, clone, origin at the start; one line", h.startsWith("g7-run-id: " + r.id + " ms=" + ms + " clone=clone-007 clone_origin_at_start=clone-001/in_progress") && h.indexOf('\n') == h.length() - 1);
        check("parsed back: id, ms, tokens", G7RunId.idOfLine(h.trim()).equals(r.id) && G7RunId.msOfLine(h.trim()) == ms && "clone-007".equals(G7RunId.tokenOfLine(h.trim(), "clone")) && "clone-001/in_progress".equals(G7RunId.tokenOfLine(h.trim(), "clone_origin_at_start")));
        check("a line that is not a run id line parses to nothing", G7RunId.idOfLine("g7-cboot-start: 1") == null && G7RunId.idOfLine("g7-run-id: garbage ms=1") == null && G7RunId.msOfLine("x") == -1);
        check("config text and info lines carry the id and the origin", r.configText().contains("run_id=" + r.id) && r.configText().contains("clone_origin_at_start=clone-001/in_progress") && r.infoLines().startsWith("run_id=" + r.id + "\n") && r.infoLines().contains("run_ms=" + ms));
        G7RunId odd = G7RunId.begin(d, ms, "a b;c=d", "");
        check("separators in a clone name or an empty origin cannot break the line format", odd.headerLine().split(" ").length == 5 && !odd.configText().contains("; ;") && odd.origin.equals("?"));
        check("name/id agreement: right stamp yes, other stamp no, other file kinds no", G7RunId.nameMatchesId(r.cbootName(), r.id) && G7RunId.nameMatchesId(r.lagfxName(), r.id) && !G7RunId.nameMatchesId(G7RunId.cbootName(ms + 1), r.id) && !G7RunId.nameMatchesId("g7_run_" + ms + ".txt", r.id));
        // two starts in the same millisecond, or an artefact with that stamp already there: the id moves forward, never reuses
        Files.write(new File(d, r.cbootName()).toPath(), "x".getBytes());
        G7RunId r2 = G7RunId.begin(d, ms, "clone-007", "x");
        check("a stamp already used by a VM log is not reused", r2.ms == ms + 1 && !r2.id.equals(r.id));
        Files.write(new File(d, G7RunId.lagfxName(ms + 1)).toPath(), "x".getBytes());
        check("... nor one used only by a GPU log", G7RunId.begin(d, ms, "c", "o").ms == ms + 2);

        // lagfxEnv with the identity of the run being started
        File files = new File(d, "files"); files.mkdirs();
        List<String> cmd = Arrays.asList("/x/lib.so", "--shm", new File(files, "g7_cloneboot.shm").getPath(), "--rom", "/r");
        G7RunId run = G7RunId.begin(files, ms, "clone-003", "install-pair/done");
        File dump = new File(d, "g7_gpudump"), cap = new File(d, "g7_aircapture");
        boolean ge = G7CloneBoot.gpuExec; File gd = G7CloneBoot.gpuDumpDir, ac = G7CloneBoot.airCaptureBase;
        try {
            G7CloneBoot.gpuExec = true; G7CloneBoot.gpuDumpDir = dump; G7CloneBoot.airCaptureBase = cap; G7CloneBoot.spawningRun = run;
            Map<String, String> env = new HashMap<>(); G7CloneBoot.lagfxEnv(env, cmd);
            check("lagfxEnv: the GPU log is named by the run's stamp, and the id is passed", new File(env.get("LAGFX_LOG_FILE")).getName().equals(run.lagfxName()) && run.id.equals(env.get("LAGFX_RUN_ID")) && G7CloneBoot.lastLagfxLogName.equals(run.lagfxName()));
            check("lagfxEnv: the dump folder is run-<id> and its run-info.txt has run_id, ms, clone and the origin at the start", run.dumpFolderName().equals(new File(env.get("LAGFX_ARM64_DUMP_DIR")).getName()) && G7ExecDumpExport.info(new File(env.get("LAGFX_ARM64_DUMP_DIR")), "run_id").equals(run.id) && ("" + ms).equals(G7ExecDumpExport.info(new File(env.get("LAGFX_ARM64_DUMP_DIR")), "run_ms")) && "clone-003".equals(G7ExecDumpExport.info(new File(env.get("LAGFX_ARM64_DUMP_DIR")), "clone")) && "install-pair/done".equals(G7ExecDumpExport.info(new File(env.get("LAGFX_ARM64_DUMP_DIR")), "clone_origin_at_start")));
            G7CloneBoot.gpuDumpDir = null; Map<String, String> e2 = new HashMap<>(); G7CloneBoot.lagfxEnv(e2, cmd);
            File capRun = new File(e2.get("LAGFX_AIR_CAPTURE_DIR"));
            check("lagfxEnv: the air-capture folder is run-<id> too, with the same info", capRun.getName().equals(run.dumpFolderName()) && run.id.equals(G7ExecDumpExport.info(capRun, "run_id")) && "install-pair/done".equals(G7ExecDumpExport.info(capRun, "clone_origin_at_start")));
            G7CloneBoot.spawningRun = null; Map<String, String> e3 = new HashMap<>(); G7CloneBoot.gpuDumpDir = null; G7CloneBoot.airCaptureBase = null; G7CloneBoot.lagfxEnv(e3, cmd);
            check("without a run identity (a direct call) the old behaviour stays: own clock, no LAGFX_RUN_ID", !e3.containsKey("LAGFX_RUN_ID") && new File(e3.get("LAGFX_LOG_FILE")).getName().matches("g7_lagfx_[0-9]{13}\\.txt"));
        } finally { G7CloneBoot.gpuExec = ge; G7CloneBoot.gpuDumpDir = gd; G7CloneBoot.airCaptureBase = ac; G7CloneBoot.spawningRun = null; }
        // the origin text as read at the start
        File priv = new File(d, "priv"); priv.mkdirs();
        check("origin at start without a record", G7CloneBoot.originAtStart(priv, "clone-001").equals("no record"));
        Files.write(new File(priv, "clone_origins.txt").toPath(), "clone-001 from=install-pair source_state=done t=1\nclone-002 from=clone-001 source_state=in_progress t=2\n".getBytes());
        check("origin at start: from and source state of the LAST record of that clone", G7CloneBoot.originAtStart(priv, "clone-002").equals("clone-001/in_progress") && G7CloneBoot.originAtStart(priv, "clone-001").equals("install-pair/done") && G7CloneBoot.originAtStart(priv, "clone-009").equals("no record"));
        System.out.println(failed == 0 ? "ALL PASS" : "FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }
}
