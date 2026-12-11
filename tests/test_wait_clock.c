/* A guest CPU asleep in WFI waits on its wake_cv with pthread_cond_timedwait_relative_np. On Linux and Android the shim in host/platform.h must wait on a clock the condition variable
   was made for: a monotonic one (hv_cond_init_relative), so a wall-clock step cannot lengthen or cut a 10 ms wait. What a host test can pin without changing the clock: the pairing works
   (a mismatch, a monotonic deadline on a wall-clock variable, returns at once or never), and a signal still ends the wait early. */
#define _GNU_SOURCE
#include "../host/platform.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static int fails;
#define CHECK(c, ...) do { if (c) printf("PASS " __VA_ARGS__); else { printf("FAIL " __VA_ARGS__); fails++; } printf("\n"); } while (0)

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void *signaller(void *arg) {
    (void)arg;
    struct timespec d = {0, 50 * 1000 * 1000};
    nanosleep(&d, NULL);
    pthread_mutex_lock(&mu);
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mu);
    return NULL;
}

int main(void) {
    CHECK(hv_cond_init_relative(&cv) == 0, "the condition variable is made");
    struct timespec rel = {0, 100 * 1000 * 1000}; /* 100 ms */
    pthread_mutex_lock(&mu);
    double t0 = now_s();
    int r = pthread_cond_timedwait_relative_np(&cv, &mu, &rel);
    double dt = now_s() - t0;
    pthread_mutex_unlock(&mu);
    CHECK(r == ETIMEDOUT, "an unsignalled wait times out (rc %d)", r);
    CHECK(dt >= 0.09 && dt < 2.0, "and after about the time asked for: %.3f s for 0.100 s", dt);

    struct timespec rel2 = {2, 0}; /* a signal 50 ms in ends a 2 s wait early */
    pthread_t th;
    pthread_create(&th, NULL, signaller, NULL);
    pthread_mutex_lock(&mu);
    t0 = now_s();
    r = pthread_cond_timedwait_relative_np(&cv, &mu, &rel2);
    dt = now_s() - t0;
    pthread_mutex_unlock(&mu);
    pthread_join(th, NULL);
    CHECK(r == 0 && dt < 1.5, "a signal ends the wait early (rc %d after %.3f s of 2 s)", r, dt);

    struct timespec rel3 = {0, 999999999L}; /* the nanosecond carry */
    pthread_mutex_lock(&mu);
    t0 = now_s();
    r = pthread_cond_timedwait_relative_np(&cv, &mu, &rel3);
    dt = now_s() - t0;
    pthread_mutex_unlock(&mu);
    CHECK(r == ETIMEDOUT && dt >= 0.9 && dt < 3.0, "999999999 ns carries into the seconds (rc %d, %.3f s)", r, dt);
    printf(fails ? "FAILED\n" : "ALL PASS\n");
    return fails != 0;
}
