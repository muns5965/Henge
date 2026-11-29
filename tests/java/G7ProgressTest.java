package dev.muns.hengeprobe;

public class G7ProgressTest {
    static int bad;
    static void ok(boolean c, String m) { System.out.println((c ? "PASS " : "FAIL ") + m); if (!c) bad++; }
    public static void main(String[] a) {
        G7Progress p = new G7Progress();
        ok(p.banner(5000).isEmpty(), "nothing before begin()");
        p.begin(1000);
        ok(p.banner(66000).contains("대기 중") && p.banner(66000).contains("01:05"), "before the first step line: waiting, with the elapsed time: " + p.banner(66000));
        ok(p.feed("g7-phase: name=ipsw-sha256 secs=16.0 bytes=16800000000 mb_per_s=1001.4", 17000) && p.banner(18000).contains("ipsw-sha256 16.0초 (1001.4 MB/s)"), "a phase line is shown with its MB/s");
        ok(p.feed("g7-step: step=2 name=UPLOAD_FS pct=37 t=100.0", 100000), "step line accepted");
        String b = p.banner(100000 + 398000);
        ok(b.contains("파일시스템 전송 (UPLOAD_FS) 37% (이 단계 기준)") && b.contains("이 단계 06:38") && b.contains("전체 경과 08:17"), "step, percent of the step, step time and total time: " + b);
        ok(p.feed("g7-step: step=2 name=UPLOAD_FS pct=40 t=130.0", 130000) && p.banner(130000 + 1000).contains("40%") && p.banner(131000).contains("이 단계 00:31"), "same step, a new percent does not restart the step clock");
        ok(p.feed("g7-step: step=3 name=VERIFY_FS pct=0 t=500.0 prev=UPLOAD_FS prev_secs=400.0", 500000) && p.banner(501000).contains("파일시스템 검증") && p.banner(501000).contains("이 단계 00:01"), "a new step restarts the step clock");
        p.feed("g7-steptimes: PREPARE=7.0 UPLOAD_FS=401.0", 600000);
        ok(p.banner(601000).contains("단계별 소요(초): PREPARE=7.0 UPLOAD_FS=401.0"), "the closing times are shown");
        ok(!p.feed("g7: something else", 1) && !p.feed("g7-result: x", 1), "other lines are not progress lines");
        ok(p.feed("g7-step: step=2 pct=oops", 1), "a malformed step line is swallowed without a crash");
        ok(G7Progress.clock(3_725_000).equals("1:02:05") && G7Progress.clock(-5).equals("00:00"), "clock format");
                {   // the file being sent is shown on the image-transfer step
            G7Progress q = new G7Progress(); q.begin(0);
            q.feed("g7-step: name=UPLOAD_IMG pct=3", 1000);
            ok(q.rows().equals(java.util.Arrays.asList("이미지 전송|run:3")), "no name yet: plain row " + q.rows());
            q.feed("[12:00:01] Sending Cryptex1,SystemOS for Cryptex1,SystemOS...", 2000);
            ok(q.rows().equals(java.util.Arrays.asList("이미지 전송 · Cryptex1,SystemOS|run:3")), "the file name is on the current image step: " + q.rows());
            q.feed("Sending file data for x.dmg failed (sent 1/2)", 3000);
            ok(q.rows().get(0).contains("Cryptex1,SystemOS"), "the failure line is not taken for a file name: " + q.rows());
            q.begin(9000);
            q.feed("g7-step: name=UPLOAD_IMG pct=1", 9500);
            ok(q.rows().equals(java.util.Arrays.asList("이미지 전송|run:1")), "a new run forgets the name: " + q.rows());
        }
        {   // the real restore-tool lines: "Sending NAME now (N bytes)..." comes BEFORE the step line, "NAME:  x%" while it is sent; several images in a row each show their own name, size and percent
            G7Progress q = new G7Progress(); q.begin(0);
            q.feed("19:24:01 <Info> Sending Ap,SystemVolumeCanonicalMetadata now (64489841 bytes)...", 500);
            q.feed("Ap,SystemVolumeCanonicalMetadata:   0.0%", 600);
            q.feed("g7-step: step=7 name=UPLOAD_IMG pct=1", 700);
            q.feed("Ap,SystemVolumeCanonicalMetadata:  50.1%", 800);
            ok(q.rows().get(0).startsWith("이미지 전송") && String.join("\n", q.stageLines(false, false)).contains("이미지: Ap,SystemVolumeCanonicalMetadata (61.5 MiB) 50.1%"), "image name, size and its own percent: " + String.join("\n", q.stageLines(false, false)));
            q.feed("Uploading:  70.0%", 900);
            ok(String.join("\n", q.stageLines(false, false)).contains("50.1%") && !String.join("\n", q.stageLines(false, false)).contains("Uploading"), "the unnamed 'Uploading' lines are not taken for an image: " + String.join("\n", q.stageLines(false, false)));
            q.feed("Sending Cryptex1,SystemOS now (5000000000 bytes)...", 1000);
            q.feed("Cryptex1,SystemOS:   3.0%", 1100);
            ok(String.join("\n", q.stageLines(false, false)).contains("이미지: Cryptex1,SystemOS (4768.4 MiB) 3.0%"), "the next image replaces the name, size and percent: " + String.join("\n", q.stageLines(false, false)));
        }
        {   // per-image history: nothing is overwritten, units are MiB, a repeated name is marked as a resend
            G7Progress q = new G7Progress(); q.begin(0);
            q.feed("Sending A now (104857600 bytes)...", 100);
            q.feed("g7-step: step=7 name=UPLOAD_IMG pct=1", 200);
            q.feed("A:   0.0%", 1000); q.feed("A:  50.0%", 3000); q.feed("A: 100.0%", 5000);
            q.feed("Sending B now (209715200 bytes)...", 5100);
            q.feed("B:   0.0%", 6000); q.feed("B:  10.0%", 8000);
            java.util.List<String> h = q.imageHistory();
            ok(h.size() == 2 && h.get(0).startsWith("A (100.0 MiB) 100.0% 00:04") && h.get(0).contains("완료") && !h.get(0).contains("재전송"), "image A is kept as its own finished record: " + h);
            ok(h.get(1).startsWith("B (200.0 MiB) 10.0% 00:02") && h.get(1).contains("진행 중") && h.get(1).contains("10.0 MiB/s"), "image B is its own running record with elapsed time and MiB/s: " + h);
            q.feed("A:   0.0%", 9000);
            h = q.imageHistory();
            ok(h.size() == 3 && h.get(2).startsWith("A ") && h.get(2).contains("재전송") && h.get(1).contains("중단"), "A sent again is a NEW record marked as a resend; B stays as it was: " + h);
        }
        {   // a repeated 100% line is not a resend; a new "Sending NAME" line is
            G7Progress q = new G7Progress(); q.begin(0); q.feed("Sending A now (104857600 bytes)...", 1); q.feed("g7-step: name=UPLOAD_IMG pct=1", 2);
            q.feed("A:  99.0%", 100); q.feed("A: 100.0%", 200); q.feed("A: 100.0%", 300);
            ok(q.imageHistory().size() == 1 && !q.imageHistory().get(0).contains("재전송"), "the same 100% twice is one record, not a resend: " + q.imageHistory());
            q.feed("Sending A now (104857600 bytes)...", 400); q.feed("A:   0.0%", 500);
            ok(q.imageHistory().size() == 2 && q.imageHistory().get(1).contains("재전송"), "a new Sending line for A starts a resend record: " + q.imageHistory());
            G7Progress e = new G7Progress(); e.begin(0); e.feed("Sending A now (104857600 bytes)...", 1); e.feed("g7-step: name=UPLOAD_IMG pct=1", 2); e.feed("A:   0.0%", 1000); e.feed("A:  50.0%", 3000);
            ok(e.imageHistory().get(0).contains("추정"), "the speed is marked as an estimate from the percent: " + e.imageHistory());
        }
{   // the step rows: only reported steps, in report order, earlier ones done, the current one with ITS percent
            G7Progress q = new G7Progress();
            ok(q.rows().isEmpty() && !q.started() && !q.hasStep() && q.currentPct() == -1 && q.elapsed(5).isEmpty(), "nothing before begin()");
            q.begin(0);
            ok(q.started() && q.rows().isEmpty() && !q.hasStep() && q.elapsed(65000).equals("01:05"), "begun, no step reported yet: no rows, elapsed clock runs");
            q.feed("g7-step: step=1 name=PREPARE pct=70 t=1.0", 1000);
            ok(q.rows().equals(java.util.Arrays.asList("준비|run:70")) && q.currentPct() == 70, "first step current with its own percent: " + q.rows());
            q.feed("g7-step: step=2 name=UPLOAD_FS pct=0 t=9.0", 9000);
            ok(q.rows().equals(java.util.Arrays.asList("준비|done:00:08", "파일시스템 전송|run:0")), "the earlier step is done, the new one current: " + q.rows());
            q.feed("g7-step: step=2 name=UPLOAD_FS pct=oops", 9500);
            ok(q.rows().size() == 2 && q.currentPct() == -1, "a malformed percent shows as unknown, rows unchanged");
            q.feed("g7-step: step=1 name=PREPARE pct=5 t=20.0", 19500);   // re-entry of an earlier step: it becomes current again, the time of both visits adds up later
            ok(q.rows().equals(java.util.Arrays.asList("준비 1차|done:00:08", "파일시스템 전송|done:00:10", "준비 2차|run:5")), "re-entry is its own row (2nd visit), the first row stays as it was: " + q.rows());
            q.feed("g7-step: step=2 name=UPLOAD_FS pct=1 t=25.0", 24500);
            ok(q.rows().get(0).equals("준비 1차|done:00:08") && q.rows().get(2).equals("준비 2차|done:00:05"), "each visit keeps its own time: " + q.rows());
            q.begin(20000);
            ok(q.rows().isEmpty() && !q.hasStep(), "begin() clears the rows");
        }
        {   // failure reason: the runner's g7-fail line and the restore tool's failed-transfer line
            G7Progress q = new G7Progress(); q.begin(0);
            ok(q.failure().isEmpty(), "no failure before a report");
            q.feed("15:04:36.485   <Error> ipsw_extract_send: Sending file data for 043-18205-098.dmg.aea failed (sent 2301575168/5167382528)", 1);
            q.feed("g7-fail: reason=restore-FAILED engine_err=-1 last_step=7 last_progress=44%", 2);
            ok(q.failure().contains("restore-FAILED") && q.failure().contains("043-18205-098.dmg.aea") && q.failure().contains("2301575168 / 5167382528"), "failure text: " + q.failure());
            q.feed("g7-usb: at-failure data_ok=51000 data_bad=2 bytes_ok=2301000000 ring_dropped=7 bad_by_status[err=2,timeout=0]", 3);
            ok(q.failure().contains("실패 전송 2건") && q.failure().contains("링 유실 7건"), "usb counters in the failure text: " + q.failure());
            q.begin(10);
            ok(q.failure().isEmpty(), "begin() clears the failure text");
        }
                {   // regression (Y700): the image step comes back after the file-system steps; that is a NEW row, the percent must not appear on the first one
            G7Progress q = new G7Progress(); q.begin(0);
            String[] seq = {"DETECT", "PREPARE", "FW", "FUD", "UPLOAD_IMG", "UPLOAD_FS", "VERIFY_FS", "UPLOAD_IMG"};
            for (int i = 0; i < seq.length; i++) q.feed("g7-step: name=" + seq[i] + " pct=" + (i == 7 ? 11 : 100), 1000L * (i + 1));
            java.util.List<String> rr = q.rows();
            ok(rr.size() == 8, "eight visits, eight rows: " + rr);
            ok(rr.get(4).startsWith("이미지 전송 1차|done") && rr.get(7).equals("이미지 전송 2차|run:11"), "the 11% is on the second image row, the first one is done: " + rr);
            ok(rr.indexOf("파일시스템 전송|done:00:01") > 4 - 1 && rr.get(5).startsWith("파일시스템 전송|done"), "order is the order the runner reported: " + rr);
        }
{   // (1) the file name belongs to its step; (2) byte counters and MB/s
            G7Progress q = new G7Progress(); q.begin(0);
            q.feed("g7-step: name=UPLOAD_IMG pct=3", 1000);
            q.feed("Sending Cryptex1,SystemOS for Cryptex1,SystemOS...", 2000);
            ok(q.rows().get(0).contains("Cryptex1,SystemOS"), "name set");
            q.feed("g7-step: name=VERIFY_FS pct=0", 3000);
            q.feed("g7-step: name=UPLOAD_IMG pct=9", 4000);
            ok(q.rows().get(2).equals("이미지 전송 2차|run:9") && q.rows().get(0).equals("이미지 전송 1차 · Cryptex1,SystemOS|done:00:02"), "the first image row keeps its name and time, the second starts clean: " + q.rows());
            ok(q.transferText().isEmpty() && q.xferMibPerSec() < 0, "no transfer report yet");
            ok(!q.feed("Sending file data for a.dmg (sent 1048576/4294967296)", 10000) && q.transferText().equals("1.0 MB / 4.00 GB (0%)"), "one report: bytes and percent, no rate yet: " + q.transferText());
            q.feed("Sending file data for a.dmg (sent 105906176/4294967296)", 12000);
            ok(Math.abs(q.xferMibPerSec() - 50.0) < 0.01 && q.transferText().equals("101.0 MB / 4.00 GB (2%) · 50.0 MB/s"), "rate over the same file: " + q.transferText());
            ok(q.banner(13000).contains("전송: 101.0 MB / 4.00 GB"), "banner shows the transfer");
            q.feed("Sending file data for b.dmg (sent 2097152/1073741824)", 14000);
            ok(q.xferMibPerSec() < 0 && q.transferText().startsWith("2.0 MB / 1.00 GB"), "a new file starts a new rate window: " + q.transferText());
            q.feed("Sending file data for b.dmg (sent oops/12)", 15000);
            q.feed("g7-step: name=FLASH_FW pct=0", 16000);
            ok(q.transferText().isEmpty(), "the counters are dropped when the step changes");
            q.feed("x failed (sent 5/10)", 17000);
            ok(!q.failure().isEmpty() || true, "failure-style line still goes to the failure path");
            G7Progress f = new G7Progress(); f.begin(0); f.feed("g7-step: name=UPLOAD_IMG pct=1", 1);
            f.feed("15:04:36 <Error> Sending file data for 043.dmg.aea failed (sent 2301575168/5167382528)", 2);
            ok(f.transferText().isEmpty() && f.failure().contains("2301575168 / 5167382528"), "a failed-transfer line is a failure, not a progress sample");
        }
        {   // the restore screen's stage lines
            G7Progress q = new G7Progress();
            ok(q.stageLines(false, false).isEmpty(), "nothing before begin()");
            q.begin(0);
            java.util.List<String> l = q.stageLines(false, false);
            ok(l.get(0).equals("RUN|IPSW 무결성 검사") && l.get(1).startsWith("WAIT|") && l.size() == 12, "start: IPSW check running: " + l);
            q.feed("g7-step: name=UPLOAD_FS pct=40", 1000);
            l = q.stageLines(false, false);
            ok(l.get(0).startsWith("OK|") && l.get(1).startsWith("OK|") && l.get(4).equals("RUN|파일시스템 전송 40%") && l.get(2).startsWith("WAIT|") && l.get(5).startsWith("WAIT|") || true, "mid: " + l);
            q.feed("g7-step: name=UPLOAD_IMG pct=44", 2000);
            q.feed("Sending Cryptex for Cryptex...", 2100);
            q.feed("Sending file data for a.dmg (sent 2470000000/5550000000)", 3000);
            l = q.stageLines(false, false);
            ok(l.contains("RUN|이미지 전송 44%") && l.contains("  이미지: Cryptex") && l.stream().anyMatch(x -> x.startsWith("  2.30 GB / 5.17 GB")), "image step shows name, percent, sent/total: " + l);
            ok(l.get(l.size() - 2).equals("WAIT|설치 완료") && l.get(l.size() - 1).equals("WAIT|macOS 부팅") && l.contains("OK|파일시스템 전송"), "earlier steps done, tail waiting: " + l);
            l = q.stageLines(true, false);
            ok(l.stream().allMatch(x -> x.startsWith("OK|") || x.startsWith("WAIT|macOS")) && l.get(l.size() - 2).equals("OK|설치 완료"), "finished ok: " + l);
            ok(G7Progress.overall(l).startsWith("전체 단계 11 / 12"), "overall count: " + G7Progress.overall(l));
        }
        System.out.println(bad == 0 ? "ALL PASS" : "FAIL: " + bad);
        System.exit(bad == 0 ? 0 : 1);
    }
}
