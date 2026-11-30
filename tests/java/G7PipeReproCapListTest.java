package dev.muns.hengeprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

/** The capture draw list of the no-VM repro dialog: parseCapList on the library's CAPLIST / CAPDRAW / CAPAUTO lines (real shape, the A2Xghfc case, no match, error, unknown keys), labels, default index, list command,
 *  and listCaptureDraws against a FAKE runner script (arguments, error paths). No Android classes, no Vulkan. */
public class G7PipeReproCapListTest {
    static int fails;
    static void check(String name, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + name); if (!ok) fails++; }
    static File exe(Path dir, String name, String body) throws IOException {
        File f = new File(dir.toFile(), name); Files.write(f.toPath(), ("#!/bin/sh\n" + body).getBytes(StandardCharsets.UTF_8));
        if (!f.setExecutable(true)) throw new IOException("chmod"); return f;
    }
    static void rm(File f) { File[] k = f.listFiles(); if (k != null) for (File c : k) rm(c); f.delete(); }
    static final String OK = "== lagfx pipeline repro ==\nbundle: /b/pipefail_1\n"
        + "CAPLIST: capture=/c draws=40 executed=38 skipped=2 vs_fn=VfxXgh fs_fn=A2Xghfc pipe_ref=86 first_draw=12 spirv_match=3 same_ref=4 same_ref_other_spirv=1 fetch_bundle=1 fetch_spirv=1 auto=12 future_key=7\n"
        + "CAPDRAW n=5 pass=2 pipe_ref=12 target=64x32 count=6 instances=1 match=SPIRV fetch=1 ref=0 vs_fn=VfxXgh fs_fn=A2Xghfc\n"
        + "CAPDRAW n=12 pass=3 pipe_ref=86 target=1920x1080 count=6 instances=2 match=SPIRV fetch=1 ref=1 vs_fn=VfxXgh fs_fn=A2Xghfc extra=1\n"
        + "CAPDRAW n=20 pass=3 pipe_ref=86 target=1920x1080 count=3 instances=1 match=SPIRV fetch=0 ref=1 vs_fn=VfxXgh fs_fn=A2Xghfc\n"
        + "CAPDRAW (+17 more)\nCAPAUTO: draw=12\nsome unrelated line\n";

    public static void main(String[] a) throws Exception {
        Path root = Files.createTempDirectory("g7capl");
        try {
            G7PipeRepro.CapList L = G7PipeRepro.parseCapList(OK);
            check("summary fields", L.error == null && L.draws == 40 && L.executed == 38 && L.skipped == 2 && L.vsFn.equals("VfxXgh") && L.fsFn.equals("A2Xghfc") && L.pipeRef == 86 && L.firstDraw == 12 && L.spirvMatch == 3 && L.sameRef == 4 && L.sameRefOtherSpirv == 1 && L.fetchBundle == 1 && L.fetchSpirv == 1);
            check("auto draw 12, 3 listed, 17 more", L.autoDraw == 12 && L.list.size() == 3 && L.more == 17 && L.hasMatch());
            G7PipeRepro.CapDraw d = L.list.get(1);
            check("draw fields", d.n == 12 && d.pass == 3 && d.pipeRef == 86 && d.w == 1920 && d.h == 1080 && d.count == 6 && d.instances == 2 && d.fetch && d.refMatch == 1 && d.vs.equals("VfxXgh") && d.fs.equals("A2Xghfc"));
            check("label: shader names, pipe_ref, draw, pass, target, fetch, auto", G7PipeRepro.capDrawLabel(L, d).equals("셰이더명 VfxXgh/A2Xghfc · pipe_ref=86 · draw 12 · pass 3 · 타깃 1920x1080 · FB fetch · 자동 선택(번들 일치)"));
            check("label: other pipe_ref is marked, no fetch has no mark", G7PipeRepro.capDrawLabel(L, L.list.get(0)).contains("번들과 다른 pipe_ref") && !G7PipeRepro.capDrawLabel(L, L.list.get(2)).contains("FB fetch") && !G7PipeRepro.capDrawLabel(L, L.list.get(2)).contains("자동"));
            check("default index = the automatic draw", G7PipeRepro.capDefaultIndex(L) == 1);
            check("summary text names shaders, counts, auto, more", G7PipeRepro.capListSummary(L).contains("VfxXgh/A2Xghfc") && G7PipeRepro.capListSummary(L).contains("자동 선택 draw 12") && G7PipeRepro.capListSummary(L).contains("+17"));

            G7PipeRepro.CapList N = G7PipeRepro.parseCapList("CAPLIST: capture=/c draws=9 executed=9 skipped=0 vs_fn=V fs_fn=F pipe_ref=7 first_draw=0 spirv_match=0 same_ref=2 same_ref_other_spirv=2 fetch_bundle=0 fetch_spirv=0 auto=none\nCAPAUTO: none reason=no-draw-with-the-bundle-spirv\n");
            check("no matching draw: no entries, auto -1, the fact is shown", N.error == null && !N.hasMatch() && N.autoDraw == -1 && G7PipeRepro.capListEmptyText(N).contains("SPIR-V가 같은 실행 draw가 캡처에 없습니다") && G7PipeRepro.capListEmptyText(N).contains("no-draw-with-the-bundle-spirv") && G7PipeRepro.capListEmptyText(N).contains("2개"));
            G7PipeRepro.CapList E = G7PipeRepro.parseCapList("CAPLIST: error=cannot-load capture=/c why=no cap_header\n");
            check("library error line", E.error != null && E.error.contains("cannot-load") && E.error.contains("no cap_header") && !E.hasMatch());
            check("no CAPLIST line (old library) is an error, not an empty list", G7PipeRepro.parseCapList("usage: x\n").error != null && G7PipeRepro.parseCapList(null).error != null && G7PipeRepro.parseCapList("").error != null);
            check("garbage numbers do not throw", G7PipeRepro.parseCapList("CAPLIST: draws=x auto=y\nCAPDRAW n=3 target=axb count=zz\nCAPDRAW n=\nCAPAUTO: draw=q\n").list.size() == 1);

            File lib = new File("/x/nativelib"); File bnd = new File("/b/pipefail_1"); File cap = new File("/c");
            G7PipeRepro.vkDriver = 0;
            check("list command", G7PipeRepro.buildListCommand(lib, bnd, cap).equals(Arrays.asList("/x/nativelib/libg7pipelinerepro.so", "/b/pipefail_1", "--list-capture-draws", "--capture", "/c")));

            // ---- against a fake runner
            File capDir = new File(root.toFile(), "cap"); capDir.mkdirs(); Files.write(new File(capDir, "index.txt").toPath(), "cap_header version=1\n".getBytes(StandardCharsets.UTF_8));
            File bun = new File(root.toFile(), "pipefail_1"); bun.mkdirs();
            Path d1 = Files.createDirectory(root.resolve("n1"));
            exe(d1, G7PipeRepro.LIB_NAME, "echo \"args: $*\" >&2\ncase \"$*\" in *--list-capture-draws*--capture*) ;; *) echo BADARGS; exit 3;; esac\nif [ -n \"$LAGFX_REPRO_DRAW\" ]; then echo ENV-LEAK; fi\ncat <<'EOT'\n" + OK + "EOT\nexit 0\n");
            G7PipeRepro.CapList R = G7PipeRepro.listCaptureDraws(d1.toFile(), bun, capDir, null);
            check("listCaptureDraws via the runner", R.error == null && R.list.size() == 3 && R.autoDraw == 12);
            Path d2 = Files.createDirectory(root.resolve("n2")); exe(d2, G7PipeRepro.LIB_NAME, "echo 'unknown option --list-capture-draws'\nexit 2\n");
            G7PipeRepro.CapList R2 = G7PipeRepro.listCaptureDraws(d2.toFile(), bun, capDir, null);
            check("an old library (no list mode): error with the exit code", R2.error != null && R2.error.contains("종료 코드 2"));
            check("no capture index: error, runner not needed", G7PipeRepro.listCaptureDraws(d1.toFile(), bun, new File(root.toFile(), "nodir"), null).error != null);
            check("not packaged: error", G7PipeRepro.listCaptureDraws(new File(root.toFile(), "none"), bun, capDir, null).error != null);
            G7PipeRepro.Cancel c = new G7PipeRepro.Cancel(); c.cancel("test");
            check("cancelled before start: error 취소됨", "취소됨".equals(G7PipeRepro.listCaptureDraws(d1.toFile(), bun, capDir, c).error));
            check("selected draw goes to --capture-draw", G7PipeRepro.buildCommand(lib, bnd, false, false, new G7PipeRepro.Options().draw(true).capture(cap).captureDraw(L.list.get(1).n)).contains("12"));
        } finally { rm(root.toFile()); }
        System.out.println(fails == 0 ? "G7PIPEREPROCAPLIST OK" : "G7PIPEREPROCAPLIST FAILED");
        System.exit(fails == 0 ? 0 : 1);
    }
}
