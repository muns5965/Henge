package dev.muns.hengeprobe;

import android.graphics.Bitmap;

/** Reader of the runner's shared picture file (native library henge_g7shm). Only reads; every method is a no-op when the library is missing. One thread uses one handle. */
final class G7ShmFrame {
    static final boolean LOADED;
    static { boolean ok; try { System.loadLibrary("henge_g7shm"); ok = true; } catch (Throwable t) { ok = false; } LOADED = ok; }

    private long h;
    boolean open(String path) { if (!LOADED) return false; if (h != 0) return true; h = nativeOpen(path); return h != 0; }
    /** 1 a newer picture was buffered (wh = its size), 0 nothing newer, -1 none yet or error. */
    int next(int[] wh) { return h == 0 ? -1 : nativeNext(h, wh); }
    /** 0 copied, -2 wrong bitmap size, -1 error. */
    int blit(Bitmap b) { return h == 0 ? -1 : nativeBlit(h, b); }
    void close() { if (h != 0) { nativeClose(h); h = 0; } }

    private static native long nativeOpen(String path);
    private static native void nativeClose(long h);
    private static native int nativeNext(long h, int[] wh);
    private static native int nativeBlit(long h, Bitmap b);
}
