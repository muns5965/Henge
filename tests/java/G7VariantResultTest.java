package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;

/** G7VariantResult on a plain JVM: result classes, 3-file SHA verification, manifest read, resume context. */
public final class G7VariantResultTest {
    static int fails = 0;
    static void eq(String what, Object want, Object got) { if (!want.equals(got)) { fails++; System.out.println("FAIL " + what + ": want " + want + " got " + got); } else System.out.println("PASS " + what); }
    public static void main(String[] a) throws Exception {
        String built = "RESULT: the pipeline builds here: does NOT reproduce (recorded -13)\n";
        eq("built", "BUILT", G7VariantResult.classify(1, built));
        eq("built (recorded success)", "BUILT", G7VariantResult.classify(0, "RESULT: the recorded SUCCESS reproduces (the pipeline builds) (recorded 0)\n"));
        eq("-13 reproduces", "ERROR_-13", G7VariantResult.classify(0, "RESULT: the recorded failure REPRODUCES (recorded -13)\n"));
        eq("same VkResult", "ERROR_-13", G7VariantResult.classify(0, "RESULT: same VkResult but not consistent (recorded -13)\n"));
        eq("other vk", "ERROR_-1", G7VariantResult.classify(0, "x vk=-1 y"));
        eq("device lost", "DEVICE_LOST", G7VariantResult.classify(0, "vkQueueSubmit: VK_ERROR_DEVICE_LOST"));
        eq("device lost wins over a build line", "DEVICE_LOST", G7VariantResult.classify(0, built + "DEVICE_LOST"));
        eq("timeout", "TIMEOUT", G7VariantResult.classify(-2, built));
        eq("crash -3", "CRASH", G7VariantResult.classify(-3, ""));
        eq("crash signal", "CRASH", G7VariantResult.classify(139, "nothing"));
        eq("skip", "SKIP", G7VariantResult.classify(-6, ""));
        eq("invalid", "INVALID", G7VariantResult.classify(2, "bad bundle"));
        eq("unknown", "UNKNOWN_EXIT_7", G7VariantResult.classify(7, "?"));

        File d = Files.createTempDirectory("g7vr").toFile();
        Files.write(new File(d, "fs.spv").toPath(), "fs".getBytes()); Files.write(new File(d, "vs.spv").toPath(), "vs".getBytes()); Files.write(new File(d, "state").toPath(), "st".getBytes());
        String f = G7VariantResult.sha16(new File(d, "fs.spv")), v = G7VariantResult.sha16(new File(d, "vs.spv")), s = G7VariantResult.sha16(new File(d, "state"));
        eq("sha16 of 'fs'", "7bfcbfdcf0d53b3b".length(), f.length());
        eq("verify ok", "", G7VariantResult.verify(d, new String[] { f, v, s, "00010400", "x" }));
        eq("verify vs differs", "vs.spv SHA differs", G7VariantResult.verify(d, new String[] { f, "0000000000000000", s, "00010400", "x" }));
        eq("verify fs+state differ", "fs.spv state SHA differs", G7VariantResult.verify(d, new String[] { "0", v, "0", "00010400", "x" }));
        eq("verify no row", "manifest row missing", G7VariantResult.verify(d, null));
        File m = new File(d, "asset-manifest.tsv");
        Files.write(m.toPath(), ("id\tfs_sha16\tvs_sha16\tstate_sha16\tspv_version\tsource\tclass\nA_V00\t" + f + "\t" + v + "\t" + s + "\t00010400\tb1\torig\n").getBytes());
        String[] row = G7VariantResult.readManifest(m).get("A_V00");
        eq("manifest read", f + "|" + v + "|" + s + "|00010400|b1", String.join("|", row));
        eq("manifest absent", 0, G7VariantResult.readManifest(new File(d, "none.tsv")).size());

        String ctx = "8ae04dd drivers=2 asset=abc";
        eq("resume same ctx", true, G7VariantResult.resumable("#CTX " + ctx + "\nhead\nrow\n", ctx));
        eq("no resume: finished (#END)", false, G7VariantResult.resumable("#CTX " + ctx + "\nhead\nrow\n#END\n", ctx));
        eq("no resume: other lagfx/driver/asset", false, G7VariantResult.resumable("#CTX 9999999 drivers=2 asset=abc\nhead\n", ctx));
        eq("no resume: other asset", false, G7VariantResult.resumable("#CTX 8ae04dd drivers=2 asset=zzz\nhead\n", ctx));
        eq("no resume: old file without ctx line", false, G7VariantResult.resumable("driver\tvariant\nrow\n", ctx));
        eq("no resume: null", false, G7VariantResult.resumable(null, ctx));
        System.out.println(fails == 0 ? "ALL PASS" : fails + " FAILED");
        System.exit(fails == 0 ? 0 : 1);
    }
}
