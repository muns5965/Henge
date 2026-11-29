package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;

/** Builds a g7_aircap_<run>.zip with the REAL Android exporter (G7AirCaptureExport) from a synthetic run folder: arg0 = output dir. Used by ios/RefTest/tests/run.sh. */
public class MakeFixture {
    public static void main(String[] a) throws Exception {
        File fd = new File(a[0]), root = new File(fd, "g7_aircapture");
        String id = "20261128-225407-209"; long ms = G7ExecDumpExport.parseId(id);
        File run = new File(root, "run-" + id), b1 = new File(run, "pipefail_97616db90c97964c"), b2 = new File(run, "pipefail_5c94ee185eb48f9c");
        b1.mkdirs(); b2.mkdirs();
        String state = "lagfx-pipefail-bundle 1\nresult -3\ntranslator lagfx test\norigin exec-fail \"quoted\"\nvs_entry main0\nfs_entry main0\nvs_fn color_fill_vertex\nfs_fn color_fill_fragment\n"
            + "vs_hash 00000000000000aa\nfs_hash 00000000000000bb\nvs_bytes 8\nfs_bytes 8\ndesc.topology 3\ndesc.width 64\nlayout.binding 0 7 1 17\ndev.name Adreno (TM) 830\n# informational\n";
        Files.write(new File(b1, "state").toPath(), state.getBytes("UTF-8"));
        Files.write(new File(b1, "vs.spv").toPath(), new byte[] {0x03, 0x02, 0x23, 0x07, 1, 2, 3, 4});
        Files.write(new File(b1, "fs.spv").toPath(), new byte[] {0x03, 0x02, 0x23, 0x07, 5, 6, 7, 8});
        byte[] bc = new byte[4096]; bc[0] = 'B'; bc[1] = 'C'; bc[2] = (byte) 0xC0; bc[3] = (byte) 0xDE;   // compressible, deflated by the exporter
        Files.write(new File(b1, "vs.bc").toPath(), bc);
        byte[] ml = new byte[100]; ml[0] = 'M'; ml[1] = 'T'; ml[2] = 'L'; ml[3] = 'B'; ml[50] = 9;
        Files.write(new File(b1, "fs.bc").toPath(), ml);                                  // a metallib-looking blob in the .bc slot, to test classification
        Files.write(new File(b1, "exec-failure.txt").toPath(), "fence timeout\n".getBytes());
        Files.write(new File(b2, "state").toPath(), "lagfx-pipefail-bundle 1\nresult -4\nvs_fn a\nfs_fn b\n".getBytes());
        Files.write(new File(b2, "vs.spv").toPath(), new byte[] {5});
        Files.write(new File(run, "segdump_0001.bin").toPath(), new byte[] {9, 9}); Files.write(new File(run, "segdump_0002.bin").toPath(), new byte[] {8});
        Files.write(new File(run, "rejected.air").toPath(), new byte[] {7});
        G7ExecDumpExport.Result r = G7AirCaptureExport.export(fd, G7AirCaptureExport.listRuns(root).get(0), "v", "henge-sha", "lagfx-sha", "dev");
        System.out.println(r.zip.getAbsolutePath());
    }
}
