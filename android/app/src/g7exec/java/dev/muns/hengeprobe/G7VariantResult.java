package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;

/** [G7-EXEC] Pure (no Android classes) parts of the shader-variant batch: the result class of one child run, the asset manifest, file SHAs and the resume context. Tested on a plain JVM (tests/java/G7VariantResultTest.java). */
final class G7VariantResult {
    private G7VariantResult() {}

    /** BUILT / ERROR_<vk> / DEVICE_LOST / TIMEOUT / CRASH / INVALID / SKIP / UNKNOWN_EXIT_n: pipeline BUILD only (the draw verdict is a separate column). */
    static String classify(int exit, String text) {
        if (exit == -2) return "TIMEOUT";
        if (exit == -3 || exit == -4) return "CRASH";
        if (exit == -6) return "SKIP";
        if (text.contains("DEVICE_LOST") || text.contains("vk=-4(")) return "DEVICE_LOST";
        if (text.contains("the pipeline builds here") || text.contains("(the pipeline builds)")) return "BUILT";
        java.util.regex.Matcher rec = java.util.regex.Pattern.compile("RESULT: [^\\n]*\\(recorded (-?\\d+)\\)").matcher(text);
        if ((text.contains("failure REPRODUCES") || text.contains("same VkResult")) && rec.find()) return "ERROR_" + rec.group(1);
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("vk=(-?\\d+)").matcher(text);
        if (m.find()) return "ERROR_" + m.group(1);
        if (exit == 2) return "INVALID";
        if (exit > 128) return "CRASH";
        return "UNKNOWN_EXIT_" + exit;
    }

    static String sha16(File f) throws IOException {
        try {
            java.security.MessageDigest md = java.security.MessageDigest.getInstance("SHA-256");
            try (java.io.FileInputStream in = new java.io.FileInputStream(f)) { byte[] b = new byte[16384]; int n; while ((n = in.read(b)) > 0) md.update(b, 0, n); }
            StringBuilder sb = new StringBuilder(); for (byte x : md.digest()) sb.append(String.format("%02x", x)); return sb.substring(0, 16);
        } catch (java.security.NoSuchAlgorithmException e) { throw new IOException(e); }
    }

    /** id -> {fs_sha16, vs_sha16, state_sha16, spv_version, source} from asset-manifest.tsv (header skipped). */
    static Map<String, String[]> readManifest(File m) throws IOException {
        Map<String, String[]> out = new HashMap<>();
        if (!m.isFile()) return out;
        boolean first = true;
        for (String l : new String(java.nio.file.Files.readAllBytes(m.toPath()), StandardCharsets.UTF_8).split("\n")) {
            if (first) { first = false; continue; }
            String[] c = l.split("\t", -1); if (c.length >= 6) out.put(c[0], new String[] { c[1], c[2], c[3], c[4], c[5] });
        }
        return out;
    }

    /** "" when fs.spv, vs.spv and state of dir all match the manifest row, else what differs. A variant without a manifest row is never run. */
    static String verify(File dir, String[] row) throws IOException {
        if (row == null) return "manifest row missing";
        StringBuilder bad = new StringBuilder();
        if (!sha16(new File(dir, "fs.spv")).equals(row[0])) bad.append("fs.spv ");
        if (!sha16(new File(dir, "vs.spv")).equals(row[1])) bad.append("vs.spv ");
        if (!sha16(new File(dir, "state")).equals(row[2])) bad.append("state ");
        return bad.length() == 0 ? "" : bad.toString().trim() + " SHA differs";
    }

    /** A partial progress file is resumed only for the SAME context (APK commits, driver set, manifest SHA); anything else starts fresh. */
    static boolean resumable(String progressText, String ctx) {
        if (progressText == null || progressText.contains("\n#END")) return false;
        return progressText.startsWith("#CTX " + ctx + "\n");
    }
}
