package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.attribute.PosixFilePermissions;
import java.util.concurrent.atomic.AtomicBoolean;

/** RomPrep on a plain JVM with shell scripts standing in for the ROM extractor: a hung, cancelled or wrong run must leave nothing under the final ROM name; one preparation at a time. */
public final class RomPrepTest {
    static int fails = 0;
    static void check(boolean ok, String what) { if (!ok) { fails++; System.out.println("FAIL " + what); } else System.out.println("ok   " + what); }

    static File script(File d, String name, String body) throws Exception {
        File f = new File(d, name);
        Files.write(f.toPath(), ("#!/bin/sh\n" + body + "\n").getBytes("UTF-8"));
        Files.setPosixFilePermissions(f.toPath(), PosixFilePermissions.fromString("rwxr-xr-x"));
        return f;
    }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("romprep").toFile();
        File block = new File(d, "block.bin"); Files.write(block.toPath(), new byte[16]);
        File rom = new File(d, "rom.bin"), part = new File(d, "rom.bin.part");
        java.util.function.Predicate<File> okIf3 = f -> f.isFile() && f.length() == 3;

        // 1. success: written to .part, verified, renamed; no .part left
        File good = script(d, "good.sh", "printf abc > \"$2\"; echo extracted; exit 0");
        StringBuilder acc = new StringBuilder();
        check(RomPrep.extract(good, block, rom, 10000, null, okIf3, acc) && rom.length() == 3 && !part.exists(), "good extractor -> rom in place, no .part");

        // 2. the final ROM is never touched while the extractor is still running
        rom.delete();
        File slow = script(d, "slow.sh", "printf ab > \"$2\"; sleep 1; printf abc > \"$2\"; exit 0");
        final boolean[] seen = {false};
        Thread watcher = new Thread(() -> { for (int i = 0; i < 20; i++) { if (rom.exists()) seen[0] = true; try { Thread.sleep(50); } catch (InterruptedException e) { } } });
        watcher.start();
        boolean r2 = RomPrep.extract(slow, block, rom, 10000, null, okIf3, new StringBuilder());
        watcher.join();
        check(r2 && !seen[0], "final name appears only after verification (" + r2 + ", early=" + seen[0] + ")");

        // 3. hang: killed at the timeout, nothing left
        rom.delete();
        File hang = script(d, "hang.sh", "printf a > \"$2\"; sleep 30");
        acc = new StringBuilder();
        long t0 = System.currentTimeMillis();
        boolean r3 = RomPrep.extract(hang, block, rom, 800, null, okIf3, acc);
        long ms = System.currentTimeMillis() - t0;
        check(!r3 && ms < 8000 && !rom.exists() && !part.exists() && acc.indexOf("시간 초과") >= 0, "hung extractor times out (" + ms + " ms) and leaves no file");

        // 4. output pipe held open by a child after the extractor exits: still returns (reader is bounded)
        rom.delete();
        File child = script(d, "child.sh", "printf abc > \"$2\"; (sleep 20 >&1 &) ; exit 0");
        t0 = System.currentTimeMillis();
        boolean r4 = RomPrep.extract(child, block, rom, 10000, null, okIf3, new StringBuilder());
        ms = System.currentTimeMillis() - t0;
        check(r4 && ms < 8000, "exit with a lingering child holding the output returns (" + ms + " ms)");
        rom.delete();

        // 5. cancel kills it
        final AtomicBoolean cancel = new AtomicBoolean();
        new Thread(() -> { try { Thread.sleep(500); } catch (InterruptedException e) { } cancel.set(true); }).start();
        t0 = System.currentTimeMillis();
        boolean r5 = RomPrep.extract(hang, block, rom, 60000, cancel, okIf3, new StringBuilder());
        ms = System.currentTimeMillis() - t0;
        check(!r5 && ms < 8000 && !part.exists(), "cancel stops the extractor (" + ms + " ms)");

        // 6. non-zero exit and wrong content: nothing under the final name; message names the reason
        File bad7 = script(d, "bad7.sh", "printf abc > \"$2\"; exit 7");
        acc = new StringBuilder();
        check(!RomPrep.extract(bad7, block, rom, 10000, null, okIf3, acc) && !rom.exists() && !part.exists() && acc.indexOf("SHA-256") >= 0, "exit 7 -> no file, reason shown");
        File wrong = script(d, "wrong.sh", "printf abcdef > \"$2\"; exit 0");
        acc = new StringBuilder();
        check(!RomPrep.extract(wrong, block, rom, 10000, null, okIf3, acc) && !rom.exists() && !part.exists() && acc.indexOf("맞지 않습니다") >= 0, "exit 0 but wrong content -> rejected, no file");

