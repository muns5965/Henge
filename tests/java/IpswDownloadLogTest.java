package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.attribute.PosixFilePermissions;
import java.util.ArrayList;
import java.util.List;

/** IpswDownload's error log on a plain JVM with a shell script standing in for libipswdl.so: one log per run, kept after success / network failure / no space / cancel / native crash;
 *  nothing about the Result changes; with no setLog() nothing is written. New-feature coverage (the existing cancel tests are in IpswDownloadTest, which still runs unchanged). */
public final class IpswDownloadLogTest {
    static int fails = 0, passes = 0;
    static void check(boolean ok, String what) { if (!ok) { fails++; System.out.println("FAIL " + what); } else { passes++; System.out.println("ok   " + what); } }
    static File script(File d, String name, String body) throws Exception {
        File exe = new File(d, name);
        Files.write(exe.toPath(), ("#!/bin/sh\n" + body).getBytes(StandardCharsets.UTF_8));
        Files.setPosixFilePermissions(exe.toPath(), PosixFilePermissions.fromString("rwxr-xr-x"));
        return exe;
    }
    static String read(File f) throws Exception { return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("ipswdllog").toFile();
        File work = new File(d, "work"), logs = new File(d, "logs");

        // 1. success: log kept, g7-ipsw lines stay out of the listener, ctx reaches the program through the environment
        File ok = script(d, "ok.sh", "echo \"dl: g7-ipsw-start: v=1 ctx=\\\"$HENGE_IPSW_CTX\\\"\"\necho \"dl: PROGRESS 5 10\"\necho \"dl: g7-ipsw-end: exit=0 code=done resume=n/a sha256=match\"\necho \"dl: RESULT 0 complete\"\nexit 0\n");
        IpswDownload dl = new IpswDownload(ok, work); dl.setLog(logs, "model=TestPad soc=TestSoC sdk=34");
        final List<String> seen = new ArrayList<>(); final long[] prog = {-1};
        IpswDownload.Result r = dl.run(0, new IpswDownload.Listener() { public void onProgress(long x, long t) { prog[0] = x; } public void onLine(String l) { seen.add(l); } });
        String t = read(r.log);
        check(r.code == 0 && r.text.equals("complete") && prog[0] == 5, "success: Result as before (code 0, text, progress callback)");
        check(r.log != null && r.log.getParentFile().equals(logs) && IpswRunLog.isLogName(r.log.getName()), "  a log file g7_ipsw_dl_<stamp>.txt exists in the log directory and is kept after the run (" + r.log.getName() + ")");
        check(t.contains("g7-ipsw-start: v=1 ctx=\"model=TestPad soc=TestSoC sdk=34\"") && t.contains("g7-ipsw-end: exit=0") && t.contains("g7-ipsw-java-end: exit=0") && t.contains("native_end_line=seen") && !t.contains("PROGRESS"), "  the program's lines (with the device context it was given), the end line and java-end are in the file; PROGRESS is not");
        boolean leakedLine = false; for (String s : seen) if (s.startsWith("dl: g7-ipsw-")) leakedLine = true;
        check(!leakedLine && seen.contains("dl: RESULT 0 complete"), "  the listener (the screen's line list) gets no g7-ipsw lines, and still gets the others");

        // 2. network failure
        File net = script(d, "net.sh", "echo \"dl: g7-ipsw-start: v=1\"\necho \"dl: g7-ipsw-error: stage=dns curl_code=6 curl_name=COULDNT_RESOLVE_HOST curl_msg=\\\"could not resolve host x\\\" errno=0 errno_msg=\\\"\\\" op=- http=0 retry=no committed=0\"\necho \"dl: g7-ipsw-end: exit=5 code=interrupted stage=dns resume=from_start\"\necho \"dl: RESULT 5 transfer interrupted\"\nexit 5\n");
        dl = new IpswDownload(net, work); dl.setLog(logs, "m");
        r = dl.run(0, null);
        IpswRunLog.Summary s = IpswRunLog.summarize(r.log);
        check(r.code == 5 && s.stage.equals("dns") && s.curlCode.equals("6") && IpswRunLog.isFailure(s), "network failure (exit 5): Result unchanged; the log says stage=dns curl 6");

        // 3. no space (exit 2)
        File sp = script(d, "sp.sh", "echo \"dl: g7-ipsw-error: stage=storage curl_code=0 curl_name=OK curl_msg=\\\"\\\" errno=28 errno_msg=\\\"No space\\\" op=- http=0 retry=no committed=0\"\necho \"dl: g7-ipsw-end: exit=2 code=refused stage=storage resume=from_start\"\necho \"dl: RESULT 2 not enough free space\"\nexit 2\n");
        dl = new IpswDownload(sp, work); dl.setLog(logs, "m"); r = dl.run(0, null);
        s = IpswRunLog.summarize(r.log);
        check(r.code == 2 && s.stage.equals("storage") && s.errno.equals("28") && IpswRunLog.describe(s).contains("저장 공간"), "no space (exit 2): log kept, stage=storage errno 28");

        // 4. user cancel
        File cx = script(d, "cx.sh", "trap 'echo \"dl: g7-ipsw-error: stage=cancel curl_code=0 curl_name=OK curl_msg=\\\"\\\" errno=0 errno_msg=\\\"\\\" op=- http=0 retry=no\"; echo \"dl: g7-ipsw-end: exit=8 code=cancelled stage=cancel resume=yes\"; echo \"dl: RESULT 8 stopped\"; exit 8' TERM\necho \"dl: PROGRESS 1 10\"\ni=0; while [ $i -lt 200 ]; do sleep 0.1; i=$((i+1)); done\nexit 0\n");
        final IpswDownload dl4 = new IpswDownload(cx, work); dl4.setLog(logs, "m");
        new Thread(() -> { try { Thread.sleep(700); } catch (InterruptedException e) { } dl4.cancel(); }).start();
        long t0 = System.currentTimeMillis(); r = dl4.run(0, null); long ms = System.currentTimeMillis() - t0;
        s = IpswRunLog.summarize(r.log); t = read(r.log);
        // on this JVM (SDK_INT 0) a cancel is destroy(), which also closes the pipe: Result code 5, as IpswDownloadTest expects; on API 33+ it is SIGTERM and the program's own end line (exit 8) arrives
        check((r.code == 5 || r.code == 8) && ms < 10000 && s.cancelled && t.contains("cancel_requested=yes"), "user cancel: ends quickly, log kept, cancelled, cancel_requested=yes (code " + r.code + ", " + ms + " ms)");
        check(!IpswRunLog.isFailure(s) && IpswRunLog.describe(s).contains("사용자가 중단"), "  shown with the text 'stopped by the user', not as a failure");

        // 5. native crash: killed by a signal, no end line, no RESULT line
        File cr = script(d, "cr.sh", "echo \"dl: g7-ipsw-start: v=1\"\necho \"dl: PROGRESS 4096 99999\"\nkill -SEGV $$\nsleep 5\n");
        dl = new IpswDownload(cr, work); dl.setLog(logs, "m"); r = dl.run(0, null);
        t = read(r.log); s = IpswRunLog.summarize(r.log);
        check(r.code == 139 && r.text.contains("139"), "native crash: Result as before (code = 128 + signal, 'ended without a result line') (" + r.code + ")");
        check(t.contains("native_end_line=MISSING") && t.contains("exit=139") && t.contains("SIGSEGV") && t.contains("last_progress=4096/99999") && IpswRunLog.isFailure(s) && !s.hasNativeEnd, "  the log has the exit status, the signal and the last progress; the summary says the program ended without its end line");

        // 6. a program that cannot be started
        dl = new IpswDownload(new File(d, "missing.sh"), work); dl.setLog(logs, "m"); r = dl.run(0, null);
        t = read(r.log);
        check(r.code == -1 && t.contains("g7-ipsw-java-error:") && IpswRunLog.isFailure(IpswRunLog.summarize(r.log)), "program missing: Result -1 as before, the log has the java-error line");

        // 7. no setLog: nothing is written, nothing else changes
        File logs2 = new File(d, "logs2");
        dl = new IpswDownload(ok, work); r = dl.run(0, null);
        check(r.code == 0 && r.log == null && !logs2.exists() && IpswRunLog.list(logs).size() >= 1, "without setLog(): no log file, Result.log null, same result");

        // 8. status() and deletePartial() never write a log
        int before = IpswRunLog.list(logs).size();
        File st = script(d, "st.sh", "echo \"dl: STATUS none\"\necho \"dl: RESULT 0 ok\"\n");
        dl = new IpswDownload(st, work); dl.setLog(logs, "m"); dl.status(); dl.deletePartial();
        check(IpswRunLog.list(logs).size() == before, "status() and deletePartial() leave no log");

        // 9. retention across runs: 8 more runs, at most KEEP files, newest kept
        for (int i = 0; i < 8; i++) { dl = new IpswDownload(ok, work); dl.setLog(logs, "m"); dl.run(0, null); Thread.sleep(3); }
        check(IpswRunLog.list(logs).size() == IpswRunLog.KEEP, "after many runs exactly " + IpswRunLog.KEEP + " logs remain (" + IpswRunLog.list(logs).size() + ")");
        // 10. survives an app restart: a new process only has the files
        IpswRunLog.Summary again = IpswRunLog.summarize(IpswRunLog.newest(logs));
        check(again.file != null && again.hasNativeEnd && again.ok, "the newest log can be read back from the file alone (app restart): hasNativeEnd=" + again.hasNativeEnd);

        System.out.println(fails == 0 ? "ALL PASS (" + passes + ")" : "FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
