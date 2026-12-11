/* The guest's sound on Android: an AAudio output stream whose data callback pulls PCM from the virtio-snd ring (hv_virtio_snd_pull: lock-free, fills silence on
   underrun, so the callback never blocks the VM). Off unless HV_AAUDIO=1 (see hv_audio_attach in stubs_portable.c, which includes this file on Android only).
   Compiled only by tools/ui-runner-vm-clone-build.sh (-DHV_AAUDIO_LINKED, linked with -laaudio; minSdk is 30). The runner safety checks forbid dlopen, so the library is
   linked, not opened at run time. If the stream cannot be opened, start() fails, virtio_snd drops the backend and drains the ring by the wall clock, exactly as with no audio.
   This file defines the strong hv_audio_attach (stubs_portable.c keeps a weak no-op), and attaches only when HV_AAUDIO=1.
   Rules kept: the error callback only marks the stream dead (it never closes or reopens it; the next start() does that from the CPU thread); stop() asks for a
   stop and keeps the stream for the next start (a format change closes it); nothing is allocated or logged in the data callback. */
#include <stdatomic.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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
    int32_t (*get_channels)(AAudioStream *);
    int32_t (*get_format)(AAudioStream *);
} HvAAudioApi;

enum { AA_OUTPUT = 0, AA_PERF_LOW_LATENCY = 12, AA_FMT_I16 = 1, AA_FMT_FLOAT = 2, AA_FMT_I32 = 4, AA_CONTINUE = 0 };

static const HvAAudioApi *g_api;
static AAudioStream *g_stream;
static _Atomic int g_dead;      /* set by the AAudio error callback thread, read by the CPU thread */
static int g_started;          /* CPU thread only */
static unsigned g_ch, g_fmt, g_rate, g_frame_bytes;
static HvVirtioSnd *g_snd;
static int g_want;                 /* the guest's stream is started (start() succeeded, stop() not yet called) */
static uint64_t g_retry_at_ns;     /* poll(): no reopen attempt before this time */
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static uint64_t (*g_now)(void) = mono_ns;
void hv_audio_android_use_clock(uint64_t (*now)(void)) { g_now = now ? now : mono_ns; }   /* tests only */
enum { REOPEN_INTERVAL_NS = 1000000000 };

/* tests only: replace the library (a fake that records calls); NULL goes back to dlopen */
void hv_audio_android_use_api(const HvAAudioApi *api) { g_api = api; }

#ifdef HV_AAUDIO_LINKED
int32_t AAudio_createStreamBuilder(AAudioStreamBuilder **);
void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *, int32_t);
void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder *, int32_t);
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *, int32_t);
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *, int32_t);
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *, int32_t);
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *, aa_data_cb, void *);
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *, aa_err_cb, void *);
int32_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *, AAudioStream **);
int32_t AAudioStreamBuilder_delete(AAudioStreamBuilder *);
int32_t AAudioStream_requestStart(AAudioStream *);
int32_t AAudioStream_requestStop(AAudioStream *);
int32_t AAudioStream_close(AAudioStream *);
int32_t AAudioStream_getChannelCount(AAudioStream *);
int32_t AAudioStream_getFormat(AAudioStream *);
static const HvAAudioApi g_real = {AAudio_createStreamBuilder, AAudioStreamBuilder_setDirection, AAudioStreamBuilder_setPerformanceMode, AAudioStreamBuilder_setSampleRate,
    AAudioStreamBuilder_setChannelCount, AAudioStreamBuilder_setFormat, AAudioStreamBuilder_setDataCallback, AAudioStreamBuilder_setErrorCallback,
    AAudioStreamBuilder_openStream, AAudioStreamBuilder_delete, AAudioStream_requestStart, AAudioStream_requestStop, AAudioStream_close,
    AAudioStream_getChannelCount, AAudioStream_getFormat};
#endif

static const HvAAudioApi *api_get(void) {
#ifdef HV_AAUDIO_LINKED
    if (!g_api) g_api = &g_real;
#endif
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
        /* The data callback fills frames * g_frame_bytes: if the stream was opened with another channel count or sample format than asked for, that would write past
           the buffer AAudio hands over (a different sample RATE is harmless: the framework converts). Refuse it instead; virtio_snd then drains by the clock. */
        if (a->get_channels(g_stream) != (int32_t)channels || a->get_format(g_stream) != f) {
            fprintf(stderr, "hengevm: sound: AAudio opened %d ch, format %d instead of %u ch, format %d; refused\n", (int)a->get_channels(g_stream), (int)a->get_format(g_stream), channels, (int)f);
            close_stream(a);
            return -1;
        }
    }
    if (!g_started) {
        if (a->req_start(g_stream) != 0) { close_stream(a); return -1; }
        g_started = 1;
    }
    g_want = 1;
    return 0;
}

static void stop(void *opaque) {
    (void)opaque;
    const HvAAudioApi *a = g_api;
    if (a && g_stream && g_started) a->req_stop(g_stream);   /* asynchronous; the stream stays for the next start() */
    g_started = 0;
    g_want = 0;
}

/* CPU thread, each tick while the guest's stream runs. A dead stream (the error callback only marks it: a headset pulled out, a route change, the audio server
   restarted) is reopened here, at most once a second; until it plays again the device drains the ring by the clock (return 1), so the guest's audio clock keeps moving. */
static int poll(void *opaque) {
    (void)opaque;
    if (!g_want || (g_stream && !g_dead)) return 0;
    uint64_t now = g_now();
    if (now < g_retry_at_ns) return 1;
    g_retry_at_ns = now + REOPEN_INTERVAL_NS;
    if (!g_snd || start(g_snd, g_ch, g_fmt, g_rate) != 0) return 1;
    return 0;
}

void hv_audio_attach_android(HvVirtioSnd *d) { d->backend = (HvVirtioSndBackend){start, stop, d, poll}; }

#ifdef HV_AAUDIO_LINKED
void hv_audio_attach(HvVirtioSnd *d) {
    const char *e = getenv("HV_AAUDIO");
    if (e && !strcmp(e, "1")) hv_audio_attach_android(d);
}
#endif
