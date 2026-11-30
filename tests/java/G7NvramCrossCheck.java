package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.List;

/** Command-line helper for tools/g7-nvram-edit-test.sh (cross-checks the Python and Java editors on one synthetic image). edit SRC OUT SECTION NAME VALUE|-DELETE ; dump AUX */
public class G7NvramCrossCheck {
    public static void main(String[] a) throws Exception {
        if (a[0].equals("edit")) {
            G7NvramWrite.writeCopy(new File(a[1]), new File(a[2]), a[3], a[4], a[5].equals("-DELETE") ? null : a[5].getBytes(StandardCharsets.ISO_8859_1));
        } else if (a[0].equals("bootplan")) {          // bootplan MODE [CANDIDATE [VALUE]] : rendered plan text
            System.out.print(G7BootModePlan.plan(a[1], a.length > 2 ? a[2] : null, a.length > 3 ? a[3] : null).render());
        } else if (a[0].equals("plandiff")) {          // plandiff AUX MODE CANDIDATE [VALUE] : bootplan text + dry-run byte diff on the in-memory region (nothing written)
            G7BootModePlan.Plan p = G7BootModePlan.plan(a[2], a[3], a.length > 4 ? a[4] : null);
            byte[] region = G7BootEnvCompare.readRegion(new File(a[1]));
            String[] sec = new String[p.steps.size()], nm = new String[sec.length]; byte[][] val = new byte[sec.length][];
            for (int i = 0; i < sec.length; i++) { sec[i] = p.steps.get(i).section; nm[i] = p.steps.get(i).name; val[i] = p.steps.get(i).value; }
            G7NvramWrite.Result r = G7NvramWrite.editAll(region, sec, nm, val);
            for (String l : G7NvramWrite.diffLines(region, r.region, G7BootEnvCompare.GUEST_START)) System.out.println(l);
        } else if (a[0].equals("diff")) {              // diff AUX SECTION NAME VALUE|-DELETE : byte diff of the edit, nothing written
            byte[] region = G7BootEnvCompare.readRegion(new File(a[1]));
            G7NvramWrite.Result r = G7NvramWrite.edit(region, a[2], a[3], a[4].equals("-DELETE") ? null : a[4].getBytes(StandardCharsets.ISO_8859_1));
            for (String l : G7NvramWrite.diffLines(region, r.region, G7BootEnvCompare.GUEST_START)) System.out.println(l);
        } else {
            List<G7BootEnvCompare.Part> ps = G7BootEnvCompare.findPartitions(G7BootEnvCompare.readRegion(new File(a[1])));
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(ps);
            if (act == null) { System.out.println("none"); System.exit(2); }
            System.out.println("gen=" + act.generation + " off=" + act.offset + " adler=" + act.adlerOk);
            for (G7BootEnvCompare.Section s : act.sections) for (G7BootEnvCompare.Entry e : s.entries) System.out.println(s.name + "/" + e.key() + "=" + G7BootEnvCompare.show(e.value, 200));
        }
    }
}
