package dev.muns.hengeprobe;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;

/**
 * The live full-screen picture: draws the newest guest frame through G7LiveXform (zoom and pan) and turns touches into guest actions. One finger: the guest pointer follows it; a short tap clicks where
 * the finger went down. Two fingers: pinch zoom and pan (no pointer action until every finger is up). The coordinates come from the same G7LiveXform numbers the drawing uses. It only draws and reports;
 * sending to the runner is the Sink's job. Frames arrive from the activity's frame loader (the bitmap is the activity's own double buffer: this view only reads it on the screen thread).
 */
final class G7LiveView extends View {
    interface Sink {
        void pointer(int gx, int gy, boolean force);   // the guest pointer should be here (throttled by the sink)
        void tap(int gx, int gy);                       // a short tap
        void dragStart(int gx, int gy);                 // a long press: the left button goes down here and stays down
        void dragEnd(int gx, int gy);                   // the finger left (or the gesture was cancelled): the button is released here
        void info(String text);                         // one line of state for the corner label
    }

    private final G7LiveXform xf = new G7LiveXform();
    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Matrix mat = new Matrix();
    private Bitmap bmp; private int srcW, srcH;
    private Sink sink;
    private static final long TAP_MS = 280, LONG_MS = 450;
    private final android.os.Handler h = new android.os.Handler(android.os.Looper.getMainLooper());
    private int[] lastG;   // the newest guest point of the finger
    private final Runnable longPress = this::onLong;
    private void onLong() { if (mode == 1 && !moved && lastG != null) { mode = 4; if (sink != null) sink.dragStart(lastG[0], lastG[1]); } }
    private void endDrag() { h.removeCallbacks(longPress); if (mode == 4) { mode = 0; if (sink != null && lastG != null) sink.dragEnd(lastG[0], lastG[1]); } }
    private final float slop;
    private int mode;   // 0 idle, 1 one finger (pointer), 2 zoom/pan (until all fingers are up)
    private float downX, downY, lastCx, lastCy, lastDist; private long downMs; private boolean moved;

    G7LiveView(Context c) { super(c); setBackgroundColor(Color.BLACK); slop = 12f * c.getResources().getDisplayMetrics().density; setFocusable(false); }

    void setSink(Sink s) { sink = s; }
    G7LiveXform xform() { return xf; }
    int srcW() { return srcW; }
    int srcH() { return srcH; }

    /** A new frame (screen thread). The bitmap is only read by onDraw. */
    void setFrame(Bitmap b, int w, int h) { bmp = b; srcW = w; srcH = h; xf.setSource(w, h); invalidate(); }
    void resetZoom() { xf.reset(); invalidate(); report(); }

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { xf.setView(w, h); report(); }

    private volatile long draws;
    /** How many times the picture was really drawn (onDraw calls): the number to compare with "screen updates" to see whether the view keeps up. */
    long draws() { return draws; }
    @Override protected void onDraw(Canvas c) {
        draws++;
        c.drawColor(Color.BLACK);
        if (bmp == null || !xf.ready()) return;
        float s = (float) xf.scale();
        mat.setScale(s, s); mat.postTranslate((float) xf.left(), (float) xf.top());
        c.drawBitmap(bmp, mat, paint);
    }

    private void report() { if (sink != null) sink.info(String.format(java.util.Locale.US, "확대 %.1f배 · 화면 %dx%d", xf.zoom(), srcW, srcH)); }

    private int[] guest(float x, float y) { return srcW <= 0 ? null : xf.viewToGuestClamped(x, y, srcW, srcH); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int act = e.getActionMasked();
        switch (act) {
            case MotionEvent.ACTION_DOWN: {
                moved = false; downX = e.getX(); downY = e.getY(); downMs = e.getEventTime();
                int[] g = srcW <= 0 ? null : xf.viewToGuest(downX, downY, srcW, srcH);   // the first touch counts only on the picture itself (the black margin is not a click target)
                lastG = g; mode = g == null ? 3 : 1; if (g != null) h.postDelayed(longPress, LONG_MS);   // 3: started in the margin: no pointer action until a second finger turns it into a zoom/pan
                if (g != null && sink != null) sink.pointer(g[0], g[1], true);
                return true;
            }
            case MotionEvent.ACTION_POINTER_DOWN: {
                endDrag(); h.removeCallbacks(longPress); mode = 2; moved = true;   // a second finger: this is a zoom/pan gesture, never a click
                lastCx = (e.getX(0) + e.getX(1)) / 2f; lastCy = (e.getY(0) + e.getY(1)) / 2f; lastDist = dist(e);
                return true;
            }
            case MotionEvent.ACTION_MOVE: {
                if (mode == 2 && e.getPointerCount() >= 2) {
                    float cx = (e.getX(0) + e.getX(1)) / 2f, cy = (e.getY(0) + e.getY(1)) / 2f, d = dist(e);
                    if (lastDist > 8f && d > 8f) xf.zoomAt(cx, cy, d / lastDist);
                    xf.pan(cx - lastCx, cy - lastCy);
                    lastCx = cx; lastCy = cy; lastDist = d;
                    invalidate(); report();
                } else if (mode == 1 || mode == 4) {
                    if (mode == 1 && (Math.abs(e.getX() - downX) > slop || Math.abs(e.getY() - downY) > slop)) { moved = true; h.removeCallbacks(longPress); }
                    int[] g = guest(e.getX(), e.getY()); if (g != null) { lastG = g; if (sink != null) sink.pointer(g[0], g[1], false); }
                }
                return true;
            }
            case MotionEvent.ACTION_POINTER_UP: {
                if (e.getPointerCount() == 2) {   // down to one finger: keep zooming state so the remaining finger does not move the pointer or click
                    mode = 2;
                }
                return true;
            }
            case MotionEvent.ACTION_UP: {
                h.removeCallbacks(longPress);
                if (mode == 4) { int[] g = guest(e.getX(), e.getY()); if (g != null) lastG = g; endDrag(); return true; }
                if (mode == 1 && !moved && e.getEventTime() - downMs <= TAP_MS) {
                    int[] g = xf.viewToGuest(downX, downY, srcW, srcH); if (g != null && sink != null) sink.tap(g[0], g[1]);
                } else if (mode == 1) {   // a move gesture: the last place is always sent, so the guest pointer ends where the finger was lifted (inside a drag the edge correction applies)
                    int[] g = guest(e.getX(), e.getY()); if (g != null && sink != null) sink.pointer(g[0], g[1], true);
                }
                mode = 0; return true;
            }
            case MotionEvent.ACTION_CANCEL: endDrag(); h.removeCallbacks(longPress); mode = 0; return true;
            default: return true;
        }
    }

    private static float dist(MotionEvent e) { float dx = e.getX(0) - e.getX(1), dy = e.getY(0) - e.getY(1); return (float) Math.sqrt(dx * dx + dy * dy); }

    @Override protected void onDetachedFromWindow() { endDrag(); super.onDetachedFromWindow(); }
    /** Releases a held drag now (the screen closes, the app pauses). */
    void releaseDrag() { endDrag(); }

    /** External mouse / DeX hover over the live picture: the guest pointer follows it. */
    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if (e.getActionMasked() == MotionEvent.ACTION_HOVER_MOVE && srcW > 0) {
            int[] g = xf.viewToGuest(e.getX(), e.getY(), srcW, srcH);
            if (g != null && sink != null) sink.pointer(g[0], g[1], false);
            return true;
        }
        return super.onGenericMotionEvent(e);
    }
}
