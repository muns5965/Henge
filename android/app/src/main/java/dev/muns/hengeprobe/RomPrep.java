package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/** The AVPBooter ROM in the app's private folder (moved out of MainActivity so the G7 screen uses the very same code; behaviour unchanged). */
final class RomPrep {
    private RomPrep() { }
    static final String ROM_URL = "https://updates.cdn-apple.com/2024SummerFCS/fullrestores/062-52859/932E0A8F-6644-4759-82DA-F8FA8DEA806A/UniversalMac_14.6.1_23G93_Restore.ipsw";
    static final long ROM_BLOCK_OFFSET = 5349700747L;
    static final int ROM_BLOCK_LENGTH = 859848;

    /**
     * The cached ROM if its size and SHA-256 are right, else downloaded from Apple (one HTTP Range request for the 859,848 bytes that hold it, as Henge's iOS app does) and unpacked by
     * libromextract.so. Each failure has its own message in acc. Returns null on failure. Blocking: call from a worker thread.
     */
    static File ensure(File filesDir, File cacheDir, File nativeLibDir, StringBuilder acc) {
        return ensure(filesDir, cacheDir, nativeLibDir, acc, null);
    }

    /** One preparation at a time per process: two callers would write the same cache block and ROM files. */
    static final java.util.concurrent.locks.ReentrantLock LOCK = new java.util.concurrent.locks.ReentrantLock();
    /** An extractor that has not finished by now is killed (the real one takes well under a second). */
    static final long EXTRACT_TIMEOUT_MS = 60000;

    /** Same as above; setting cancel (from any thread) ends the wait for the lock, the download retries and the extractor. */
    static File ensure(File filesDir, File cacheDir, File nativeLibDir, StringBuilder acc, java.util.concurrent.atomic.AtomicBoolean cancel) {
        try {
            while (!LOCK.tryLock(200, java.util.concurrent.TimeUnit.MILLISECONDS)) {
                if (cancel != null && cancel.get()) { acc.append("ROM: 취소됨 (다른 준비가 끝나기를 기다리던 중).\n"); return null; }
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            acc.append("ROM: 중단됨 (대기 중 스레드 인터럽트).\n");
            return null;
        }
        try {
            return ensureLocked(filesDir, cacheDir, nativeLibDir, acc, cancel);
        } finally {
            LOCK.unlock();
        }
    }

    /** Returned by download() (compared by identity) when cancel ended it. */
    static final String CANCELLED = new String("cancelled");

    /**
     * One HTTP Range request for len bytes at off into file. null = got exactly len bytes; CANCELLED = cancel was set (checked between
     * 64 KiB chunks, so a stalled read still ends at the 30 s read timeout); else the failure text. A SecurityException propagates.
     */
    static String download(String url, long off, int len, File file, java.util.concurrent.atomic.AtomicBoolean cancel) {
        java.net.HttpURLConnection c = null;
        try {
            c = (java.net.HttpURLConnection) new java.net.URL(url).openConnection();
            c.setConnectTimeout(20000);
            c.setReadTimeout(30000);
            c.setRequestProperty("Range", "bytes=" + off + "-" + (off + len - 1));
            int status = c.getResponseCode();
            if (status != 206) return "HTTP 상태 " + status + " (206 아님: Range 요청이 받아들여지지 않음)";
            long total = 0;
            try (java.io.InputStream in = c.getInputStream(); java.io.FileOutputStream out = new java.io.FileOutputStream(file)) {
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                    total += n;
                    if (cancel != null && cancel.get()) return CANCELLED;
                }
            }
            if (cancel != null && cancel.get()) return CANCELLED;
            return total != len ? "받은 바이트 " + total + " (기대 " + len + ")" : null;
        } catch (SecurityException e) {
            throw e;
        } catch (Exception e) {
            return "네트워크 오류: " + e;
        } finally {
            if (c != null) c.disconnect();
        }
    }

