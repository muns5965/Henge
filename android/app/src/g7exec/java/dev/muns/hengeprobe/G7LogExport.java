package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.Deflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/**
 * [G7-EXEC] Streams a run log (g7_cboot_*.txt, g7_lagfx_*.txt, perf files) to an OutputStream the caller got from the system file-save window (ACTION_CREATE_DOCUMENT).
 * Rules: the FILE IS NEVER CHANGED OR DELETED (read only); the whole file is exported, never a tail; a log still being written (the VM is running) is exported up to the length it had
 * when the export was STARTED (an append-only file: that prefix is a consistent log, no half line is promised but no byte of it is missing); nothing is held in memory but one 64 KiB buffer;
 * the caller runs this off the UI thread. If the file is shorter than the length recorded at the start (it was replaced) the export fails with an IOException instead of padding or cutting.
 */
final class G7LogExport {
    private G7LogExport() {}

    /** One file with the length it had when the export started. */
    static final class Item {
        final String entry; final File file; final long limit;
        Item(String entry, File file, long limit) { this.entry = entry; this.file = file; this.limit = limit; }
    }
    interface Progress { void update(long doneBytes, long totalBytes); }

    static Item snapshot(File f) { return new Item(f.getName(), f, f.length()); }

    /** File name offered in the save window: the run id and stamp of the log are kept (g7_cboot_1796817826840.txt -> g7_cboot_1796817826840.zip). */
    static String outName(File src, boolean zip) {
        String n = src.getName();
        int dot = n.lastIndexOf('.');
        String base = dot > 0 ? n.substring(0, dot) : n;
        return zip ? base + ".zip" : (dot > 0 ? n : n + ".txt");
    }

    /** Name of the combined export of a run: g7_run_<13-digit stamp of the VM log>.zip; null when the VM log name has no stamp. */
    static String combinedName(File cboot) {
        if (cboot == null) return null;
        String n = cboot.getName();
        if (!n.matches("g7_cboot_[0-9]{13}\\.txt")) return null;
        return "g7_run_" + n.substring("g7_cboot_".length(), n.length() - ".txt".length()) + ".zip";
    }

    /** The files of a combined export: the VM log, the lagfx log, and the run's own perf files; each at its length now. Missing ones are not listed (the caller says so in the status). GPU captures and images are NOT included. */
    static List<Item> combinedItems(File cboot, File lagfx, File perfDir) {
        List<Item> l = new ArrayList<>();
        if (cboot != null && cboot.isFile()) l.add(snapshot(cboot));
        if (lagfx != null && lagfx.isFile()) l.add(snapshot(lagfx));
        if (perfDir != null && perfDir.isDirectory()) for (String pf : G7CrashExport.PERF_FILES) { File f = new File(perfDir, pf); if (f.isFile()) l.add(new Item(perfDir.getName() + "/" + pf, f, f.length())); }
        return l;
    }

    /** Raw copy of one file (first `limit` bytes). Returns the bytes written. */
    static long writeTxt(Item it, OutputStream out, Progress p) throws IOException {
        long[] done = { 0 };
        try (OutputStream o = out) { copy(it, o, done, it.limit, p); o.flush(); }
        return done[0];
    }

    /** One ZIP with every item as an entry (DEFLATE). Returns the uncompressed bytes read. */
    static long writeZip(List<Item> items, OutputStream out, Progress p) throws IOException {
        long total = 0; for (Item it : items) total += it.limit;
        long[] done = { 0 };
        try (ZipOutputStream z = new ZipOutputStream(out)) {
            z.setLevel(Deflater.DEFAULT_COMPRESSION);
            for (Item it : items) {
                ZipEntry e = new ZipEntry(it.entry); e.setTime(it.file.lastModified());
                z.putNextEntry(e);
                copy(it, z, done, total, p);
                z.closeEntry();
            }
            z.finish();
        }
        return done[0];
    }

    private static void copy(Item it, OutputStream o, long[] done, long total, Progress p) throws IOException {
        byte[] b = new byte[64 * 1024];
        long left = it.limit, lastReport = 0;
        try (InputStream in = Files.newInputStream(it.file.toPath())) {
            while (left > 0) {
                int n = in.read(b, 0, (int) Math.min(b.length, left));
                if (n < 0) throw new IOException(it.file.getName() + " is shorter than when the export started (" + (it.limit - left) + " of " + it.limit + " bytes): the file was replaced");
                o.write(b, 0, n); left -= n; done[0] += n;
                long now = System.nanoTime();
                if (p != null && now - lastReport > 250_000_000L) { lastReport = now; p.update(done[0], total); }
            }
        }
        if (p != null) p.update(done[0], total);
    }
}
