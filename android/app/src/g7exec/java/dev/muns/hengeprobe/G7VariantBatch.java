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

    static Result runAll(File nativeLibDir, android.content.res.AssetManager am, File filesDir, String deviceId, Progress pr) throws IOException {
        List<File> vars = stage(am, new File(filesDir, "pipefail_variants"));
        File manifest = new File(new File(filesDir, "pipefail_variants"), "manifest.tsv");
        StringBuilder tsv = new StringBuilder("driver\tvariant\texit\tbuild_result\tdraw_verdict\tms\treport\n"), sum = new StringBuilder();
        sum.append("g7-variant-batch: ").append(new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date())).append(" | 기기: ").append(deviceId)
           .append(" | LAGFX ").append(G7ExecLauncher.LAGFX_SHA).append(" | 변형 ").append(vars.size()).append("개\n");
        List<File> reports = new ArrayList<>(); int ran = 0; final int saved = G7PipeRepro.vkDriver;
        try {
            for (int vk = 0; vk < G7CloneBoot.VK_DRIVER_FILES.length; vk++) {
                G7PipeRepro.vkDriver = vk; String dn = G7CloneBoot.vkDriverName(vk);
                if (!G7PipeRepro.isPackaged(nativeLibDir)) { sum.append(dn).append(": 이 APK에 없음(실행하지 않음)\n"); continue; }
                for (File v : vars) {
                    if (pr != null) pr.step("변형 시험: " + dn + " / " + v.getName() + " (" + (ran + 1) + ")…");
                    long t0 = System.currentTimeMillis(); G7PipeRepro.Result r;
                    try { r = G7PipeRepro.run(nativeLibDir, v, false, false, am, filesDir, new G7PipeRepro.Options().draw(true).drawTimeoutMs(10000)); }
                    catch (Throwable t) { r = new G7PipeRepro.Result(false, -4, "실행 중 오류: " + t, null); }
                    long ms = System.currentTimeMillis() - t0; ran++;
                    String res = line(r.text, "RESULT"), dv = line(r.text, "g7-pipelinerepro-draw-verdict:");
                    tsv.append(dn).append('\t').append(v.getName()).append('\t').append(r.exitCode).append('\t').append(res.replace('\t', ' ')).append('\t').append(dv.replace('\t', ' ')).append('\t').append(ms).append('\t').append(r.file != null ? r.file.getName() : "-").append('\n');
                    if (r.file != null) reports.add(r.file);
                    if (r.exitCode == -2 || r.exitCode == -3) break;   // a hung driver call: do not keep hammering this driver (listed as such, remaining variants noted)
                }
            }
        } finally { G7PipeRepro.vkDriver = saved; }
        sum.append(tsv).append("(한 번씩 실행한 기록입니다. 빌드 성공과 Draw 성공은 다른 열입니다. 판정이 아니며 재현성은 반복해야 압니다.)\n");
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
