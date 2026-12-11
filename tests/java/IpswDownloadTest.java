package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.attribute.PosixFilePermissions;

/** IpswDownload on a plain JVM with a shell script standing in for libipswdl.so: a cancel() that arrives before the process exists must not be lost. */
public final class IpswDownloadTest {
    static int fails = 0;
    static void check(boolean ok, String what) { if (!ok) { fails++; System.out.println("FAIL " + what); } else System.out.println("ok   " + what); }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("ipswdl").toFile();
        File exe = new File(d, "fake.sh");
        // prints progress, then waits for SIGTERM like the real program (exit 5 + RESULT line); without it, finishes after 20 s
        Files.write(exe.toPath(), ("#!/bin/sh\n" +
            "trap 'echo \"dl: RESULT 5 interrupted\"; exit 5' TERM\n" +
            "echo \"dl: PROGRESS 1 10\"\n" +
            "i=0; while [ $i -lt 200 ]; do sleep 0.1; i=$((i+1)); done\n" +
            "echo \"dl: RESULT 0 done\"; exit 0\n").getBytes("UTF-8"));
        Files.setPosixFilePermissions(exe.toPath(), PosixFilePermissions.fromString("rwxr-xr-x"));
        File work = new File(d, "work");

        // 1. cancel before run(): the run must end quickly with code 5, not after the full 20 s
        IpswDownload dl = new IpswDownload(exe, work);
        dl.cancel();
        long t0 = System.currentTimeMillis();
        IpswDownload.Result r = dl.run(0, null);
        long ms = System.currentTimeMillis() - t0;
        check(r.code == 5, "cancel before run -> code 5 (got " + r.code + " " + r.text + ")");
        check(ms < 10000, "cancel before run ends quickly (" + ms + " ms)");

        // 2. cancel during the run still works
        final IpswDownload dl2 = new IpswDownload(exe, work);
        new Thread(() -> { try { Thread.sleep(700); } catch (InterruptedException e) { } dl2.cancel(); }).start();
        t0 = System.currentTimeMillis();
        r = dl2.run(0, null);
        ms = System.currentTimeMillis() - t0;
        check(r.code == 5 && ms < 10000, "cancel during run -> code 5 quickly (" + r.code + ", " + ms + " ms)");

        // 3. status() is not affected by an earlier cancel() (it is a separate one-shot command)
        IpswDownload dl3 = new IpswDownload(exe, work);
        dl3.cancel();
        Files.write(exe.toPath(), "#!/bin/sh\necho \"dl: STATUS none\"\necho \"dl: RESULT 0 ok\"\n".getBytes("UTF-8"));
        r = dl3.status();
        check(r.code == 0 && r.detail.contains("STATUS"), "status() ignores a pending cancel (" + r.code + ")");

        System.out.println(fails == 0 ? "ALL PASS" : "FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
