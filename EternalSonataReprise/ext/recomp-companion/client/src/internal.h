/* Internal declarations shared by the library sources and the tests. */
#ifndef RCOMP_INTERNAL_H
#define RCOMP_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "rcomp/rcomp.h"

/* ---- growable buffer + JSON emitter ---- */
typedef struct rc_buf {
  char* p;
  size_t len, cap;
  int oom;
} rc_buf;

void rc_buf_init(rc_buf* b);
void rc_buf_free(rc_buf* b);
void rc_buf_append(rc_buf* b, const void* data, size_t n);
void rc_buf_puts(rc_buf* b, const char* s);
void rc_buf_putc(rc_buf* b, char c);
void rc_buf_printf(rc_buf* b, const char* fmt, ...);
/* Quoted, escaped; invalid UTF-8 bytes become '?'. NULL emits "". */
void rc_buf_json_str(rc_buf* b, const char* s);
void rc_buf_json_i64(rc_buf* b, int64_t v);
void rc_buf_json_f64(rc_buf* b, double v);
/* NUL-terminated view (never NULL). */
const char* rc_buf_cstr(rc_buf* b);

/* ---- JSON parser (tolerant, DOM) ---- */
typedef enum { RJ_NULL, RJ_BOOL, RJ_NUM, RJ_STR, RJ_ARR, RJ_OBJ } rj_type;
typedef struct rj {
  rj_type t;
  int b;
  int is_int;
  int64_t i;
  double num;
  char* s;
  char* key;      /* set when this node is an object member */
  struct rj* kids;
  size_t n;
} rj;

rj* rj_parse(const char* text, size_t len); /* NULL on error */
void rj_free(rj* v);
/* Compact JSON text of a parsed node. */
void rj_dump(const rj* v, rc_buf* b);
const rj* rj_get(const rj* obj, const char* key);
const char* rj_str(const rj* obj, const char* key, const char* dflt);
int64_t rj_int(const rj* obj, const char* key, int64_t dflt);
double rj_num(const rj* obj, const char* key, double dflt);
int rj_bool(const rj* obj, const char* key, int dflt);

/* ---- base64 (standard alphabet, padded) ---- */
size_t rc_b64_encoded_len(size_t n);
size_t rc_b64_encode(const uint8_t* in, size_t n, char* out); /* no NUL written */
/* Returns decoded length or (size_t)-1 on malformed input. */
size_t rc_b64_decode(const char* in, size_t n, uint8_t* out);

/* ---- platform ---- */
void rc_sleep_ms(int ms);
int64_t rc_mono_ms(void);
int64_t rc_unix_time(void);
/* Minutes east of UTC right now, DST included; 0 when unknown. */
int rc_tz_offset_min(void);
int rc_random(void* buf, size_t n);
void rc_hostname(char* out, size_t n);
int rc_mkdir_p(const char* path);
int rc_file_write_atomic(const char* path, const void* data, size_t len);
int rc_file_read(const char* path, uint8_t** data, size_t* len); /* free(*data) */
int rc_file_remove(const char* path);
/* Calls cb for each regular file name (not path) in dir. */
int rc_dir_foreach(const char* dir, void (*cb)(void* user, const char* name), void* user);

/* ---- images ---- */
void rc_fit_dims(int w, int h, int max_dim, int* ow, int* oh);
/* RGBA8 or RGB8 (bpp 4 or 3) to RGB8, top-down. Negative stride: bottom-up.
   The output size comes from rc_fit_dims or any size <= the source. */
int rc_downscale(const uint8_t* src, int w, int h, int stride, int bpp,
                 int ow, int oh, uint8_t* out_rgb);
/* Quality ladder 72..40 step 8, then halve the size, until <= max_bytes.
   *jpg is malloc'd. */
int rc_jpeg_fit(const uint8_t* rgb, int w, int h, int max_bytes,
                uint8_t** jpg, size_t* jpg_len, int* ow, int* oh);
/* Straight alpha RGBA8 to RGBA8 at ow x oh (<= the source), weighting colour
   by coverage so transparent pixels do not darken the edges. */
int rc_downscale_rgba(const uint8_t* src, int w, int h, int stride, int ow, int oh, uint8_t* out);
/* RGBA8 to PNG, alpha kept. *png is malloc'd. */
int rc_png_encode(const uint8_t* rgba, int w, int h, uint8_t** png, size_t* png_len);

/* ---- spool ---- */
typedef struct rc_shot {
  int kind;
  char trigger[256];
  char caption[256];
  char variant[20];
  int64_t taken_at;
  int w, h;
  uint8_t* jpg;
  size_t jpg_len;
  uint8_t* ui_png; /* optional UI layer, same size as the JPEG */
  size_t ui_png_len;
} rc_shot;
#define RC_SPOOL_MAX 4
/* path_out receives the written file path. */
int rc_spool_write(const char* dir, const rc_shot* s, unsigned seq, char* path_out, size_t path_cap);
/* Loads up to RC_SPOOL_MAX files oldest first; extras and unreadable files are
   deleted. Returns the count. Caller frees jpg and ui_png of each. */
int rc_spool_load(const char* dir, rc_shot* shots, char paths[][400]);

/* ---- built-in transport ---- */
const rcomp_transport* rc_builtin_transport(void); /* NULL when none compiled in */
void rc_builtin_set_timeout_ms(int ms);
int rc_builtin_timeout_ms(void);
int rc_builtin_post(void* user, const char* url, const char* body, size_t len,
                    char** out_body, size_t* out_len);
/* Same with an explicit total timeout; safe to call from several threads. */
int rc_builtin_post_ms(const char* url, const char* body, size_t len, int timeout_ms,
                       char** out_body, size_t* out_len);
void rc_builtin_free(void* user, char* body);

/* ---- core hooks for tests ---- */
/* Builds a sync request body from the live state exactly like the worker and
   marks it acknowledged. Requires rcomp_init. */
int rc__build_sync(int full, rc_buf* out);

#endif