    private static File ensureLocked(File filesDir, File cacheDir, File nativeLibDir, StringBuilder acc, java.util.concurrent.atomic.AtomicBoolean cancel) {
        File dir = new File(filesDir, "vm");
        dir.mkdirs();
        File rom = new File(dir, "AVPBooter.vmapple2.bin");
        if (VmRomCheck.isGenuine(rom)) {
            acc.append("ROM: 저장된 파일의 크기와 SHA-256이 맞습니다 (다시 받지 않음).\n");
            return rom;
        }
        if (rom.exists()) {
            acc.append("ROM: 저장된 파일이 맞지 않아 지우고 다시 받습니다.\n");
            rom.delete();
        }
        File block = new File(cacheDir, "rom_block.bin");
        String failure = "응답 없음";
        boolean got = false;
        for (int attempt = 1; attempt <= 3 && !got; attempt++) {
            if (cancel != null && cancel.get()) { acc.append("ROM: 취소됨.\n"); block.delete(); return null; }
            try {
                failure = download(ROM_URL, ROM_BLOCK_OFFSET, ROM_BLOCK_LENGTH, block, cancel);
            } catch (SecurityException e) {
                acc.append("ROM 다운로드 중단: 앱에 네트워크 권한(INTERNET)이 없습니다 (재시도하지 않음): ").append(e).append('\n');
                return null;
            }
            if (failure == null) got = true;
            else if (failure == CANCELLED) { acc.append("ROM: 취소됨 (다운로드 중).\n"); block.delete(); return null; }
            if (!got) {
                acc.append("ROM 다운로드 ").append(attempt).append("/3 실패: ").append(failure).append('\n');
                try { Thread.sleep(attempt * 1000L); } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();   // keep the flag for the caller; stop retrying
                    acc.append("ROM: 중단됨 (스레드 인터럽트).\n");
                    block.delete();
                    return null;
                }
            }
        }
        if (!got) { block.delete(); return null; }   // a short or failed block would otherwise stay in the cache folder (up to ~0.9 MB) until the next try
        acc.append("ROM: 859,848바이트 받음 (HTTP 206).\n");
        try {
            File exe = new File(nativeLibDir, "libromextract.so");
            if (!exe.exists()) {
                acc.append("ROM 추출기(libromextract.so)가 이 APK에 없습니다.\n");
                return null;
            }
            if (!extract(exe, block, rom, EXTRACT_TIMEOUT_MS, cancel, VmRomCheck::isGenuine, acc)) return null;
            acc.append("ROM: 추출 성공, 크기와 SHA-256 확인됨.\n");
            return rom;
        } catch (Exception e) {
            acc.append("ROM 추출 중 오류: ").append(e).append('\n');
            return null;
        } finally {
            block.delete();
        }
    }

    /**
     * Runs the extractor into rom + ".part" and renames it over rom only after it exited 0 and the file passed genuine, so a killed,
     * hung or wrong run never leaves a file under the final name. At most timeoutMs; cancel kills it earlier. The extractor's output is
     * read on its own thread so the timeout also covers a program that never closes its output.
     */
    static boolean extract(File exe, File block, File rom, long timeoutMs, java.util.concurrent.atomic.AtomicBoolean cancel,
                           java.util.function.Predicate<File> genuine, StringBuilder acc) {
        File part = new File(rom.getPath() + ".part");
        part.delete();
        Process p = null;
        try {
            p = new ProcessBuilder(exe.getAbsolutePath(), block.getAbsolutePath(), part.getAbsolutePath()).redirectErrorStream(true).start();
            final java.io.InputStream is = p.getInputStream();
            final java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
            Thread reader = new Thread(() -> {
                try { byte[] b = new byte[8192]; int n; while ((n = is.read(b)) > 0) synchronized (bo) { bo.write(b, 0, n); } } catch (IOException ignored) { }
            }, "rom-extract-out");
            reader.setDaemon(true);
            reader.start();
            long end = System.currentTimeMillis() + timeoutMs;
            boolean done = false;
            while (!(done = p.waitFor(100, java.util.concurrent.TimeUnit.MILLISECONDS))) {
                if (cancel != null && cancel.get()) { acc.append("ROM 추출 취소됨.\n"); break; }
                if (System.currentTimeMillis() >= end) { acc.append("ROM 추출 시간 초과 (").append(timeoutMs / 1000).append("초)\n"); break; }
            }
            if (!done) { p.destroyForcibly(); p.waitFor(2, java.util.concurrent.TimeUnit.SECONDS); part.delete(); return false; }
            reader.join(2000);
            String out;
            synchronized (bo) { out = new String(bo.toByteArray(), StandardCharsets.UTF_8); }
            int rc = p.exitValue();
            acc.append(out);
            if (rc != 0 || !genuine.test(part)) {
                String why;
                switch (rc) {
                    case 3: why = "받은 조각의 크기가 다릅니다"; break;
                    case 4: why = "LZFSE 해제 실패"; break;
                    case 5: why = "내부 리소스 포크 형식 오류"; break;
                    case 6: why = "LZVN 해제 실패"; break;
                    case 7: why = "크기 또는 SHA-256 불일치 (받은 데이터가 예상한 ROM이 아님)"; break;
                    case 0: why = "추출기는 성공했지만 파일의 크기나 SHA-256이 맞지 않습니다"; break;
                    default: why = "추출기 종료 코드 " + rc;
                }
                acc.append("ROM 추출 실패: ").append(why).append('\n');
                part.delete();
                return false;
            }
            rom.delete();
            if (!part.renameTo(rom)) { acc.append("ROM 추출 실패: 임시 파일 이름 바꾸기 실패\n"); part.delete(); return false; }
            return true;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            if (p != null) p.destroyForcibly();
            part.delete();
            acc.append("ROM 추출 중단됨 (스레드 인터럽트).\n");
            return false;
        } catch (Exception e) {
            if (p != null) p.destroyForcibly();
            part.delete();
            acc.append("ROM 추출 중 오류: ").append(e).append('\n');
            return false;
        }
    }
}
