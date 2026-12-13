package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.List;

/** IpswRunLog on a plain JVM: naming, retention, size bound, credential scrubbing, exit-status text, reading a log back (failure summary, after an app restart). New-feature coverage: nothing like it existed before. */
public final class IpswRunLogTest {
    static int fails = 0, passes = 0;
    static void check(boolean ok, String what) { if (!ok) { fails++; System.out.println("FAIL " + what); } else { passes++; System.out.println("ok   " + what); } }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("ipswlog").toFile();

        // names and collisions
        IpswRunLog l1 = IpswRunLog.open(d, 1796817826840L, "model=A", "mode=full");
        IpswRunLog l2 = IpswRunLog.open(d, 1796817826840L, "model=A", "mode=full");
        check(l1 != null && l2 != null && l1.file().getName().equals("g7_ipsw_dl_1796817826840.txt") && l2.file().getName().equals("g7_ipsw_dl_1796817826840-2.txt"), "same millisecond twice: second file gets -2 (" + l2.file().getName() + ")");
        check(IpswRunLog.isLogName("g7_ipsw_dl_1796817826840.txt") && IpswRunLog.isLogName("g7_ipsw_dl_1796817826840-2.txt") && !IpswRunLog.isLogName("g7_ipsw_dl_17968178268.txt") && !IpswRunLog.isLogName("../g7_ipsw_dl_1796817826840.txt") && !IpswRunLog.isLogName("g7_run_1796817826840.txt"), "isLogName accepts only this class's names");
        l1.finish(0, false, "x"); l2.finish(0, false, "x");

        // retention: the newest KEEP files stay
        File d2 = Files.createTempDirectory("ipswlog2").toFile();
        for (int i = 0; i < 9; i++) { IpswRunLog l = IpswRunLog.open(d2, 1796817826000L + i * 1000, "", "mode=full"); l.finish(0, false, ""); }
        List<File> left = IpswRunLog.list(d2);
        check(left.size() == IpswRunLog.KEEP && left.get(0).getName().equals("g7_ipsw_dl_1796817830000.txt") && IpswRunLog.newest(d2).getName().equals("g7_ipsw_dl_1796817834000.txt"), "9 runs: only the newest " + IpswRunLog.KEEP + " logs remain (" + left.size() + ", oldest " + left.get(0).getName() + ")");
        new File(d2, "g7_run_1796817826000.txt").createNewFile(); new File(d2, "other.txt").createNewFile();
        IpswRunLog.open(d2, 1796817840000L, "", "mode=full").finish(0, false, "");
        check(new File(d2, "g7_run_1796817826000.txt").exists() && new File(d2, "other.txt").exists(), "retention touches no other file of the directory");

        // size bound: noise is cut, the lines that matter still get in
        File d3 = Files.createTempDirectory("ipswlog3").toFile();
        IpswRunLog b = IpswRunLog.open(d3, 1796817826000L, "", "mode=full");
        b.line("dl: g7-ipsw-start: v=1 build_id=abc");
        for (int i = 0; i < 20000; i++) b.line("dl: REPLY 206 Content-Range bytes " + i + "-" + (i + 1) + "/99 accepted, line number " + i);
        b.line("dl: g7-ipsw-error: stage=transfer curl_code=56 http=206");
        b.line("dl: g7-ipsw-end: exit=5 code=interrupted resume=yes");
        b.finish(5, false, "gave up");
        String txt = new String(Files.readAllBytes(b.file().toPath()), StandardCharsets.UTF_8);
        check(b.file().length() <= IpswRunLog.MAX_BYTES + IpswRunLog.RESERVE, "a flood of 20000 lines: file is " + b.file().length() + " bytes, not more than " + (IpswRunLog.MAX_BYTES + IpswRunLog.RESERVE));
        check(txt.contains("g7-ipsw-start:") && txt.contains("g7-ipsw-error: stage=transfer") && txt.contains("g7-ipsw-end: exit=5") && txt.contains("g7-ipsw-java-end:") && txt.contains("lines_dropped="), "  start, error, end and java-end lines survive the flood; the count of dropped lines is written");

