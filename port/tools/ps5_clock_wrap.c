/*
 * Fast clocks for a PS5 title. On the console clock_gettime and gettimeofday
 * are system calls, about 0.5-0.9 us each (measured 2026-12-08: an empty
 * profile zone, two clock reads, cost 0.9 us), and the runtime reads the clock
 * a lot: every guest KeQueryPerformanceCounter, every std::chrono now(), every
 * timed wait. ps5-title-link links clock_gettime and gettimeofday through
 * these wrappers (lld --wrap), which answer from the CPU's time stamp counter
 * (rdtsc, ~10 ns): invariant and in step across the PS5's cores, and the
 * counter the kernel's own clock is built on.
 *
 * Each clock is the kernel's reading taken once at first use, plus the TSC
 * ticks since then. Clocks this does not know go to the kernel unchanged.
 */
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/time.h>
#include <time.h>

int __real_clock_gettime(clockid_t id, struct timespec* tp);
int __real_gettimeofday(struct timeval* tv, struct timezone* tz);

/* libkernel's; weak so a missing import falls back to calibrating. */
uint64_t sceKernelGetTscFrequency(void) __attribute__((weak));

/* FreeBSD clock ids. */
enum {
  kRealtime = 0, kMonotonic = 4, kUptime = 5, kUptimePrecise = 7, kUptimeFast = 8,
  kRealtimePrecise = 9, kRealtimeFast = 10, kMonotonicPrecise = 11, kMonotonicFast = 12,
};

static uint64_t g_mult;  /* ns per tick, 32.32 fixed point */
static uint64_t g_base_tsc;
static uint64_t g_base_mono_ns, g_base_real_ns, g_base_uptime_ns;
static atomic_int g_state; /* 0 not started, 1 starting, 2 ready, 3 unusable */

static inline uint64_t rdtsc(void) { return __builtin_ia32_rdtsc(); }

static uint64_t ts_ns(const struct timespec* t) {
  return (uint64_t)t->tv_sec * 1000000000ull + (uint64_t)t->tv_nsec;
}

static void init_clock(void) {
  int expected = 0;
  if (!atomic_compare_exchange_strong(&g_state, &expected, 1)) {
    while (atomic_load(&g_state) == 1) {
    }
    return;
  }
  uint64_t hz = sceKernelGetTscFrequency ? sceKernelGetTscFrequency() : 0;
  if (hz < 100000000ull || hz > 10000000000ull) {
    /* Calibrate against the kernel's monotonic clock over ~20 ms. */
    struct timespec a, b;
    __real_clock_gettime(kMonotonic, &a);
    const uint64_t t0 = rdtsc();
    do {
      __real_clock_gettime(kMonotonic, &b);
    } while (ts_ns(&b) - ts_ns(&a) < 20000000ull);
    const uint64_t t1 = rdtsc();
    hz = (uint64_t)((unsigned __int128)(t1 - t0) * 1000000000ull / (ts_ns(&b) - ts_ns(&a)));
  }
  if (hz < 100000000ull || hz > 10000000000ull) {
    atomic_store(&g_state, 3);
    return;
  }
  g_mult = (uint64_t)(((unsigned __int128)1000000000ull << 32) / hz);
  struct timespec mono, real, up;
  __real_clock_gettime(kMonotonic, &mono);
  __real_clock_gettime(kRealtime, &real);
  if (__real_clock_gettime(kUptime, &up) != 0) up = mono;
  g_base_tsc = rdtsc();
  g_base_mono_ns = ts_ns(&mono);
  g_base_real_ns = ts_ns(&real);
  g_base_uptime_ns = ts_ns(&up);
  atomic_store(&g_state, 2);
}

static inline int ready(void) {
  int s = atomic_load_explicit(&g_state, memory_order_acquire);
  if (s == 2) return 1;
  if (s != 3) {
    init_clock();
    return atomic_load(&g_state) == 2;
  }
  return 0;
}

static inline uint64_t elapsed_ns(void) {
  return (uint64_t)(((unsigned __int128)(rdtsc() - g_base_tsc) * g_mult) >> 32);
}

static const uint64_t* base_for(int id) {
  switch (id) {
    case kMonotonic: case kMonotonicPrecise: case kMonotonicFast: return &g_base_mono_ns;
    case kRealtime: case kRealtimePrecise: case kRealtimeFast: return &g_base_real_ns;
    case kUptime: case kUptimePrecise: case kUptimeFast: return &g_base_uptime_ns;
    default: return 0;
  }
}

int __wrap_clock_gettime(clockid_t id, struct timespec* tp) {
  const uint64_t* base = base_for((int)id);
  if (!base || !tp || !ready()) return __real_clock_gettime(id, tp);
  const uint64_t ns = *base + elapsed_ns();
  tp->tv_sec = (time_t)(ns / 1000000000ull);
  tp->tv_nsec = (long)(ns % 1000000000ull);
  return 0;
}

int __wrap_gettimeofday(struct timeval* tv, struct timezone* tz) {
  if (tz || !tv || !ready()) return __real_gettimeofday(tv, tz);
  const uint64_t ns = g_base_real_ns + elapsed_ns();
  tv->tv_sec = (time_t)(ns / 1000000000ull);
  tv->tv_usec = (suseconds_t)((ns % 1000000000ull) / 1000);
  return 0;
}

/* ---- The GPU suspend point, off the frame thread (--wrap=sceAgcSuspendPoint).
 *
 * RADV calls sceAgcSuspendPoint after every submission: without it the
 * console starts the work up to a refresh late (PS5_Vulkan R68), and skipping
 * it made the game's text glitch. But on this game it blocked the calling
 * thread about 1.5 ms a call, twice a frame, which held the frame thread over
 * its 16.7 ms budget (measured 2026-12-09: 57-59 fps with it, 60 without).
 * So the call runs on a helper thread, woken right after each submission: the
 * GPU still starts promptly and the frame thread goes on. If the helper cannot
 * be started the call is made in place, as RADV does. ---- */
int __real_sceAgcSuspendPoint(void);
int scePthreadSetaffinity(pthread_t thread, uint64_t mask) __attribute__((weak));
static sem_t g_suspend_sem;
static atomic_int g_suspend_helper; /* 0 none, 1 starting, 2 running, 3 failed */

static void* suspend_helper(void* arg) {
  (void)arg;
  /* Created from the frame thread, so it would inherit that thread's single
   * cpu: the title's cpus (0x1fff) less the frame thread's core (4, 5). */
  if (scePthreadSetaffinity) scePthreadSetaffinity(pthread_self(), 0x1fcfull);
  for (;;) {
    while (sem_wait(&g_suspend_sem) != 0) {
    }
    __real_sceAgcSuspendPoint();
  }
  return NULL;
}

static int suspend_helper_ready(void) {
  int state = atomic_load_explicit(&g_suspend_helper, memory_order_acquire);
  if (state == 0 && atomic_compare_exchange_strong(&g_suspend_helper, &state, 1)) {
    pthread_t thread;
    const int ok = sem_init(&g_suspend_sem, 0, 0) == 0 &&
                   pthread_create(&thread, NULL, suspend_helper, NULL) == 0;
    atomic_store_explicit(&g_suspend_helper, ok ? 2 : 3, memory_order_release);
    return ok;
  }
  return state == 2;
}

int __wrap_sceAgcSuspendPoint(void) {
  if (suspend_helper_ready()) {
    sem_post(&g_suspend_sem);
    return 0;
  }
  return __real_sceAgcSuspendPoint();
}
