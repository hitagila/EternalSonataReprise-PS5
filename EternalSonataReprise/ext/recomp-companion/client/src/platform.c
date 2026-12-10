#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "internal.h"
#include "platform.h"

#ifdef _WIN32
#include <bcrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "bcrypt.lib")
#endif

static wchar_t* widen(const char* s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
  if (n <= 0) return NULL;
  wchar_t* w = (wchar_t*)malloc((size_t)n * sizeof(wchar_t));
  if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
  return w;
}

void rc_lock(rc_mutex* m) { AcquireSRWLockExclusive(m); }
void rc_unlock(rc_mutex* m) { ReleaseSRWLockExclusive(m); }
void rc_cond_wait_ms(rc_cond* c, rc_mutex* m, int ms) {
  SleepConditionVariableSRW(c, m, (DWORD)ms, 0);
}
void rc_cond_broadcast(rc_cond* c) { WakeAllConditionVariable(c); }

typedef struct {
  void (*fn)(void*);
  void* arg;
} thr_start;

static DWORD WINAPI thr_tramp(LPVOID p) {
  thr_start s = *(thr_start*)p;
  free(p);
  s.fn(s.arg);
  return 0;
}

int rc_thread_start(rc_thread* t, void (*fn)(void*), void* arg) {
  thr_start* s = (thr_start*)malloc(sizeof(*s));
  if (!s) return -1;
  s->fn = fn;
  s->arg = arg;
  *t = CreateThread(NULL, 0, thr_tramp, s, 0, NULL);
  if (!*t) {
    free(s);
    return -1;
  }
  return 0;
}
void rc_thread_join(rc_thread* t) {
  WaitForSingleObject(*t, INFINITE);
  CloseHandle(*t);
}
void rc_thread_detach(rc_thread* t) { CloseHandle(*t); }

void rc_sleep_ms(int ms) { Sleep((DWORD)ms); }
int64_t rc_mono_ms(void) { return (int64_t)GetTickCount64(); }
int64_t rc_unix_time(void) { return (int64_t)time(NULL); }

int rc_random(void* buf, size_t n) {
  return BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 ? 0 : -1;
}

void rc_hostname(char* out, size_t n) {
  wchar_t w[MAX_COMPUTERNAME_LENGTH + 1];
  DWORD len = MAX_COMPUTERNAME_LENGTH + 1;
  out[0] = 0;
  if (GetComputerNameW(w, &len)) WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL);
}

int rc_mkdir_p(const char* path) {
  wchar_t* w = widen(path);
  if (!w) return -1;
  for (wchar_t* p = w + 1; *p; p++) {
    if (*p == L'/' || *p == L'\\') {
      wchar_t c = *p;
      *p = 0;
      CreateDirectoryW(w, NULL);
      *p = c;
    }
  }
  CreateDirectoryW(w, NULL);
  DWORD attr = GetFileAttributesW(w);
  free(w);
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) ? 0 : -1;
}

int rc_file_write_atomic(const char* path, const void* data, size_t len) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  wchar_t* wt = widen(tmp);
  wchar_t* wp = widen(path);
  int rc = -1;
  if (wt && wp) {
    HANDLE h = CreateFileW(wt, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD wrote = 0;
      BOOL ok = len == 0 || WriteFile(h, data, (DWORD)len, &wrote, NULL);
      ok = ok && FlushFileBuffers(h);
      CloseHandle(h);
      if (ok && (len == 0 || wrote == len) &&
          MoveFileExW(wt, wp, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        rc = 0;
      else
        DeleteFileW(wt);
    }
  }
  free(wt);
  free(wp);
  return rc;
}

int rc_file_read(const char* path, uint8_t** data, size_t* len) {
  wchar_t* w = widen(path);
  if (!w) return -1;
  HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  free(w);
  if (h == INVALID_HANDLE_VALUE) return -1;
  LARGE_INTEGER sz;
  if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (64 << 20)) {
    CloseHandle(h);
    return -1;
  }
  uint8_t* b = (uint8_t*)malloc((size_t)sz.QuadPart + 1);
  DWORD got = 0;
  if (!b || (sz.QuadPart && !ReadFile(h, b, (DWORD)sz.QuadPart, &got, NULL)) || got != sz.QuadPart) {
    free(b);
    CloseHandle(h);
    return -1;
  }
  CloseHandle(h);
  b[got] = 0;
  *data = b;
  *len = got;
  return 0;
}

int rc_file_remove(const char* path) {
  wchar_t* w = widen(path);
  if (!w) return -1;
  BOOL ok = DeleteFileW(w);
  free(w);
  return ok ? 0 : -1;
}

int rc_dir_foreach(const char* dir, void (*cb)(void*, const char*), void* user) {
  char pat[1024];
  snprintf(pat, sizeof(pat), "%s/*", dir);
  wchar_t* w = widen(pat);
  if (!w) return -1;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(w, &fd);
  free(w);
  if (h == INVALID_HANDLE_VALUE) return -1;
  do {
    char name[512];
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) > 0) cb(user, name);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return 0;
}

#else /* POSIX */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

void rc_lock(rc_mutex* m) { pthread_mutex_lock(m); }
void rc_unlock(rc_mutex* m) { pthread_mutex_unlock(m); }

