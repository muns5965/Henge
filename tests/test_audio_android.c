/* Host test of host/audio_android.c with a fake AAudio (hv_audio_android_use_api): parameter mapping, the data callback's byte count, error callback only marks the
   stream dead, reopen on the next start, stop keeps the stream, format change closes it, open failure returns -1. Fake pull stands in for virtio_snd.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/audio_mac.h"
#include "../host/audio_android.c"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s (line %d)\n", m, __LINE__); fails++; } else printf("PASS %s\n", m); } while (0)

static uint32_t last_pull_len; static int pulls;
uint32_t hv_virtio_snd_pull(HvVirtioSnd *d, void *buf, uint32_t len) { (void)d; memset(buf, 0, len); last_pull_len = len; pulls++; return 0; }

static uint64_t fake_now_v; static uint64_t now_fake(void) { return fake_now_v; }
static int n_open, n_start, n_stop, n_close, fail_open, last_rate, last_ch, last_fmt, last_dir, last_perf;
static aa_data_cb dcb; static aa_err_cb ecb; static void *dud;
static AAudioStreamBuilder *B = (AAudioStreamBuilder *)1; static AAudioStream *S = (AAudioStream *)2;
static int32_t f_create(AAudioStreamBuilder **b) { *b = B; return 0; }
static void f_dir(AAudioStreamBuilder *b, int32_t v) { (void)b; last_dir = v; }
static void f_perf(AAudioStreamBuilder *b, int32_t v) { (void)b; last_perf = v; }
static void f_rate(AAudioStreamBuilder *b, int32_t v) { (void)b; last_rate = v; }
static void f_ch(AAudioStreamBuilder *b, int32_t v) { (void)b; last_ch = v; }
static void f_fmt(AAudioStreamBuilder *b, int32_t v) { (void)b; last_fmt = v; }
static void f_dc(AAudioStreamBuilder *b, aa_data_cb c, void *u) { (void)b; dcb = c; dud = u; }
static void f_ec(AAudioStreamBuilder *b, aa_err_cb c, void *u) { (void)b; (void)u; ecb = c; }
static int32_t f_open(AAudioStreamBuilder *b, AAudioStream **s) { (void)b; n_open++; if (fail_open) { *s = NULL; return -1; } *s = S; return 0; }
static int32_t f_del(AAudioStreamBuilder *b) { (void)b; return 0; }
static int32_t f_start(AAudioStream *s) { (void)s; n_start++; return 0; }
static int32_t f_stop(AAudioStream *s) { (void)s; n_stop++; return 0; }
static int32_t f_close(AAudioStream *s) { (void)s; n_close++; return 0; }
static int act_ch_delta, act_fmt_delta;
static int32_t f_gch(AAudioStream *s) { (void)s; return last_ch + act_ch_delta; }
static int32_t f_gfmt(AAudioStream *s) { (void)s; return last_fmt + act_fmt_delta; }
static const HvAAudioApi fake = {f_create, f_dir, f_perf, f_rate, f_ch, f_fmt, f_dc, f_ec, f_open, f_del, f_start, f_stop, f_close, f_gch, f_gfmt};

int main(void) {
    HvVirtioSnd d; memset(&d, 0, sizeof d);
    hv_audio_android_use_api(&fake);
    hv_audio_attach_android(&d);
    CHECK(d.backend.start && d.backend.stop, "attach installs start and stop");
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 48000) == 0, "start 2ch S16 48000 succeeds");
    CHECK(last_dir == 0 && last_perf == 12 && last_rate == 48000 && last_ch == 2 && last_fmt == 1, "builder: output, low latency, 48000, 2ch, I16");
    CHECK(n_open == 1 && n_start == 1, "one open, one start");
    char buf[4096];
    dcb(S, dud, buf, 480);
    CHECK(pulls == 1 && last_pull_len == 480u * 4u, "data callback pulls frames*channels*2 bytes (1920)");
    d.backend.stop(&d);
    CHECK(n_stop == 1 && n_close == 0, "stop requests a stop and keeps the stream");
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 48000) == 0 && n_open == 1 && n_start == 2, "restart with the same format reuses the stream");
    ecb(S, dud, -899);
    CHECK(n_close == 0, "error callback does not close the stream");
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 48000) == 0 && n_close == 1 && n_open == 2, "next start after an error closes and reopens");
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_FLOAT, 44100) == 0 && n_close == 2 && n_open == 3 && last_fmt == 2 && last_rate == 44100, "format change reopens as float 44100");
    dcb(S, dud, buf, 100);
    CHECK(last_pull_len == 100u * 8u, "float stereo frame is 8 bytes");
    d.backend.stop(&d);
    CHECK(d.backend.start(&d, 1, HV_VSND_FMT_S32, 48000) == 0 && last_fmt == 4, "S32 maps to I32");
    dcb(S, dud, buf, 10);
    CHECK(last_pull_len == 40, "mono S32 frame is 4 bytes");
    fail_open = 1; d.backend.stop(&d);
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 48000) == -1, "open failure makes start return -1 (virtio_snd then drains by the clock)");
    fail_open = 0;
    CHECK(d.backend.start(&d, 2, 99, 48000) == -1, "unknown format refused");

    /* a dead stream is reopened from poll(), rate limited, and poll() reports "cannot play" meanwhile */
        hv_audio_android_use_clock(now_fake);
    fake_now_v = 5000000000ull;
    fail_open = 0; d.backend.stop(&d);
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 48000) == 0, "restart for the poll tests");
    CHECK(d.backend.poll && d.backend.poll(&d) == 0, "poll: healthy stream returns 0");
    int o0 = n_open;
    ecb(S, dud, -899);
    fail_open = 1;
    CHECK(d.backend.poll(&d) == 1 && n_open == o0 + 1, "poll: dead stream, reopen fails -> 1 (the device drains by the clock)");
    CHECK(d.backend.poll(&d) == 1 && n_open == o0 + 1, "poll: no second attempt inside one second");
    fake_now_v += 999000000ull;
    CHECK(d.backend.poll(&d) == 1 && n_open == o0 + 1, "poll: still inside the interval at 999 ms");
    fake_now_v += 2000000ull; fail_open = 0;
    CHECK(d.backend.poll(&d) == 0 && n_open == o0 + 2, "poll: after the interval the stream is reopened -> 0");
    CHECK(d.backend.poll(&d) == 0 && n_open == o0 + 2, "poll: healthy again, no further open");
    d.backend.stop(&d);
    ecb(S, dud, -899);
    CHECK(d.backend.poll(&d) == 0 && n_open == o0 + 2, "poll: a stopped stream is never reopened");

    /* the stream opened with another channel count or format than asked for: refused and closed (the callback would write past AAudio's buffer) */
    d.backend.stop(&d);
    int c0 = n_close; act_ch_delta = -1;
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 44100) == -1 && n_close == c0 + 2, "stream opened with fewer channels: refused and closed (old one closed for the rate change, new one closed on refusal)");
    act_ch_delta = 0; act_fmt_delta = 1;
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 44100) == -1, "stream opened with another format: refused");
    act_fmt_delta = 0;
    CHECK(d.backend.start(&d, 2, HV_VSND_FMT_S16, 44100) == 0, "matching stream is accepted again");
    printf(fails ? "RESULT FAIL %d\n" : "RESULT pass\n", fails);
    return fails != 0;
}
