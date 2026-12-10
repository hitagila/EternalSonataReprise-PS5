#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* File layout: one JSON header line, then the raw JPEG, then the UI layer PNG
   when the header has "ui" (its length in bytes). */

int rc_spool_write(const char* dir, const rc_shot* s, unsigned seq, char* path_out, size_t path_cap) {
  rc_buf b;
  char path[400];
  int rc;
  rc_buf_init(&b);
  rc_buf_puts(&b, "{\"kind\":");
  rc_buf_json_i64(&b, s->kind);
  rc_buf_puts(&b, ",\"trigger\":");
  rc_buf_json_str(&b, s->trigger);
  rc_buf_puts(&b, ",\"caption\":");
  rc_buf_json_str(&b, s->caption);
  rc_buf_puts(&b, ",\"variant\":");
  rc_buf_json_str(&b, s->variant);
  rc_buf_puts(&b, ",\"taken_at\":");
  rc_buf_json_i64(&b, s->taken_at);
  rc_buf_printf(&b, ",\"w\":%d,\"h\":%d", s->w, s->h);
  if (s->ui_png && s->ui_png_len) rc_buf_printf(&b, ",\"ui\":%zu", s->ui_png_len);
  rc_buf_puts(&b, "}\n");
  rc_buf_append(&b, s->jpg, s->jpg_len);
  if (s->ui_png && s->ui_png_len) rc_buf_append(&b, s->ui_png, s->ui_png_len);
  snprintf(path, sizeof(path), "%s/%012" PRId64 "_%04u.shot", dir, s->taken_at, seq % 10000);
  rc = b.oom ? -1 : rc_file_write_atomic(path, b.p, b.len);
  rc_buf_free(&b);
  if (rc == 0 && path_out) snprintf(path_out, path_cap, "%s", path);
  return rc;
}

typedef struct {
  char names[32][128];
  int n;
} namelist;

static void collect(void* user, const char* name) {
  namelist* l = (namelist*)user;
  size_t n = strlen(name);
  if (l->n < 32 && n > 5 && n < 127 && strcmp(name + n - 5, ".shot") == 0) strcpy(l->names[l->n++], name);
}

static int cmp_names(const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); }

static int load_one(const char* path, rc_shot* s) {
  uint8_t* data = NULL;
  size_t len = 0;
  const uint8_t* nl;
  rj* h;
  int64_t ui_len;
  size_t body;
  if (rc_file_read(path, &data, &len) != 0) return -1;
  nl = (const uint8_t*)memchr(data, '\n', len);
  if (!nl) goto bad;
  h = rj_parse((const char*)data, (size_t)(nl - data));
  if (!h) goto bad;
  memset(s, 0, sizeof(*s));
  s->kind = (int)rj_int(h, "kind", 0);
  snprintf(s->trigger, sizeof(s->trigger), "%s", rj_str(h, "trigger", ""));
  snprintf(s->caption, sizeof(s->caption), "%s", rj_str(h, "caption", ""));
  snprintf(s->variant, sizeof(s->variant), "%s", rj_str(h, "variant", ""));
  s->taken_at = rj_int(h, "taken_at", 0);
  s->w = (int)rj_int(h, "w", 0);
  s->h = (int)rj_int(h, "h", 0);
  ui_len = rj_int(h, "ui", 0);
  rj_free(h);
  body = len - (size_t)(nl + 1 - data);
  if (ui_len < 0 || (uint64_t)ui_len >= body) goto bad;
  s->jpg_len = body - (size_t)ui_len;
  s->jpg = (uint8_t*)malloc(s->jpg_len ? s->jpg_len : 1);
  if (!s->jpg || s->jpg_len < 4) {
    free(s->jpg);
    goto bad;
  }
  memcpy(s->jpg, nl + 1, s->jpg_len);
  if (ui_len > 0) {
    s->ui_png_len = (size_t)ui_len;
    s->ui_png = (uint8_t*)malloc(s->ui_png_len);
    if (!s->ui_png) {
      free(s->jpg);
      goto bad;
    }
    memcpy(s->ui_png, nl + 1 + s->jpg_len, s->ui_png_len);
  }
  free(data);
  return 0;
bad:
  free(data);
  return -1;
}

int rc_spool_load(const char* dir, rc_shot* shots, char paths[][400]) {
  namelist* l = (namelist*)calloc(1, sizeof(*l));
  int count = 0;
  if (!l) return 0;
  if (rc_dir_foreach(dir, collect, l) != 0) {
    free(l);
    return 0;
  }
  qsort(l->names, (size_t)l->n, sizeof(l->names[0]), cmp_names);
  /* Keep the newest RC_SPOOL_MAX, drop older ones. */
  for (int i = 0; i < l->n; i++) {
    char path[400];
    snprintf(path, sizeof(path), "%s/%s", dir, l->names[i]);
    if (l->n - i > RC_SPOOL_MAX) {
      rc_file_remove(path);
      continue;
    }
    if (load_one(path, &shots[count]) == 0) {
      snprintf(paths[count], 400, "%s", path);
      count++;
    } else {
      rc_file_remove(path);
    }
  }
  free(l);
  return count;
}