void rc_cond_wait_ms(rc_cond* c, rc_mutex* m, int ms) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_sec += ms / 1000;
  ts.tv_nsec += (long)(ms % 1000) * 1000000L;
  if (ts.tv_nsec >= 1000000000L) {
    ts.tv_sec++;
    ts.tv_nsec -= 1000000000L;
  }
  pthread_cond_timedwait(c, m, &ts);
}
void rc_cond_broadcast(rc_cond* c) { pthread_cond_broadcast(c); }

typedef struct {
  void (*fn)(void*);
  void* arg;
} thr_start;

static void* thr_tramp(void* p) {
  thr_start s = *(thr_start*)p;
  free(p);
  s.fn(s.arg);
  return NULL;
}

int rc_thread_start(rc_thread* t, void (*fn)(void*), void* arg) {
  thr_start* s = (thr_start*)malloc(sizeof(*s));
  if (!s) return -1;
  s->fn = fn;
  s->arg = arg;
  if (pthread_create(t, NULL, thr_tramp, s) != 0) {
    free(s);
    return -1;
  }
  return 0;
}
void rc_thread_join(rc_thread* t) { pthread_join(*t, NULL); }
void rc_thread_detach(rc_thread* t) { pthread_detach(*t); }

void rc_sleep_ms(int ms) {
  struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
  nanosleep(&ts, NULL);
}

int64_t rc_mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
int64_t rc_unix_time(void) { return (int64_t)time(NULL); }

int rc_random(void* buf, size_t n) {
  int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
  if (fd < 0) return -1;
  size_t got = 0;
  while (got < n) {
    ssize_t r = read(fd, (char*)buf + got, n - got);
    if (r <= 0) {
      if (r < 0 && errno == EINTR) continue;
      break;
    }
    got += (size_t)r;
  }
  close(fd);
  return got == n ? 0 : -1;
}

void rc_hostname(char* out, size_t n) {
  out[0] = 0;
  if (gethostname(out, n) != 0) out[0] = 0;
  out[n - 1] = 0;
}

int rc_mkdir_p(const char* path) {
  char tmp[1024];
  struct stat st;
  size_t len = strlen(path);
  if (len == 0 || len >= sizeof(tmp)) return -1;
  memcpy(tmp, path, len + 1);
  for (char* p = tmp + 1; *p; p++) {
    if (*p == '/') {
      *p = 0;
      mkdir(tmp, 0755);
      *p = '/';
    }
  }
  mkdir(tmp, 0755);
  return stat(tmp, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

int rc_file_write_atomic(const char* path, const void* data, size_t len) {
  char tmp[1024];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return -1;
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, (const char*)data + done, len - done);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) break;
    done += (size_t)w;
  }
  int ok = done == len && fsync(fd) == 0;
  close(fd);
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

int rc_file_read(const char* path, uint8_t** data, size_t* len) {
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < 0 || sz > (64 << 20)) {
    fclose(f);
    return -1;
  }
  uint8_t* b = (uint8_t*)malloc((size_t)sz + 1);
  if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz) {
    free(b);
    fclose(f);
    return -1;
  }
  fclose(f);
  b[sz] = 0;
  *data = b;
  *len = (size_t)sz;
  return 0;
}

int rc_file_remove(const char* path) { return unlink(path); }

int rc_dir_foreach(const char* dir, void (*cb)(void*, const char*), void* user) {
  DIR* d = opendir(dir);
  if (!d) return -1;
  struct dirent* e;
  while ((e = readdir(d)) != NULL) {
    if (e->d_name[0] == '.') continue;
    cb(user, e->d_name);
  }
  closedir(d);
  return 0;
}

#endif

/* ---- local time zone ---- */

#ifdef _WIN32
int rc_tz_offset_min(void) {
  DYNAMIC_TIME_ZONE_INFORMATION tz;
  DWORD id = GetDynamicTimeZoneInformation(&tz);
  LONG bias = tz.Bias;
  if (id == TIME_ZONE_ID_DAYLIGHT) bias += tz.DaylightBias;
  else if (id == TIME_ZONE_ID_STANDARD) bias += tz.StandardBias;
  else if (id == TIME_ZONE_ID_INVALID) return 0;
  return (int)-bias;
}
#else
/* Seconds since the epoch of a broken down time read as if it were UTC. */
static int64_t civil_secs(const struct tm* t) {
  int64_t y = (int64_t)t->tm_year + 1900, m = t->tm_mon + 1, d = t->tm_mday;
  int64_t era, yoe, doy, doe;
  y -= m <= 2;
  era = (y >= 0 ? y : y - 399) / 400;
  yoe = y - era * 400;
  doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (era * 146097 + doe - 719468) * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec;
}

/* localtime minus gmtime of the same instant; includes DST, and avoids
   tm_gmtoff which strict POSIX modes hide. */
int rc_tz_offset_min(void) {
  time_t now = time(NULL);
  struct tm lt, gt;
  int64_t off;
  if (!localtime_r(&now, &lt) || !gmtime_r(&now, &gt)) return 0;
  off = (civil_secs(&lt) - civil_secs(&gt)) / 60;
  return off < -1440 ? -1440 : off > 1440 ? 1440 : (int)off;
}
#endif