        // progress and speed are not stored, but the last one is reported
        File d4 = Files.createTempDirectory("ipswlog4").toFile();
        IpswRunLog p = IpswRunLog.open(d4, 1796817826000L, "model=Pad soc=X", "mode=full parallel=4");
        for (int i = 1; i <= 100; i++) { p.line("dl: PROGRESS " + (i * 1000) + " 500000"); p.line("dl: SPEED " + (i * 10) + " conns=4 allowed=4"); }
        p.finish(139, false, "no result line");
        String t4 = new String(Files.readAllBytes(p.file().toPath()), StandardCharsets.UTF_8);
        check(!t4.contains("dl: PROGRESS") && !t4.contains("dl: SPEED") && t4.contains("last_progress=100000/500000") && t4.contains("last_speed=\"1000 conns=4 allowed=4\""), "PROGRESS/SPEED lines are not stored, the last of each is in the java-end line");
        check(t4.contains("native_end_line=MISSING") && t4.contains("exit=139") && t4.contains("SIGSEGV") && t4.startsWith("g7-ipsw-launch: v=1 ts_ms=1796817826000 mode=full parallel=4 ctx=\"model=Pad soc=X\""), "native death: exit status, signal name, 'end line MISSING' and the launch line (device context) are in the log");

        // credentials
        File d5 = Files.createTempDirectory("ipswlog5").toFile();
        IpswRunLog c = IpswRunLog.open(d5, 1796817826000L, "model=Pad url=https://ctxuser:ctxpw@h.example/p?ctxtoken=1", "mode=full");
        c.line("dl: g7-ipsw-start: url=https://user:secretpw@cdn.example.com/a/b.ipsw?token=TOK123#frag size=1");
        c.line("dl: RECONNECT 1: transfer interrupted: connection to https://user2:pw2@x.example/q?sig=SIG failed");
        c.line("something on stderr from http://u:p@h/x?k=v");
        c.finish(5, false, "see https://a:b@c/d?e=f");
        String t5 = new String(Files.readAllBytes(c.file().toPath()), StandardCharsets.UTF_8);
        boolean leak = false; for (String s : new String[] { "secretpw", "TOK123", "frag", "pw2", "SIG", "u:p@", "k=v", "ctxpw", "ctxtoken", "a:b@", "?e=f" }) if (t5.contains(s)) { leak = true; System.out.println("   leaked: " + s); }
        check(!leak && t5.contains("https://cdn.example.com/a/b.ipsw") && t5.contains("x.example/q"), "URL userinfo, query and fragment never reach the file (all kinds of lines, ctx and result text too); scheme+host+path stay");
        check(IpswRunLog.scrub("a https://u:p@h:8443/x/y?z=1&w=2 b").equals("a https://h:8443/x/y b") && IpswRunLog.scrub("no url here").equals("no url here"), "scrub(): exact result on an example");

        // exit status text
        check(IpswRunLog.describeExit(0).equals("done") && IpswRunLog.describeExit(8).startsWith("stopped") && IpswRunLog.describeExit(137).contains("SIGKILL") && IpswRunLog.describeExit(134).contains("SIGABRT") && IpswRunLog.describeExit(-1).contains("not started"), "describeExit: program codes, signals, -1");

