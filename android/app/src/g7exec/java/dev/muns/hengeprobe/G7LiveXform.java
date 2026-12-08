package dev.muns.hengeprobe;

/**
 * Pure-Java view transform of the live full-screen mode: the guest picture (srcW x srcH, also the guest coordinate space after scaling to guestW x guestH) is shown FIT_CENTER in the view at zoom 1 and can
 * be enlarged up to MAX_ZOOM times and panned. Touch positions are converted to guest pixels through the same numbers the drawing uses, so a zoomed or panned picture, a landscape view and the black
 * margins cannot make the pointer land anywhere other than under the finger. No Android classes (host-testable).
 */
public final class G7LiveXform {
    public static final double MIN_ZOOM = 1.0, MAX_ZOOM = 8.0;
    private int vw, vh, sw, sh;
    private double zoom = 1.0, panX, panY;   // pan: view pixels the picture is moved from its centred place

    public void setView(int viewW, int viewH) { vw = viewW; vh = viewH; clamp(); }
    /** A source of another size is another display mode (640x1136 boot framebuffer -> 1920x1080 PVG surface): the zoom and pan the user set for the old picture do not belong to it, so it starts fit and centred. The same size again (every new frame) keeps them. */
    public void setSource(int srcW, int srcH) {
        if (sw > 0 && sh > 0 && (srcW != sw || srcH != sh)) { zoom = 1.0; panX = panY = 0; }
        sw = srcW; sh = srcH; clamp();
    }
    public boolean ready() { return vw > 0 && vh > 0 && sw > 0 && sh > 0; }
    public double zoom() { return zoom; }
    public void reset() { zoom = 1.0; panX = panY = 0; }

    /** Pixels of the view per source pixel at the current zoom. */
    public double scale() { return ready() ? Math.min((double) vw / sw, (double) vh / sh) * zoom : 0; }
    /** Where the picture's top-left corner is drawn, in view pixels. */
    public double left() { return (vw - sw * scale()) / 2.0 + panX; }
    public double top() { return (vh - sh * scale()) / 2.0 + panY; }

    private void clamp() {
        if (!ready()) return;
        double w = sw * scale(), h = sh * scale();
        double mx = Math.max(0, (w - vw) / 2.0), my = Math.max(0, (h - vh) / 2.0);
        panX = Math.max(-mx, Math.min(mx, panX));
        panY = Math.max(-my, Math.min(my, panY));
    }

    /** Moves the picture by (dx, dy) view pixels (only as far as it still covers the view; at zoom 1 nothing moves along an axis that already fits). */
    public void pan(double dx, double dy) { panX += dx; panY += dy; clamp(); }

    /** Multiplies the zoom by factor around the view point (fx, fy): the picture point under it stays under it (as far as the limits allow). */
    public void zoomAt(double fx, double fy, double factor) {
        if (!ready() || !(factor > 0)) return;
        double oldScale = scale(), px = (fx - left()) / oldScale, py = (fy - top()) / oldScale;   // the source point under the focus
        zoom = Math.max(MIN_ZOOM, Math.min(MAX_ZOOM, zoom * factor));
        double ns = scale();
        panX = fx - px * ns - (vw - sw * ns) / 2.0;
        panY = fy - py * ns - (vh - sh * ns) / 2.0;
        clamp();
    }

    /** The guest pixel under the view point, or null when it is in the black margin or outside. */
    public int[] viewToGuest(double x, double y, int guestW, int guestH) {
        if (!ready() || guestW <= 0 || guestH <= 0) return null;
        double s = scale(), l = left(), t = top(), w = sw * s, h = sh * s;
        if (x < l || y < t || x >= l + w || y >= t + h) return null;
        int gx = (int) ((x - l) / w * guestW), gy = (int) ((y - t) / h * guestH);
        return new int[] { Math.min(gx, guestW - 1), Math.min(gy, guestH - 1) };
    }

    /** Like viewToGuest, but a point in the margin is pulled to the nearest picture edge: a finger that slides off the picture keeps dragging the pointer along the edge. */
    public int[] viewToGuestClamped(double x, double y, int guestW, int guestH) {
        if (!ready() || guestW <= 0 || guestH <= 0) return null;
        double s = scale(), l = left(), t = top(), w = sw * s, h = sh * s;
        double cx = Math.max(l, Math.min(l + w - 1e-6, x)), cy = Math.max(t, Math.min(t + h - 1e-6, y));
        return viewToGuest(cx, cy, guestW, guestH);
    }
}
