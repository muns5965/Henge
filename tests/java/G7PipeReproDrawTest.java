package dev.muns.hengeprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

/** The no-VM pipeline repro with --draw (G7PipeRepro.buildCommand / prepareEnv / listBundles(roots) / run) on a plain JVM against FAKE runner scripts: argument construction, LAGFX_* environment cleaning, driver
 *  selection variables, bundle listing over several roots, draw timeout clamping, a hanging runner (killed, bounded time), the report saved next to the bundle. No Android classes, no Vulkan, nothing real is started. */
public class G7PipeReproDrawTest {
    static int fails;
    static void check(String name, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + name); if (!ok) fails++; }
    static File exe(Path dir, String name, String body) throws IOException {
        File f = new File(dir.toFile(), name); Files.write(f.toPath(), ("#!/bin/sh\n" + body).getBytes(StandardCharsets.UTF_8));
        if (!f.setExecutable(true)) throw new IOException("chmod"); return f;
    }
    static void rm(File f) { File[] k = f.listFiles(); if (k != null) for (File c : k) rm(c); f.delete(); }
    static File bundle(File root, String run, String name) throws IOException {
        File b = new File(root, run == null ? name : run + "/" + name); b.mkdirs(); Files.write(new File(b, "state").toPath(), new byte[]{1}); return b;
    }

    public static void main(String[] a) throws Exception {
        Path root = Files.createTempDirectory("g7draw");
        try {
            File lib = new File("/x/nativelib"); File bnd = new File("/b/pipefail_1");
            // ---- arguments
            G7PipeRepro.vkDriver = 0;
            List<String> c0 = G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options());
            check("default: exe + bundle only (draw off, as before)", c0.equals(Arrays.asList("/x/nativelib/libg7pipelinerepro.so", "/b/pipefail_1")));
            List<String> c1 = G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true));
            check("draw: --draw --draw-timeout 10000 appended", c1.equals(Arrays.asList("/x/nativelib/libg7pipelinerepro.so", "/b/pipefail_1", "--draw", "--draw-timeout", "10000")));
            check("draw with matrix: matrix flags first, draw last", G7PipeRepro.buildCommand(lib, bnd, true, false, new G7PipeRepro.Options().draw(true)).toString().endsWith("--matrix, --m13, --draw, --draw-timeout, 10000]"));
            check("draw is never combined with the ladder", !G7PipeRepro.buildCommand(lib, bnd, false, true, new G7PipeRepro.Options().draw(true)).contains("--draw"));
            check("draw timeout is clamped to 1..120 s", G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true).drawTimeoutMs(5)).contains("1000")
                && G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true).drawTimeoutMs(10_000_000)).contains("120000"));
            G7PipeRepro.vkDriver = 1;
            check("turnip driver choice selects the _tu runner", G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options()).get(0).endsWith("/libg7pipelinerepro_tu.so"));
            G7PipeRepro.vkDriver = 0;

            // ---- environment
            Map<String, String> env = new HashMap<>(); env.put("LAGFX_REPRO_DRAW", "1"); env.put("LAGFX_PIPELINE_MATRIX", "1"); env.put("LAGFX_LOG_FILE", "/x"); env.put("PATH", "/bin"); env.put("G7_TURNIP_DRIVER", "evil.so");
            G7PipeRepro.vkDriver = 0; G7PipeRepro.prepareEnv(env, "/x/nativelib/libg7pipelinerepro.so", null, 0);
            check("system driver: every inherited LAGFX_* gone (also LAGFX_REPRO_DRAW), PATH kept, no Turnip variables", env.size() == 1 && "/bin".equals(env.get("PATH")));
            G7PipeRepro.prepareEnv(env, "/x/nativelib/libg7pipelinerepro.so", new File("/red"), 0);
            check("matrix dir variable set only when a red dir is given", "/red".equals(env.get("LAGFX_PIPELINE_MATRIX_DIR")) && env.size() == 2);
            Map<String, String> e1 = new HashMap<>(); e1.put("LAGFX_REPRO_DRAW", "1"); G7PipeRepro.vkDriver = 1;
            G7PipeRepro.prepareEnv(e1, "/x/nativelib/libg7pipelinerepro_tu.so", null, 1);
            check("turnip: LD_LIBRARY_PATH = runner folder, fixed driver name, no LAGFX_*", "/x/nativelib".equals(e1.get("LD_LIBRARY_PATH")) && "libvulkan_freedreno.so".equals(e1.get("G7_TURNIP_DRIVER")) && e1.size() == 2);
            Map<String, String> e2 = new HashMap<>(); G7PipeRepro.vkDriver = 2;
            G7PipeRepro.prepareEnv(e2, "/x/nativelib/libg7pipelinerepro_tu.so", null, 2);
            check("turnip-a8xx: the a8 driver file name", "libvulkan_freedreno_a8.so".equals(e2.get("G7_TURNIP_DRIVER")));
            G7PipeRepro.vkDriver = 0;

            // ---- bundle listing over several roots
            File dump = new File(root.toFile(), "g7_gpudump"), air = new File(root.toFile(), "g7_aircapture"), imp = new File(root.toFile(), "g7_pipefail_import");
            bundle(dump, "run-1", "pipefail_a"); bundle(dump, "run-2", "pipefail_b"); new File(dump, "run-2/pipefail_nostate").mkdirs();
            bundle(air, "run-3", "pipefail_c"); bundle(imp, null, "pipefail_d"); new File(imp, "notabundle").mkdirs();
            List<File> bl = G7PipeRepro.listBundles(dump, air, imp, new File(root.toFile(), "missing"), null, dump);
            List<String> n = new ArrayList<>(); for (File f : bl) n.add(f.getName());
            check("listBundles(roots): dump newest first, then aircapture, then drop-in; state file required; missing/null roots and duplicates ignored", n.equals(Arrays.asList("pipefail_b", "pipefail_a", "pipefail_c", "pipefail_d")));

            // ---- draw summary
            String out = "build: BUILT\nDRAW: COMPLETED: submit OK, fence signalled, 64x64 readback: 0 of 4095 pixels differ\nDRAW: FRAGMENT OUTPUT colour 0: NOT PROVEN - x\nDRAW: submit/fence = COMPLETED; y\nother\n";
            String ds = G7PipeRepro.drawSummary(out);
            check("drawSummary keeps the DRAW: verdict lines only", ds.contains("DRAW: COMPLETED") && ds.contains("NOT PROVEN") && !ds.contains("build:") && !ds.contains("other"));
            check("drawSummary without DRAW lines says so", G7PipeRepro.drawSummary("build: BUILT\n").contains("no DRAW: line"));

            // ---- run() with fake runners
            File logDir = Files.createDirectory(root.resolve("log")).toFile();
            Path d1 = Files.createDirectory(root.resolve("n1"));
            exe(d1, G7PipeRepro.LIB_NAME, "echo \"args: $*\"\nif [ -n \"$LAGFX_REPRO_DRAW\" ]; then echo ENV-LEAK; fi\necho 'DRAW: COMPLETED: submit OK, fence signalled'\nexit 1\n");
            File b1 = bundle(dump, "run-9", "pipefail_z");
            G7PipeRepro.Result r = G7PipeRepro.run(d1.toFile(), b1, false, false, null, logDir, new G7PipeRepro.Options().draw(true));
            check("run(draw): started, exit 1, header says draw on, draw summary, runner got --draw --draw-timeout 10000", r.started && r.exitCode == 1 && r.text.contains("draw=on(timeout 10000 ms)") && r.text.contains("g7-pipelinerepro-draw")
                && r.text.contains("args: " + b1.getPath() + " --draw --draw-timeout 10000"));
            check("run(draw): report saved in the files dir and a copy next to the bundle", r.file != null && r.file.isFile() && r.text.contains("copy next to the bundle")
                && Arrays.stream(b1.getParentFile().listFiles()).anyMatch(f -> f.getName().startsWith("pipefail_z-repro-system-") && f.getName().endsWith(".txt")));
            G7PipeRepro.Result r0 = G7PipeRepro.run(d1.toFile(), b1, false, false, null, logDir);
            check("run() without draw: no --draw, header says off", r0.text.contains("draw=off") && !r0.text.contains("--draw") && !r0.text.contains("g7-pipelinerepro-draw"));

            // ---- a hanging runner (a device lost in the draw can block the process): killed after the run timeout, bounded wall time, UI thread never involved
            Path d2 = Files.createDirectory(root.resolve("n2"));
            exe(d2, G7PipeRepro.LIB_NAME, "echo 'DRAW: FENCE NOT SIGNALLED within 10000 ms'\nsleep 60\n");
            int old = G7PipeRepro.runTimeoutS; G7PipeRepro.runTimeoutS = 2;
            long t0 = System.currentTimeMillis();
            G7PipeRepro.Result rh = G7PipeRepro.run(d2.toFile(), b1, false, false, null, logDir, new G7PipeRepro.Options().draw(true));
            long dt = System.currentTimeMillis() - t0; G7PipeRepro.runTimeoutS = old;
            check("hang: exit -2 within a few seconds, kill note, partial output kept", rh.exitCode == -2 && dt < 15_000 && rh.text.contains("강제 종료") && rh.text.contains("FENCE NOT SIGNALLED") && rh.text.contains("시간 초과"));
            check("hang: the result file is still written", rh.file != null && rh.file.isFile());

            // ---- cancel (activity destroy) while a draw runs
            Path d3 = Files.createDirectory(root.resolve("n3"));
            exe(d3, G7PipeRepro.LIB_NAME, "sleep 60\n");
            G7PipeRepro.Cancel cn = new G7PipeRepro.Cancel();
            new Thread(() -> { try { Thread.sleep(700); } catch (InterruptedException ignored) {} cn.cancel("test"); }).start();
            t0 = System.currentTimeMillis();
            G7PipeRepro.Result rc = G7PipeRepro.run(d3.toFile(), b1, false, false, null, logDir, new G7PipeRepro.Options().draw(true).cancel(cn));
            check("cancel: exit -6 promptly", rc.exitCode == -6 && System.currentTimeMillis() - t0 < 15_000);

            // ---- stage verdicts and the explicit experiment choice
            check("verdict none", G7PipeRepro.drawVerdict("hello\n").equals("NONE"));
            check("verdict build failed", G7PipeRepro.drawVerdict("DRAW: NOT RUN: the pipeline did not build (VkResult -13)").equals("BUILD_FAILED"));
            check("verdict submit failed", G7PipeRepro.drawVerdict("DRAW: SUBMIT FAILED (VkResult -4 VK_ERROR_DEVICE_LOST): x").equals("DEVICE_LOST"));
            check("verdict submit failed other", G7PipeRepro.drawVerdict("DRAW: SUBMIT FAILED (VkResult -1 VK_ERROR_OUT_OF_HOST_MEMORY): x").equals("SUBMIT_FAILED"));
            check("verdict fence timeout", G7PipeRepro.drawVerdict("DRAW: FENCE NOT SIGNALLED within 10000 ms").equals("FENCE_TIMEOUT"));
            check("verdict fence wait failed with device lost", G7PipeRepro.drawVerdict("DRAW: FENCE WAIT FAILED: VK_ERROR_DEVICE_LOST or another error (device_lost=1)").equals("DEVICE_LOST"));
            check("verdict fence wait failed, device NOT lost", G7PipeRepro.drawVerdict("DRAW: FENCE WAIT FAILED: VK_ERROR_DEVICE_LOST or another error (device_lost=0)").equals("FENCE_WAIT_FAILED_OTHER"));
            check("verdict completed + changed", G7PipeRepro.drawVerdict("DRAW: COMPLETED (x)\nDRAW: FRAGMENT OUTPUT colour 0: CHANGED (3 of 4)\nDRAW: FRAGMENT OUTPUT colour 1: NOT PROVEN - x").equals("COMPLETED_OUTPUT_CHANGED"));
            check("verdict completed, not proven", G7PipeRepro.drawVerdict("DRAW: COMPLETED (x)\nDRAW: FRAGMENT OUTPUT colour 0: NOT PROVEN - x").equals("COMPLETED_NOT_PROVEN"));
            check("verdict completed, unknown format", G7PipeRepro.drawVerdict("DRAW: COMPLETED (x)\nDRAW: FRAGMENT OUTPUT colour 0: UNKNOWN (VkFormat 9)").equals("COMPLETED_UNKNOWN"));
            check("verdict flags synthetic inputs", G7PipeRepro.drawVerdict("DRAW INPUTS: 3 SYNTHETIC of 5: this is NOT a reproduction\nDRAW: FENCE NOT SIGNALLED within 1 ms").contains("SYNTHETIC"));
            java.util.Map<String, String> envA = new HashMap<>(); envA.put("LAGFX_VK_NO_RASTER_ORDER", "1"); envA.put("LAGFX_X", "y");
            G7PipeRepro.prepareEnv(envA, "/x/libg7pipelinerepro.so", null, 0, false);
            check("env: inherited LAGFX_* removed by default", !envA.containsKey("LAGFX_VK_NO_RASTER_ORDER") && !envA.containsKey("LAGFX_X"));
            java.util.Map<String, String> envB = new HashMap<>(); envB.put("LAGFX_X", "y");
            G7PipeRepro.prepareEnv(envB, "/x/libg7pipelinerepro.so", null, 0, true);
            check("env: explicit raster-order choice set, nothing else survives", "1".equals(envB.get("LAGFX_VK_NO_RASTER_ORDER")) && !envB.containsKey("LAGFX_X"));
            check("process limit: default fence leaves the base limit, a 120 s fence extends it by 110 s, no draw = base", G7PipeRepro.procLimitS(true, 10_000) == G7PipeRepro.runTimeoutS && G7PipeRepro.procLimitS(true, 120_000) == G7PipeRepro.runTimeoutS + 110 && G7PipeRepro.procLimitS(false, 120_000) == G7PipeRepro.runTimeoutS);
            G7PipeRepro.Result rv = G7PipeRepro.run(d1.toFile(), b1, false, false, null, logDir, new G7PipeRepro.Options().draw(true).noRasterOrder(true));
            check("report header records env and draw verdict", rv.text.contains("env=LAGFX_VK_NO_RASTER_ORDER=1") && rv.text.contains("g7-pipelinerepro-draw-verdict:") && rv.text.contains("limits=process"));

            // ---- Render Replay capture (--capture / --capture-draw)
            File capA = new File(dump, "run-9/capture"); capA.mkdirs(); Files.write(new File(capA, "index.txt").toPath(), "cap_version 1\ncap_header foo\n".getBytes(StandardCharsets.UTF_8));
            File capBad = new File(dump, "run-9/badcap"); capBad.mkdirs(); Files.write(new File(capBad, "index.txt").toPath(), "nothing\n".getBytes(StandardCharsets.UTF_8));
            File capNo = new File(dump, "run-9/nocap"); capNo.mkdirs();
            check("hasCapture: needs index.txt with cap_header", G7PipeRepro.hasCapture(capA) && !G7PipeRepro.hasCapture(capBad) && !G7PipeRepro.hasCapture(capNo) && !G7PipeRepro.hasCapture(null));
            List<String> cc = G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true).capture(capA).captureDraw(7));
            check("capture args: --draw --capture <dir> --capture-draw 7 --draw-timeout last", cc.equals(Arrays.asList("/x/nativelib/libg7pipelinerepro.so", "/b/pipefail_1", "--draw", "--capture", capA.getPath(), "--capture-draw", "7", "--draw-timeout", "10000")));
            check("capture without draw number: no --capture-draw", !G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true).capture(capA)).contains("--capture-draw"));
            check("capture never in the ladder", !G7PipeRepro.buildCommand(lib, bnd, false, true, new G7PipeRepro.Options().draw(true).capture(capA)).contains("--capture"));
            check("default options: no --capture (library default stays)", !G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true)).contains("--capture"));
            check("captureError: ok / reduce / no draw / missing dir / no index / negative", G7PipeRepro.captureError(new G7PipeRepro.Options().draw(true).capture(capA), false) == null
                && G7PipeRepro.captureError(new G7PipeRepro.Options().draw(true).capture(capA), true) != null && G7PipeRepro.captureError(new G7PipeRepro.Options().capture(capA), false) != null
                && G7PipeRepro.captureError(new G7PipeRepro.Options().draw(true).capture(new File(root.toFile(), "nodir")), false) != null && G7PipeRepro.captureError(new G7PipeRepro.Options().draw(true).capture(capBad), false) != null
                && G7PipeRepro.captureError(new G7PipeRepro.Options().draw(true).capture(capA).captureDraw(-5), false) != null && G7PipeRepro.captureError(new G7PipeRepro.Options(), false) == null);
            File b9 = new File(dump, "run-9/pipefail_cap"); b9.mkdirs(); Files.write(new File(b9, "state").toPath(), new byte[]{1});
            List<String> lc = new ArrayList<>(); for (File f : G7PipeRepro.listCaptures(b9, dump, air, imp)) lc.add(f.getParentFile().getName() + "/" + f.getName());
            check("listCaptures: capture folders beside the bundle, no bad/empty ones, no duplicates", lc.equals(Arrays.asList("run-9/capture")));
            // fake runner that echoes its args and prints the library's DRAW INPUT lines
            Path d4 = Files.createDirectory(root.resolve("n4"));
            exe(d4, G7PipeRepro.LIB_NAME, "echo \"args: $*\"\n"
                + "echo 'DRAW INPUT vertex buffer 0                  REAL     : restored from capture draw 7'\n"
                + "echo 'DRAW INPUT texture binding 2                SYNTHETIC: no captured bytes'\n"
                + "echo 'DRAW INPUT sampler binding 3                REAL     : captured'\n"
                + "echo 'DRAW INPUT DEMOTED to SYNTHETIC: binding 1: buffer could not be created'\n"
                + "echo 'DRAW INPUTS: 2 SYNTHETIC of 3: this is NOT a reproduction of the recorded failure'\n"
                + "echo 'DRAW: COMPLETED: submit OK, fence signalled'\nexit 1\n");
            G7PipeRepro.Result rcap = G7PipeRepro.run(d4.toFile(), b9, false, false, null, logDir, new G7PipeRepro.Options().draw(true).capture(capA).captureDraw(7));
            check("run(capture): runner got --capture <dir> --capture-draw 7", rcap.started && rcap.text.contains("args: " + b9.getPath() + " --draw --capture " + capA.getPath() + " --capture-draw 7 --draw-timeout 10000"));
            check("run(capture): header records capture and capture-draw", rcap.text.contains("capture=" + capA.getPath() + " capture-draw=7") && rcap.text.indexOf("capture=") < rcap.text.indexOf("g7-pipelinerepro: exit="));
            String sumPart = rcap.text.substring(rcap.text.indexOf("g7-pipelinerepro-draw (exit code"), rcap.text.indexOf("args: "));
            check("run(capture): DRAW INPUT lines copied into the draw summary", sumPart.contains("DRAW INPUT vertex buffer 0") && sumPart.contains("DRAW INPUT DEMOTED") && sumPart.contains("DRAW INPUTS: 2 SYNTHETIC"));
            check("run(capture): 'inputs: 1 REAL / 2 SYNTHETIC' (a demoted REAL counts as SYNTHETIC) and NOT-a-reproduction flag", sumPart.contains("inputs: 1 REAL / 2 SYNTHETIC") && sumPart.contains("NOT a reproduction") && rcap.text.contains("SYNTHETIC inputs: not a reproduction"));
            check("drawInputs: all REAL", G7PipeRepro.drawInputs("DRAW INPUT a   REAL     : x\nDRAW INPUT b   REAL     : y\nDRAW INPUTS: all REAL: the draw uses only inputs restored from the bundle\n").contains("inputs: 2 REAL / 0 SYNTHETIC -> every listed input is REAL"));
            check("drawInputs: NONE counted separately, no line -> empty", G7PipeRepro.drawInputs("DRAW INPUT a   NONE     : x\n").contains("inputs: 0 REAL / 0 SYNTHETIC / 1 NONE") && G7PipeRepro.drawInputs("DRAW: COMPLETED\n").isEmpty());
            G7PipeRepro.Result rno = G7PipeRepro.run(d4.toFile(), b9, false, false, null, logDir, new G7PipeRepro.Options().draw(true));
            check("run(no capture): no --capture, header has no capture=", !rno.text.contains("--capture") && !rno.text.contains(" capture="));
            // refusals: nothing is started
            Path d5 = Files.createDirectory(root.resolve("n5")); File mark = new File(root.toFile(), "started"); exe(d5, G7PipeRepro.LIB_NAME, "touch " + mark.getPath() + "\nexit 0\n");
            G7PipeRepro.Result rb1 = G7PipeRepro.run(d5.toFile(), b9, false, false, null, logDir, new G7PipeRepro.Options().draw(true).capture(capBad));
            G7PipeRepro.Result rb2 = G7PipeRepro.run(d5.toFile(), b9, false, false, null, logDir, new G7PipeRepro.Options().draw(true).capture(new File(root.toFile(), "nodir")));
            G7PipeRepro.Result rb3 = G7PipeRepro.run(d5.toFile(), b9, false, false, null, logDir, new G7PipeRepro.Options().capture(capA));
            G7PipeRepro.Result rb4 = G7PipeRepro.run(d5.toFile(), b9, false, true, null, logDir, new G7PipeRepro.Options().draw(true).capture(capA));
            check("capture refusals (no index, missing dir, draw off, reduce): not started, nothing executed", !rb1.started && !rb2.started && !rb3.started && !rb4.started && !mark.exists());

            // ---- missing runner / bundle
            G7PipeRepro.Result rm = G7PipeRepro.run(root.resolve("none").toFile(), b1, false, false, null, logDir, new G7PipeRepro.Options().draw(true));
            check("no runner in the APK: not started", !rm.started && rm.file == null);
        } finally { rm(root.toFile()); }
        System.out.println(fails == 0 ? "G7PIPEREPRODRAW OK" : "G7PIPEREPRODRAW FAILED");
        System.exit(fails == 0 ? 0 : 1);
    }
}