        // reading back: a failed run's summary (fresh object graph = what the screen sees after an app restart)
        File d6 = Files.createTempDirectory("ipswlog6").toFile();
        IpswRunLog f = IpswRunLog.open(d6, 1796817826000L, "model=Pad", "mode=full");
        f.line("dl: g7-ipsw-start: v=1 build_id=abc");
        f.line("dl: g7-ipsw-error: stage=dns curl_code=6 curl_name=COULDNT_RESOLVE_HOST curl_msg=\"could not resolve host cdn\" errno=0 errno_msg=\"\" op=- http=0 retry=yes committed=0");
        f.line("dl: g7-ipsw-error: stage=tls_connect curl_code=60 curl_name=PEER_FAILED_VERIFICATION curl_msg=\"certificate check failed\" errno=0 errno_msg=\"\" op=- http=0 retry=no committed=1048576");
        f.line("dl: g7-ipsw-end: exit=5 code=interrupted elapsed_ms=900 downloaded_bytes=0 committed_bytes=1048576 expected_bytes=16814137790 retries=2 attempts=3 stage=tls_connect final_reason=\"transfer interrupted\" partial_preserved=yes part_bytes=1048576 meta=present sha256=not_run resume=yes");
        f.finish(5, false, "transfer interrupted");
        IpswRunLog.Summary s = IpswRunLog.summarize(IpswRunLog.newest(d6));
        String ds = IpswRunLog.describe(s);
        check(IpswRunLog.isFailure(s) && s.stage.equals("tls_connect") && s.curlCode.equals("60") && s.exit.equals("5") && s.resume.equals("yes") && s.errorLines == 2, "summary of a failed log: last error stage/code, exit, resume, 2 error lines");
        check(ds.contains("보안 연결") && ds.contains("curl 60 PEER_FAILED_VERIFICATION") && ds.contains("종료 코드 5") && ds.contains("이어받기: 가능") && ds.contains("16814137790"), "failure text (Korean) names the cause, the codes and that resume is possible");
        // success
        File d7 = Files.createTempDirectory("ipswlog7").toFile();
        IpswRunLog ok = IpswRunLog.open(d7, 1796817826000L, "", "mode=full");
        ok.line("dl: g7-ipsw-end: exit=0 code=done resume=n/a sha256=match"); ok.finish(0, false, "complete");
        check(!IpswRunLog.isFailure(IpswRunLog.summarize(ok.file())), "a successful run is not shown as a failure (but its log is kept: " + ok.file().exists() + ")");
        IpswRunLog pz = IpswRunLog.open(d7, 1796817827000L, "", "mode=stop_after");
        pz.line("dl: g7-ipsw-end: exit=7 code=paused resume=yes"); pz.finish(7, false, "paused");
        check(!IpswRunLog.isFailure(IpswRunLog.summarize(pz.file())), "a planned pause is not a failure");
        // a cancel below API 33: the pipe is closed, no end line, but the person asked for it
        File dc = Files.createTempDirectory("ipswlogc").toFile();
        IpswRunLog cn = IpswRunLog.open(dc, 1796817826000L, "", "mode=full");
        cn.failed(new java.io.IOException("Stream closed"), true);
        IpswRunLog.Summary scn = IpswRunLog.summarize(cn.file());
        check(scn.cancelled && !IpswRunLog.isFailure(scn) && IpswRunLog.describe(scn).contains("사용자가 중단"), "a stop pressed by the person is not shown as a failure, also without an end line");
        // a log whose program died (no end line)
        File d8 = Files.createTempDirectory("ipswlog8").toFile();
        IpswRunLog dead = IpswRunLog.open(d8, 1796817826000L, "", "mode=full");
        dead.line("dl: PROGRESS 4096 99999"); dead.finish(139, false, "no result");
        IpswRunLog.Summary sd = IpswRunLog.summarize(dead.file());
        String dd = IpswRunLog.describe(sd);
        check(IpswRunLog.isFailure(sd) && !sd.hasNativeEnd && dd.contains("139") && dd.contains("SIGSEGV") && dd.contains("4096/99999"), "native death: shown as failure with the signal and the last progress");
        // a log with no java-end either (the app was killed during the run)
        File d9 = Files.createTempDirectory("ipswlog9").toFile();
        IpswRunLog cut = IpswRunLog.open(d9, 1796817826000L, "", "mode=full"); cut.line("dl: g7-ipsw-start: v=1");
        IpswRunLog.Summary sc = IpswRunLog.summarize(cut.file());
        check(IpswRunLog.isFailure(sc) && IpswRunLog.describe(sc).contains("앱이 다운로드 도중 종료"), "a log that just stops (app killed mid-run) is a failure with its own text");
        // view
        String v = IpswRunLog.readForView(b.file(), 20000);
        check(v.length() < 25000 && v.contains("bytes omitted") && v.contains("g7-ipsw-end: exit=5"), "readForView of a big log: head + tail with the end line (" + v.length() + " chars)");

        System.out.println(fails == 0 ? "ALL PASS (" + passes + ")" : "FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
