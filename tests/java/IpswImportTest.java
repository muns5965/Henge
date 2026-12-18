package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.attribute.PosixFilePermissions;
import java.util.ArrayList;
import java.util.List;

/** IpswDownload.importFrom (DL-002) on a plain JVM with a shell script standing in for libipswdl.so: the command line it builds (no --full, no --parallel, the source path as given),
 *  the Result and the per-run log (mode=import), progress forwarding, and cancel. The copy / SHA-256 / install logic is tested natively (tests/test_ipsw_import.py). */
public final class IpswImportTest {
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
        File d = Files.createTempDirectory("ipswimport").toFile();
        File work = new File(d, "work"), logs = new File(d, "logs"), args = new File(d, "args.txt");
        String src = "/proc/1234/fd/57";   // the shape the app passes for a document it holds open; the script never opens it

        File ok = script(d, "ok.sh", "printf '%s\\n' \"$@\" > '" + args.getPath() + "'\necho \"dl: g7-ipsw-start: v=1 mode=import\"\necho \"dl: PROGRESS 5 10\"\necho \"dl: PROGRESS 10 10\"\necho \"dl: g7-ipsw-end: exit=0 code=done sha256=match resume=n/a\"\necho \"dl: RESULT 0 imported: 10 bytes copied, SHA-256 verified\"\n");
        IpswDownload dl = new IpswDownload(ok, work); dl.setParallel(8); dl.setLog(logs, "model=TestPad");
        final long[] prog = {-1, -1};
        IpswDownload.Result r = dl.importFrom(src, new IpswDownload.Listener() { public void onProgress(long x, long t) { prog[0] = x; prog[1] = t; } public void onLine(String l) { } });
        List<String> argv = Files.readAllLines(args.toPath());
        check(r.code == 0 && r.text.startsWith("imported"), "import success: Result code 0 and the program's text");
        check(argv.size() == 4 && argv.get(0).equals("--dir") && argv.get(1).equals(work.getAbsolutePath()) && argv.get(2).equals("--import-from") && argv.get(3).equals(src), "  the command line is exactly --dir <dir> --import-from <src> (" + argv + ")");
        check(!argv.contains("--full") && !argv.contains("--parallel") && !argv.contains("--stop-after"), "  no download switch is passed (a set parallel count does not leak into an import)");
        check(prog[0] == 10 && prog[1] == 10, "  PROGRESS lines reach the listener");
        String t = read(r.log);
        check(r.log != null && t.contains("mode=import") && t.contains("g7-ipsw-end: exit=0") && t.contains("g7-ipsw-java-end: exit=0"), "  the per-run log is written with mode=import");

        File bad = script(d, "bad.sh", "echo \"dl: g7-ipsw-end: exit=6 code=hash_mismatch sha256=mismatch\"\necho \"dl: RESULT 6 the file has the right size but its SHA-256 differs: NOT installed\"\nexit 6\n");
        dl = new IpswDownload(bad, work); dl.setLog(logs, "m"); r = dl.importFrom("/x/y.ipsw", null);
        check(r.code == 6 && r.text.contains("NOT installed"), "hash mismatch (6) comes back as it is");

        File cx = script(d, "cx.sh", "trap 'echo \"dl: RESULT 8 stopped on request\"; exit 8' TERM\nwhile true; do sleep 0.1; done\n");
        final IpswDownload dl3 = new IpswDownload(cx, work);
        new Thread(() -> { try { Thread.sleep(700); } catch (InterruptedException e) { } dl3.cancel(); }).start();
        long t0 = System.currentTimeMillis(); r = dl3.importFrom("/x/y.ipsw", null); long ms = System.currentTimeMillis() - t0;
        check((r.code == 5 || r.code == 8) && ms < 10000, "cancel() ends an import quickly (code " + r.code + ", " + ms + " ms)");

        // the download path: no --recv-buffer by default (as before), "--recv-buffer 1" only when asked
        File args2 = new File(d, "args2.txt");
        File rs = script(d, "rs.sh", "printf '%s\\n' \"$@\" > '" + args2.getPath() + "'\necho \"dl: RESULT 0 ok\"\n");
        dl = new IpswDownload(rs, work); dl.run(0, null);
        check(!Files.readAllLines(args2.toPath()).contains("--recv-buffer"), "run(): no --recv-buffer unless it was asked for (default as before)");
        dl = new IpswDownload(rs, work); dl.setRecvBuffer(true); dl.run(0, null);
        List<String> a2 = Files.readAllLines(args2.toPath()); int ix = a2.indexOf("--recv-buffer");
        check(ix >= 0 && a2.get(ix + 1).equals("1") && a2.contains("--full"), "run(): setRecvBuffer(true) adds --recv-buffer 1");
        dl = new IpswDownload(rs, work); dl.run(0, null);
        check(!Files.readAllLines(args2.toPath()).contains("--keepalive"), "run(): no --keepalive unless it was asked for (default as before)");
        dl = new IpswDownload(rs, work); dl.setKeepAlive(true); dl.setRecvBuffer(true); dl.run(0, null);
        a2 = Files.readAllLines(args2.toPath()); ix = a2.indexOf("--keepalive");
        check(ix >= 0 && a2.get(ix + 1).equals("1") && a2.contains("--recv-buffer"), "run(): setKeepAlive(true) adds --keepalive 1 (independent of --recv-buffer)");
        dl = new IpswDownload(rs, work); dl.setRecvBuffer(true); dl.setKeepAlive(true); dl.run(1000, null);
        check(!Files.readAllLines(args2.toPath()).contains("--recv-buffer") && !Files.readAllLines(args2.toPath()).contains("--keepalive"), "a --stop-after run carries neither");

        System.out.println(fails == 0 ? "ALL PASS (" + passes + ")" : "FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
