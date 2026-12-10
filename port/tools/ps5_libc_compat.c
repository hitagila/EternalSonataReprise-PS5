/*
 * libc functions third-party code (SDL3, FFmpeg) expects from FreeBSD but the
 * PS5's libc.prx does not export. Linked into every title by ps5-title-link.
 *
 * Also functions the SDK stubs place in libScePosixForWebKit.sprx: the system
 * does not load that module for a title, so its imports stay null (spdlog's
 * isatty call crashed the first game run with RIP 0, 2026-12-08). The same
 * goes for what only libkernel_sys.sprx has (link, crashed the next run).
 * A title cannot make system calls of its own (the kernel takes them only
 * from libkernel), so these fail cleanly with errno and callers fall back.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <stdio.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>

int ffs(int value) { return __builtin_ffs(value); }

size_t fwrite_unlocked(const void* ptr, size_t size, size_t count, FILE* stream) {
  return fwrite(ptr, size, count, stream);
}

/* A title runs as one user; real, effective and saved ids are the same. */
int getresuid(uid_t* ruid, uid_t* euid, uid_t* suid) {
  const uid_t id = getuid();
  if (ruid) *ruid = id;
  if (euid) *euid = geteuid();
  if (suid) *suid = id;
  return 0;
}

int getresgid(gid_t* rgid, gid_t* egid, gid_t* sgid) {
  const gid_t id = getgid();
  if (rgid) *rgid = id;
  if (egid) *egid = getegid();
  if (sgid) *sgid = id;
  return 0;
}

/* Days from 1970-01-01 to y-m-d (proleptic Gregorian; Howard Hinnant's). */
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

time_t timegm(struct tm* tm) {
  /* Normalise the month into [0, 11] first, as mktime would. */
  int64_t year = (int64_t)tm->tm_year + 1900;
  int64_t month = tm->tm_mon;
  year += month / 12;
  month %= 12;
  if (month < 0) {
    month += 12;
    --year;
  }
  const int64_t days = days_from_civil(year, (unsigned)month + 1, 1) + tm->tm_mday - 1;
  const int64_t t = days * 86400 + (int64_t)tm->tm_hour * 3600 + (int64_t)tm->tm_min * 60 + tm->tm_sec;
  struct tm out;
  const time_t result = (time_t)t;
  if (gmtime_r(&result, &out)) *tm = out;
  return result;
}

size_t wcsnlen(const wchar_t* s, size_t max) {
  size_t n = 0;
  while (n < max && s[n]) ++n;
  return n;
}

size_t wcslcpy(wchar_t* dst, const wchar_t* src, size_t size) {
  size_t len = 0;
  while (src[len]) ++len;
  if (size) {
    const size_t n = len < size - 1 ? len : size - 1;
    for (size_t i = 0; i < n; ++i) dst[i] = src[i];
    dst[n] = 0;
  }
  return len;
}

size_t wcslcat(wchar_t* dst, const wchar_t* src, size_t size) {
  const size_t dlen = wcsnlen(dst, size);
  if (dlen == size) {
    size_t slen = 0;
    while (src[slen]) ++slen;
    return size + slen;
  }
  return dlen + wcslcpy(dst + dlen, src, size - dlen);
}

/* A title has no terminal. */
int isatty(int fd) {
  (void)fd;
  errno = ENOTTY;
  return 0;
}

/* Replaces the trailing XXXXXX of tmpl and creates the file exclusively. */
int mkstemp(char* tmpl) {
  static const char chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  size_t len = 0;
  while (tmpl[len]) ++len;
  if (len < 6) {
    errno = EINVAL;
    return -1;
  }
  char* x = tmpl + len - 6;
  for (int i = 0; i < 6; ++i) {
    if (x[i] != 'X') {
      errno = EINVAL;
      return -1;
    }
  }
  static uint64_t state;
  state ^= (uint64_t)(uintptr_t)tmpl ^ (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 32);
  for (int attempt = 0; attempt < 1000; ++attempt) {
    for (int i = 0; i < 6; ++i) {
      state = state * 6364136223846793005ULL + 1442695040888963407ULL;
      x[i] = chars[(state >> 33) % (sizeof chars - 1)];
    }
    const int fd = open(tmpl, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0 || errno != EEXIST) return fd;
  }
  errno = EEXIST;
  return -1;
}

