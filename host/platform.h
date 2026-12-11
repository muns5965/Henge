#ifndef HENGEVM_PLATFORM_H
#define HENGEVM_PLATFORM_H

/* What the engine takes from the host OS beyond plain POSIX. On Apple platforms
   this is the Mach headers, unchanged. Elsewhere (Linux, Android) the few Mach
   calls the engine makes are given a small stand-in here, so the engine files
   themselves stay the same. */
#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>

/* A condition variable that pthread_cond_timedwait_relative_np waits on: Apple's relative wait needs nothing special. */
static inline int hv_cond_init_relative(pthread_cond_t *cv) { return pthread_cond_init(cv, NULL); }
#else
#include <pthread.h>
#include <stdint.h>
#include <time.h>

/* A condition variable that pthread_cond_timedwait_relative_np (below) waits on must be made with this: it runs on the monotonic clock, as the wait does.
   A plain condition variable runs on the wall clock, which Android steps (network time, the user): a step back during a short wait made the waiting thread sleep for
   as long as the step (a guest CPU in WFI whose nobody-signals timer then lagged by that long). */
static inline int hv_cond_init_relative(pthread_cond_t *cv) {
    pthread_condattr_t attr;
    int r = pthread_condattr_init(&attr);
    if (r) return r;
    r = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (!r) r = pthread_cond_init(cv, &attr);
    pthread_condattr_destroy(&attr);
    return r;
}

/* Wait on a condition variable for a time from now (Apple's relative form).
   The wait is made absolute against the monotonic clock, which the condition variable must have been made for (hv_cond_init_relative). */
static inline int pthread_cond_timedwait_relative_np(pthread_cond_t *cv, pthread_mutex_t *mu, const struct timespec *rel) {
    struct timespec abs;
    clock_gettime(CLOCK_MONOTONIC, &abs);
    abs.tv_sec += rel->tv_sec;
    abs.tv_nsec += rel->tv_nsec;
    if (abs.tv_nsec >= 1000000000L) {
        abs.tv_sec++;
        abs.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(cv, mu, &abs);
}

/* The guest's counter ticks at 24 MHz, the rate mach_absolute_time has on
   Apple silicon. Elsewhere it is made from the monotonic clock at the same rate. */
static inline uint64_t mach_absolute_time(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 24000000ull + (uint64_t)ts.tv_nsec * 3 / 125; /* 24,000,000 ticks per second */
}

/* Apple's timebase query: the ratio that turns ticks into nanoseconds. Ours are 24 MHz ticks, so 125/3. */
typedef struct {
    uint32_t numer, denom;
} mach_timebase_info_data_t;
static inline int mach_timebase_info(mach_timebase_info_data_t *t) {
    t->numer = 125;
    t->denom = 3;
    return 0;
}

/* CPU time of the calling thread in seconds (what the stats line wants from thread_info). */
static inline double hv_thread_cpu_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* Stand-ins for the few Apple locking and reference types the device files use.
   os_unfair_lock is a plain mutex here; a zeroed pthread mutex is a valid unlocked one on Linux and Android,
   as a zeroed os_unfair_lock is on Apple. The display layer is an opaque pointer the host owns; nothing is
   retained or released off Apple. */
typedef pthread_mutex_t os_unfair_lock;
#define OS_UNFAIR_LOCK_INIT ((os_unfair_lock)PTHREAD_MUTEX_INITIALIZER)
static inline void os_unfair_lock_lock(os_unfair_lock *l) { pthread_mutex_lock(l); }
static inline void os_unfair_lock_unlock(os_unfair_lock *l) { pthread_mutex_unlock(l); }
typedef const void *CFTypeRef;
static inline CFTypeRef CFRetain(CFTypeRef x) { return x; }
static inline void CFRelease(CFTypeRef x) { (void)x; }
#endif

#endif
