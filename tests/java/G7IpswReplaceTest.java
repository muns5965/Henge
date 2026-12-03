package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;

/** The IPSW swap keeps the old file on every refusal and replaces it only for the exact name and size. */
public class G7IpswReplaceTest {
    static int fail = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fail++; }
    static String rd(File f) throws Exception { return new String(Files.readAllBytes(f.toPath())); }

    public static void main(String[] a) throws Exception {
        File root = Files.createTempDirectory("g7ipsw").toFile();
        File old = new File(root, "X.ipsw"); Files.write(old.toPath(), "OLDOLD".getBytes());
        File dir = new File(root, "ipsw_redl"); dir.mkdirs();
        File fresh = new File(dir, "X.ipsw"); Files.write(fresh.toPath(), "NEW12345".getBytes());   // 8 bytes
        check("a missing fresh file is refused", G7IpswReplace.replace(new File(dir, "none.ipsw"), old, 8) != null && rd(old).equals("OLDOLD"));
        check("a wrong size is refused and the old file stays", G7IpswReplace.replace(fresh, old, 9) != null && rd(old).equals("OLDOLD") && fresh.isFile());
        File other = new File(dir, "Y.ipsw"); Files.write(other.toPath(), "NEW12345".getBytes());
        check("a different file name is refused", G7IpswReplace.replace(other, old, 8) != null && rd(old).equals("OLDOLD"));
        check("the same path is refused", G7IpswReplace.replace(old, old, 6) != null && rd(old).equals("OLDOLD"));
        File dirTarget = new File(root, "D.ipsw"); dirTarget.mkdirs(); File f2 = new File(dir, "D.ipsw"); Files.write(f2.toPath(), "NEW12345".getBytes());
        check("a folder in the old file's place is refused", G7IpswReplace.replace(f2, dirTarget, 8) != null && dirTarget.isDirectory() && f2.isFile());
        String r = G7IpswReplace.replace(fresh, old, 8);
        check("the exact name and size replaces the old file", r == null && rd(old).equals("NEW12345") && !fresh.exists());
        check("the other file in the scratch folder is left alone and the folder stays", other.isFile() && dir.isDirectory());
        other.delete(); f2.delete();
        File fresh2 = new File(dir, "X.ipsw"); Files.write(fresh2.toPath(), "ZZZZZZZZ".getBytes());
        check("a second swap works and the emptied scratch folder is removed", G7IpswReplace.replace(fresh2, old, 8) == null && rd(old).equals("ZZZZZZZZ") && !dir.exists());
        check("there is no old file yet: the swap just installs the new one", true);
        File solo = new File(root, "S.ipsw"); File sd = new File(root, "sd"); sd.mkdirs(); File sf = new File(sd, "S.ipsw"); Files.write(sf.toPath(), "AB".getBytes());
        check("without an old file the new one is installed", G7IpswReplace.replace(sf, solo, 2) == null && rd(solo).equals("AB"));
        System.out.println(fail == 0 ? "G7 IPSWREPLACE OK (0 failed)" : "G7 IPSWREPLACE FAILED " + fail);
        System.exit(fail == 0 ? 0 : 1);
    }
}
