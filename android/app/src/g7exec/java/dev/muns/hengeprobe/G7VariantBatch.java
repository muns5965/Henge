package dev.muns.hengeprobe;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * [G7-EXEC] ONE action for the Adreno -13 variant test: runs every shader variant packaged in the APK asset pipefail_variants.zip (made by libapplegfx-vulkan tools/make-pipefail-variants.sh from the
 * failing bundle) through the existing independent pipeline repro (G7PipeRepro, one child process per variant, with the synthetic draw), once per packaged driver (system, Turnip, ...; never in
 * parallel), and writes ONE zip: summary.tsv (driver, variant, sha, exit, build result, draw verdict, ms), the manifest, and every report. A crash / timeout of one variant costs that variant only.
 * Build success and draw success are separate columns. Touches no clone, ROM or disk image; starts no VM. The summary is a record, not a verdict.
 */
final class G7VariantBatch {
    static final String ASSET = "pipefail_variants.zip", ZIP_PREFIX = "g7_variants_all_";
    private G7VariantBatch() {}

    static final class Result { final File zip; final String summary; final int ran; Result(File zip, String summary, int ran) { this.zip = zip; this.summary = summary; this.ran = ran; } }
    interface Progress { void step(String text); }

    static boolean hasAsset(android.content.res.AssetManager am) { try (InputStream in = am.open(ASSET)) { return in != null; } catch (IOException e) { return false; } }

    /** Extracts the asset into dir (replacing an older copy); returns the variant folders sorted by name. Zip-slip safe. */
    static List<File> stage(android.content.res.AssetManager am, File dir) throws IOException {
        File root = dir.getCanonicalFile();
        deleteTree(root); root.mkdirs();
        try (ZipInputStream z = new ZipInputStream(am.open(ASSET))) {
            ZipEntry e;
            while ((e = z.getNextEntry()) != null) {
                File f = new File(root, e.getName()).getCanonicalFile();
                if (!f.getPath().startsWith(root.getPath() + File.separator)) throw new IOException("bad zip entry " + e.getName());
                if (e.isDirectory()) { f.mkdirs(); continue; }
                f.getParentFile().mkdirs();
                try (FileOutputStream o = new FileOutputStream(f)) { byte[] b = new byte[16384]; int n; while ((n = z.read(b)) > 0) o.write(b, 0, n); }
            }
        }
        File[] k = root.listFiles(File::isDirectory); List<File> out = new ArrayList<>();
        if (k != null) { Arrays.sort(k); for (File d : k) if (new File(d, "state").isFile() && new File(d, "fs.spv").isFile()) out.add(d); }
        return out;
    }
    private static void deleteTree(File f) { File[] k = f.listFiles(); if (k != null) for (File c : k) deleteTree(c); f.delete(); }

    static String line(String text, String key) {
        for (String l : text.split("\n")) if (l.startsWith(key) || l.contains(key)) return l.trim();
        return "-";
    }

    static final String HEAD = "driver\tvariant\tsha16\tspv\tresult\texit\tbuild_line\tdraw_verdict\tms\treport\n";

