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
        // keys of the soft keyboard
        check("a".equals(G7InputMap.charToChord('a')) && "shift+a".equals(G7InputMap.charToChord('A')) && "space".equals(G7InputMap.charToChord(' ')) && "shift+1".equals(G7InputMap.charToChord('!')), "chars: letters, shift, space, symbols");
        check(G7InputMap.charToChord('한') == null, "a Hangul character has no key: null");
        for (char c = 32; c < 127; c++) { String n = G7InputMap.charToChord(c); if (n == null) { check(false, "printable ASCII has a chord: " + c); break; } }
        System.out.println(fail == 0 ? "G7LIVEXFORM OK" : "G7LIVEXFORM FAILED");
        System.exit(fail == 0 ? 0 : 1);
    }
}
