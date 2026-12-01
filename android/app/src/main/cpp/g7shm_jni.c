/* The G7 live screen's reader of the runner's shared picture file (host/frame_shm.h, the repository's own frame_shm.c, unchanged). The runner already publishes the guest picture into that file
   (hv_runner_pump_frame, every --shm-frame-ms); this is only the app-side read: copy the newest picture out under the file's lock, then turn BGRA into the bitmap's RGBA. Nothing is written to the file
   from here (the app side never touches the frame, pointer or state words; only a command ring, which this library does not use). */
#include <jni.h>
#include <android/bitmap.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "frame_shm.h"
#include "frame_auto.h"   /* hv_frame_hash: the same hash the runner logs in FRAME-STAMP / SCREEN-HISTORY */

typedef struct { HvShm *shm; uint8_t *buf; size_t cap; uint64_t seen; uint32_t w, h; uint64_t hash; } G7S;

/* Opens the file only when it names `pid` (the runner the app started; pid <= 0: refuse, the caller retries once it knows the pid) - a file an earlier runner left behind is not read (same rule as ui_jni.c). */
JNIEXPORT jlong JNICALL Java_dev_muns_hengeprobe_G7ShmFrame_nativeOpen(JNIEnv *e, jclass c, jstring path, jlong pid) {
    (void)c;
    const char *p = (*e)->GetStringUTFChars(e, path, NULL);
    if (!p) return 0;
    HvShm *s = NULL;
    int rc = hv_shm_open(p, &s);
    (*e)->ReleaseStringUTFChars(e, path, p);
    if (rc != 0 || !s) return 0;
    HvShmStats rs;
    if (pid <= 0 || hv_shm_stats(s, &rs) != 0 || rs.runner_pid != (uint32_t)pid) { hv_shm_close(s); return 0; }
    G7S *g = calloc(1, sizeof *g);
    if (!g) { hv_shm_close(s); return 0; }
    g->shm = s;
    return (jlong)(intptr_t)g;
}

JNIEXPORT void JNICALL Java_dev_muns_hengeprobe_G7ShmFrame_nativeClose(JNIEnv *e, jclass c, jlong h) {
    (void)e; (void)c;
    G7S *g = (G7S *)(intptr_t)h;
    if (!g) return;
    hv_shm_close(g->shm);
    free(g->buf);
    free(g);
}

/* 1: a newer picture was copied into the library's buffer (size in wh[0], wh[1]); 0: nothing newer; -1: no picture yet / lock not taken / bad arguments. */
JNIEXPORT jint JNICALL Java_dev_muns_hengeprobe_G7ShmFrame_nativeNext(JNIEnv *e, jclass c, jlong h, jintArray wh) {
    (void)c;
    G7S *g = (G7S *)(intptr_t)h;
    if (!g || !wh || (*e)->GetArrayLength(e, wh) < 2) return -1;
    uint32_t w = 0, hh = 0;
    int rc = hv_shm_read_frame_grow(g->shm, &g->seen, &g->buf, &g->cap, &w, &hh);
    if (rc != 1) return rc == 0 ? 0 : -1;
    g->w = w; g->h = hh; g->hash = hv_frame_hash(g->buf, w, hh);
    jint v[2] = { (jint)w, (jint)hh };
    (*e)->SetIntArrayRegion(e, wh, 0, 2, v);
    return 1;
}

/* Copies the buffered picture into the bitmap (ARGB_8888, same size), BGRA to RGBA with alpha 255. 0 ok; -2 the bitmap has another size (allocate one of the picture's size); -1 error. */
JNIEXPORT jint JNICALL Java_dev_muns_hengeprobe_G7ShmFrame_nativeBlit(JNIEnv *e, jclass c, jlong h, jobject bmp) {
    (void)c;
    G7S *g = (G7S *)(intptr_t)h;
    AndroidBitmapInfo bi;
    if (!g || !g->buf || g->w == 0 || g->h == 0 || !bmp) return -1;
    if (AndroidBitmap_getInfo(e, bmp, &bi) != ANDROID_BITMAP_RESULT_SUCCESS || bi.format != ANDROID_BITMAP_FORMAT_RGBA_8888) return -1;
    if (bi.width != g->w || bi.height != g->h) return -2;
    void *px = NULL;
    if (AndroidBitmap_lockPixels(e, bmp, &px) != ANDROID_BITMAP_RESULT_SUCCESS || !px) return -1;
    for (uint32_t y = 0; y < g->h; y++) {
        const uint32_t *s = (const uint32_t *)(g->buf + (size_t)y * g->w * 4u);
        uint32_t *d = (uint32_t *)((uint8_t *)px + (size_t)y * bi.stride);
        for (uint32_t x = 0; x < g->w; x++) { uint32_t v = s[x]; d[x] = 0xff000000u | (v & 0x0000ff00u) | ((v >> 16) & 0xffu) | ((v & 0xffu) << 16); }
    }
    AndroidBitmap_unlockPixels(e, bmp);
    return 0;
}

/* st[0] runner pid, st[1] heartbeat, st[2] pictures the runner has published, st[3] pictures it refused. 0 ok, -1 lock not taken / bad arguments. */
JNIEXPORT jint JNICALL Java_dev_muns_hengeprobe_G7ShmFrame_nativeStats(JNIEnv *e, jclass c, jlong h, jlongArray st) {
    (void)c;
    G7S *g = (G7S *)(intptr_t)h;
    HvShmStats rs;
    if (!g || !st || (*e)->GetArrayLength(e, st) < 4 || hv_shm_stats(g->shm, &rs) != 0) return -1;
    jlong v[4] = { (jlong)rs.runner_pid, (jlong)rs.heartbeat, (jlong)rs.frames, (jlong)rs.rejected };
    (*e)->SetLongArrayRegion(e, st, 0, 4, v);
    return 0;
}

/* Hash of the picture copied by the last successful nativeNext (the runner's hv_frame_hash over the guest's own pixels): lets the app count PICTURES THAT CHANGED, not just sequence numbers. */
JNIEXPORT jlong JNICALL Java_dev_muns_hengeprobe_G7ShmFrame_nativeHash(JNIEnv *e, jclass c, jlong h) {
    (void)e; (void)c;
    G7S *g = (G7S *)(intptr_t)h;
    return g ? (jlong)g->hash : 0;
}
