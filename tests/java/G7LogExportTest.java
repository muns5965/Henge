package dev.muns.hengeprobe;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** G7LogExport on a plain JVM: the whole file (not a tail), the length at the START of the export for a file that keeps growing, the original untouched, streaming (big file, small heap use), names, failure cases. */
public class G7LogExportTest {
    static int fail = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fail++; }
    static byte[] pattern(int n, int seed) { byte[] b = new byte[n]; for (int i = 0; i < n; i++) b[i] = (byte) ((i * 31 + seed + (i >> 8)) & 0x7f); return b; }
    static void write(File f, byte[] b) throws IOException { Files.write(f.toPath(), b); }
    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("g7le").toFile();
        File cb = new File(d, "g7_cboot_1796817826840.txt"), lg = new File(d, "g7_lagfx_1796817826840.txt");
        // names keep the run stamp
        check("zip name keeps the run id", G7LogExport.outName(cb, true).equals("g7_cboot_1796817826840.zip") && G7LogExport.outName(lg, true).equals("g7_lagfx_1796817826840.zip"));
        check("txt name unchanged", G7LogExport.outName(lg, false).equals("g7_lagfx_1796817826840.txt"));
        check("combined name from the VM log stamp", "g7_run_1796817826840.zip".equals(G7LogExport.combinedName(cb)) && G7LogExport.combinedName(new File(d, "g7_start_refused_1.txt")) == null && G7LogExport.combinedName(null) == null);
        // 1) whole file, TXT: byte-identical, 5 MB
        byte[] big = pattern(5_000_003, 7); write(lg, big);
        long mtime = lg.lastModified();
        ByteArrayOutputStream o1 = new ByteArrayOutputStream();
        long n1 = G7LogExport.writeTxt(G7LogExport.snapshot(lg), o1, null);
        check("txt: every byte, not a tail", n1 == big.length && Arrays.equals(o1.toByteArray(), big));
        // 2) ZIP: one entry named like the file, inflates to the same bytes, and is smaller for a text-like log
        byte[] text = new byte[2_000_000]; for (int i = 0; i < text.length; i++) { String ln = "g7-lock: gpu_doorbell=619/251643.2\n"; text[i] = (byte) ln.charAt(i % ln.length()); }
        write(cb, text);
        ByteArrayOutputStream o2 = new ByteArrayOutputStream();
        long n2 = G7LogExport.writeZip(Arrays.asList(G7LogExport.snapshot(cb)), o2, null);
        try (ZipInputStream zi = new ZipInputStream(new java.io.ByteArrayInputStream(o2.toByteArray()))) {
            ZipEntry e = zi.getNextEntry(); byte[] got = zi.readAllBytes();
            check("zip: entry name and content", e != null && e.getName().equals(cb.getName()) && Arrays.equals(got, text) && zi.getNextEntry() == null);
        }
        check("zip: compressed and the read count is the file length", n2 == text.length && o2.size() < text.length / 10);
        // 3) a log that grows after the export started: the snapshot length wins
        G7LogExport.Item snap = G7LogExport.snapshot(cb); long len0 = snap.limit;
        try (FileOutputStream fo = new FileOutputStream(cb, true)) { fo.write(pattern(300_000, 3)); }
        ByteArrayOutputStream o3 = new ByteArrayOutputStream();
        G7LogExport.writeTxt(snap, o3, null);
        check("growing file: exactly the bytes present at the start", o3.size() == len0 && Arrays.equals(o3.toByteArray(), text));
        // 4) the original is not changed
        check("original untouched (size and time)", lg.length() == big.length && lg.lastModified() == mtime && cb.length() == len0 + 300_000);
        // 5) a file that got shorter / replaced: an error, not padding
        G7LogExport.Item st = G7LogExport.snapshot(lg); write(lg, pattern(100, 1));
        boolean threw = false; try { G7LogExport.writeTxt(st, new ByteArrayOutputStream(), null); } catch (IOException e) { threw = e.getMessage().contains("shorter"); }
        check("a replaced (shorter) file fails with an IOException", threw);
        // 6) a destination that fails mid-way: the exception reaches the caller and the source stays
        write(lg, big);
        boolean thr2 = false;
        try { G7LogExport.writeTxt(G7LogExport.snapshot(lg), new java.io.OutputStream() { long n; @Override public void write(int b) throws IOException { if (++n > 1000) throw new IOException("disk full"); } @Override public void write(byte[] b, int o, int l) throws IOException { n += l; if (n > 1000) throw new IOException("disk full"); } }, null); } catch (IOException e) { thr2 = e.getMessage().equals("disk full"); }
        check("a failing destination: IOException, source intact", thr2 && lg.length() == big.length);
        // 7) progress goes up, ends at the total
        final long[] last = { -1, -1 }; final boolean[] mono = { true };
        G7LogExport.writeTxt(G7LogExport.snapshot(lg), new ByteArrayOutputStream(), (dn, tt) -> { if (dn < last[0]) mono[0] = false; last[0] = dn; last[1] = tt; });
        check("progress is monotonic and ends at done == total == length", mono[0] && last[0] == big.length && last[1] == big.length);
        // 8) combined: VM log + lagfx log + the run's perf files; captures excluded; missing perf summary simply absent
        File pd = new File(d, "g7_perf_1796817826840"); pd.mkdir(); write(new File(pd, "g7_perf.csv"), "a,b\n1,2\n".getBytes(StandardCharsets.UTF_8));
        File cap = new File(d, "cap_deadbeef.bin"); write(cap, pattern(1000, 9));
        List<G7LogExport.Item> items = G7LogExport.combinedItems(cb, lg, pd);
        ByteArrayOutputStream o8 = new ByteArrayOutputStream(); G7LogExport.writeZip(items, o8, null);
        java.util.Set<String> names = new java.util.TreeSet<>();
        try (ZipInputStream zi = new ZipInputStream(new java.io.ByteArrayInputStream(o8.toByteArray()))) { for (ZipEntry e; (e = zi.getNextEntry()) != null;) names.add(e.getName()); }
        check("combined zip: boot log, gpu log, perf csv; no capture, no missing perf summary", names.equals(new java.util.TreeSet<>(Arrays.asList("g7_cboot_1796817826840.txt", "g7_lagfx_1796817826840.txt", "g7_perf_1796817826840/g7_perf.csv"))));
        check("combined with nothing present: empty list", G7LogExport.combinedItems(null, null, null).isEmpty());
        // 8b) the light ZIP also carries THIS run's screen pictures and index.txt (never another run's, never resource blobs, nothing cut)
        File picRoot = new File(d, "g7_gpudump"); File picMine = new File(picRoot, "run-20261210-075325-806"), picOther = new File(picRoot, "run-20261209-010101-001");
        picMine.mkdirs(); picOther.mkdirs();
        write(new File(picMine, "run-info.txt"), "vm_log=g7_cboot_1796817826840.txt\n".getBytes("UTF-8")); write(new File(picOther, "run-info.txt"), "vm_log=g7_cboot_1700000000000.txt\n".getBytes("UTF-8"));
        write(new File(picMine, "g7_frame_pvg_surface_0_t0s_1920x1080.png"), pattern(300, 1)); write(new File(picMine, "g7_frame_pvg_surface_last_t48s_1920x1080.png"), pattern(400, 2));
        write(new File(picMine, "index.txt"), "cap_draw_coord draw=1\n".getBytes("UTF-8")); write(new File(picMine, "blob_000001.bin"), pattern(5000, 3)); write(new File(picOther, "g7_frame_old.png"), pattern(100, 4)); write(new File(picOther, "index.txt"), pattern(10, 5));
        java.util.ArrayList<String> picNotes = new java.util.ArrayList<>();
        java.util.Set<String> picNames = new java.util.TreeSet<>(); for (G7LogExport.Item it : G7LogExport.runPictureItems(picRoot, cb, picNotes)) picNames.add(it.entry);
        check("pictures: this run's two PNGs and index.txt, no blob, nothing of the picOther run, no note", picNames.equals(new java.util.TreeSet<>(Arrays.asList("run-20261210-075325-806/g7_frame_pvg_surface_0_t0s_1920x1080.png", "run-20261210-075325-806/g7_frame_pvg_surface_last_t48s_1920x1080.png", "run-20261210-075325-806/index.txt"))) && picNotes.isEmpty());
        java.util.ArrayList<String> picNote2 = new java.util.ArrayList<>(); File picCb2 = new File(d, "g7_cboot_1799999999999.txt");
        check("pictures: a VM log with no dump folder gives nothing and says why (another run's pictures are never substituted)", G7LogExport.runPictureItems(picRoot, picCb2, picNote2).isEmpty() && picNote2.size() == 1 && picNote2.get(0).contains("no GPU-dump folder belongs to"));
        for (int i = 0; i < G7LogExport.PIC_MAX_FILES + 3; i++) write(new File(picMine, String.format("g7_frame_x%03d.png", i)), pattern(10, i));
        java.util.ArrayList<String> picNote3 = new java.util.ArrayList<>(); int picCnt = 0; for (G7LogExport.Item it : G7LogExport.runPictureItems(picRoot, cb, picNote3)) if (it.entry.endsWith(".png")) picCnt++;
        check("pictures: the file-count limit holds and every picture left out is named in the note", picCnt == G7LogExport.PIC_MAX_FILES && picNote3.size() == (2 + G7LogExport.PIC_MAX_FILES + 3) - G7LogExport.PIC_MAX_FILES);
        G7LogExport.Item noteIt = G7LogExport.noteItem(d, Arrays.asList("a", "b"));
        check("note item: named picture-export-note.txt, holds every line; nothing to say gives no item", noteIt != null && noteIt.entry.equals("picture-export-note.txt") && new String(Files.readAllBytes(noteIt.file.toPath()), "UTF-8").equals("a\nb") && G7LogExport.noteItem(d, new java.util.ArrayList<String>()) == null);
        // 9) streaming: a 300 MB file is exported with a small heap (the JVM runs with -Xmx64m)
        if (Runtime.getRuntime().maxMemory() <= 80L << 20) {
            File huge = new File(d, "g7_lagfx_1796817826841.txt");
            try (FileOutputStream fo = new FileOutputStream(huge)) { byte[] blk = pattern(1 << 20, 5); for (int i = 0; i < 300; i++) fo.write(blk); }
            long h = G7LogExport.writeZip(Arrays.asList(G7LogExport.snapshot(huge)), new java.io.OutputStream() { @Override public void write(int b) {} @Override public void write(byte[] b, int o, int l) {} }, null);
            check("300 MB log exported as ZIP inside a 64 MB heap (streaming)", h == 300L << 20);
        } else System.out.println("INFO streaming check skipped (run with -Xmx64m)");
        System.out.println(fail == 0 ? "PASS all" : "FAILED " + fail); System.exit(fail == 0 ? 0 : 1);
    }
}
