package dev.muns.hengeprobe;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.List;

/** Command-line helper for tools/g7-nvram-edit-test.sh (cross-checks the Python and Java editors on one synthetic image). edit SRC OUT SECTION NAME VALUE|-DELETE ; dump AUX */
public class G7NvramCrossCheck {
    public static void main(String[] a) throws Exception {
        if (a[0].equals("edit")) {
            G7NvramWrite.writeCopy(new File(a[1]), new File(a[2]), a[3], a[4], a[5].equals("-DELETE") ? null : a[5].getBytes(StandardCharsets.ISO_8859_1));
        } else {
            List<G7BootEnvCompare.Part> ps = G7BootEnvCompare.findPartitions(G7BootEnvCompare.readRegion(new File(a[1])));
            G7BootEnvCompare.Part act = G7BootEnvCompare.active(ps);
            if (act == null) { System.out.println("none"); System.exit(2); }
            System.out.println("gen=" + act.generation + " off=" + act.offset + " adler=" + act.adlerOk);
            for (G7BootEnvCompare.Section s : act.sections) for (G7BootEnvCompare.Entry e : s.entries) System.out.println(s.name + "/" + e.key() + "=" + G7BootEnvCompare.show(e.value, 200));
        }
    }
}
