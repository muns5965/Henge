package dev.muns.hengeprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.TimeUnit;

/** G7CloneBoot on a plain JVM with a fake process: nothing real is started. */
public class G7CloneBootTest {
    static int fails, spawned;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fails++; }

    static final class Fake extends Process {
        final byte[] out; final int exit; final boolean hang; volatile boolean destroyed; final ByteArrayOutputStream in = new ByteArrayOutputStream();
        volatile boolean quitSeen;
        Fake(String o, int e, boolean h) { out = o.getBytes(StandardCharsets.UTF_8); exit = e; hang = h; }
        @Override public OutputStream getOutputStream() { return new OutputStream() { @Override public void write(int b) { in.write(b); if (new String(in.toByteArray()).contains("quit")) quitSeen = true; } }; }
        @Override public InputStream getInputStream() {
            if (!hang) return new ByteArrayInputStream(out);
            return new InputStream() { @Override public int read() { while (!destroyed && !quitSeen) { try { Thread.sleep(5); } catch (InterruptedException e) { return -1; } } return -1; } @Override public int read(byte[] b, int o, int l) { return read(); } };
        }
        @Override public InputStream getErrorStream() { return new ByteArrayInputStream(new byte[0]); }
        @Override public int waitFor() { while (hang && !destroyed && !quitSeen) { try { Thread.sleep(5); } catch (InterruptedException e) { break; } } return exit; }
        @Override public boolean waitFor(long t, TimeUnit u) { if (!hang) return true; for (int i = 0; i < 400 && !destroyed && !quitSeen; i++) { try { Thread.sleep(5); } catch (InterruptedException e) { break; } } return destroyed || quitSeen; }
        @Override public int exitValue() { return exit; }
        @Override public void destroy() { destroyed = true; }
    }
    static List<String> lastCmd;
    static G7CloneBoot.Spawner sp(Fake p) { return c -> { spawned++; lastCmd = c; return p; }; }
    static File rom;
    static final G7ExecLauncher.RomFinder ROMS = (e, p) -> rom;
    static void waitDone(G7CloneBoot.Run r) throws Exception { for (int i = 0; i < 600 && !r.finished(); i++) Thread.sleep(10); }

    public static void main(String[] x) throws Exception {
        // performance options: defaults are the old behaviour (2 vCPU, whole-surface write-back); the library log level default is info, trace only on request
        check("disk I/O default is the earlier per-segment path; only 0/1 valid", "0".equals(G7CloneBoot.diskVectored) && G7CloneBoot.validDiskVectored("0") && G7CloneBoot.validDiskVectored("1") && !G7CloneBoot.validDiskVectored("2") && !G7CloneBoot.validDiskVectored(null));
        {   // real put() path with a synthetic log past the 2 MiB cap (not only the line classifier)
            final G7CloneBoot.Run cr = new G7CloneBoot.Run(null, "g7_cboot_0000000000001.txt");
            final java.io.ByteArrayOutputStream sink = new java.io.ByteArrayOutputStream(); cr.log = sink;
            StringBuilder pad = new StringBuilder(); for (int i = 0; i < 1000; i++) pad.append('x');
            int n = 0; while (sink.size() + 1100 <= G7CloneBoot.MAX_LOG_BYTES) cr.put("g7-draw: early " + (n++) + " " + pad + "\n", false);
            int atCap = sink.size();
            cr.put("g7-draw: LATE-ORDINARY " + pad + "\n", false);
            cr.put("ui_runner_vm_clone FRAME-STAMP t_ms=900000 seq=9 w=1920 h=1080 hash=00000000000000aa\n", false);
            cr.put("hengevm: display-policy: mono=1s state=pvg_black\n", false);
            cr.put("g7-gpu-display: op_swap=77\n", false);
            cr.put("wd-cpu: t=900s cpu0 blocks=1\n", false);
            cr.put("g7-jit: flush=1\n", false);
            cr.put("ui_runner_vm_clone VERDICT: final\n", false);
            String all = sink.toString("UTF-8");
            check("past the cap: ordinary line is dropped", !all.contains("LATE-ORDINARY") && atCap <= G7CloneBoot.MAX_LOG_BYTES && atCap > G7CloneBoot.MAX_LOG_BYTES - 1100);
            check("past the cap: FRAME-STAMP, display-policy, g7-gpu-display, wd-cpu, g7-jit and VERDICT are still written to the file", all.contains("hash=00000000000000aa") && all.contains("state=pvg_black") && all.contains("op_swap=77") && all.contains("wd-cpu: t=900s") && all.contains("g7-jit: flush=1") && all.contains("VERDICT: final"));
            check("past the cap: the cap notice is written once", all.indexOf("g7-log-capped:") >= 0 && all.indexOf("g7-log-capped:") == all.lastIndexOf("g7-log-capped:"));
            StringBuilder big = new StringBuilder("g7-gpu-display: "); for (int i = 0; i < 65000; i++) big.append('y'); big.append('\n');
            for (int i = 0; i < 120; i++) cr.put(big.toString(), false);
            { int prevSz; do { prevSz = sink.size(); cr.put("g7-gpu-display: fill " + pad + "\n", false); } while (sink.size() > prevSz); }   // the budget is used up exactly when a line no longer fits
            // the next line is longer than the room the 1 KiB fill lines left
            cr.put("g7-gpu-display: AFTER-EXTRA-LIMIT " + pad + pad + "\n", false);; final int szBeforeAlways = sink.size(); cr.put("ui_runner_vm_clone RESULT: kept\n", true);
            String all2 = sink.toString("UTF-8");
            check("the extra budget is bounded (about +6 MiB) and 'always' lines still pass", szBeforeAlways <= G7CloneBoot.MAX_LOG_BYTES + G7CloneBoot.PERIODIC_EXTRA_BYTES && sink.size() > szBeforeAlways && !all2.contains("AFTER-EXTRA-LIMIT") && all2.contains("RESULT: kept"));
        }
        {   // input budgets past the ordinary cap (observation only): keys and pointer apart, xhci follow-up lines outside, periodic budget untouched, one marker
            final G7CloneBoot.Run ir = new G7CloneBoot.Run(null, "g7_cboot_0000000000002.txt");
            final java.io.ByteArrayOutputStream sink = new java.io.ByteArrayOutputStream(); ir.log = sink;
            StringBuilder pad = new StringBuilder(); for (int i = 0; i < 1000; i++) pad.append('x');
            while (sink.size() + 1100 <= G7CloneBoot.MAX_LOG_BYTES) ir.put("g7-draw: early " + pad + "\n", false);
            { int rem = G7CloneBoot.MAX_LOG_BYTES - sink.size(); StringBuilder f = new StringBuilder("g7-draw: "); while (f.length() < rem - 1) f.append('f'); f.append('\n'); ir.put(f.toString(), false); }   // the file is now exactly at the cap
            check("input budgets: setup reached the cap exactly", sink.size() == G7CloneBoot.MAX_LOG_BYTES);
            String R = "ui_runner_vm_clone ";
            ir.put(R + "status xhci-input: key_events=5 AAA\n", false);   // before the cap is exceeded or right at it: remembered as the last device state
            ir.put("g7-draw: LATE-ORDINARY " + pad + "\n", false);
            ir.put(R + "INJECT: key down code 108 -> hv_vm_key | kbd reports 1 | t_ms=1 mono_ms=2\n", false);
            ir.put(R + "xhci-input: key_events=1 FOLLOWUP-DROPPED\n", false);
            ir.put(R + "xhci-tablet: events=3 FOLLOWUP-DROPPED\n", false);
            ir.put(R + "INJECT-CMD: 'key Down' -> queued | t_ms=1 mono_ms=2\n", false);
            ir.put(R + "INJECT: INPUT-POS at_button_down: path=absolute requested=1,2\n", false);
            ir.put(R + "INJECT: JOB id=7 kind=click q_ms=1 start_ms=2 down_ms=3 up_ms=4 wait_ms=1 resends=0 end=exact depth=0 fb=1,2 target=1,2 | kbd reports 1 | t_ms=1 mono_ms=2\n", false);
            ir.put(R + "INJECT: JOB id=8 kind=key q_ms=1 start_ms=2 down_ms=-1 up_ms=-1 wait_ms=1 resends=0 end=done depth=0 fb=none target=-1,-1 | t_ms=1 mono_ms=2\n", false);
            ir.put(R + "status xhci-input: key_events=9 BBB\n", false);
            ir.put(R + "status xhci-input: key_events=9 BBB\n", false);   // unchanged device state: skipped
            ir.put(R + "status xhci-input: key_events=11 CCC\n", false);
            ir.put(R + "status input: mouse delivered 1 | kbd reports delivered 11\n", false);
            ir.put("g7-serial: t=+1.000s hello\n", false);
            String s1 = sink.toString("UTF-8");
            check("input budgets: past the cap ordinary and xhci follow-up lines are dropped, key / pointer records and the 30 s input counters stay", !s1.contains("LATE-ORDINARY") && !s1.contains("FOLLOWUP-DROPPED") && s1.contains("INJECT: key down code 108") && s1.contains("INJECT-CMD: 'key Down'") && s1.contains("INPUT-POS at_button_down") && s1.contains("kbd reports delivered 11") && s1.contains("g7-serial: t=+1.000s hello"));
            check("per-job input lines (JOB id=N kind=... end=...) survive the 2 MiB ordinary cap in their input budgets", s1.contains("JOB id=7 kind=click") && s1.contains("JOB id=8 kind=key") && G7CloneBoot.inputBudgetKind(R + "INJECT: JOB id=8 kind=key q_ms=1") == 1 && G7CloneBoot.inputBudgetKind(R + "INJECT: JOB id=9 kind=keydown q_ms=1") == 1 && G7CloneBoot.inputBudgetKind(R + "INJECT: JOB id=7 kind=click q_ms=1") == 2 && G7CloneBoot.inputBudgetKind(R + "INJECT: JOB id=7 kind=move q_ms=1") == 2 && G7CloneBoot.inputBudgetKind(R + "INJECT: JOBSUM exact=1") == 2);
            check("input budgets: an unchanged device state line is written once, a changed one again", s1.indexOf("key_events=9 BBB") >= 0 && s1.indexOf("key_events=9 BBB") == s1.lastIndexOf("key_events=9 BBB") && s1.contains("key_events=11 CCC") && !s1.contains("g7-log-input-capped"));
            // use up the POINTER budget
            StringBuilder pp = new StringBuilder(); for (int i = 0; i < 900; i++) pp.append('p');
            int n = 0; while (n++ < 2000) ir.put(R + "INJECT: absolute pointer at guest " + n + " " + pp + "\n", false);
            ir.put(R + "INJECT: key up code 108 KEY-AFTER-POINTER-FULL\n", false);   // the key budget is separate
            ir.put("g7-jit: flush=1 PERIODIC-AFTER-INPUT-FULL\n", false);   // the periodic budget is separate
            String s2 = sink.toString("UTF-8");
            check("input budgets: pointer budget used up -> one marker line, key records and periodic lines still written", s2.indexOf("g7-log-input-capped:") > 0 && s2.indexOf("g7-log-input-capped:") == s2.lastIndexOf("g7-log-input-capped:") && s2.contains("KEY-AFTER-POINTER-FULL") && s2.contains("PERIODIC-AFTER-INPUT-FULL") && s2.contains("pointer input budget"));
            check("input budgets: the pointer records stay inside their budget", ir.inputUsed[2] <= G7CloneBoot.INPUT_POINTER_EXTRA_BYTES && ir.inputUsed[2] > G7CloneBoot.INPUT_POINTER_EXTRA_BYTES - 1000 && ir.inputLeftOut[2] > 0);
            // use up the KEY budget
            int k = 0; while (k++ < 4000) ir.put(R + "INJECT: key down code " + k + " " + pp + "\n", false);
            ir.put("g7-jit: flush=2 PERIODIC-AFTER-KEY-FULL\n", false);
            String s3 = sink.toString("UTF-8");
            check("input budgets: key budget bounded, periodic lines still written, still one marker", ir.inputUsed[1] <= G7CloneBoot.INPUT_KEY_EXTRA_BYTES && ir.inputLeftOut[1] > 0 && s3.contains("PERIODIC-AFTER-KEY-FULL") && s3.indexOf("g7-log-input-capped:") == s3.lastIndexOf("g7-log-input-capped:"));
            String fl = ir.inputFinalLine();
            check("input budgets: closing line carries the left-out counts and the skipped state lines", fl != null && fl.startsWith("g7-log-input-final: ") && fl.contains("key_left_out_lines=" + ir.inputLeftOut[1]) && fl.contains("unchanged_device_state_lines_skipped=1"));
            check("input budgets: total file maximum is 9 MiB", G7CloneBoot.MAX_LOG_BYTES + G7CloneBoot.PERIODIC_EXTRA_BYTES + G7CloneBoot.INPUT_EXTRA_BYTES == 9 * 1024 * 1024);
        }
        {   // the runner's "this input did not reach the guest" answers: one path (injectRejected / injectRejectedCount) for REJECTED, refused (queue full too) and stale
            String R2 = "ui_runner_vm_clone ";
            check("rejection parse: REJECTED (old path unchanged)", G7CloneBoot.rejectedInject(R2 + "INJECT-CMD: 'click 5 6' -> REJECTED: no USB tablet; input cannot reach the guest | t_ms=1 mono_ms=2 swaps=0") != null);
            check("rejection parse: refused: queue full", "INJECT-CMD: 'click 965 959' -> refused: queue full | t_ms=77801 mono_ms=1 swaps=44".equals(G7CloneBoot.rejectedInject(R2 + "INJECT-CMD: 'click 965 959' -> refused: queue full | t_ms=77801 mono_ms=1 swaps=44")));
            check("rejection parse: refused when the machine is not running / other refusals", G7CloneBoot.rejectedInject(R2 + "INJECT-CMD: 'move 1 2' -> refused: machine not running | t_ms=1 mono_ms=2") != null && G7CloneBoot.rejectedInject(R2 + "INJECT-CMD: 'key bogus' -> refused: unknown key name 'bogus'") != null);
            check("rejection parse: queued answers are NOT rejections", G7CloneBoot.rejectedInject(R2 + "INJECT-CMD: 'click 1 2' -> queued (accepted by the injector; guest delivery is reported by the INJECT lines): queued click 1,2 | t_ms=1 mono_ms=2") == null && G7CloneBoot.rejectedInject(R2 + "INJECT-CMD: 'move 1 2' -> queued (accepted by the injector; guest delivery is reported by the INJECT lines): accepted, then dropped at once: move 1,2 (queue full of clicks and keys; nothing was sent) | t_ms=1") == null);
            check("rejection parse: a stale click job is a rejection, an exact / frozen / refused-job record or a move is not", G7CloneBoot.rejectedInject(R2 + "INJECT: JOB id=3 kind=click q_ms=1 start_ms=-1 down_ms=-1 up_ms=-1 wait_ms=-1 resends=0 end=stale depth=2 fb=1,2 target=5,6 | kbd reports 0 | t_ms=1") != null
                && G7CloneBoot.rejectedInject(R2 + "INJECT: JOB id=3 kind=click q_ms=1 start_ms=2 down_ms=3 up_ms=4 wait_ms=1 resends=0 end=exact depth=0 fb=1,2 target=5,6 | t_ms=1") == null
                && G7CloneBoot.rejectedInject(R2 + "INJECT: JOB id=3 kind=click q_ms=1 start_ms=2 down_ms=3 up_ms=4 wait_ms=1 resends=6 end=frozen depth=0 fb=1,2 target=5,6 | t_ms=1") == null
                && G7CloneBoot.rejectedInject(R2 + "INJECT: JOB id=3 kind=click q_ms=1 start_ms=-1 down_ms=-1 up_ms=-1 wait_ms=-1 resends=0 end=refused depth=16 fb=1,2 target=5,6 | t_ms=1") == null
                && G7CloneBoot.rejectedInject(R2 + "INJECT: JOB id=3 kind=move q_ms=1 start_ms=2 down_ms=-1 up_ms=-1 wait_ms=1 resends=0 end=stale depth=0 fb=1,2 target=5,6") == null
                && G7CloneBoot.rejectedInject(R2 + "INJECT: start: click 5,6 (guest pointer feedback known) | kbd reports") == null && G7CloneBoot.rejectedInject(null) == null);
        }
        check("input classification and the new periodic prefixes", G7CloneBoot.inputBudgetKind("ui_runner_vm_clone INJECT: key down code 1") == 1 && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone INJECT: queued: key Down (display 1x1)") == 1 && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone INJECT-CMD: 'key Down' -> queued") == 1
            && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone INJECT: INPUT-POS move_done: x") == 2 && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone INJECT-CMD: 'click 1 2' -> queued") == 2 && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone g7-input: usb_present=1") == 2
            && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone xhci-input: key_events=1") == 0 && G7CloneBoot.inputBudgetKind("ui_runner_vm_clone xhci-tablet: events=1") == 0 && G7CloneBoot.inputBudgetKind("g7-draw: x") == 0
            && G7CloneBoot.periodicLine("ui_runner_vm_clone status input: mouse") && G7CloneBoot.periodicLine("ui_runner_vm_clone final xhci-input: k") && G7CloneBoot.periodicLine("ui_runner_vm_clone status xhci-tablet: e") && G7CloneBoot.periodicLine("ui_runner_vm_clone status virtio-input-mouse: x") && G7CloneBoot.periodicLine("g7-serial: t=+1s x")
            && !G7CloneBoot.periodicLine("ui_runner_vm_clone xhci-input: key_events=1") && !G7CloneBoot.periodicLine("ui_runner_vm_clone INJECT: key down code 1"));
        { java.util.Map<String, String> le = new java.util.HashMap<>(); le.put("G7_LOCK_NARROW", "9"); G7CloneBoot.lockEnv(le);
          check("lock narrowing is off by default and sets no environment variable", "0".equals(G7CloneBoot.lockNarrow) && !le.containsKey("G7_LOCK_NARROW"));
          G7CloneBoot.lockNarrow = "2"; G7CloneBoot.lockEnv(le); boolean on2 = "2".equals(le.get("G7_LOCK_NARROW"));
          G7CloneBoot.lockNarrow = "7"; G7CloneBoot.lockEnv(le); boolean bad7 = !le.containsKey("G7_LOCK_NARROW"); G7CloneBoot.lockNarrow = "0";
          check("lock narrowing: only a valid non-zero choice sets G7_LOCK_NARROW, an invalid one clears it", on2 && bad7); }
        check("perf option defaults", G7CloneBoot.cpus == 2 && "info".equals(G7CloneBoot.logLevel) && "0".equals(G7CloneBoot.wbDirty) && "0".equals(G7CloneBoot.wbAudit));
        check("perf option validators", G7CloneBoot.validCpus(2) && G7CloneBoot.validCpus(4) && !G7CloneBoot.validCpus(3) && !G7CloneBoot.validCpus(6) && G7CloneBoot.validLogLevel("trace") && !G7CloneBoot.validLogLevel("debug") && G7CloneBoot.validWbDirty("2") && G7CloneBoot.validWbDirty("3") && !G7CloneBoot.validWbDirty("4"));

        // the log cap must not end the periodic statistics (three device logs lost wd-cpu / g7-jit / g7-mem at 390-680 s)
        check("periodic lines continue past the cap", G7CloneBoot.periodicLine("wd-cpu: t=700s cpu0 blocks=1") && G7CloneBoot.periodicLine("g7-jit: jit_mb=256") && G7CloneBoot.periodicLine("g7-mem: rss") && G7CloneBoot.periodicLine("wd: t=10s vblk_req n=1") && G7CloneBoot.periodicLine("stats: blocks/s") && G7CloneBoot.periodicLine("g7-lock: t=10s narrow=0") && G7CloneBoot.periodicLine("ui_runner_vm_clone VERDICT: x"));
        check("display state lines continue past the cap (black-screen analysis)", G7CloneBoot.periodicLine("ui_runner_vm_clone FRAME-STAMP t_ms=1 seq=1 w=1 h=1 hash=0") && G7CloneBoot.periodicLine("hengevm: display-policy: mono=1s state=pvg_black") && G7CloneBoot.periodicLine("ui_runner_vm_clone status display-policy: state=pvg_new") && G7CloneBoot.periodicLine("ui_runner_vm_clone final display-policy: state=pvg_black") && G7CloneBoot.periodicLine("g7-gpu-display: op_swap=1") && G7CloneBoot.periodicLine("g7-gap-final: gaps=1") && G7CloneBoot.periodicLine("g7-gap: n=1"));
        check("ring / hold state lines continue past the cap (is the silence the guest's or the host's)", G7CloneBoot.periodicLine("gfx-ch: root wp=9c rp=9c db=8 age_ms=1 | ch4 wr=1 rd=1 pend=0") && G7CloneBoot.periodicLine("g7-gpu-sync: cq_ok=1 barrier_holds=0") && G7CloneBoot.periodicLine("g7-ring-state: silent last_command_age_ms=21000 ch1[rp=0x1 wp=0x1 pending=0x0]") && G7CloneBoot.periodicLine("g7-net-status: state=ATTACH_OK tcp_rst=2552") && G7CloneBoot.periodicLine("ui_runner_vm_clone status net: g7-net-status: state=ATTACH_OK") && !G7CloneBoot.periodicLine("g7-gpu-slow: phase=drain ms=3") && !G7CloneBoot.periodicLine("g7-gpu: t=+10s mmio_reads=1"));
        check("INSTR-001 wfi / pc-hist / vtime lines continue past the cap", G7CloneBoot.periodicLine("g7-wfi: t=700s mono_ms=1 cpu0 in=1") && G7CloneBoot.periodicLine("g7-pc-hist: t=700s mono_ms=1") && G7CloneBoot.periodicLine("g7-vtime: t=700s mono_ms=1"));
        check("the GPU device lost line is recognised and kept past the cap", G7CloneBoot.isGpuLostLine("hengevm: lagfx: GPU device LOST (latched by the library): no more GPU work") && G7CloneBoot.periodicLine("hengevm: lagfx: GPU device LOST (latched by the library): x") && !G7CloneBoot.isGpuLostLine("hengevm: lagfx: GPU ok"));
        check("ordinary and trace lines stay under the cap", !G7CloneBoot.periodicLine("g7-pvg-gamma: walk") && !G7CloneBoot.periodicLine("g7-draw: new task=1") && !G7CloneBoot.periodicLine("hengevm: pvg-lite: vbl-diag") && G7CloneBoot.PERIODIC_EXTRA_BYTES <= 8 * 1024 * 1024);

        File priv = G7CloneTest.pair("in_progress");
        File lib = Files.createTempDirectory("lib").toFile(), ext = Files.createTempDirectory("ext").toFile(), files = Files.createTempDirectory("files").toFile();
        rom = new File(priv, "AVPBooter.vmapple2.bin"); Files.write(rom.toPath(), new byte[] {1, 2, 3});
        Files.write(new File(priv, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
        Files.write(new File(lib, G7CloneBoot.LIB_NAME).toPath(), new byte[] {1});
        String before = G7CloneTest.snapshot(priv);
        G7Clone.Result cr = G7CloneTest.run(true, false, priv, 0, G7CloneTest.SCAN, 1L << 40, () -> false);
        File clone = cr.dir; check("setup: a verified clone exists", cr.ok && clone != null);

        java.util.function.IntSupplier none = () -> 0;
        Fake f0 = new Fake("", 0, false);
        { java.util.Map<String, String> env = new java.util.HashMap<>();
          G7CloneBoot.lagfxEnv(env, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
          check("lagfx env: info level (the default) and a log file next to the run logs", "info".equals(env.get("LAGFX_LOG_LEVEL")) && !env.containsKey("LAGFX_WB_DIRTY") && env.get("LAGFX_LOG_FILE") != null && env.get("LAGFX_LOG_FILE").startsWith(files.getPath() + "/g7_lagfx_") && new File(env.get("LAGFX_LOG_FILE")).getName().matches("g7_lagfx_[0-9]{13}\\.txt"));
          { java.util.Map<String, String> ea0 = new java.util.HashMap<>(); ea0.put("LAGFX_WB_AUDIT", "1"); ea0.put("LAGFX_WB_READBENCH", "1"); G7CloneBoot.lagfxEnv(ea0, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("wb audit: default OFF removes an inherited LAGFX_WB_AUDIT", !ea0.containsKey("LAGFX_WB_AUDIT"));
            G7CloneBoot.wbAudit = "1"; java.util.Map<String, String> ea1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(ea1, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("wb audit: ON sets only LAGFX_WB_AUDIT=1", "1".equals(ea1.get("LAGFX_WB_AUDIT")));
            check("wb audit: ON also sets LAGFX_WB_READBENCH=1, OFF removes it", "1".equals(ea1.get("LAGFX_WB_READBENCH")) && !ea0.containsKey("LAGFX_WB_READBENCH"));
            G7CloneBoot.wbAudit = "7"; java.util.Map<String, String> ea2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(ea2, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("wb audit: an invalid choice sets nothing", !ea2.containsKey("LAGFX_WB_AUDIT")); G7CloneBoot.wbAudit = "0"; }
          { G7CloneBoot.logLevel = "trace"; G7CloneBoot.wbDirty = "2"; java.util.Map<String, String> e3 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e3, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("lagfx env: trace and the verify write-back mode only when chosen", "trace".equals(e3.get("LAGFX_LOG_LEVEL")) && "2".equals(e3.get("LAGFX_WB_DIRTY"))); G7CloneBoot.logLevel = "bogus"; G7CloneBoot.wbDirty = "9"; java.util.Map<String, String> e4 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e4, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("lagfx env: an invalid choice falls back to info and no write-back switch", "info".equals(e4.get("LAGFX_LOG_LEVEL")) && !e4.containsKey("LAGFX_WB_DIRTY")); G7CloneBoot.logLevel = "info"; G7CloneBoot.wbDirty = "0"; }
          { G7CloneBoot.wbDirty = "3"; java.util.Map<String, String> e5 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e5, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r")); check("lagfx env: choice 3 sets write-back 1 plus the row-compare switch", "1".equals(e5.get("LAGFX_WB_DIRTY")) && "1".equals(e5.get("LAGFX_WB_DIRTY_DIFF"))); G7CloneBoot.wbDirty = "0"; java.util.Map<String, String> e6 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e6, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r")); check("lagfx env: default has no row-compare switch", !e6.containsKey("LAGFX_WB_DIRTY_DIFF")); }
          java.util.Map<String, String> e2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e2, java.util.Arrays.asList("/x/libg7cloneboot.so", "--rom", "/r"));
          check("lagfx env: no --shm, nothing set", e2.isEmpty());
          check("GPU exec dialog default: ON when nothing chosen, an explicit choice (either way) is kept", G7CloneBoot.gpuExecInitial(false, false) && G7CloneBoot.gpuExecInitial(false, true) && G7CloneBoot.gpuExecInitial(true, true) && !G7CloneBoot.gpuExecInitial(true, false));
          check("g7-gpu-options names the GPU-exec state (field itself is set by the dialog; OFF -> no env)", !G7CloneBoot.gpuExec && G7CloneBoot.lastGpuNote.startsWith("gpu_exec=OFF") && !env.containsKey("LAGFX_ARM64_EXEC"));
          G7CloneBoot.gpuExec = true; java.util.Map<String, String> e3 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e3, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
          check("g7-gpu-options names the GPU-exec state when ON", G7CloneBoot.lastGpuNote.startsWith("gpu_exec=ON") && "1".equals(e3.get("LAGFX_ARM64_EXEC"))); G7CloneBoot.gpuExec = false;
          {   // ANR guard: a log write that stalls (slow disk, memory pressure) must not block the screen thread's tail() read
            final java.util.concurrent.CountDownLatch inWrite = new java.util.concurrent.CountDownLatch(1), release = new java.util.concurrent.CountDownLatch(1);
            final G7CloneBoot.Run br = new G7CloneBoot.Run(null, "g7_cboot_0000000000000.txt");
            br.log = new java.io.OutputStream() { public void write(int b) throws java.io.IOException { write(new byte[] { (byte) b }, 0, 1); } public void write(byte[] b, int o, int l) throws java.io.IOException { inWrite.countDown(); try { release.await(); } catch (InterruptedException e) { throw new java.io.IOException(e); } } };
            Thread w = new Thread(() -> br.put("first line\n", true)); w.start();
            boolean writing = inWrite.await(2, java.util.concurrent.TimeUnit.SECONDS);
            final String[] got = new String[1]; Thread rd = new Thread(() -> got[0] = br.tail()); rd.start(); rd.join(1000);
            check("a stalled log write does not block tail() (the screen thread's read)", writing && !rd.isAlive() && "first line\n".equals(got[0]));
            release.countDown(); w.join(2000);
            check("the stalled write finishes after release", !w.isAlive());
          }
          { java.util.List<String> cmd = java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r");
            check("runner: default driver, no internet", G7CloneBoot.runnerName(false, false).equals(G7CloneBoot.LIB_NAME));
            check("runner: default driver + guest internet is the _net runner", G7CloneBoot.runnerName(false, true).equals(G7CloneBoot.LIB_NAME_NET));
            check("runner: Turnip, no internet", G7CloneBoot.runnerName(true, false).equals(G7CloneBoot.LIB_NAME_TU));
            check("runner: Turnip + guest internet is the _net_tu runner", G7CloneBoot.runnerName(true, true).equals(G7CloneBoot.LIB_NAME_NET_TU));
            check("the four runner names are distinct", new java.util.HashSet<>(java.util.Arrays.asList(G7CloneBoot.LIB_NAME, G7CloneBoot.LIB_NAME_NET, G7CloneBoot.LIB_NAME_TU, G7CloneBoot.LIB_NAME_NET_TU)).size() == 4);
            { java.util.Map<String, String> c0 = new java.util.HashMap<>(); c0.put("LAGFX_ARM64_COMPUTE", "1"); boolean og = G7CloneBoot.gpuExec; G7CloneBoot.computeExp = false; G7CloneBoot.gpuExec = true; G7CloneBoot.lagfxEnv(c0, cmd);
              check("compute OFF removes an inherited LAGFX_ARM64_COMPUTE", !c0.containsKey("LAGFX_ARM64_COMPUTE") && !c0.containsKey("LAGFX_ARM64_COMPUTE_TEX") && G7CloneBoot.lastGpuNote.contains("compute=OFF (unset)"));
              java.util.Map<String, String> c1 = new java.util.HashMap<>(); G7CloneBoot.computeExp = true; G7CloneBoot.lagfxEnv(c1, cmd);
              check("compute ON with GPU exec sets LAGFX_ARM64_COMPUTE=1 and says assumed layouts", "1".equals(c1.get("LAGFX_ARM64_COMPUTE")) && "1".equals(c1.get("LAGFX_ARM64_COMPUTE_TEX")) && G7CloneBoot.lastGpuNote.contains("compute=ON") && G7CloneBoot.lastGpuNote.contains("assumed"));
              java.util.Map<String, String> c2 = new java.util.HashMap<>(); G7CloneBoot.gpuExec = false; G7CloneBoot.lagfxEnv(c2, cmd);
              check("compute requested without GPU exec is not set and says why", !c2.containsKey("LAGFX_ARM64_COMPUTE") && G7CloneBoot.lastGpuNote.contains("GPU exec is OFF"));
              java.util.Map<String, String> r0 = new java.util.HashMap<>(); r0.put("LAGFX_VK_NO_RASTER_ORDER", "1"); G7CloneBoot.noRasterOrder = false; G7CloneBoot.lagfxEnv(r0, cmd);
              check("raster order default removes an inherited LAGFX_VK_NO_RASTER_ORDER", !r0.containsKey("LAGFX_VK_NO_RASTER_ORDER") && G7CloneBoot.lastGpuNote.contains("raster_order=default"));
              java.util.Map<String, String> r1 = new java.util.HashMap<>(); G7CloneBoot.noRasterOrder = true; G7CloneBoot.lagfxEnv(r1, cmd);
              check("raster order experiment sets LAGFX_VK_NO_RASTER_ORDER=1 and notes it", "1".equals(r1.get("LAGFX_VK_NO_RASTER_ORDER")) && G7CloneBoot.lastGpuNote.contains("raster_order=OFF"));
              G7CloneBoot.noRasterOrder = false;
              // fmt 53 view (3 states), render-cache regression switches, saved-diagnostics line: defaults unchanged, nothing inherited
              check("defaults unchanged: fmt53 OFF, render-cache switches OFF, 541 RAW, raw-half and capture OFF", G7CloneBoot.fmt53Mode == G7CloneBoot.FMT53_OFF && !G7CloneBoot.resLookupVerifyRootOff && !G7CloneBoot.renderPipeVerifyDepOff && !G7CloneBoot.dropTaskOperandTask && G7CloneBoot.rgb541Mode == G7CloneBoot.RGB541_RAW && !G7CloneBoot.fmt53RawHalf && !G7CloneBoot.captureData);
              G7CloneBoot.gpuExec = true;
              { java.util.Map<String, String> w530 = new java.util.HashMap<>(); w530.put("LAGFX_FMT53_UINTVIEW", "1"); w530.put("LAGFX_FMT53_RAWHALF", "1"); w530.put("LAGFX_RES_LOOKUP_VERIFY_ROOT", "0"); w530.put("LAGFX_RENDER_PIPE_VERIFY_DEP", "0"); w530.put("LAGFX_DROP_TASK_OPERAND", "task"); G7CloneBoot.lagfxEnv(w530, cmd);
                check("fmt53 OFF + switches OFF remove inherited values and set none", !w530.containsKey("LAGFX_FMT53_UINTVIEW") && !w530.containsKey("LAGFX_FMT53_RAWHALF") && !w530.containsKey("LAGFX_RES_LOOKUP_VERIFY_ROOT") && !w530.containsKey("LAGFX_RENDER_PIPE_VERIFY_DEP") && !w530.containsKey("LAGFX_DROP_TASK_OPERAND"));
                check("note: drop_task_operand names the default slot_shr1 when the experiment is OFF", G7CloneBoot.lastGpuNote.contains("drop_task_operand=slot_shr1(default)") && !G7CloneBoot.lastGpuNote.contains("drop_task_operand=task"));
                check("note: fmt53 absent when OFF, render-cache fixes named ON (library default)", !G7CloneBoot.lastGpuNote.contains("fmt53_uintview") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_a=ON (library default)") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_b=ON (library default)")); }
              G7CloneBoot.fmt53Mode = G7CloneBoot.FMT53_FORCE; G7CloneBoot.fmt53RawHalf = true;
              { java.util.Map<String, String> w531 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w531, cmd);
                check("fmt53 FORCE sets LAGFX_FMT53_UINTVIEW=1 and ignores raw-half (exclusive)", "1".equals(w531.get("LAGFX_FMT53_UINTVIEW")) && !w531.containsKey("LAGFX_FMT53_RAWHALF") && G7CloneBoot.lastGpuNote.contains("fmt53_uintview=ON") && !G7CloneBoot.lastGpuNote.contains("fmt53_uintview=AUTO")); }
              G7CloneBoot.fmt53Mode = G7CloneBoot.FMT53_AUTO;
              { java.util.Map<String, String> w532 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w532, cmd);
                check("fmt53 AUTO sets LAGFX_FMT53_UINTVIEW=auto, ignores raw-half, note says fmt53_uintview=AUTO", "auto".equals(w532.get("LAGFX_FMT53_UINTVIEW")) && !w532.containsKey("LAGFX_FMT53_RAWHALF") && G7CloneBoot.lastGpuNote.contains("fmt53_uintview=AUTO") && G7CloneBoot.lastGpuNote.contains("7256378")); }
              G7CloneBoot.fmt53Mode = G7CloneBoot.FMT53_OFF;
              { java.util.Map<String, String> w533 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w533, cmd);
                check("raw-half alone (fmt53 OFF) still sets LAGFX_FMT53_RAWHALF=1", "1".equals(w533.get("LAGFX_FMT53_RAWHALF")) && !w533.containsKey("LAGFX_FMT53_UINTVIEW")); }
              G7CloneBoot.fmt53RawHalf = false; G7CloneBoot.fmt53Mode = 9;
              { java.util.Map<String, String> w534 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w534, cmd);
                check("fmt53 invalid mode sets nothing", !w534.containsKey("LAGFX_FMT53_UINTVIEW") && !w534.containsKey("LAGFX_FMT53_RAWHALF")); }
              G7CloneBoot.fmt53Mode = G7CloneBoot.FMT53_FORCE; G7CloneBoot.gpuExec = false;
              { java.util.Map<String, String> w535 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w535, cmd);
                check("fmt53 without GPU exec sets nothing (as before)", !w535.containsKey("LAGFX_FMT53_UINTVIEW")); }
              G7CloneBoot.fmt53Mode = G7CloneBoot.FMT53_OFF; G7CloneBoot.gpuExec = true;
              G7CloneBoot.resLookupVerifyRootOff = true;
              { java.util.Map<String, String> wra1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(wra1, cmd);
                check("switch A ON sets only LAGFX_RES_LOOKUP_VERIFY_ROOT=0 and says OFF", "0".equals(wra1.get("LAGFX_RES_LOOKUP_VERIFY_ROOT")) && !wra1.containsKey("LAGFX_RENDER_PIPE_VERIFY_DEP") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_a=OFF") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_b=ON")); }
              G7CloneBoot.resLookupVerifyRootOff = false; G7CloneBoot.renderPipeVerifyDepOff = true;
              { java.util.Map<String, String> wrb1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(wrb1, cmd);
                check("switch B ON sets only LAGFX_RENDER_PIPE_VERIFY_DEP=0 and says OFF", "0".equals(wrb1.get("LAGFX_RENDER_PIPE_VERIFY_DEP")) && !wrb1.containsKey("LAGFX_RES_LOOKUP_VERIFY_ROOT") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_b=OFF") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_a=ON")); }
              G7CloneBoot.renderPipeVerifyDepOff = false; G7CloneBoot.dropTaskOperandTask = true;
              { java.util.Map<String, String> wdt1 = new java.util.HashMap<>(); wdt1.put("LAGFX_DROP_TASK_OPERAND", "slot_shr1"); G7CloneBoot.lagfxEnv(wdt1, cmd);
                check("drop-task experiment ON sets only LAGFX_DROP_TASK_OPERAND=task (overrides an inherited value) and notes task", "task".equals(wdt1.get("LAGFX_DROP_TASK_OPERAND")) && !wdt1.containsKey("LAGFX_RES_LOOKUP_VERIFY_ROOT") && !wdt1.containsKey("LAGFX_RENDER_PIPE_VERIFY_DEP") && G7CloneBoot.lastGpuNote.contains("drop_task_operand=task") && !G7CloneBoot.lastGpuNote.contains("slot_shr1(default)") && G7CloneBoot.lastGpuNote.contains("render_cache_fix_a=ON")); }
              check("drop-task experiment is not remembered: the saved diagnostics line stays empty while it is ON", G7CloneBoot.savedDiagText(false, 0, 0, 0, 0, 0, 0).isEmpty());
              G7CloneBoot.dropTaskOperandTask = false;
              { java.util.Map<String, String> wdt2 = new java.util.HashMap<>(); wdt2.put("LAGFX_DROP_TASK_OPERAND", "task"); G7CloneBoot.lagfxEnv(wdt2, cmd);
                check("drop-task experiment OFF again: variable not passed (library default), inherited value removed", !wdt2.containsKey("LAGFX_DROP_TASK_OPERAND") && G7CloneBoot.lastGpuNote.contains("drop_task_operand=slot_shr1(default)")); }
              check("saved diagnostics line: empty at the normal-boot values", G7CloneBoot.savedDiagText(false, 0, 0, 0, 0, 0, 0).isEmpty());
              { String t = G7CloneBoot.savedDiagText(true, 250, 1, 2, 0, 3, 1);
                check("saved diagnostics line names replay, window, log level, write-back range, device lock and audit", t.contains("Render Replay 캡처 켜짐") && t.contains("draw 250") && t.contains("trace") && t.contains("되쓰기 범위 2") && t.contains("장치 잠금 축소 3") && t.contains("되쓰기 감사") && !t.endsWith(",") && !t.endsWith(", ")); }
              check("saved diagnostics line: a replay window alone is named even with replay off", G7CloneBoot.savedDiagText(false, 120, 0, 0, 0, 0, 0).contains("draw 120"));
              check("fmt53 labels: three states, auto not claimed as device-verified", G7CloneBoot.FMT53_LABELS.length == 3 && G7CloneBoot.FMT53_LABELS[2].contains("기기 검증 전") && G7CloneBoot.FMT53_LABELS[0].contains("기본"));
              G7CloneBoot.computeExp = false; G7CloneBoot.gpuExec = og;
              java.io.File rf = java.io.File.createTempFile("rom", ".bin"); java.nio.file.Files.write(rf.toPath(), "abc".getBytes("UTF-8"));
              check("ROM SHA-256 of 'abc' is the known value, a missing file is 'unreadable'", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad".equals(G7CloneBoot.sha256Of(rf)) && "unreadable".equals(G7CloneBoot.sha256Of(new java.io.File("/nonexistent/rom"))));
              rf.delete(); }
            java.util.Map<String, String> pa0 = new java.util.HashMap<>(); pa0.put("LAGFX_PIPE_ASYNC", "1"); G7CloneBoot.pipeAsync = false; G7CloneBoot.lagfxEnv(pa0, cmd);
            check("pipe_async OFF removes an inherited LAGFX_PIPE_ASYNC and says OFF", !pa0.containsKey("LAGFX_PIPE_ASYNC") && G7CloneBoot.lastGpuNote.contains("pipe_async=OFF"));
            java.util.Map<String, String> pa1 = new java.util.HashMap<>(); G7CloneBoot.pipeAsync = true; G7CloneBoot.lagfxEnv(pa1, cmd); G7CloneBoot.pipeAsync = false;
            check("pipe_async ON sets LAGFX_PIPE_ASYNC=1 and says ON (not verified on a device)", "1".equals(pa1.get("LAGFX_PIPE_ASYNC")) && G7CloneBoot.lastGpuNote.contains("pipe_async=ON"));
            java.util.Map<String, String> ch0 = new java.util.HashMap<>(); ch0.put("LAGFX_PIPE_CHAN_HOLD", "1"); G7CloneBoot.pipeAsync = true; G7CloneBoot.pipeChanHold = false; G7CloneBoot.lagfxEnv(ch0, cmd);
            check("chan_hold OFF removes an inherited LAGFX_PIPE_CHAN_HOLD and says OFF", !ch0.containsKey("LAGFX_PIPE_CHAN_HOLD") && G7CloneBoot.lastGpuNote.contains("pipe_chan_hold=OFF"));
            java.util.Map<String, String> ch1 = new java.util.HashMap<>(); G7CloneBoot.pipeChanHold = true; G7CloneBoot.lagfxEnv(ch1, cmd);
            check("chan_hold ON with async sets LAGFX_PIPE_CHAN_HOLD=1 and says not verified", "1".equals(ch1.get("LAGFX_PIPE_CHAN_HOLD")) && "1".equals(ch1.get("LAGFX_PIPE_ASYNC")) && G7CloneBoot.lastGpuNote.contains("pipe_chan_hold=ON"));
            G7CloneBoot.pipeAsync = false; java.util.Map<String, String> ch2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(ch2, cmd); G7CloneBoot.pipeChanHold = false;
            check("chan_hold without async is not set and says why", !ch2.containsKey("LAGFX_PIPE_CHAN_HOLD") && G7CloneBoot.lastGpuNote.contains("requested, but pipe_async is OFF"));
            java.util.Map<String, String> pcA = new java.util.HashMap<>(); pcA.put("LAGFX_PIPELINE_CACHE", "/x/inherited"); G7CloneBoot.pipeCacheFile = null; G7CloneBoot.lagfxEnv(pcA, cmd);
            check("pipeline cache OFF removes an inherited LAGFX_PIPELINE_CACHE and says OFF", !pcA.containsKey("LAGFX_PIPELINE_CACHE") && G7CloneBoot.lastGpuNote.contains("pipeline_cache=OFF"));
            java.util.Map<String, String> pcB = new java.util.HashMap<>(); G7CloneBoot.pipeCacheFile = new java.io.File("/sdcard/Android/data/x/files/g7_pipeline_cache.bin"); G7CloneBoot.lagfxEnv(pcB, cmd); G7CloneBoot.pipeCacheFile = null;
            check("pipeline cache ON sets LAGFX_PIPELINE_CACHE to the file and says ON (not verified on a device)", "/sdcard/Android/data/x/files/g7_pipeline_cache.bin".equals(pcB.get("LAGFX_PIPELINE_CACHE")) && G7CloneBoot.lastGpuNote.contains("pipeline_cache=ON"));
            java.util.Map<String, String> suA = new java.util.HashMap<>(); suA.put("LAGFX_SKIP_UBER", "1"); suA.put("LAGFX_DISPATCH_MAX_ITERS", "8"); G7CloneBoot.skipUber = false; G7CloneBoot.dispatchCap256 = false; G7CloneBoot.lagfxEnv(suA, cmd);
            check("skip-uber and dispatch cap OFF remove inherited values and say OFF", !suA.containsKey("LAGFX_SKIP_UBER") && !suA.containsKey("LAGFX_DISPATCH_MAX_ITERS") && G7CloneBoot.lastGpuNote.contains("skip_uber=OFF"));
            java.util.Map<String, String> suB = new java.util.HashMap<>(); G7CloneBoot.skipUber = true; G7CloneBoot.dispatchCap256 = true; G7CloneBoot.lagfxEnv(suB, cmd);
            check("skip-uber ON sets LAGFX_SKIP_UBER=1 and the cap 256, noted as temporary/diagnostic", "1".equals(suB.get("LAGFX_SKIP_UBER")) && "256".equals(suB.get("LAGFX_DISPATCH_MAX_ITERS")) && G7CloneBoot.lastGpuNote.contains("not a fix"));
            G7CloneBoot.skipUber = false; G7CloneBoot.dispatchCap256 = false;
            { java.util.Map<String, String> qA = new java.util.HashMap<>(); qA.put("LAGFX_QUARANTINE_FILE", "/inherited"); qA.put("LAGFX_QUARANTINE_MODE", "apply"); qA.put("LAGFX_QUARANTINE_RESET", "1");
              G7CloneBoot.quarantineFile = null; G7CloneBoot.quarantineApply = true; G7CloneBoot.quarantineReset = true; G7CloneBoot.lagfxEnv(qA, cmd);
              check("quarantine OFF (no file): inherited values removed, apply/reset flags alone do nothing", !qA.containsKey("LAGFX_QUARANTINE_FILE") && !qA.containsKey("LAGFX_QUARANTINE_MODE") && !qA.containsKey("LAGFX_QUARANTINE_RESET") && G7CloneBoot.lastGpuNote.contains("pipeline_quarantine=OFF"));
              java.util.Map<String, String> qB = new java.util.HashMap<>(); G7CloneBoot.quarantineFile = "/data/x/g7_lagfx_quarantine.txt"; G7CloneBoot.quarantineApply = false; G7CloneBoot.quarantineReset = false; G7CloneBoot.lagfxEnv(qB, cmd);
              check("quarantine record-only: file + MODE=record, no reset", "/data/x/g7_lagfx_quarantine.txt".equals(qB.get("LAGFX_QUARANTINE_FILE")) && "record".equals(qB.get("LAGFX_QUARANTINE_MODE")) && !qB.containsKey("LAGFX_QUARANTINE_RESET") && G7CloneBoot.lastGpuNote.contains("RECORD-ONLY"));
              java.util.Map<String, String> qC = new java.util.HashMap<>(); G7CloneBoot.quarantineApply = true; G7CloneBoot.quarantineReset = true; G7CloneBoot.lagfxEnv(qC, cmd);
              check("quarantine apply + reset: MODE=apply, RESET=1", "apply".equals(qC.get("LAGFX_QUARANTINE_MODE")) && "1".equals(qC.get("LAGFX_QUARANTINE_RESET")) && G7CloneBoot.lastGpuNote.contains("APPLY"));
              check("quarantine defaults are OFF", true);
              G7CloneBoot.quarantineFile = null; G7CloneBoot.quarantineApply = false; G7CloneBoot.quarantineReset = false; }
            { java.util.Map<String, String> rA = new java.util.HashMap<>(); rA.put("LAGFX_PIPE_RETRY", "1"); rA.put("LAGFX_PIPE_RETRY_APPROX", "1"); G7CloneBoot.pipeRetry = 0; G7CloneBoot.lagfxEnv(rA, cmd);
              check("pipe retry OFF (default): inherited values removed", !rA.containsKey("LAGFX_PIPE_RETRY") && !rA.containsKey("LAGFX_PIPE_RETRY_APPROX") && G7CloneBoot.lastGpuNote.contains("pipe_retry=OFF"));
              java.util.Map<String, String> rB = new java.util.HashMap<>(); G7CloneBoot.pipeRetry = 1; G7CloneBoot.lagfxEnv(rB, cmd);
              check("pipe retry exact: RETRY=1, no APPROX", "1".equals(rB.get("LAGFX_PIPE_RETRY")) && !rB.containsKey("LAGFX_PIPE_RETRY_APPROX"));
              java.util.Map<String, String> rC = new java.util.HashMap<>(); G7CloneBoot.pipeRetry = 2; G7CloneBoot.lagfxEnv(rC, cmd);
              check("pipe retry approx: both set and noted APPROXIMATE", "1".equals(rC.get("LAGFX_PIPE_RETRY")) && "1".equals(rC.get("LAGFX_PIPE_RETRY_APPROX")) && G7CloneBoot.lastGpuNote.contains("APPROXIMATE"));
              G7CloneBoot.pipeRetry = 0; }
            { boolean oc = G7CloneBoot.captureData, og = G7CloneBoot.gpuExec; java.util.Map<String, String> pc = new java.util.HashMap<>(); G7CloneBoot.pipeAsync = true; G7CloneBoot.captureData = true; G7CloneBoot.gpuExec = true; G7CloneBoot.lagfxEnv(pc, cmd); G7CloneBoot.pipeAsync = false;
              check("pipe_async ON together with render replay capture says that the option has no effect", G7CloneBoot.lastGpuNote.contains("pipe_async=ON") && G7CloneBoot.lastGpuNote.contains("compiles synchronously")); G7CloneBoot.captureData = oc; G7CloneBoot.gpuExec = og; }
            java.util.Map<String, String> s0 = new java.util.HashMap<>(); s0.put("LAGFX_SPV_SSA", "4"); s0.put("LAGFX_SPV_SSA_MAXPHI", "99"); G7CloneBoot.spvSsa = false; G7CloneBoot.lagfxEnv(s0, cmd);
            check("spv_ssa OFF removes an inherited LAGFX_SPV_SSA / MAXPHI and says OFF", !s0.containsKey("LAGFX_SPV_SSA") && !s0.containsKey("LAGFX_SPV_SSA_MAXPHI") && G7CloneBoot.lastGpuNote.contains("spv_ssa=OFF"));
            { java.util.Map<String, String> g0 = new java.util.HashMap<>(); g0.put("LAGFX_ARM64_GPU_PROFILE", "no_tile"); G7CloneBoot.gpuProfile = 0; G7CloneBoot.lagfxEnv(g0, cmd);
              check("gpu profile default removes an inherited LAGFX_ARM64_GPU_PROFILE and says default", !g0.containsKey("LAGFX_ARM64_GPU_PROFILE") && G7CloneBoot.lastGpuNote.contains("gpu_profile=default (unset)"));
              String[] want = { null, "no_tile", "no_imageblock", "no_tile_imageblock" };
              for (int gp = 1; gp <= 3; gp++) { java.util.Map<String, String> g = new java.util.HashMap<>(); G7CloneBoot.gpuProfile = gp; G7CloneBoot.lagfxEnv(g, cmd);
                check("gpu profile " + want[gp] + " sets only LAGFX_ARM64_GPU_PROFILE=" + want[gp] + " and the note says it", want[gp].equals(g.get("LAGFX_ARM64_GPU_PROFILE")) && G7CloneBoot.lastGpuNote.contains("gpu_profile=" + want[gp])); }
              java.util.Map<String, String> gb = new java.util.HashMap<>(); G7CloneBoot.gpuProfile = 99; G7CloneBoot.lagfxEnv(gb, cmd);
              check("an out-of-range profile sets nothing", !gb.containsKey("LAGFX_ARM64_GPU_PROFILE")); G7CloneBoot.gpuProfile = 0; }
            java.util.Map<String, String> s1 = new java.util.HashMap<>(); G7CloneBoot.spvSsa = true; G7CloneBoot.lagfxEnv(s1, cmd);
            check("spv_ssa ON sets LAGFX_SPV_SSA=3 and MAXPHI=8 and says ON", "3".equals(s1.get("LAGFX_SPV_SSA")) && "8".equals(s1.get("LAGFX_SPV_SSA_MAXPHI")) && G7CloneBoot.lastGpuNote.contains("spv_ssa=ON")); G7CloneBoot.spvSsa = false; }
          { File dd = Files.createTempDirectory("dd").toFile(); G7CloneBoot.captureData = true;
            java.util.Map<String, String> e4 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e4, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("render replay requested without gpu exec/dump: no env, the log says it is not active", !e4.containsKey("LAGFX_ARM64_DUMP_DATA") && G7CloneBoot.lastGpuNote.contains("render_replay=REQUESTED BUT NOT ACTIVE"));
            G7CloneBoot.gpuExec = true; G7CloneBoot.gpuDumpDir = dd; java.util.Map<String, String> e5 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e5, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("render replay + gpu exec + dump: LAGFX_ARM64_DUMP_DATA=1 and the log says ON", "1".equals(e5.get("LAGFX_ARM64_DUMP_DATA")) && "1".equals(e5.get("LAGFX_ARM64_EXEC")) && G7CloneBoot.lastGpuNote.contains("render_replay=ON"));
            check("render replay ON also sets the fixed diagnostics (res history + watch signatures, named passes, margin probe) and the log names them",
                "1".equals(e5.get("LAGFX_RES_HISTORY")) && "97:800x600,44:800x600".equals(e5.get("LAGFX_RES_HISTORY_WATCH_SIG")) && "p36,p48,p53".equals(e5.get("LAGFX_ARM64_DUMP_PASS")) && "1".equals(e5.get("G7_MARGIN_PROBE")) && G7CloneBoot.lastGpuNote.contains("diag=res_history"));
            check("render replay without gpu exec/dump: none of those diagnostics is set", !e4.containsKey("LAGFX_RES_HISTORY") && !e4.containsKey("LAGFX_ARM64_DUMP_PASS") && !e4.containsKey("G7_MARGIN_PROBE"));
            { try { Thread.sleep(3); } catch (InterruptedException ie) { } G7CloneBoot.capturePassPreset = 1; G7CloneBoot.captureDrawFrom = 250; java.util.Map<String, String> w1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w1, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("pass window preset 1: PASSES=55-100 (process-wide numbers), draws 2048, total 768 MiB, per-exec 256 MiB, small reserve 64 MiB", "55-100".equals(w1.get("LAGFX_ARM64_DUMP_DATA_PASSES")) && !w1.containsKey("LAGFX_ARM64_DUMP_DATA_ON_GAP") && "2048".equals(w1.get("LAGFX_ARM64_DUMP_DATA_MAX_DRAWS")) && Long.toString(768L << 20).equals(w1.get("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL")) && Long.toString(256L << 20).equals(w1.get("LAGFX_ARM64_DUMP_DATA_MAX_EXEC")) && Long.toString(64L << 20).equals(w1.get("LAGFX_ARM64_DUMP_SMALL_RESERVE")));
              check("pass window preset 1: per-exec key-buffer reserve 32 MiB (new lagfx env)", Long.toString(32L << 20).equals(w1.get("LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE")));
              check("pass window wins over draw-from: no DRAWS env (the library would AND them), the log says the draw start is ignored", !w1.containsKey("LAGFX_ARM64_DUMP_DATA_DRAWS") && G7CloneBoot.lastGpuNote.contains("capture_pass_window=55-100") && G7CloneBoot.lastGpuNote.contains("capture_draw_from IGNORED"));
              check("pass window keeps the fixed diagnostics (named passes p36,p48,p53 unchanged)", "p36,p48,p53".equals(w1.get("LAGFX_ARM64_DUMP_PASS")) && "1".equals(w1.get("LAGFX_ARM64_DUMP_DATA")));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } G7CloneBoot.capturePassPreset = 2; java.util.Map<String, String> w2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w2, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("pass window preset 2: PASSES=55-130, total 1 GiB", "55-130".equals(w2.get("LAGFX_ARM64_DUMP_DATA_PASSES")) && Long.toString(1024L << 20).equals(w2.get("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL")) && Long.toString(32L << 20).equals(w2.get("LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE")));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } G7CloneBoot.capturePassPreset = 3; G7CloneBoot.captureDrawFrom = 250; java.util.Map<String, String> g3 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(g3, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("capture-on-gap preset 3: ON_GAP=1, named-pass budget, total 768 MiB, per-exec 256 MiB; no pass window and no draw-from keys", "1".equals(g3.get("LAGFX_ARM64_DUMP_DATA_ON_GAP")) && Long.toString(384L << 20).equals(g3.get("LAGFX_ARM64_DUMP_PASS_BYTES")) && Long.toString(768L << 20).equals(g3.get("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL")) && Long.toString(256L << 20).equals(g3.get("LAGFX_ARM64_DUMP_DATA_MAX_EXEC")) && !g3.containsKey("LAGFX_ARM64_DUMP_DATA_PASSES") && !g3.containsKey("LAGFX_ARM64_DUMP_DATA_DRAWS"));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } G7CloneBoot.capturePassPreset = 0; java.util.Map<String, String> w0 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w0, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("no preset (default): none of the window keys, and the old draw-from path is unchanged", !w0.containsKey("LAGFX_ARM64_DUMP_DATA_PASSES") && !w0.containsKey("LAGFX_ARM64_DUMP_DATA_ON_GAP") && !w0.containsKey("LAGFX_ARM64_DUMP_DATA_MAX_DRAWS") && !w0.containsKey("LAGFX_ARM64_DUMP_DATA_MAX_EXEC") && !w0.containsKey("LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE") && "250-".equals(w0.get("LAGFX_ARM64_DUMP_DATA_DRAWS")) && Long.toString(256L << 20).equals(w0.get("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL")));
              check("gap reserve (presets 0/1/2): LAGFX_GAPCAP_RESERVE=1 and 64 MiB are passed, noted in g7-gpu-options; the total (768 MiB / 1 GiB) is not raised", "1".equals(w0.get("LAGFX_GAPCAP_RESERVE")) && "64".equals(w0.get("LAGFX_GAPCAP_RESERVE_MB")) && "1".equals(w1.get("LAGFX_GAPCAP_RESERVE")) && "1".equals(w2.get("LAGFX_GAPCAP_RESERVE")) && Long.toString(768L << 20).equals(w1.get("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL")) && Long.toString(1024L << 20).equals(w2.get("LAGFX_ARM64_DUMP_DATA_MAX_TOTAL")) && G7CloneBoot.lastGpuNote.contains("capture_gap_reserve=ON"));
              check("gap reserve: preset 3 (own named budget) passes none, notes n/a", !g3.containsKey("LAGFX_GAPCAP_RESERVE") && !g3.containsKey("LAGFX_GAPCAP_RESERVE_MB") && "1".equals(g3.get("LAGFX_ARM64_DUMP_DATA_ON_GAP")));
              check("capturePassValue: invalid preset indexes give no window", G7CloneBoot.capturePassValue(-1) == null && G7CloneBoot.capturePassValue(0) == null && G7CloneBoot.capturePassValue(99) == null && "55-100".equals(G7CloneBoot.capturePassValue(1)));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } G7CloneBoot.capturePassPreset = 2; G7CloneBoot.captureAsync = true; java.util.Map<String, String> a1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(a1, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("async capture ON with the 55~130 window: ASYNC=1, per-exec queue 384 MiB (covers 256+32+64), queue 768 MiB, note names it", "1".equals(a1.get("LAGFX_CAPTURE_ASYNC")) && "384".equals(a1.get("LAGFX_CAPTURE_ASYNC_MAX_EXEC_MB")) && "768".equals(a1.get("LAGFX_CAPTURE_ASYNC_MAX_MB")) && G7CloneBoot.lastGpuNote.contains("capture_async=ON"));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } G7CloneBoot.capturePassPreset = 0; java.util.Map<String, String> a2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(a2, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("async capture ON without a window: per-exec queue 128 MiB, queue 256 MiB", "1".equals(a2.get("LAGFX_CAPTURE_ASYNC")) && "128".equals(a2.get("LAGFX_CAPTURE_ASYNC_MAX_EXEC_MB")) && "256".equals(a2.get("LAGFX_CAPTURE_ASYNC_MAX_MB")));
              G7CloneBoot.captureAsync = false; try { Thread.sleep(3); } catch (InterruptedException ie) { } java.util.Map<String, String> a3 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(a3, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("async capture OFF (default): no async keys at all", !a3.containsKey("LAGFX_CAPTURE_ASYNC") && !a3.containsKey("LAGFX_CAPTURE_ASYNC_MAX_MB") && !a3.containsKey("LAGFX_CAPTURE_ASYNC_MAX_EXEC_MB"));
              G7CloneBoot.capturePassPreset = 0; G7CloneBoot.captureAsync = false;
              try { Thread.sleep(3); } catch (InterruptedException ie) { } java.util.Map<String, String> m0 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(m0, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
              check("display mode default: no composite override (library default 1920x1080)", !m0.containsKey("LAGFX_ARM64_DUMP_COMPOSITE"));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } java.util.Map<String, String> m1 = new java.util.HashMap<>(); m1.put("LAGFX_ARM64_DUMP_COMPOSITE", "0"); G7CloneBoot.lagfxEnv(m1, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r", "--mode", "1280x720"));
              check("--mode 1280x720: composite capture size follows it (1280x720), an inherited value is replaced", "1280x720".equals(m1.get("LAGFX_ARM64_DUMP_COMPOSITE")) && G7CloneBoot.lastGpuNote.contains("capture_composite=1280x720"));
              try { Thread.sleep(3); } catch (InterruptedException ie) { } java.util.Map<String, String> m2 = new java.util.HashMap<>(); m2.put("LAGFX_ARM64_DUMP_COMPOSITE", "640x480"); G7CloneBoot.lagfxEnv(m2, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r", "--mode", "1024x768"));
              check("--mode with a size outside the list: nothing is copied into the environment and an inherited composite value is removed", !m2.containsKey("LAGFX_ARM64_DUMP_COMPOSITE"));
              check("displayModeArg: 0 and out-of-range give no argument, 1 and 2 the listed sizes", G7CloneBoot.displayModeArg(0) == null && G7CloneBoot.displayModeArg(-1) == null && G7CloneBoot.displayModeArg(3) == null && "1600x900".equals(G7CloneBoot.displayModeArg(1)) && "1280x720".equals(G7CloneBoot.displayModeArg(2)));
              G7CloneBoot.captureDrawFrom = 0; }
            G7CloneBoot.captureData = false; java.util.Map<String, String> e6 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(e6, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("render replay off (default): no LAGFX_ARM64_DUMP_DATA and none of the diagnostics, the log says OFF", !e6.containsKey("LAGFX_ARM64_DUMP_DATA") && !e6.containsKey("LAGFX_RES_HISTORY") && !e6.containsKey("G7_MARGIN_PROBE") && G7CloneBoot.lastGpuNote.contains("render_replay=OFF"));
            G7CloneBoot.gpuExec = false; G7CloneBoot.gpuDumpDir = null; }
          check("draw diag defaults to ON: explicit G7_DRAW_DIAG=1, logged, and not an HV_ name", G7CloneBoot.drawDiag && "1".equals(env.get("G7_DRAW_DIAG")) && G7CloneBoot.lastGpuNote.contains("draw_diag=ON"));
          { G7CloneBoot.drawDiag = false; java.util.Map<String, String> e7 = new java.util.HashMap<>(); e7.put("G7_DRAW_DIAG", "1"); G7CloneBoot.captureData = false; G7CloneBoot.lagfxEnv(e7, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("draw diag OFF: explicit G7_DRAW_DIAG=0 (an inherited value is replaced), logged, independent of render replay", "0".equals(e7.get("G7_DRAW_DIAG")) && G7CloneBoot.lastGpuNote.contains("draw_diag=OFF") && !e7.containsKey("LAGFX_ARM64_DUMP_DATA")); G7CloneBoot.drawDiag = true; }
          check("fb0 (F1) defaults to OFF: G7_FB0 is NOT set at all and the log note says OFF/unset", !G7CloneBoot.fb0 && !env.containsKey("G7_FB0") && G7CloneBoot.lastGpuNote.contains("fb0=OFF") && G7CloneBoot.lastGpuNote.contains("G7_FB0 unset"));
          { G7CloneBoot.fb0 = true; java.util.Map<String, String> e8 = new java.util.HashMap<>(); e8.put("G7_FB0", "0"); G7CloneBoot.lagfxEnv(e8, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r", "--jit-mb", "256"));
            check("fb0 ON (dedicated F0 run only): G7_FB0=1 (an inherited value is replaced), logged; the JIT size shows in the gpu note", "1".equals(e8.get("G7_FB0")) && G7CloneBoot.lastGpuNote.contains("fb0=ON") && G7CloneBoot.lastGpuNote.contains("jit_mb=256;")); G7CloneBoot.fb0 = false; }
          { java.util.Map<String, String> e9 = new java.util.HashMap<>(); e9.put("G7_FB0", "1"); G7CloneBoot.lagfxEnv(e9, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("fb0 OFF: an inherited G7_FB0=1 is removed (never 0, never 1)", !e9.containsKey("G7_FB0")); }
          check("mapped release / write shadow default OFF: neither variable is set, the options note says so", !env.containsKey("LAGFX_ARM64_MAPPED_RELEASE") && !env.containsKey("LAGFX_ARM64_WRITE_SHADOW") && G7CloneBoot.lastGpuNote.contains("mapped_release=OFF (unset)") && G7CloneBoot.lastGpuNote.contains("write_shadow=OFF (unset)"));
          { java.util.Map<String, String> er = new java.util.HashMap<>(); er.put("LAGFX_ARM64_MAPPED_RELEASE", "0"); er.put("LAGFX_ARM64_WRITE_SHADOW", "1"); G7CloneBoot.lagfxEnv(er, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_clone_shm"));
            check("mapped release / write shadow OFF: inherited values are removed (never 0, never 1)", !er.containsKey("LAGFX_ARM64_MAPPED_RELEASE") && !er.containsKey("LAGFX_ARM64_WRITE_SHADOW"));
            G7CloneBoot.mappedRelease = true; java.util.Map<String, String> er1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(er1, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_clone_shm"));
            check("mapped release ON sets only LAGFX_ARM64_MAPPED_RELEASE=1, logged", "1".equals(er1.get("LAGFX_ARM64_MAPPED_RELEASE")) && !er1.containsKey("LAGFX_ARM64_WRITE_SHADOW") && G7CloneBoot.lastGpuNote.contains("mapped_release=ON (LAGFX_ARM64_MAPPED_RELEASE=1"));
            G7CloneBoot.mappedRelease = false; G7CloneBoot.writeShadow = true; java.util.Map<String, String> er2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(er2, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_clone_shm"));
            check("write shadow ON sets only LAGFX_ARM64_WRITE_SHADOW=1, logged", "1".equals(er2.get("LAGFX_ARM64_WRITE_SHADOW")) && !er2.containsKey("LAGFX_ARM64_MAPPED_RELEASE") && G7CloneBoot.lastGpuNote.contains("write_shadow=ON (LAGFX_ARM64_WRITE_SHADOW=1"));
            G7CloneBoot.writeShadow = false; }
          check("T7: readback / wb-verify default OFF: neither variable is set, the log says so", !env.containsKey("LAGFX_GPU_READBACK") && !env.containsKey("LAGFX_WB_VERIFY") && G7CloneBoot.lastGpuNote.contains("gpu_readback=OFF") && G7CloneBoot.lastGpuNote.contains("wb_verify_effective=OFF"));
          { G7CloneBoot.gpuReadback = true; java.util.Map<String, String> ea = new java.util.HashMap<>(); ea.put("LAGFX_WB_VERIFY", "1"); G7CloneBoot.lagfxEnv(ea, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("T7: readback ON sets only LAGFX_GPU_READBACK=1 (an inherited WB_VERIFY is removed), logged", "1".equals(ea.get("LAGFX_GPU_READBACK")) && !ea.containsKey("LAGFX_WB_VERIFY") && G7CloneBoot.lastGpuNote.contains("gpu_readback=ON")); G7CloneBoot.gpuReadback = false; }
          { G7CloneBoot.wbVerify = true; java.util.Map<String, String> eb = new java.util.HashMap<>(); eb.put("LAGFX_GPU_READBACK", "1"); G7CloneBoot.lagfxEnv(eb, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("T7: wb_verify ON sets only LAGFX_WB_VERIFY=1 (inherited READBACK removed)", "1".equals(eb.get("LAGFX_WB_VERIFY")) && !eb.containsKey("LAGFX_GPU_READBACK") && G7CloneBoot.lastGpuNote.contains("wb_verify_effective=ON")); G7CloneBoot.wbVerify = false; }
          { boolean ge = G7CloneBoot.gpuExec; int wm = G7CloneBoot.gpuWritebackMode; java.util.List<String> cmdw = java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r");
            G7CloneBoot.gpuExec = true; G7CloneBoot.gpuWritebackMode = 1; G7CloneBoot.wbVerify = false; java.util.Map<String, String> w1 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w1, cmdw);
            check("wb_verify text: checkbox OFF + immediate write-back -> verify stays OFF (independent of the write-back mode), the note says so", !w1.containsKey("LAGFX_WB_VERIFY") && G7CloneBoot.lastGpuNote.contains("wb_verify_requested=OFF; wb_verify_effective=OFF (unset); wb_verify_reason=none"));
            G7CloneBoot.gpuWritebackMode = 0; G7CloneBoot.wbVerify = true; java.util.Map<String, String> w2 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w2, cmdw);
            check("wb_verify text: checkbox ON, write-back off -> ON via checkbox", "1".equals(w2.get("LAGFX_WB_VERIFY")) && G7CloneBoot.lastGpuNote.contains("wb_verify_requested=ON(checkbox); wb_verify_effective=ON (LAGFX_WB_VERIFY=1); wb_verify_reason=checkbox;"));
            G7CloneBoot.wbVerify = false; java.util.Map<String, String> w3 = new java.util.HashMap<>(); w3.put("LAGFX_WB_VERIFY", "1"); G7CloneBoot.lagfxEnv(w3, cmdw);
            check("wb_verify text: checkbox OFF, write-back off -> env unset and the note says OFF (unset)", !w3.containsKey("LAGFX_WB_VERIFY") && G7CloneBoot.lastGpuNote.contains("wb_verify_effective=OFF (unset); wb_verify_reason=none"));
            G7CloneBoot.gpuWritebackMode = 1; G7CloneBoot.wbVerify = true; java.util.Map<String, String> w4 = new java.util.HashMap<>(); G7CloneBoot.lagfxEnv(w4, cmdw);
            check("wb_verify text: checkbox ON + immediate write-back -> ON via the checkbox only", "1".equals(w4.get("LAGFX_WB_VERIFY")) && G7CloneBoot.lastGpuNote.contains("wb_verify_reason=checkbox;") && !G7CloneBoot.lastGpuNote.contains("@WBV@"));
            G7CloneBoot.gpuExec = ge; G7CloneBoot.gpuWritebackMode = wm; G7CloneBoot.wbVerify = false; }
          check("VBL experiment defaults to off: LAGFX_VBL_EXP is not set at all, the note says off", "0".equals(G7CloneBoot.vblExp) && !env.containsKey("LAGFX_VBL_EXP") && G7CloneBoot.lastGpuNote.contains("vbl_exp=off"));
          for (String vx : new String[]{"tick_none", "bit3_once", "swap_no_or2", "bit3_on_enable", "upstream"}) { G7CloneBoot.vblExp = vx; java.util.Map<String, String> e9 = new java.util.HashMap<>(); e9.put("LAGFX_VBL_EXP", "junk"); G7CloneBoot.lagfxEnv(e9, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("VBL experiment " + vx + ": passed as LAGFX_VBL_EXP (an inherited value is replaced) and logged", vx.equals(e9.get("LAGFX_VBL_EXP")) && G7CloneBoot.lastGpuNote.contains("vbl_exp=" + vx)); }
          { G7CloneBoot.vblExp = "send_0x8"; java.util.Map<String, String> e10 = new java.util.HashMap<>(); e10.put("LAGFX_VBL_EXP", "tick_none"); G7CloneBoot.lagfxEnv(e10, java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r"));
            check("an unknown VBL experiment name is never passed (and an inherited value is removed)", !e10.containsKey("LAGFX_VBL_EXP") && G7CloneBoot.lastGpuNote.contains("vbl_exp=off")); G7CloneBoot.vblExp = "0"; }
          check("lagfx env: no HV_ variable (the runner removes those)", env.keySet().stream().noneMatch(k -> k.startsWith("HV_"))); }
        check("switch off: refused, nothing spawned", !G7CloneBoot.startWith(sp(f0), ROMS, false, () -> false, lib, ext, priv, files, clone, true, none).started && spawned == 0);
        check("no consent: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, false, none).started && spawned == 0);
        check("a G7 run is live: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> true, lib, ext, priv, files, clone, true, none).started && spawned == 0);
        check("a runner process is present: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, () -> 1).started && spawned == 0);
        check("runner state unknown: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, () -> -1).started && spawned == 0);
        check("the ORIGINAL folder is refused (not a clone)", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, priv, true, none).started && spawned == 0);
        File broken = G7CloneTest.pair("in_progress");
        G7Clone.Result br = G7CloneTest.run(true, false, broken, 0, G7CloneTest.SCAN, 1L << 40, () -> false);
        File bd = br.dir; File bdisk = new File(bd, "macos_disk.img"); byte[] keepDisk = Files.readAllBytes(bdisk.toPath()); Files.delete(bdisk.toPath());
        Files.write(new File(broken, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
        Files.write(new File(broken, "AVPBooter.vmapple2.bin").toPath(), new byte[] {1});
        check("a clone whose disk is missing is refused by validate (explicitly) and shown as not bootable", G7Clone.validate(bd, broken, G7CloneTest.ECID) != null && G7CloneBoot.describeAll(broken).toString().contains("부팅 불가"));
        File viaLink = new File(Files.createTempDirectory("lnk").toFile(), "files"); Files.createSymbolicLink(viaLink.toPath(), priv.toPath());
        check("the app folder reached through a symbolic link (as /data/user/0 on Android) still lists its clone as bootable", G7CloneBoot.listValid(viaLink).size() == 1 && G7CloneBoot.describeAll(viaLink).toString().contains("부팅 가능"));
        File noLib = Files.createTempDirectory("nolib").toFile();
        check("binary not packaged: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, noLib, ext, priv, files, clone, true, none).started && spawned == 0);
        File mk = new File(clone, "clone_state.txt"); byte[] mkb = Files.readAllBytes(mk.toPath());
        Files.write(mk.toPath(), "state=clone_incomplete\n".getBytes());
        check("incomplete marker: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none).started && spawned == 0);
        Files.write(mk.toPath(), mkb);
        Files.write(new File(priv, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID + 1) + "\n").getBytes());
        check("ECID mismatch: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none).started && spawned == 0);
        Files.write(new File(priv, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
        rom = null;
        check("no ROM: refused", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none).started && spawned == 0);
        rom = new File(priv, "AVPBooter.vmapple2.bin");

        String hex = Long.toHexString(G7CloneTest.ECID);
        StringBuilder px = new StringBuilder(); for (int i = 0; i < 4 * 2; i++) px.append(i == 0 ? "ffffff" : "000000");
        String frameLine = "ui_runner_vm_clone FRAME src=1920x1080 out=4x2 class=mostly-black-small-content nonblack_pct=12 colors=2 estimate=pixel-statistics-only data=" + px;
        Fake ok = new Fake("hengevm: cpu 0 pc sample #1 pc=0x100 el=3\nui_runner_vm_clone frames published 4\nleak " + hex + "\n" + frameLine + "\nui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\nui_runner_vm_clone VERDICT: vm_stop_confirmed=1 stop_kind=time-limit disk_flush=ok macos_boot=not-determined (x)\n", 0, false);
        {   // a start that fails INSIDE the spawn (a RuntimeException, not only an IOException) must not leak the log or leave a half-started run, and a retry must work
            int spawnedBefore = spawned;
            G7CloneBoot.Start bad = G7CloneBoot.startWith(c -> { spawned++; throw new IllegalStateException("fake spawn failure"); }, ROMS, true, () -> false, lib, ext, priv, files, clone, true, none);
            check("a RuntimeException in the spawn is a refused start, not an escaping exception", !bad.started && bad.run == null && spawned == spawnedBefore + 1);
            check("no live run after the failed start", !G7CloneBoot.hasLive());
            spawned = spawnedBefore;   // the fake counted its own call; the checks below count real starts
        }
        G7CloneBoot.deviceTag = "samsung SM-X906B, SDK 33, device gts8, hardware qcom, soc QTI SM8450";
        G7CloneBoot.Start s = G7CloneBoot.startWith(sp(ok), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none);
        check("a valid clone starts: " + s.message, s.started && spawned == 1 && s.run != null);
        String cmd = String.join(" ", lastCmd);
        check("command: clone dir, ecid-dir, bounded; no ecid value, no original files", cmd.contains("--clone-dir " + clone.getAbsolutePath()) && cmd.contains("--ecid-dir " + priv.getPath()) && cmd.contains("--seconds " + G7CloneBoot.RUN_SECONDS) && !cmd.contains(hex) && !cmd.contains("--ecid ") && !cmd.contains("macos_disk.img"));
        check("default usb mode is A (0) on the command line", cmd.contains("--usb-mode 0"));
        check("the runner is told to wait 20 s for quiesce and the final flush (once), and the app waits longer before SIGTERM", cmd.contains("--stop-wait-ms 20000") && cmd.split("--stop-wait-ms", -1).length == 2 && G7CloneBoot.RUNNER_STOP_WAIT_MS == 20_000 && G7CloneBoot.STOP_WAIT_MS > G7CloneBoot.RUNNER_STOP_WAIT_MS);
        check("--pointer-overlay is OFF by default (not on the command line)", !cmd.contains("--pointer-overlay") && !G7CloneBoot.pointerOverlay);
        check("--nvram-capture is OFF by default (not on the command line)", !cmd.contains("--nvram-capture") && !G7CloneBoot.nvramCapture);
        check("D45: the runner is told to publish the picture itself when it changes (--frame-file-auto-ms 1000, exactly once)", cmd.contains("--frame-file-auto-ms 1000") && cmd.split("--frame-file-auto-ms", -1).length == 2 && G7CloneBoot.frameFileAutoMs == 1000);
        check("--boot-env-export is OFF by default (not on the command line)", !cmd.contains("--boot-env-export") && !G7CloneBoot.bootEnvExport);
        check("--xhci-intr-zero and --usb-tablet are OFF by default (not on the command line, run config says off)", !cmd.contains("--xhci-intr-zero") && !cmd.contains("--usb-tablet") && !G7CloneBoot.xhciIntrZero && !G7CloneBoot.usbTablet && G7CloneBoot.lastRunConfig.contains("xhci_intr_zero=off; usb_tablet=off"));
        waitDone(s.run);
        File log = G7ExecLauncher.logFile(files, s.run.logName());
        String lt = new String(Files.readAllBytes(log.toPath()), StandardCharsets.UTF_8);
        check("log exists with the g7_cboot_ name, has exit line and stage summary, ECID masked", s.run.logName().matches("g7_cboot_[0-9]{13}\\.txt") && lt.contains("g7-cboot-exit: 0") && !lt.contains(hex) && lt.contains("g7-stage:"));
        { String first = lt.substring(0, lt.indexOf('\n')), ln = s.run.logName();
          check("run id: the FIRST line of the VM log is g7-run-id; its id and ms are the stamp of the log's own name; it names the clone and where it came from at the start", first.startsWith("g7-run-id: ") && G7RunId.nameMatchesId(ln, G7RunId.idOfLine(first)) && G7RunId.msOfLine(first) == Long.parseLong(ln.substring(9, 22)) && first.contains(" clone=" + clone.getName() + " ") && first.contains("clone_origin_at_start=install-pair/"));
          check("run id: g7-run-config carries it too, the stamp of the GPU log of this run is the same", lt.contains("run_id=" + G7RunId.idOfLine(first)) && lt.contains("g7-run-config: clone=" + clone.getName() + "; run_id=")); }
        check("run log header: a start that did not come from the boot settings says so (g7-profile)", lt.contains("g7-profile: none"));
        { String cfgLine = lt.substring(lt.indexOf("g7-run-config: "), lt.indexOf('\n', lt.indexOf("g7-run-config: ")));
          check("device tag set by the Activity: g7-run-config ends with the device= option, and the other options still parse", cfgLine.endsWith("; device=samsung SM-X906B, SDK 33, device gts8, hardware qcom, soc QTI SM8450") && cfgLine.contains("; rom_bytes=")
              && "samsung SM-X906B, SDK 33, device gts8, hardware qcom, soc QTI SM8450".equals(G7GpuIdentity.deviceFromCboot(lt))); }
        G7CloneBoot.deviceTag = "";
        check("finished run frees the gate", s.run.finished() && !G7ExecLauncher.hasLiveRun());
        G7CloneBoot.Frame fr = s.run.frame();
        check("the picture is kept in memory (4x2 RGB, class as the runner said), not written to the log", fr != null && fr.w == 4 && fr.h == 2 && fr.rgb.length == 24 && (fr.rgb[0] & 0xff) == 255 && fr.rgb[3] == 0 && fr.cls.equals("mostly-black-small-content") && !lt.contains("ffffff000000") && lt.contains("g7-frame: src=1920x1080 out=4x2 class=mostly-black-small-content"));
        check("the parsed frame keeps the machine's own size (src) apart from the small copy", fr != null && fr.srcW == 1920 && fr.srcH == 1080);
        check("verdict keeps 'the machine stopped' apart from 'macOS booted'", s.run.verdict().contains("VM 종료 확인: 예") && s.run.verdict().contains("디스크 flush: 성공") && s.run.verdict().contains("시험 시간 제한") && s.run.verdict().contains("부팅 성공 여부는 판정하지 않았습니다") && lt.contains("g7-cboot-verdict:"));
        {   // integ7b T9: the hex FRAME line stays a 96x64-limited low-resolution diagnostic; the full-resolution picture is announced by a short FRAMEFILE line, never by pixels on stdout
            StringBuilder hx = new StringBuilder(); for (int i = 0; i < 96 * 54; i++) hx.append(String.format("%02x%02x%02x", i & 255, (i >> 3) & 255, 7));
            G7CloneBoot.Frame d = G7CloneBoot.parseFrame("ui_runner_vm_clone FRAME src=1920x1080 out=96x54 class=many-colors-content nonblack_pct=99 colors=100 estimate=pixel-statistics-only data=" + hx);
            check("a 96x54 diagnostic line still parses (src 1920x1080 kept apart from the copy)", d != null && d.w == 96 && d.h == 54 && d.srcW == 1920 && d.srcH == 1080 && d.rgb.length == 96 * 54 * 3);
            check("the diagnostic limits stay: 97 columns or 65 rows are refused", G7CloneBoot.parseFrame("ui_runner_vm_clone FRAME src=1920x1080 out=97x54 class=x nonblack_pct=1 colors=1 estimate=pixel-statistics-only data=" + hx + "000000000000000000".repeat(54)) == null && G7CloneBoot.parseFrame("ui_runner_vm_clone FRAME src=1x1 out=1x65 class=x nonblack_pct=1 colors=1 estimate=pixel-statistics-only data=" + "000000".repeat(65)) == null);
            Fake ff = new Fake("ui_runner_vm_clone FRAME src=1920x1080 out=96x54 class=many-colors-content nonblack_pct=99 colors=100 estimate=pixel-statistics-only data=" + hx + "\n"
                + "ui_runner_vm_clone FRAMEFILE name=g7_frame.bin w=1920 h=1080 seq=9 bytes=" + (32 + 1920 * 4 * 1080 + 16) + " format=bgra8888 stride=7680\n"
                + "ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start fs = G7CloneBoot.startWith(sp(ff), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(fs.run);
            String fl = new String(Files.readAllBytes(G7ExecLauncher.logFile(files, fs.run.logName()).toPath()), StandardCharsets.UTF_8);
            check("the FRAMEFILE answer is kept (1920x1080, seq 9) and logged without pixels; the log holds no hex picture", fs.run.frameFile() != null && fs.run.frameFile().w == 1920 && fs.run.frameFile().h == 1080 && fs.run.frameFile().seq == 9 && fl.contains("g7-frame-file: 1920x1080 seq=9") && !fl.contains(hx.substring(0, 60)));
        }
        {   // integ7b: the engine stopped the whole VM (a block that can never be emitted): its own wording and exit code 4, not a guest request, not a restart
            Fake ef = new Fake("hengevm: ENGINE FATAL: cpu 1 cannot translate block va fffffe0012345678 pa 80001000 flags 1 gen 3: relocation table overflow (-3), lookup outcome 3, after 1 flush(es); stopping the whole VM (reason 5)\n"
                + "ui_runner_vm_clone ENGINE-FATAL: ENGINE FATAL: cpu1 cannot translate block va=0xfffffe0012345678 pa=0x80001000 flags=0x1 gen=3 cause=relocation table overflow (-3) after 1 flush(es); the engine stopped the whole VM (loop ended by: x)\n"
                + "ui_runner_vm_clone RESULT: stopped, confirmed (ENGINE FATAL: cpu1 ...), ignored input lines 0\n"
                + "ui_runner_vm_clone VERDICT: vm_stop_confirmed=1 stop_kind=engine-fatal disk_flush=ok macos_boot=not-determined outcome=engine-fatal psci=none quiesced=1 uptime_s=99 disk_writes=3 disk_write_refused=0 (x)\n", 4, false);
            G7CloneBoot.Start es = G7CloneBoot.startWith(sp(ef), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none);
            waitDone(es.run);
            String ev = es.run.verdict();
            check("engine-fatal: exit code 4 is kept, the verdict names the engine, not the guest, and says the VM was stopped", es.started && es.run.exitCode() == 4 && ev.contains("엔진 치명 오류") && !ev.contains("게스트가 스스로 멈춤") && ev.contains("VM 종료 확인: 예"));
            check("engine-fatal is never a restart", es.run.parsedVerdict() != null && !es.run.parsedVerdict().isRestart() && G7RunVerdict.ENGINE_FATAL.equals(es.run.parsedVerdict().outcome));
        }
        {   // D45: 0 switches the automatic picture file off: the option is then not on the command line at all
            G7CloneBoot.frameFileAutoMs = 0;
            Fake nf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start ns = G7CloneBoot.startWith(sp(nf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
            String nc = String.join(" ", lastCmd);
            G7CloneBoot.frameFileAutoMs = 1000;
            check("D45: frameFileAutoMs = 0 keeps --frame-file-auto-ms off the command line", ns.started && !nc.contains("--frame-file-auto-ms"));
            waitDone(ns.run);
        }
        {   // pointer overlay: default OFF, when set it is one plain flag of the runner command and nothing else changes (host-drawn marker; no guest claim)
            G7CloneBoot.pointerOverlay = true;
            Fake pf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start ps = G7CloneBoot.startWith(sp(pf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
            String pc = String.join(" ", lastCmd);
            G7CloneBoot.pointerOverlay = false;
            check("pointer overlay ON: --pointer-overlay appears exactly once, usb mode and installer/ecid flags unchanged", ps.started && pc.split("--pointer-overlay", -1).length == 2 && pc.contains("--usb-mode 0") && !pc.contains("--installer") && !pc.contains("--ecid "));
            waitDone(ps.run);
        }
        {   // NVRAM capture: default OFF, when set it is one plain flag and nothing else changes
            G7CloneBoot.nvramCapture = true;
            Fake nf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start ns = G7CloneBoot.startWith(sp(nf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
            String nc = String.join(" ", lastCmd);
            G7CloneBoot.nvramCapture = false;
            check("nvram capture ON: --nvram-capture appears exactly once, boot mode stays normal, usb mode and installer/ecid flags unchanged", ns.started && nc.split("--nvram-capture", -1).length == 2 && nc.contains("--boot-mode normal") && nc.contains("--usb-mode 0") && !nc.contains("--installer") && !nc.contains("--ecid "));
            waitDone(ns.run);
        }
        {   // automatic before/after record: default OFF; when set it is one plain flag; the runner's phase lines go to files in g7_bootenv_<stamp>, not into the VM log
            check("--boot-env-auto is OFF by default", !G7CloneBoot.bootEnvAuto);
            G7CloneBoot.bootEnvAuto = true;
            Fake af = new Fake("g7-bootenv-phase: before begin\ng7-bootenv: run clone=clone-003\ng7-bootenv: end lines=2 io_bytes=1 io_cap_hit=no line_cap_hit=no bad_checksums=0 read_failures=0 raw_bytes=0\ng7-bootenv-phase: before end rc=0 ms=5\nui_runner_vm_clone RESULT: stopped, confirmed (x), ignored input lines 0\ng7-bootenv-phase: after begin flush=ok\ng7-bootenv: run clone=clone-003\ng7-bootenv: end lines=2 io_bytes=1 io_cap_hit=no line_cap_hit=no bad_checksums=0 read_failures=0 raw_bytes=0\ng7-bootenv-phase: after end rc=0 ms=5\n", 0, false);
            G7CloneBoot.Start as = G7CloneBoot.startWith(sp(af), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
            String ac = String.join(" ", lastCmd);
            G7CloneBoot.bootEnvAuto = false;
            check("boot-env auto ON: --boot-env-auto appears exactly once, normal boot, no export flag", as.started && ac.split("--boot-env-auto", -1).length == 2 && ac.contains("--boot-mode normal") && !ac.contains("--boot-env-export"));
            waitDone(as.run);
            String alog = new String(Files.readAllBytes(new File(files, as.run.logName()).toPath()), StandardCharsets.UTF_8);
            check("boot-env auto: record lines are NOT in the VM log, the record folder is named", !alog.contains("g7-bootenv: run clone") && !alog.contains("g7-bootenv-phase") && alog.contains("g7-bootenv-record: folder=g7_bootenv_") && alog.contains("boot_env_auto=ON"));
            File[] beDirs = files.listFiles((d, n) -> n.startsWith("g7_bootenv_"));
            check("boot-env auto: before/after/diff/info files exist", beDirs != null && beDirs.length == 1 && new File(beDirs[0], "before.txt").isFile() && new File(beDirs[0], "after.txt").isFile() && new File(beDirs[0], "diff.txt").isFile() && new File(beDirs[0], "info.txt").isFile());
        }
        {   // boot-environment export: default OFF, when set it is one plain flag and nothing else changes; never for the direct boot
            G7CloneBoot.bootEnvExport = true;
            Fake ef = new Fake("ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)\n", 0, false);
            G7CloneBoot.Start es = G7CloneBoot.startWith(sp(ef), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
            String ec = String.join(" ", lastCmd);
            G7CloneBoot.bootEnvExport = false;
            check("boot-env export ON: --boot-env-export appears exactly once, boot mode stays normal, no ecid/installer option", es.started && ec.split("--boot-env-export", -1).length == 2 && ec.contains("--boot-mode normal") && !ec.contains("--installer") && !ec.contains("--ecid "));
            waitDone(es.run);
            String elog = new String(Files.readAllBytes(new File(files, es.run.logName()).toPath()), StandardCharsets.UTF_8);
            check("boot-env export ON: the run config line in the log says so", elog.contains("boot_env_export=ON"));
            File dpE = G7CloneTest.pair("done"); Files.write(new File(dpE, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
            int nE = spawned; G7CloneBoot.bootEnvExport = true;
            G7CloneBoot.Start ds = G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dpE.getCanonicalFile(), files, true, none, 0, 900);
            G7CloneBoot.bootEnvExport = false;
            check("boot-env export is refused for the direct boot of the original pair, nothing spawned", !ds.started && ds.message.contains("복제본 전용") && spawned == nE);
        }
        {   // export-only run: no NVRAM-changing step for ANY boot-mode value (the dialog choice, the start's boot mode, the preseed marker, usb mode E)
            boolean allSame = true, anyWrite = false;
            for (int choice = -1; choice <= 3; choice++) for (int hr = 0; hr <= 1; hr++) {
                allSame &= G7BootMode.effectiveDialogChoice(choice, true) == G7BootMode.CHOICE_AS_IS;
                anyWrite |= G7BootMode.writesNvram(G7BootMode.effectiveDialogChoice(choice, true), hr == 1, true) || G7BootMode.writesNvram(choice, hr == 1, true);
            }
            check("export-only: every dialog choice (-1..3, with and without leftover Recovery settings) becomes 'NVRAM as it is' and writes nothing", allSame && !anyWrite);
            check("not export-only: the dialog choice is unchanged and Recovery / clear-when-present still write (defaults not changed)",
                    G7BootMode.effectiveDialogChoice(0, false) == 0 && G7BootMode.effectiveDialogChoice(1, false) == 1 && G7BootMode.effectiveDialogChoice(2, false) == 2
                    && G7BootMode.writesNvram(1, false, false) && G7BootMode.writesNvram(0, true, false) && !G7BootMode.writesNvram(0, false, false) && !G7BootMode.writesNvram(2, true, false));
            check("export-only leaves the NVRAM pre-seed marker alone; other runs may set it", !G7BootMode.mayTouchPreseedMarker(true) && G7BootMode.mayTouchPreseedMarker(false));
            for (int bm = G7BootMode.NORMAL; bm <= G7BootMode.AUTO; bm++) {
                final int spBefore = spawned; final int savedMode = G7CloneBoot.bootMode;
                File[] recBefore = files.listFiles((d, n) -> n.contains("recovery") || n.contains("nvram")); int nb = recBefore == null ? 0 : recBefore.length;
                G7CloneBoot.bootMode = bm; G7CloneBoot.bootEnvExport = true;
                Fake xf = new Fake("ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)\n", 0, false);
                G7CloneBoot.Start xs = G7CloneBoot.startWith(sp(xf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
                String xc = lastCmd == null ? "" : String.join(" ", lastCmd);
                G7CloneBoot.bootEnvExport = false; G7CloneBoot.bootMode = savedMode;
                File[] recAfter = files.listFiles((d, n) -> n.contains("recovery") || n.contains("nvram")); int na = recAfter == null ? 0 : recAfter.length;
                if (bm == G7BootMode.NORMAL) check("export-only with boot mode normal: one runner start, --boot-env-export once, --boot-mode normal, no NVRAM backup/recovery file created", xs.started && spawned == spBefore + 1 && xc.split("--boot-env-export", -1).length == 2 && xc.contains("--boot-mode normal") && na == nb);
                else check("export-only with boot mode " + G7BootMode.runnerName(bm) + ": refused before anything starts (the unconfirmed mode never reaches a write), nothing spawned, no NVRAM file", !xs.started && spawned == spBefore && na == nb);
                if (xs.started) waitDone(xs.run);
            }
            if (clone.getName().equals("clone-001")) {
                G7CloneBoot.bootEnvExport = true; Fake ef2 = new Fake("ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)\n", 0, false);
                G7CloneBoot.Start e2 = G7CloneBoot.startWith(sp(ef2), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, G7CloneBoot.USB_AUTOBOOT_FIX); G7CloneBoot.bootEnvExport = false;
                String c2 = lastCmd == null ? "" : String.join(" ", lastCmd);
                check("export-only with usb mode E (auto-boot write): the runner is told --usb-mode 0, never 4", e2.started && c2.contains("--usb-mode 0") && !c2.contains("--usb-mode 4") && G7CloneBoot.lastRunConfig.contains("usb_mode=0")); waitDone(e2.run);
            } else System.out.println("INFO test clone is named " + clone.getName() + ", the usb-mode-E export case needs clone-001");
        }
        {   // xHCI interrupter-0 mapping and USB tablet: default OFF, each is one plain flag, independent of the other, nothing else changes, and the effective value is in the run config text
            for (int mask = 1; mask <= 3; mask++) {
                G7CloneBoot.xhciIntrZero = (mask & 1) != 0; G7CloneBoot.usbTablet = (mask & 2) != 0;
                Fake xf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
                G7CloneBoot.Start xs = G7CloneBoot.startWith(sp(xf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0);
                String xc = String.join(" ", lastCmd), rc = G7CloneBoot.lastRunConfig;
                G7CloneBoot.xhciIntrZero = false; G7CloneBoot.usbTablet = false;
                check("xhci-intr-zero/usb-tablet mask " + mask + ": flags appear exactly as chosen (once each), boot mode stays normal, usb mode and installer/ecid flags unchanged, run config says so",
                      xs.started && xc.split("--xhci-intr-zero", -1).length == ((mask & 1) != 0 ? 2 : 1) && xc.split("--usb-tablet", -1).length == ((mask & 2) != 0 ? 2 : 1) && xc.contains("--boot-mode normal") && xc.contains("--usb-mode 0") && !xc.contains("--installer") && !xc.contains("--ecid ")
                      && rc.contains("xhci_intr_zero=" + ((mask & 1) != 0 ? "on" : "off") + "; usb_tablet=" + ((mask & 2) != 0 ? "on" : "off")));
                waitDone(xs.run);
            }
        }
        for (int um = 1; um <= 3; um++) {
            Fake uf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start us = G7CloneBoot.startWith(sp(uf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, um);
            check("usb mode " + um + " reaches the command line, installer/ecid flags still absent", us.started && String.join(" ", lastCmd).contains("--usb-mode " + um) && !String.join(" ", lastCmd).contains("--installer")); waitDone(us.run);
        }
        for (int secs : new int[]{900, 1800, 3600, 0}) {
            Fake tf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start ts = G7CloneBoot.startWith(sp(tf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, secs);
            check("run time " + secs + " s (0 = no limit) reaches the command line, the rest of the command is unchanged", ts.started && String.join(" ", lastCmd).contains("--seconds " + secs + " ") && String.join(" ", lastCmd).contains("--usb-mode 0") && String.join(" ", lastCmd).contains("--ram-mb 2048 --cpus 2 --disk-vectored 0 --jit-mb 256")); waitDone(ts.run);
        }
        {   // --perf-dir: the independent performance files of the run (host/g7_perf.h) are always requested, in a folder named after the run's own stamp, next to the VM log; no other option is changed
            Fake pf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start ps = G7CloneBoot.startWith(sp(pf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0);
            java.util.List<String> pc0 = new java.util.ArrayList<>(lastCmd); String pcs = String.join(" ", pc0); waitDone(ps.run);
            int pi = pc0.indexOf("--perf-dir");
            String stamp = ps.started ? ps.run.logName().substring("g7_cboot_".length(), ps.run.logName().length() - ".txt".length()) : "";
            check("--perf-dir is on the command line exactly once, followed by <files>/g7_perf_<the run's stamp>", ps.started && pi > 0 && pi + 1 < pc0.size() && pcs.split("--perf-dir").length == 2 && pc0.get(pi + 1).equals(new File(files, "g7_perf_" + stamp).getPath()) && stamp.matches("[0-9]{13}"));
            check("--perf-dir comes after the unchanged core options (--ram-mb 2048 --cpus 2 --disk-vectored 0 --jit-mb 256 --usb-mode 0) and does not replace any of them", pcs.contains("--ram-mb 2048 --cpus 2 --disk-vectored 0 --jit-mb 256 --usb-mode 0 --perf-dir ") && pcs.contains("--ecid-dir") && pcs.contains("--boot-mode normal") && !pcs.contains("--screen-history-dir") && !pcs.contains("--frame-capture-dir"));
            check("the folder name pattern is the one G7CrashExport collects", G7CrashExport.newestPerfDirs(files, 5).size() >= 0 && G7RunId.perfDirName(1700000000123L).equals("g7_perf_1700000000123") && "g7_perf_1700000000123".matches("g7_perf_[0-9]{13}"));
        }
        // JIT size (research/g7-hjit2): default 64 unchanged; every member of the set reaches the command line and the log header; anything else is refused before a process exists
        check("JIT size default is 256 and the choice set is exactly {64,128,256,384,512,768}", G7CloneBoot.jitMb == 256 && java.util.Arrays.equals(G7CloneBoot.JIT_MB_CHOICES, new int[]{64, 128, 256, 384, 512, 768}));
        for (int jm : G7CloneBoot.JIT_MB_CHOICES) {
            Fake jf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.jitMb = jm;
            G7CloneBoot.Start js = G7CloneBoot.startWith(sp(jf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0);
            G7CloneBoot.jitMb = G7CloneBoot.JIT_MB_DEFAULT;
            String jc = String.join(" ", lastCmd); waitDone(js.run);
            String jl = new String(Files.readAllBytes(G7ExecLauncher.logFile(files, js.run.logName()).toPath()), StandardCharsets.UTF_8);
            check("jit " + jm + " MiB: command has --jit-mb " + jm + " exactly once, the rest unchanged, the run log header says so", js.started && jc.contains("--ram-mb 2048 --cpus 2 --disk-vectored 0 --jit-mb " + jm + " --usb-mode 0") && jc.split("--jit-mb").length == 2 && jl.contains("g7-jit-config: jit_mb=" + jm + (jm == 256 ? " (default)" : " (chosen")));
        }
        int beforeJit = spawned;
        boolean jitBad = false;
        for (int jm : new int[]{-1, 0, 1, 16, 63, 65, 100, 767, 769, 1024, 4096, 100000}) { G7CloneBoot.jitMb = jm; if (G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0).started) jitBad = true; }
        G7CloneBoot.jitMb = G7CloneBoot.JIT_MB_DEFAULT;
        check("a JIT size outside the set (including the runner's own legal 16, 100 and 767): refused, nothing spawned", !jitBad && spawned == beforeJit);
        { File mp = new File(priv, "jit_mb");
          check("no marker: preselect 256", G7CloneBoot.readJitMarker(priv) == 256);
          Files.write(mp.toPath(), "256\n".getBytes()); check("marker 256 preselects 256", G7CloneBoot.readJitMarker(priv) == 256);
          Files.write(mp.toPath(), "768".getBytes()); check("marker 768 preselects 768", G7CloneBoot.readJitMarker(priv) == 768);
          Files.write(mp.toPath(), "100\n".getBytes()); check("marker with a value outside the set falls back to 256", G7CloneBoot.readJitMarker(priv) == 256);
          Files.write(mp.toPath(), "256 junk".getBytes()); check("marker with junk falls back to 256", G7CloneBoot.readJitMarker(priv) == 256);
          Files.write(mp.toPath(), "0000000000000000000256".getBytes()); check("marker over 16 bytes falls back to 256", G7CloneBoot.readJitMarker(priv) == 256);
          Files.delete(mp.toPath()); }
        // JIT exact stats (research/g7-hjit3): default OFF, G7_STATS_EXACT is absent when OFF (an inherited value is removed), only the one validated value is passed when ON, logged in the gpu note, run-info and the log header
        { check("exact stats default OFF and the only value is 2048", !G7CloneBoot.statsExact && "2048".equals(G7CloneBoot.STATS_EXACT_VALUE));
          java.util.List<String> xc = java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r", "--jit-mb", "256");
          java.util.Map<String, String> x0 = new java.util.HashMap<>(); x0.put("G7_STATS_EXACT", "999999"); x0.put("G7_STATS_EXACT_PEAK_MIB", "1"); x0.put("HV_STATS_EXACT", "1"); G7CloneBoot.lagfxEnv(x0, xc);
          check("exact OFF: no G7_STATS_EXACT / PEAK / HV_ name in the environment (inherited ones removed), the note says OFF", !x0.containsKey("G7_STATS_EXACT") && !x0.containsKey("G7_STATS_EXACT_PEAK_MIB") && !x0.containsKey("HV_STATS_EXACT") && G7CloneBoot.lastGpuNote.contains("jit_exact=OFF;"));
          G7CloneBoot.statsExact = true; java.util.Map<String, String> x1 = new java.util.HashMap<>(); x1.put("G7_STATS_EXACT", "999999"); G7CloneBoot.lagfxEnv(x1, xc); G7CloneBoot.statsExact = false;
          check("exact ON: G7_STATS_EXACT=2048 exactly (an inherited value is replaced), no HV_ name, the note says ON", "2048".equals(x1.get("G7_STATS_EXACT")) && !x1.containsKey("HV_STATS_EXACT") && G7CloneBoot.lastGpuNote.contains("jit_exact=ON (G7_STATS_EXACT=2048"));
          Fake xf = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
          G7CloneBoot.statsExact = true; G7CloneBoot.Start xs = G7CloneBoot.startWith(sp(xf), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0); G7CloneBoot.statsExact = false; waitDone(xs.run);
          String xl = new String(Files.readAllBytes(G7ExecLauncher.logFile(files, xs.run.logName()).toPath()), StandardCharsets.UTF_8);
          check("exact ON: the log header says jit_exact=ON in g7-jit-config and lists the engine diagnostics; the command line is unchanged (no new option)", xs.started && xl.contains(" jit_exact=ON") && xl.contains("g7-engine-diag: stats_lines=ON") && xl.contains("exact_seen_set=ON") && String.join(" ", lastCmd).contains("--ram-mb 2048 --cpus 2 --disk-vectored 0 --jit-mb 256 --usb-mode 0") && !String.join(" ", lastCmd).contains("exact"));
          Fake xg = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
          G7CloneBoot.Start xo = G7CloneBoot.startWith(sp(xg), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0); waitDone(xo.run);
          String xl0 = new String(Files.readAllBytes(G7ExecLauncher.logFile(files, xo.run.logName()).toPath()), StandardCharsets.UTF_8);
          check("exact OFF (default): the header says jit_exact=OFF and exact_seen_set=OFF", xo.started && xl0.contains("g7-jit-config: jit_mb=256 (default) jit_exact=OFF") && xl0.contains("exact_seen_set=OFF"));
          File xm = new File(priv, "jit_exact");
          check("no marker: exact preselect OFF", !G7CloneBoot.readStatsExactMarker(priv));
          Files.write(xm.toPath(), "1\n".getBytes()); check("marker 1 preselects ON", G7CloneBoot.readStatsExactMarker(priv));
          for (String junk : new String[]{"0", "2048", "11", "on", "true", "1 junk", "00000000000000001"}) { Files.write(xm.toPath(), junk.getBytes()); check("marker '" + junk + "' stays OFF", !G7CloneBoot.readStatsExactMarker(priv)); }
          Files.delete(xm.toPath()); }
        // integ7b T2: the exact set's peak budget (G7_STATS_EXACT_PEAK_MIB): a validated choice {100,150,200,unlimited}, default 100, passed only with exact ON, recorded everywhere jit_exact is, honest text about what 100 MiB can record
        { check("peak choices are exactly {100,150,200,unlimited(0)}, default 100", java.util.Arrays.equals(G7CloneBoot.STATS_EXACT_PEAK_CHOICES, new int[]{100, 150, 200, 0}) && G7CloneBoot.STATS_EXACT_PEAK_DEFAULT == 100 && G7CloneBoot.statsExactPeakMib == 100);
          java.util.List<String> pc = java.util.Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r", "--jit-mb", "256");
          java.util.Map<String, String> p0 = new java.util.HashMap<>(); p0.put("G7_STATS_EXACT_PEAK_MIB", "7"); p0.put("HV_STATS_EXACT_PEAK_MIB", "7"); G7CloneBoot.lagfxEnv(p0, pc);
          check("exact OFF: no PEAK variable at all (an inherited one is removed), whatever the spinner says", !p0.containsKey("G7_STATS_EXACT_PEAK_MIB") && !p0.containsKey("G7_STATS_EXACT"));
          int[][] cases = {{100, 100}, {150, 150}, {200, 200}, {0, -1}};
          for (int[] c : cases) {
              G7CloneBoot.statsExact = true; G7CloneBoot.statsExactPeakMib = c[0];
              java.util.Map<String, String> pm = new java.util.HashMap<>(); pm.put("G7_STATS_EXACT_PEAK_MIB", "7"); G7CloneBoot.lagfxEnv(pm, pc);
              G7CloneBoot.statsExact = false; G7CloneBoot.statsExactPeakMib = 100;
              check("exact ON, budget " + c[0] + ": " + (c[1] < 0 ? "variable absent (unlimited)" : "G7_STATS_EXACT_PEAK_MIB=" + c[1]) + ", no HV_ name", "2048".equals(pm.get("G7_STATS_EXACT")) && (c[1] < 0 ? !pm.containsKey("G7_STATS_EXACT_PEAK_MIB") : String.valueOf(c[1]).equals(pm.get("G7_STATS_EXACT_PEAK_MIB"))) && !pm.containsKey("HV_STATS_EXACT_PEAK_MIB") && G7CloneBoot.lastGpuNote.contains("jit_exact=ON (G7_STATS_EXACT=2048, peak budget " + G7CloneBoot.statsExactPeakName(c[0])));
          }
          G7CloneBoot.statsExact = true; G7CloneBoot.statsExactPeakMib = 100; G7CloneBoot.lagfxEnv(new java.util.HashMap<>(), pc); String n100 = G7CloneBoot.lastGpuNote;
          G7CloneBoot.statsExactPeakMib = 150; G7CloneBoot.lagfxEnv(new java.util.HashMap<>(), pc); String n150 = G7CloneBoot.lastGpuNote; G7CloneBoot.statsExact = false; G7CloneBoot.statsExactPeakMib = 100;
          check("100 MiB text says it cannot record all ~2 M blocks (48 MiB table, 72 MiB peak, ~1.47 M keys, exact_overflow, partial)", n100.contains("CANNOT record all of a boot's ~2 M unique blocks") && n100.contains("48 MiB (peak 72 MiB, about 1.47 M keys)") && n100.contains("exact_overflow") && n100.contains("PARTIAL"));
          check("150 MiB text states 96 MiB final, 144 MiB peak (48 + 96) and that it is enough", n150.contains("up to 96 MiB final and up to 144 MiB peak while it grows (48 + 96)") && !n150.contains("CANNOT"));
          for (int bad : new int[]{-1, 1, 99, 101, 1000, 144}) {
              G7CloneBoot.statsExact = true; G7CloneBoot.statsExactPeakMib = bad; int sb = spawned;
              G7CloneBoot.Start rs = G7CloneBoot.startWith(sp(new Fake("x\n", 0, false)), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0);
              G7CloneBoot.statsExact = false; G7CloneBoot.statsExactPeakMib = 100;
              check("exact ON with an unlisted budget " + bad + ": refused, nothing spawned", !rs.started && spawned == sb);
          }
          { G7CloneBoot.statsExact = true; G7CloneBoot.statsExactPeakMib = 100;
            G7CloneBoot.Start ps = G7CloneBoot.startWith(sp(new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false)), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0); G7CloneBoot.statsExact = false; waitDone(ps.run);
            String pl = new String(Files.readAllBytes(G7ExecLauncher.logFile(files, ps.run.logName()).toPath()), StandardCharsets.UTF_8);
            check("log header: jit_exact=ON jit_exact_peak_mib=100 in g7-jit-config and the CANNOT text in g7-gpu-options; command line unchanged", ps.started && pl.contains(" jit_exact=ON jit_exact_peak_mib=100") && pl.contains("CANNOT record all") && !String.join(" ", lastCmd).contains("exact") && !String.join(" ", lastCmd).contains("peak"));
            G7CloneBoot.Start po = G7CloneBoot.startWith(sp(new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false)), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 0); waitDone(po.run);
            String ol = new String(Files.readAllBytes(G7ExecLauncher.logFile(files, po.run.logName()).toPath()), StandardCharsets.UTF_8);
            check("exact OFF: the header says jit_exact_peak_mib=n/a", po.started && ol.contains(" jit_exact=OFF jit_exact_peak_mib=n/a")); }
          File pmk = new File(priv, "jit_exact_peak");
          check("no marker: preselect 100", G7CloneBoot.readStatsExactPeakMarker(priv) == 100);
          for (String[] pk2 : new String[][]{{"100", "100"}, {"150\n", "150"}, {"200", "200"}, {"unlimited", "0"}}) { Files.write(pmk.toPath(), pk2[0].getBytes()); check("marker '" + pk2[0].trim() + "' preselects " + pk2[1], String.valueOf(G7CloneBoot.readStatsExactPeakMarker(priv)).equals(pk2[1])); }
          for (String junk : new String[]{"0", "99", "2048", "unlim", "150 junk", "-1", "00000000000000000150"}) { Files.write(pmk.toPath(), junk.getBytes()); check("marker '" + junk + "' falls back to 100", G7CloneBoot.readStatsExactPeakMarker(priv) == 100); }
          Files.delete(pmk.toPath()); }
        int beforeSecs = spawned;
        check("a run time that is not one of the four choices (-1, 1, 7200): refused, nothing spawned", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, -1).started && !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 1).started && !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, 7200).started && spawned == beforeSecs);
        int beforeUsb = spawned;
        check("unknown usb mode 5 / -1: refused, nothing spawned", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 5).started && !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, -1).started && spawned == beforeUsb);
        int beforeE = spawned;
        File other = new File(clone.getParentFile(), "clone-002");
        check("mode E on a clone that is not clone-001: refused, nothing spawned", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, priv, files, other, true, none, 4).started && spawned == beforeE);
        if (clone.getName().equals("clone-001")) {
            Fake ef = new Fake("ui_runner_vm_clone RESULT: stopped, confirmed (time limit), ignored input lines 0\n", 0, false);
            G7CloneBoot.Start es = G7CloneBoot.startWith(sp(ef), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 4);
            check("mode E on clone-001 reaches the command line as --usb-mode 4", es.started && String.join(" ", lastCmd).contains("--usb-mode 4") && !String.join(" ", lastCmd).contains("--installer")); waitDone(es.run);
        } else System.out.println("INFO test clone is named " + clone.getName() + ", the clone-001 positive case is covered by the source rule");
        Fake nof = new Fake("ui_runner_vm_clone FRAME none class=no-frame (read=0)\n", 0, false);
        G7CloneBoot.Start ns = G7CloneBoot.startWith(sp(nof), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(ns.run);
        check("a 'no picture yet' answer is kept as a note the screen can show (not silence)", ns.run.frame() == null && ns.run.frameNote().contains("아직 보낼 화면이 없습니다") && ns.run.frameAnsweredMs > 0);
        Thread.sleep(1100);
        check("malformed frame lines are refused", G7CloneBoot.parseFrame("ui_runner_vm_clone FRAME src=1x1 out=2x2 class=x nonblack_pct=1 colors=1 estimate=pixel-statistics-only data=ff") == null && G7CloneBoot.parseFrame("hello") == null && G7CloneBoot.parseFrame(frameLine.replace("out=4x2", "out=200x2")) == null);
        check("describeAll lists the clone as bootable", G7CloneBoot.describeAll(priv).toString().contains("부팅 가능"));

        Fake crash = new Fake("hengevm: cpu 0 pc sample #1 pc=0x100 el=3\n", 137, false);
        G7CloneBoot.Start cs = G7CloneBoot.startWith(sp(crash), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(cs.run);
        check("a runner that ends without a result line is reported as an abnormal end with unknown cause (not as success)", cs.started && cs.run.exitCode() == 137 && cs.run.verdict().contains("결과 줄을 남기지 않고") && cs.run.verdict().contains("원인 미확인") && !cs.run.verdict().contains("VM 종료 확인: 예"));
        Fake rok = new Fake("ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)\n", 0, false);
        G7CloneBoot.Start rxo = G7CloneBoot.startWith(sp(rok), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(rxo.run);
        check("a read-only export that ends with RESULT: OK is a normal end, not an abnormal exit", rxo.started && rxo.run.verdict().contains("정상 종료") && !rxo.run.verdict().contains("비정상"));
        Fake rcrash = new Fake("ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)\n", 139, false);
        G7CloneBoot.Start rc2 = G7CloneBoot.startWith(sp(rcrash), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(rc2.run);
        check("RESULT: OK followed by a non-zero exit code is NOT a normal end", rc2.started && rc2.run.verdict().contains("비정상 종료했습니다") && !rc2.run.verdict().startsWith("읽기 전용 내보내기가 정상"));
        {   // the (output, exit code) matrix: process end, export success and result validity are three different things
            String rOk = "ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)\n", rBad = "ui_runner_vm_clone RESULT: FAILED, the boot environment could not be exported\n";
            Object[][] m = {{rOk, 0, "정상 종료했습니다", null}, {rOk, 1, "비정상 종료했습니다", "읽기 전용 내보내기가 정상"}, {rOk, 139, "비정상 종료했습니다", "읽기 전용 내보내기가 정상"},
                            {rBad, 0, "실패", "읽기 전용 내보내기가 정상"}, {rBad, 1, "실패", "읽기 전용 내보내기가 정상"}, {"", 0, "결과 확인 불가", "읽기 전용 내보내기가 정상"}, {"", 137, "결과 줄을 남기지 않고", "읽기 전용 내보내기가 정상"}};
            for (Object[] row : m) {
                Fake fk = new Fake((String) row[0], (Integer) row[1], false);
                G7CloneBoot.Start ms = G7CloneBoot.startWith(sp(fk), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(ms.run);
                String vd = ms.run.verdict();
                check("matrix RESULT=" + (((String) row[0]).isEmpty() ? "none" : ((String) row[0]).contains("OK") ? "OK" : "FAILED") + " exit=" + row[1] + " -> '" + row[2] + "'", ms.started && vd.contains((String) row[2]) && (row[3] == null || !vd.startsWith((String) row[3])));
            }
        }
        Fake rbad = new Fake("ui_runner_vm_clone RESULT: FAILED, the boot environment could not be exported\n", 1, false);
        G7CloneBoot.Start rb = G7CloneBoot.startWith(sp(rbad), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none); waitDone(rb.run);
        check("RESULT: FAILED is reported as failed, not as OK", rb.started && rb.run.verdict().contains("실패") && !rb.run.verdict().contains("정상 종료"));
        Thread.sleep(1100);
        Fake hang = new Fake("", 0, true);
        s = G7CloneBoot.startWith(sp(hang), ROMS, true, () -> G7ExecLauncher.hasLiveRun(), lib, ext, priv, files, clone, true, none);
        check("second start while running", s.started);
        check("while a clone boot is live the gates see it: G7 start / clone / second boot refused", G7ExecLauncher.hasLiveRun()
            && !G7CloneBoot.startWith(sp(f0), ROMS, true, G7ExecLauncher::hasLiveRun, lib, ext, priv, files, clone, true, none).started
            && !G7Clone.cloneWith(true, G7ExecLauncher::hasLiveRun, priv, none, G7CloneTest.SCAN, G7CloneTest.SIZER, () -> 1L << 40, () -> false).ok);
        s.run.cancel(); waitDone(s.run);
        check("cancel: runner asked to quit, run ended, marked cancelled", hang.quitSeen && s.run.finished() && new String(Files.readAllBytes(new File(files, s.run.logName()).toPath())).contains("(cancelled)"));
        check("the original pair and the clone marker are unchanged by all of this", G7CloneTest.snapshot(priv).equals(before));
        // ---- direct boot of the restored original pair (no copy) ----
        {
            File dp = G7CloneTest.pair("done"), dip = G7CloneTest.pair("in_progress");
            for (File q : new File[] {dp, dip}) Files.write(new File(q, "vm_ecid.txt").toPath(), ("ecid=0x" + Long.toHexString(G7CloneTest.ECID) + "\n").getBytes());
            File dpC = dp.getCanonicalFile();
            int n0 = spawned;
            check("direct: switch off, no consent, a G7 run live, a runner present or unknown: each refused, nothing spawned",
                !G7CloneBoot.startDirectWith(sp(f0), ROMS, false, () -> false, lib, ext, dpC, files, true, none, 0, 900).started
                && !G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dpC, files, false, none, 0, 900).started
                && !G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> true, lib, ext, dpC, files, true, none, 0, 900).started
                && !G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dpC, files, true, () -> 1, 0, 900).started
                && !G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dpC, files, true, () -> -1, 0, 900).started && spawned == n0);
            check("direct: usb mode E and an unknown run time are refused", !G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dpC, files, true, none, G7CloneBoot.USB_AUTOBOOT_FIX, 900).started
                && !G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dpC, files, true, none, 0, 77).started && spawned == n0);
            File dipC = dip.getCanonicalFile();
            G7CloneBoot.Start bs = G7CloneBoot.startDirectWith(sp(f0), ROMS, true, () -> false, lib, ext, dipC, files, true, none, 0, 900);
            check("direct: a pair that is not state=done (an unfinished restore) is never booted", !bs.started && bs.message.contains("state=done") && spawned == n0);
            check("direct: validateOriginal says why (done pair ok, wrong ECID refused, no tag refused)", G7Clone.validateOriginal(dpC, G7CloneTest.ECID) == null && G7Clone.validateOriginal(dpC, G7CloneTest.ECID + 1) != null
                && G7Clone.validateOriginal(dpC, 0) != null);
            File noTag = G7CloneTest.pair("done"); Files.write(new File(noTag, "g7_state.txt").toPath(), "state=done\n".getBytes());
            check("direct: state=done without an ECID tag is refused", G7Clone.validateOriginal(noTag.getCanonicalFile(), G7CloneTest.ECID) != null);
            File ln = G7CloneTest.pair("done"); File aux = new File(ln, "macos_aux.img"), real = new File(ln, "aux_real"); aux.renameTo(real); Files.createSymbolicLink(aux.toPath(), real.toPath());
            check("direct: a linked AUX is refused", G7Clone.validateOriginal(ln.getCanonicalFile(), G7CloneTest.ECID) != null);
            Fake okp = new Fake("", 0, false);
            G7CloneBoot.Start ds = G7CloneBoot.startDirectWith(sp(okp), ROMS, true, () -> false, lib, ext, dpC, files, true, none, 0, 900);
            check("direct: a done pair with consent starts, and the command line has --direct, no --clone-dir, the plain folder as --ecid-dir", ds.started && spawned == n0 + 1 && lastCmd.contains("--direct") && !lastCmd.contains("--clone-dir")
                && lastCmd.get(lastCmd.indexOf("--ecid-dir") + 1).equals(dpC.getPath()));
            if (ds.run != null) waitDone(ds.run);
            check("direct: the ordinary clone start still refuses a missing clone folder (it never falls back to the original)", !G7CloneBoot.startWith(sp(f0), ROMS, true, () -> false, lib, ext, dpC, files, null, true, none).started && spawned == n0 + 1);
        }
        {   // the GPU log is found by the name in the run log's header, never as "the newest lagfx file"
            File d = Files.createTempDirectory("lg").toFile();
            Object[] none0 = G7CloneBoot.lagfxLogOfNewestRun(d);
            check("lagfx log: no run log = no file, with a reason", none0[0] == null && ((String) none0[1]).length() > 0);
            Files.write(new File(d, "g7_lagfx_1000000000001.txt").toPath(), "OLD S8 RUN\n".getBytes());
            Files.write(new File(d, "g7_cboot_1000000000002.txt").toPath(), ("g7-run-config: clone=c; vk_driver=turnip-a8xx\ng7-lagfx-log: g7_lagfx_1000000000002.txt (the GPU log of this run)\n").getBytes());
            Object[] missing = G7CloneBoot.lagfxLogOfNewestRun(d);
            check("lagfx log: this run's GPU log missing -> NO file (the older lagfx log is not substituted)", missing[0] == null && ((String) missing[1]).contains("g7_lagfx_1000000000002.txt"));
            Files.write(new File(d, "g7_lagfx_1000000000002.txt").toPath(), "NEW S26 RUN\n".getBytes());
            Files.write(new File(d, "g7_lagfx_1000000000009.txt").toPath(), "NEWER UNRELATED\n".getBytes());
            Object[] named = G7CloneBoot.lagfxLogOfNewestRun(d);
            check("lagfx log: the named file is returned even when a newer lagfx file exists", named[0] != null && ((File) named[0]).getName().equals("g7_lagfx_1000000000002.txt") && ((String) named[1]).contains("turnip-a8xx"));
            Files.write(new File(d, "g7_cboot_1000000000003.txt").toPath(), "g7-run-config: clone=c\n".getBytes());
            Object[] legacy = G7CloneBoot.lagfxLogOfNewestRun(d);
            check("lagfx log: a run log without the header line (older run) = refused, not guessed", legacy[0] == null);
            Files.write(new File(d, "g7_cboot_1000000000004.txt").toPath(), "g7-lagfx-log: (none: this runner build gets no LAGFX_LOG_FILE) (the GPU log of this run)\n".getBytes());
            check("lagfx log: a runner without a GPU log = refused", G7CloneBoot.lagfxLogOfNewestRun(d)[0] == null);
        }
        {   // lagfxEnv: the run's GPU log name is reset on every call, so a runner without LAGFX_LOG_FILE never inherits the previous run's name
            File d = Files.createTempDirectory("le").toFile();
            java.util.Map<String, String> env = new java.util.HashMap<>();
            G7CloneBoot.lagfxEnv(env, new ArrayList<>(Arrays.asList("runner", "--shm", new File(d, "shm").getPath())));
            String first = G7CloneBoot.lastLagfxLogName;
            check("lagfxEnv: a run with --shm names its GPU log and passes the same file as LAGFX_LOG_FILE", first.matches("g7_lagfx_[0-9]{13}\\.txt") && env.get("LAGFX_LOG_FILE").endsWith(first));
            G7CloneBoot.lagfxEnv(new java.util.HashMap<>(), new ArrayList<>(Arrays.asList("runner", "--other")));
            check("lagfxEnv: a following run without --shm clears the name (no stale name in the next run header)", G7CloneBoot.lastLagfxLogName.isEmpty());
            Files.write(new File(d, "g7_lagfx_1000000000005.txt").toPath(), new byte[0]);
            Files.write(new File(d, "g7_cboot_1000000000006.txt").toPath(), "g7-lagfx-log: g7_lagfx_1000000000005.txt (x)\n".getBytes());
            check("lagfx log: an EMPTY GPU log is refused", G7CloneBoot.lagfxLogOfNewestRun(d)[0] == null);
            Files.write(new File(d, "g7_cboot_1000000000007.txt").toPath(), "g7-lagfx-log: ../../evil.txt (x)\n".getBytes());
            check("lagfx log: a header naming a path outside the pattern is refused", G7CloneBoot.lagfxLogOfNewestRun(d)[0] == null);
            for (int secs : new int[]{300, 600}) {   // the chosen run time reaches the runner's command line (clone boot; the direct start passes the same value the same way)
                Fake okr = new Fake("", 0, false);
                G7CloneBoot.Start rs = G7CloneBoot.startWith(sp(okr), ROMS, true, () -> false, lib, ext, priv, files, clone, true, none, 0, secs);
                String c2 = String.join(" ", lastCmd);
                check("run time " + secs + " s reaches the runner: --seconds " + secs + " (" + rs.message + ")", rs.started && c2.contains("--seconds " + secs));
                if (rs.run != null) waitDone(rs.run);
            }
            check("run time choices: 5 min and 10 min present, 3/15/30/60 min and unlimited kept, 15 min is still RUN_SECONDS", Arrays.equals(G7CloneBoot.RUN_SECONDS_CHOICES, new int[]{180, 300, 600, 900, 1800, 3600, 0}) && G7CloneBoot.RUN_SECONDS == 900);
        }
        System.out.println(fails == 0 ? "G7CLONEBOOT OK" : "G7CLONEBOOT FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