/* libkernel_sys-only functions. */
int link(const char* from, const char* to) {
  (void)from;
  (void)to;
  errno = ENOTSUP;
  return -1;
}

int symlink(const char* target, const char* path) {
  (void)target;
  (void)path;
  errno = ENOTSUP;
  return -1;
}

/* Nothing a title can create is a link. */
ssize_t readlink(const char* path, char* buf, size_t size) {
  (void)buf;
  (void)size;
  struct stat st;
  if (stat(path, &st) != 0) return -1;
  errno = EINVAL;
  return -1;
}

static long pathconf_value(int name) {
  switch (name) {
    case _PC_LINK_MAX: return 1;
    case _PC_NAME_MAX: return 255;
    case _PC_PATH_MAX: return 1024;
    case _PC_PIPE_BUF: return 512;
    default: errno = EINVAL; return -1;
  }
}

long pathconf(const char* path, int name) {
  (void)path;
  return pathconf_value(name);
}

long fpathconf(int fd, int name) {
  (void)fd;
  return pathconf_value(name);
}

pid_t fork(void) {
  errno = ENOSYS;
  return -1;
}

pid_t vfork(void) {
  errno = ENOSYS;
  return -1;
}

pid_t setsid(void) {
  errno = EPERM;
  return -1;
}

/*
 * C++ thread_local destructors, run before the thread's TLS goes away.
 *
 * libps5platform's __cxa_thread_atexit_impl (in the SDK copy this port links)
 * runs them only from a pthread key destructor. The console's libkernel runs
 * key destructors in no set order, and emulated TLS frees a thread's
 * thread_local storage from its own key. When that ran first, a destructor
 * wrote into freed heap blocks. The heap then crashed in free() when a guest
 * thread exited through ExTerminateThread (2026-12-08, after the first
 * cutscene). Upstream PS5_PayloadSDK fixed it (commit 5fa43c4) the same way:
 * the thread runs its list itself, while its storage is whole, through
 * es_ps5_run_thread_destructors(), which the SDK calls before pthread_exit
 * and when a thread's start routine returns. The key stays for any other exit.
 * Defining ps5___cxa_thread_atexit_impl here keeps the library's cxa.o out.
 */
#include <pthread.h>
#include <stdlib.h>

struct es_thread_destructor {
  void (*destructor)(void*);
  void* object;
  struct es_thread_destructor* next;
};

static pthread_key_t es_destructors_key;
static pthread_once_t es_destructors_once = PTHREAD_ONCE_INIT;
static int es_destructors_ready;

static void es_run_destructors(void* list) {
  struct es_thread_destructor* entry = list;
  while (entry) {
    struct es_thread_destructor* const next = entry->next;
    entry->destructor(entry->object);
    free(entry);
    /* A destructor may register another: take what it added too. */
    struct es_thread_destructor* const added = pthread_getspecific(es_destructors_key);
    if (added) {
      pthread_setspecific(es_destructors_key, NULL);
      es_run_destructors(added);
    }
    entry = next;
  }
}

void es_ps5_run_thread_destructors(void) {
  if (!es_destructors_ready)
    return;
  struct es_thread_destructor* const list = pthread_getspecific(es_destructors_key);
  pthread_setspecific(es_destructors_key, NULL);
  es_run_destructors(list);
}

static void es_run_exiting_thread(void) { es_ps5_run_thread_destructors(); }

static void es_setup_destructors(void) {
  es_destructors_ready = pthread_key_create(&es_destructors_key, es_run_destructors) == 0 &&
                         atexit(es_run_exiting_thread) == 0;
}

int ps5___cxa_thread_atexit_impl(void (*destructor)(void*), void* object, void* dso) {
  (void)dso;
  pthread_once(&es_destructors_once, es_setup_destructors);
  if (!es_destructors_ready)
    return -1;
  struct es_thread_destructor* const entry = malloc(sizeof(*entry));
  if (!entry)
    return -1;
  entry->destructor = destructor;
  entry->object = object;
  entry->next = pthread_getspecific(es_destructors_key);
  if (pthread_setspecific(es_destructors_key, entry) != 0) {
    free(entry);
    return -1;
  }
  return 0;
}
