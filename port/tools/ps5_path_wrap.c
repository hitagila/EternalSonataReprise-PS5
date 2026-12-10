/*
 * Relative paths for a PS5 title. The console's kernel refuses a relative
 * path with EINVAL (std::filesystem's stat("gamecontrollerdb.txt") aborted the
 * game, 2026-12-08), however the working directory was set. ps5-title-link
 * links every path-taking libc call the title makes through these wrappers
 * (lld --wrap=NAME: a call to NAME reaches __wrap_NAME, and __real_NAME is the
 * libc function): the title keeps its working directory here, starting at
 * /app0, and the kernel only ever sees absolute paths.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#define PATH_CAP 1024

static char g_cwd[PATH_CAP] = "/app0";

/* Joins path to the working directory and folds "." and ".." away. Returns
 * path itself when it is already absolute, or NULL (ENAMETOOLONG). */
static const char* absolute(const char* path, char* out) {
  if (!path || path[0] == '/') return path;
  char joined[PATH_CAP * 2];
  if (snprintf(joined, sizeof joined, "%s/%s", g_cwd, path) >= (int)sizeof joined) {
    errno = ENAMETOOLONG;
    return NULL;
  }
  size_t len = 0;
  out[0] = '\0';
  for (char* seg = joined; *seg;) {
    while (*seg == '/') ++seg;
    if (!*seg) break;
    char* end = seg;
    while (*end && *end != '/') ++end;
    const size_t n = (size_t)(end - seg);
    if (n == 1 && seg[0] == '.') {
      /* nothing */
    } else if (n == 2 && seg[0] == '.' && seg[1] == '.') {
      while (len > 0 && out[len - 1] != '/') --len;
      if (len > 0) --len; /* the '/' */
      out[len] = '\0';
    } else {
      if (len + 1 + n >= PATH_CAP) {
        errno = ENAMETOOLONG;
        return NULL;
      }
      out[len++] = '/';
      memcpy(out + len, seg, n);
      len += n;
      out[len] = '\0';
    }
    seg = end;
  }
  if (len == 0) strcpy(out, "/");
  return out;
}

#define ABS(name, fail)                     \
  char name##_buf[PATH_CAP];                \
  const char* name##_abs = absolute(name, name##_buf); \
  if (!name##_abs) return fail;

int __real_chdir(const char*);
int __wrap_chdir(const char* path) {
  ABS(path, -1)
  struct stat st;
  if (stat(path_abs, &st) != 0) return -1;
  if (!S_ISDIR(st.st_mode)) {
    errno = ENOTDIR;
    return -1;
  }
  (void)__real_chdir(path_abs); /* best effort; the kernel's own is unused */
  if (strlen(path_abs) >= PATH_CAP) {
    errno = ENAMETOOLONG;
    return -1;
  }
  strcpy(g_cwd, path_abs);
  return 0;
}

char* __wrap_getcwd(char* buf, size_t size) {
  const size_t need = strlen(g_cwd) + 1;
  if (!buf) {
    buf = malloc(size > need ? size : need);
    if (!buf) return NULL;
    size = size > need ? size : need;
  }
  if (size < need) {
    errno = ERANGE;
    return NULL;
  }
  memcpy(buf, g_cwd, need);
  return buf;
}

int __real_open(const char*, int, ...);
int __wrap_open(const char* path, int flags, ...) {
  int mode = 0;
  if (flags & O_CREAT) {
    va_list args;
    va_start(args, flags);
    mode = va_arg(args, int);
    va_end(args);
  }
  ABS(path, -1)
  return __real_open(path_abs, flags, mode);
}

int __real_creat(const char*, mode_t);
int __wrap_creat(const char* path, mode_t mode) { ABS(path, -1) return __real_creat(path_abs, mode); }

FILE* __real_fopen(const char*, const char*);
FILE* __wrap_fopen(const char* path, const char* mode) { ABS(path, NULL) return __real_fopen(path_abs, mode); }

FILE* __real_freopen(const char*, const char*, FILE*);
FILE* __wrap_freopen(const char* path, const char* mode, FILE* f) {
  if (!path) return __real_freopen(path, mode, f);
  ABS(path, NULL)
  return __real_freopen(path_abs, mode, f);
}

int __real_stat(const char*, struct stat*);
int __wrap_stat(const char* path, struct stat* st) { ABS(path, -1) return __real_stat(path_abs, st); }

int __real_lstat(const char*, struct stat*);
int __wrap_lstat(const char* path, struct stat* st) { ABS(path, -1) return __real_lstat(path_abs, st); }

int __real_mkdir(const char*, mode_t);
int __wrap_mkdir(const char* path, mode_t mode) { ABS(path, -1) return __real_mkdir(path_abs, mode); }

int __real_rmdir(const char*);
int __wrap_rmdir(const char* path) { ABS(path, -1) return __real_rmdir(path_abs); }

int __real_unlink(const char*);
int __wrap_unlink(const char* path) { ABS(path, -1) return __real_unlink(path_abs); }

int __real_remove(const char*);
int __wrap_remove(const char* path) { ABS(path, -1) return __real_remove(path_abs); }

int __real_rename(const char*, const char*);
int __wrap_rename(const char* from, const char* to) {
  ABS(from, -1)
  ABS(to, -1)
  return __real_rename(from_abs, to_abs);
}

int __real_chmod(const char*, mode_t);
int __wrap_chmod(const char* path, mode_t mode) { ABS(path, -1) return __real_chmod(path_abs, mode); }

int __real_truncate(const char*, off_t);
int __wrap_truncate(const char* path, off_t length) { ABS(path, -1) return __real_truncate(path_abs, length); }

int __real_utimes(const char*, const struct timeval*);
int __wrap_utimes(const char* path, const struct timeval* times) {
  ABS(path, -1)
  return __real_utimes(path_abs, times);
}

char* __real_realpath(const char*, char*);
char* __wrap_realpath(const char* path, char* resolved) {
  ABS(path, NULL)
  return __real_realpath(path_abs, resolved);
}
