/* The guest's sound on Android: an AAudio output stream whose data callback pulls PCM from the virtio-snd ring (hv_virtio_snd_pull: lock-free, fills silence on
   underrun, so the callback never blocks the VM). Off unless HV_AAUDIO=1 (see hv_audio_attach in stubs_portable.c, which includes this file on Android only).
   libaaudio.so is opened with dlopen at run time (API 26+), so no build script needs -laaudio and a device without it simply keeps the old behaviour: the
   backend start() fails, virtio_snd drops the backend and drains the ring by the wall clock, exactly as with no audio at all.
   Rules kept: the error callback only marks the stream dead (it never closes or reopens it; the next start() does that from the CPU thread); stop() asks for a
   stop and keeps the stream for the next start (a format change closes it); nothing is allocated or logged in the data callback. */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "audio_mac.h"

typedef struct AAudioStream AAudioStream;
typedef struct AAudioStreamBuilder AAudioStreamBuilder;
typedef int32_t (*aa_data_cb)(AAudioStream *, void *user, void *data, int32_t frames);
typedef void (*aa_err_cb)(AAudioStream *, void *user, int32_t error);

typedef struct HvAAudioApi {
    int32_t (*create_builder)(AAudioStreamBuilder **);
    void (*set_direction)(AAudioStreamBuilder *, int32_t);
    void (*set_perf)(AAudioStreamBuilder *, int32_t);
    void (*set_rate)(AAudioStreamBuilder *, int32_t);
    void (*set_channels)(AAudioStreamBuilder *, int32_t);
    void (*set_format)(AAudioStreamBuilder *, int32_t);
    void (*set_data_cb)(AAudioStreamBuilder *, aa_data_cb, void *);
    void (*set_err_cb)(AAudioStreamBuilder *, aa_err_cb, void *);
    int32_t (*open)(AAudioStreamBuilder *, AAudioStream **);
    int32_t (*del_builder)(AAudioStreamBuilder *);
    int32_t (*req_start)(AAudioStream *);
    int32_t (*req_stop)(AAudioStream *);
    int32_t (*close)(AAudioStream *);
} HvAAudioApi;

enum { AA_OUTPUT = 0, AA_PERF_LOW_LATENCY = 12, AA_FMT_I16 = 1, AA_FMT_FLOAT = 2, AA_FMT_I32 = 4, AA_CONTINUE = 0 };

static const HvAAudioApi *g_api;
static HvAAudioApi g_loaded;
static AAudioStream *g_stream;
static volatile int g_dead, g_started;
static unsigned g_ch, g_fmt, g_rate, g_frame_bytes;
static HvVirtioSnd *g_snd;

/* tests only: replace the library (a fake that records calls); NULL goes back to dlopen */
void hv_audio_android_use_api(const HvAAudioApi *api) { g_api = api; }

static const HvAAudioApi *api_get(void) {
    if (g_api) return g_api;
    void *h = dlopen("libaaudio.so", RTLD_NOW);
    if (!h) return NULL;
    HvAAudioApi a;
#define L(f, n) if (!(a.f = dlsym(h, n))) return NULL
    L(create_builder, "AAudio_createStreamBuilder"); L(set_direction, "AAudioStreamBuilder_setDirection"); L(set_perf, "AAudioStreamBuilder_setPerformanceMode");
    L(set_rate, "AAudioStreamBuilder_setSampleRate"); L(set_channels, "AAudioStreamBuilder_setChannelCount"); L(set_format, "AAudioStreamBuilder_setFormat");
    L(set_data_cb, "AAudioStreamBuilder_setDataCallback"); L(set_err_cb, "AAudioStreamBuilder_setErrorCallback"); L(open, "AAudioStreamBuilder_openStream");
    L(del_builder, "AAudioStreamBuilder_delete"); L(req_start, "AAudioStream_requestStart"); L(req_stop, "AAudioStream_requestStop"); L(close, "AAudioStream_close");
#undef L
    g_loaded = a;
    g_api = &g_loaded;
    return g_api;
}

static int32_t on_data(AAudioStream *s, void *user, void *data, int32_t frames) {
    (void)s;
    HvVirtioSnd *d = user;
    hv_virtio_snd_pull(d, data, (uint32_t)frames * g_frame_bytes);   /* short ring: the rest is silence */
    return AA_CONTINUE;
}

static void on_error(AAudioStream *s, void *user, int32_t err) { (void)s, (void)user, (void)err; g_dead = 1; }   /* never close or reopen here */

static void close_stream(const HvAAudioApi *a) {
    if (g_stream) { a->req_stop(g_stream); a->close(g_stream); }
    g_stream = NULL; g_started = 0; g_dead = 0;
}

static int start(void *opaque, unsigned channels, unsigned format, unsigned rate_hz) {
    HvVirtioSnd *d = opaque;
    const HvAAudioApi *a = api_get();
    if (!a) return -1;
    if (g_stream && (g_dead || channels != g_ch || format != g_fmt || rate_hz != g_rate)) close_stream(a);
    if (!g_stream) {
        int32_t f = format == HV_VSND_FMT_S16 ? AA_FMT_I16 : format == HV_VSND_FMT_FLOAT ? AA_FMT_FLOAT : format == HV_VSND_FMT_S32 ? AA_FMT_I32 : -1;
        if (f < 0 || !channels || !rate_hz) return -1;
        AAudioStreamBuilder *b = NULL;
        if (a->create_builder(&b) != 0 || !b) return -1;
        a->set_direction(b, AA_OUTPUT); a->set_perf(b, AA_PERF_LOW_LATENCY); a->set_rate(b, (int32_t)rate_hz);
        a->set_channels(b, (int32_t)channels); a->set_format(b, f);
        a->set_data_cb(b, on_data, d); a->set_err_cb(b, on_error, d);
        g_ch = channels; g_fmt = format; g_rate = rate_hz;
        g_frame_bytes = channels * (format == HV_VSND_FMT_S16 ? 2u : 4u);
        g_snd = d;
        int32_t r = a->open(b, &g_stream);
        a->del_builder(b);
        if (r != 0 || !g_stream) { g_stream = NULL; fprintf(stderr, "hengevm: sound: AAudio refused %u ch, format %u, %u Hz (%d)\n", channels, format, rate_hz, (int)r); return -1; }
    }
    if (!g_started) {
        if (a->req_start(g_stream) != 0) { close_stream(a); return -1; }
        g_started = 1;
    }
    return 0;
}

static void stop(void *opaque) {
    (void)opaque;
    const HvAAudioApi *a = g_api;
    if (a && g_stream && g_started) a->req_stop(g_stream);   /* asynchronous; the stream stays for the next start() */
    g_started = 0;
}

void hv_audio_attach_android(HvVirtioSnd *d) { d->backend = (HvVirtioSndBackend){start, stop, d}; }
