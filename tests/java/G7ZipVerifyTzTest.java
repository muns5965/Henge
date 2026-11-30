package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.LinkedHashMap;
import java.util.TimeZone;

/**
 * A ZIP exported on the device (time zone of the phone) is verified on another machine (other time zone), with no device ZIP needed.
 * The run id text (yyyyMMdd-HHmmss-SSS) is a LOCAL time of the device, the log names carry the epoch ms: the check "does the log name carry the run id"
 * must therefore not depend on the time zone of the machine that verifies. Also: the exporter's own ZIP, made in one zone, verifies in every other zone.
 */
public class G7ZipVerifyTzTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }

    public static void main(String[] a) throws Exception {
        File d = Files.createTempDirectory("zvtz").toFile();
        TimeZone orig = TimeZone.getDefault();
        try {
            TimeZone.setDefault(TimeZone.getTimeZone("Asia/Seoul"));       // the phone
            long ms = G7ZipVerifyTest.parse(G7ZipVerifyTest.ID);
            LinkedHashMap<String, byte[]> m = G7ZipVerifyTest.good(ms);
            File z = G7ZipVerifyTest.zip(d, "seoul.zip", m, true, false);
            for (String tz : new String[] { "Asia/Seoul", "UTC", "America/Los_Angeles", "Asia/Kolkata", "Pacific/Kiritimati" }) {
                TimeZone.setDefault(TimeZone.getTimeZone(tz));               // the machine that verifies
                G7ZipVerify.Report r = G7ZipVerify.verify(z);
                check("ZIP made in Asia/Seoul verifies in " + tz + (r.ok() ? "" : ": " + r.text()), r.ok());
            }
            // a wrong stamp is still found in every zone: 1 s, 7 min and 1 ms off are no UTC offset
            for (long wrong : new long[] { 1000L, 7 * 60000L, 1L }) {
                File bad = G7ZipVerifyTest.zip(d, "wrong" + wrong + ".zip", G7ZipVerifyTest.good(G7ZipVerifyTest.parse(G7ZipVerifyTest.ID) + wrong), true, false);
                for (String tz : new String[] { "Asia/Seoul", "UTC" }) {
                    TimeZone.setDefault(TimeZone.getTimeZone(tz));
                    G7ZipVerify.Report r = G7ZipVerify.verify(bad);
                    check("a log stamp " + wrong + " ms off the run id is a problem in " + tz, !r.ok());
                }
            }
        } finally { TimeZone.setDefault(orig); }
        System.out.println(failed == 0 ? "G7ZIPVERIFYTZ OK" : "G7ZIPVERIFYTZ FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }
}