        // 7. a stale .part from an earlier killed run is replaced, not reused
        Files.write(part.toPath(), "stale".getBytes("UTF-8"));
        File stalefix = script(d, "stalefix.sh", "[ -e \"$2\" ] && exit 9; printf abc > \"$2\"; exit 0");
        check(RomPrep.extract(stalefix, block, rom, 10000, null, okIf3, new StringBuilder()) && rom.length() == 3, "stale .part removed before the run");
        rom.delete();

        // 8. lock: a second caller waits, can be cancelled, and an interrupt is kept as the thread's flag
        File fd = new File(d, "files"), cd = new File(d, "cache"), nd = new File(d, "native"); cd.mkdirs(); nd.mkdirs();
        RomPrep.LOCK.lock();
        try {
            final AtomicBoolean c2 = new AtomicBoolean();
            final Object[] res = {"unset"}; final StringBuilder acc2 = new StringBuilder();
            Thread w = new Thread(() -> res[0] = RomPrep.ensure(fd, cd, nd, acc2, c2));
            w.start(); Thread.sleep(500);
            check(w.isAlive(), "second ensure waits while the first runs");
            c2.set(true); w.join(5000);
            check(!w.isAlive() && res[0] == null && acc2.indexOf("취소됨") >= 0, "cancel ends the wait for the lock");

            final boolean[] flag = {false}; final Object[] res3 = {"unset"};
            Thread w3 = new Thread(() -> { res3[0] = RomPrep.ensure(fd, cd, nd, new StringBuilder(), null); flag[0] = Thread.currentThread().isInterrupted(); });
            w3.start(); Thread.sleep(300); w3.interrupt(); w3.join(5000);
            check(!w3.isAlive() && res3[0] == null && flag[0], "interrupt while waiting returns null and keeps the interrupt flag");
        } finally { RomPrep.LOCK.unlock(); }


        // download(): a local server answers a Range request; the file gets exactly len bytes, cancel mid-stream ends it early
        com.sun.net.httpserver.HttpServer srv = com.sun.net.httpserver.HttpServer.create(new java.net.InetSocketAddress("127.0.0.1", 0), 0);
        final java.util.concurrent.atomic.AtomicInteger sent = new java.util.concurrent.atomic.AtomicInteger();
        srv.createContext("/ok", ex -> { byte[] b = new byte[100000]; ex.sendResponseHeaders(206, b.length); ex.getResponseBody().write(b); ex.close(); });
        srv.createContext("/short", ex -> { byte[] b = new byte[10]; ex.sendResponseHeaders(206, b.length); ex.getResponseBody().write(b); ex.close(); });
        srv.createContext("/200", ex -> { ex.sendResponseHeaders(200, 0); ex.close(); });
        srv.createContext("/slow", ex -> { ex.sendResponseHeaders(206, 1000000); java.io.OutputStream o = ex.getResponseBody();
            try { for (int i = 0; i < 100; i++) { o.write(new byte[10000]); o.flush(); sent.incrementAndGet(); Thread.sleep(50); } } catch (Exception e) { } ex.close(); });
        srv.start();
        try {
            String base = "http://127.0.0.1:" + srv.getAddress().getPort();
            File dl = new File(d, "dl.bin");
            check(RomPrep.download(base + "/ok", 0, 100000, dl, null) == null && dl.length() == 100000, "download: exact length -> success");
            String sh = RomPrep.download(base + "/short", 0, 100000, dl, null);
            check(sh != null && sh != RomPrep.CANCELLED && sh.contains("받은 바이트"), "download: short body -> failure text");
            String st = RomPrep.download(base + "/200", 0, 100000, dl, null);
            check(st != null && st.contains("200"), "download: HTTP 200 -> failure text");
            AtomicBoolean cx = new AtomicBoolean(false);
            final String[] r = {"unset"};
            Thread t = new Thread(() -> r[0] = RomPrep.download(base + "/slow", 0, 1000000, dl, cx));
            t.start(); Thread.sleep(300); cx.set(true); t.join(5000);
            check(!t.isAlive() && r[0] == RomPrep.CANCELLED && sent.get() < 90, "download: cancel mid-stream ends it early (chunks sent " + sent.get() + ")");
            check(RomPrep.download(base + "/ok", 0, 100000, dl, new AtomicBoolean(true)) == RomPrep.CANCELLED, "download: cancel already set -> CANCELLED");
        } finally { srv.stop(0); }

        System.out.println(fails == 0 ? "ALL PASS" : "FAILED " + fails);
        System.exit(fails == 0 ? 0 : 1);
    }
}