    static Result runAll(File nativeLibDir, android.content.res.AssetManager am, File filesDir, String deviceId, Progress pr) throws IOException {
        List<File> vars = stage(am, new File(filesDir, "pipefail_variants"));
        File manifest = new File(new File(filesDir, "pipefail_variants"), "asset-manifest.tsv");
        java.util.Map<String, String[]> man = G7VariantResult.readManifest(manifest);
        // every finished row is appended at once (a crash or a killed app keeps it); a progress file without the END line is resumed, one with it starts a fresh run
        File prog = new File(filesDir, "g7_variants_progress.tsv");
        // resume only inside the SAME context (lagfx commit + driver set + asset manifest SHA); a different APK / driver set / asset starts fresh and the old file is kept as .old
        String ctx = G7ExecLauncher.LAGFX_SHA + " drivers=" + G7CloneBoot.VK_DRIVER_FILES.length + " asset=" + (manifest.isFile() ? G7VariantResult.sha16(manifest) : "none");
        java.util.Set<String> done = new java.util.HashSet<>(); StringBuilder tsv = new StringBuilder(HEAD);
        boolean resumed = false;
        if (prog.isFile()) {
            String old = new String(java.nio.file.Files.readAllBytes(prog.toPath()), StandardCharsets.UTF_8);
            if (G7VariantResult.resumable(old, ctx)) { resumed = true; boolean first = true; for (String l : old.split("\n")) { if (l.startsWith("#")) continue; if (first) { first = false; continue; } String[] c = l.split("\t", -1); if (c.length >= 10) { done.add(c[0] + "|" + c[1]); tsv.append(l).append('\n'); } } }
            else prog.renameTo(new File(filesDir, "g7_variants_progress.old"));
        }
        if (!resumed) java.nio.file.Files.write(prog.toPath(), ("#CTX " + ctx + "\n" + HEAD).getBytes(StandardCharsets.UTF_8));
        StringBuilder sum = new StringBuilder(), dev = new StringBuilder();
        sum.append("g7-variant-batch: ").append(new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date())).append(" | 기기: ").append(deviceId)
           .append(" | LAGFX ").append(G7ExecLauncher.LAGFX_SHA).append(" | 변형 ").append(vars.size()).append("개").append(resumed ? " | 이전 중단 지점에서 재개(완료 " + done.size() + "건 유지)" : "").append('\n');
        List<File> reports = new ArrayList<>(); int ran = 0; final int saved = G7PipeRepro.vkDriver;
        try {
            for (int vk = 0; vk < G7CloneBoot.VK_DRIVER_FILES.length; vk++) {
                G7PipeRepro.vkDriver = vk; String dn = G7CloneBoot.vkDriverName(vk);
                if (!G7PipeRepro.isPackaged(nativeLibDir)) { sum.append(dn).append(": 이 APK에 없음 -> 모든 변형 UNSUPPORTED(실행하지 않음)\n"); continue; }
                boolean stop = false;
                for (File v : vars) {
                    String key = dn + "|" + v.getName(); if (done.contains(key)) continue;
                    String[] mf = man.get(v.getName()); String want = mf == null ? "?" : mf[0], spv = mf == null ? "?" : mf[3];
                    String row;
                    if (stop) row = dn + "\t" + v.getName() + "\t" + want + "\t" + spv + "\tSKIP\t-\t이 드라이버에서 앞선 변형이 TIMEOUT/CRASH라 건너뜀\t-\t0\t-\n";
                    else {
                        String got = G7VariantResult.sha16(new File(v, "fs.spv")), vbad = G7VariantResult.verify(v, mf);
                        if (!vbad.isEmpty()) row = dn + "\t" + v.getName() + "\t" + got + "\t" + spv + "\tINVALID\t-\t" + vbad + "\t-\t0\t-\n";
                        else {
                            if (pr != null) pr.step("변형 시험: " + dn + " / " + v.getName() + " (" + (ran + 1) + ")…");
                            long t0 = System.currentTimeMillis(); G7PipeRepro.Result r;
                            try { r = G7PipeRepro.run(nativeLibDir, v, false, false, am, filesDir, new G7PipeRepro.Options().draw(true).drawTimeoutMs(10000)); }
                            catch (Throwable t) { r = new G7PipeRepro.Result(false, -4, "실행 중 오류: " + t, null); }
                            long ms = System.currentTimeMillis() - t0; ran++;
                            String cls = G7VariantResult.classify(r.exitCode, r.text);
                            for (String k : new String[] { "g7-probe:", "g7-gpu-caps:", "g7-gpu-feat:" }) { String l = line(r.text, k); if (!l.equals("-") && dev.indexOf(dn + " " + l) < 0 && dev.indexOf(dn + " " + k) < 0) dev.append(dn).append(' ').append(l).append('\n'); }
                            row = dn + "\t" + v.getName() + "\t" + got + "\t" + spv + "\t" + cls + "\t" + r.exitCode + "\t" + line(r.text, "RESULT").replace('\t', ' ') + "\t" + line(r.text, "g7-pipelinerepro-draw-verdict:").replace('\t', ' ') + "\t" + ms + "\t" + (r.file != null ? r.file.getName() : "-") + "\n";
                            if (r.file != null) reports.add(r.file);
                            if (cls.equals("TIMEOUT") || cls.equals("CRASH") || cls.equals("DEVICE_LOST")) stop = true;
                        }
                    }
                    tsv.append(row);
                    java.nio.file.Files.write(prog.toPath(), row.getBytes(StandardCharsets.UTF_8), java.nio.file.StandardOpenOption.APPEND);
                }
            }
        } finally { G7PipeRepro.vkDriver = saved; }
        java.nio.file.Files.write(prog.toPath(), "#END\n".getBytes(StandardCharsets.UTF_8), java.nio.file.StandardOpenOption.APPEND);
        sum.append("[장치·활성 기능(드라이버별 첫 실행의 g7-probe / g7-gpu-caps / g7-gpu-feat 줄. 독립 시험과 VM은 같은 lagfx_vk_init 경로)]\n").append(dev);
        sum.append(tsv).append("(한 번씩 실행한 기록입니다. result는 파이프라인 생성만의 분류이고 draw 판정은 별도 열입니다. 판정이 아니며 재현성은 반복해야 압니다.)\n");
        File zip = new File(filesDir, ZIP_PREFIX + System.currentTimeMillis() + ".zip");
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(zip))) {
            put(z, "summary.txt", sum.toString().getBytes(StandardCharsets.UTF_8)); put(z, "summary.tsv", tsv.toString().getBytes(StandardCharsets.UTF_8));
            if (manifest.isFile()) put(z, "manifest.tsv", java.nio.file.Files.readAllBytes(manifest.toPath()));
            for (File f : reports) put(z, f.getName(), java.nio.file.Files.readAllBytes(f.toPath()));
        }
        return new Result(zip, sum.toString(), ran);
    }
    private static void put(ZipOutputStream z, String n, byte[] b) throws IOException { z.putNextEntry(new ZipEntry(n)); z.write(b); z.closeEntry(); }
}
