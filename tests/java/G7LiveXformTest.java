package dev.muns.hengeprobe;

/** G7LiveXform (zoom / pan / view-to-guest for the live full-screen mode) and the soft-keyboard character mapping. Pure Java. */
public class G7LiveXformTest {
    static int fail;
    static void check(boolean ok, String what) { System.out.println((ok ? "PASS " : "FAIL ") + what); if (!ok) fail++; }
    static boolean eq(int[] g, int x, int y) { return g != null && g[0] == x && g[1] == y; }

    public static void main(String[] a) {
        G7LiveXform t = new G7LiveXform();
        check(t.viewToGuest(5, 5, 1920, 1080) == null, "not ready: no answer");
        t.setView(2400, 1080); t.setSource(1920, 1080);   // landscape phone: 240 px black bars each side
        check(t.viewToGuest(100, 500, 1920, 1080) == null, "left margin is not the picture");
        check(eq(t.viewToGuest(240, 0, 1920, 1080), 0, 0), "top-left picture pixel");
        check(eq(t.viewToGuest(2159.9, 1079.9, 1920, 1080), 1919, 1079), "bottom-right picture pixel");
        check(eq(t.viewToGuest(1200, 540, 1920, 1080), 960, 540), "centre");
        check(eq(t.viewToGuestClamped(10, 540, 1920, 1080), 0, 540), "clamped: the margin pulls to the left edge");
        check(eq(t.viewToGuestClamped(5000, 5000, 1920, 1080), 1919, 1079), "clamped: far outside pulls to the corner");
        t.pan(500, 500);
        check(t.left() == 240 && t.top() == 0, "at zoom 1 the picture cannot be panned off its place");
        // zoom 2x about the centre: the centre stays under the finger, the picture now exceeds the view
        t.zoomAt(1200, 540, 2.0);
        check(Math.abs(t.zoom() - 2.0) < 1e-9 && eq(t.viewToGuest(1200, 540, 1920, 1080), 960, 540), "zoom about the centre keeps the centre point");
        // zoom about a corner point keeps that guest pixel under the finger
        t.reset(); int[] before = t.viewToGuest(700, 300, 1920, 1080);
        t.zoomAt(700, 300, 3.0); int[] after = t.viewToGuest(700, 300, 1920, 1080);
        check(before != null && after != null && Math.abs(before[0] - after[0]) <= 1 && Math.abs(before[1] - after[1]) <= 1, "zoom about a focus keeps the guest pixel under it (" + before[0] + "," + before[1] + " -> " + after[0] + "," + after[1] + ")");
        // pan limits: never shows black beyond the picture while zoomed
        t.reset(); t.zoomAt(1200, 540, 4.0); t.pan(1e6, 1e6);
        check(t.left() <= 1e-6 && t.top() <= 1e-6, "pan to one end: the picture's corner is not inside the view");
        t.pan(-1e6, -1e6);
        check(t.left() + 1920 * t.scale() >= 2400 - 1e-6 && t.top() + 1080 * t.scale() >= 1080 - 1e-6, "pan to the other end: the picture still covers the view");
        // zoom limits
        t.zoomAt(1200, 540, 1000); check(t.zoom() == G7LiveXform.MAX_ZOOM, "zoom is capped");
        t.zoomAt(1200, 540, 1e-6); check(t.zoom() == G7LiveXform.MIN_ZOOM, "zoom does not go below 1");
        // portrait view: black bars top and bottom
        G7LiveXform p = new G7LiveXform(); p.setView(1080, 2400); p.setSource(1920, 1080);
        check(p.viewToGuest(500, 100, 1920, 1080) == null && eq(p.viewToGuest(0, 1200, 1920, 1080), 0, 540), "portrait: bars above and below, left edge maps to x 0");
        // a source of another size than the guest space (the file can be 4K): proportional
        G7LiveXform q = new G7LiveXform(); q.setView(1920, 1080); q.setSource(3840, 2160);
        check(eq(q.viewToGuest(960, 540, 1920, 1080), 960, 540), "source 4K, guest 1920x1080: centre maps to centre");
        // view size change (rotation) keeps working
        q.zoomAt(960, 540, 2); q.setView(1080, 1920); check(q.ready() && q.viewToGuest(540, 960, 1920, 1080) != null, "view resized while zoomed");
        // 9 guest points (corners, edge midpoints, centre): draw position -> touch -> guest pixel must give the same pixel, in landscape / portrait / zoomed / panned views, 1920x1080 and 640x1136 sources
        {
            int[][] views = { {2400, 1080}, {1080, 2400}, {1920, 1080}, {1600, 2560} };
            int[][] srcs = { {1920, 1080}, {640, 1136} };
            double[] zooms = { 1.0, 2.0, 4.0 };
            int bad = 0, n = 0;
            for (int[] vw : views) for (int[] sz : srcs) for (double z : zooms) for (int pan = 0; pan < 2; pan++) {
                G7LiveXform x = new G7LiveXform(); x.setView(vw[0], vw[1]); x.setSource(sz[0], sz[1]);
                x.zoomAt(vw[0] / 2.0, vw[1] / 2.0, z); if (pan == 1) x.pan(-37, 53);
                int gw = sz[0], gh = sz[1];
                int[] xs = { 0, gw / 2, gw - 1 }, ys = { 0, gh / 2, gh - 1 };
                for (int gx : xs) for (int gy : ys) {
                    double vx = x.left() + (gx + 0.5) / gw * (gw * x.scale()), vy = x.top() + (gy + 0.5) / gh * (gh * x.scale());
                    if (vx < 0 || vy < 0 || vx >= vw[0] || vy >= vw[1]) continue;   // that guest point is panned / zoomed out of the view: not touchable
                    int[] back = x.viewToGuest(vx, vy, gw, gh); n++;
                    if (back == null || back[0] != gx || back[1] != gy) { bad++; System.out.println("  mismatch view " + vw[0] + "x" + vw[1] + " src " + gw + "x" + gh + " zoom " + z + " pan " + pan + " guest " + gx + "," + gy + " -> " + (back == null ? "null" : back[0] + "," + back[1])); }
                }
            }
            check(n > 100 && bad == 0, "9 guest points round-trip exactly through draw position and touch inverse (" + n + " touchable points checked, " + bad + " off)");
        }
        // display mode switch while zoomed: 640x1136 boot framebuffer -> 1920x1080 PVG surface must start fit and centred (expected values from the FIT_CENTER arithmetic, not from G7LiveXform)
        {
            int[][] views = { {3120, 1440}, {1440, 3120}, {2400, 1080} };   // 3120x1440 = assumed S26 Ultra panel (not in the logs); the others are the file's own test sizes
            for (int[] vw : views) {
                G7LiveXform x = new G7LiveXform(); x.setView(vw[0], vw[1]); x.setSource(640, 1136);
                x.zoomAt(vw[0] / 2.0, vw[1] / 2.0, 4.0); x.pan(1e5, 1e5);   // the user zoomed in on the boot picture and pushed it to a corner
                x.setSource(640, 1136);   // same size again (every new frame): zoom and pan stay
                check(x.zoom() == 4.0, "same-size frame keeps the zoom (" + vw[0] + "x" + vw[1] + ")");
                x.setSource(1920, 1080);
                double sc = Math.min(vw[0] / 1920.0, vw[1] / 1080.0), el = (vw[0] - 1920 * sc) / 2.0, et = (vw[1] - 1080 * sc) / 2.0;
                check(x.zoom() == 1.0 && Math.abs(x.left() - el) < 1e-6 && Math.abs(x.top() - et) < 1e-6 && Math.abs(x.scale() - sc) < 1e-9, "boot 640x1136 -> PVG 1920x1080 while zoomed: fit and centred in " + vw[0] + "x" + vw[1] + " (left " + x.left() + " top " + x.top() + " want " + el + "," + et + ")");
            }
            G7LiveXform f = new G7LiveXform(); f.setView(3120, 1440); f.setSource(640, 1136); f.setSource(1920, 1080);
            check(Math.abs(f.left() - 280.0) < 1e-9 && f.top() == 0.0, "unzoomed boot -> PVG: 1920x1080 centred (left 280, top 0) in 3120x1440");
        }
        // keys of the soft keyboard
        check("a".equals(G7InputMap.charToChord('a')) && "shift+a".equals(G7InputMap.charToChord('A')) && "space".equals(G7InputMap.charToChord(' ')) && "shift+1".equals(G7InputMap.charToChord('!')), "chars: letters, shift, space, symbols");
        check(G7InputMap.charToChord('한') == null, "a Hangul character has no key: null");
        for (char c = 32; c < 127; c++) { String n = G7InputMap.charToChord(c); if (n == null) { check(false, "printable ASCII has a chord: " + c); break; } }
        System.out.println(fail == 0 ? "G7LIVEXFORM OK" : "G7LIVEXFORM FAILED");
        System.exit(fail == 0 ? 0 : 1);
    }
}
