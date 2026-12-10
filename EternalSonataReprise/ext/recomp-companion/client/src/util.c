#include <ctype.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* ---- buffer ---- */

void rc_buf_init(rc_buf* b) { memset(b, 0, sizeof(*b)); }

void rc_buf_free(rc_buf* b) {
  free(b->p);
  memset(b, 0, sizeof(*b));
}

static int buf_reserve(rc_buf* b, size_t extra) {
  size_t need = b->len + extra + 1;
  if (b->oom) return 0;
  if (need <= b->cap) return 1;
  size_t cap = b->cap ? b->cap : 256;
  while (cap < need) cap *= 2;
  char* np = (char*)realloc(b->p, cap);
  if (!np) {
    b->oom = 1;
    return 0;
  }
  b->p = np;
  b->cap = cap;
  return 1;
}

void rc_buf_append(rc_buf* b, const void* data, size_t n) {
  if (!n || !buf_reserve(b, n)) return;
  memcpy(b->p + b->len, data, n);
  b->len += n;
  b->p[b->len] = 0;
}

void rc_buf_puts(rc_buf* b, const char* s) { rc_buf_append(b, s, strlen(s)); }
void rc_buf_putc(rc_buf* b, char c) { rc_buf_append(b, &c, 1); }

void rc_buf_printf(rc_buf* b, const char* fmt, ...) {
  char tmp[128];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  if (n > 0 && (size_t)n < sizeof(tmp)) rc_buf_append(b, tmp, (size_t)n);
}

const char* rc_buf_cstr(rc_buf* b) {
  if (!b->p && buf_reserve(b, 0)) b->p[0] = 0;
  return b->p ? b->p : "";
}

/* Length of the valid UTF-8 sequence at s, or 0. */
static int utf8_seq(const unsigned char* s) {
  if (s[0] < 0x80) return 1;
  if (s[0] >= 0xC2 && s[0] <= 0xDF) return (s[1] & 0xC0) == 0x80 ? 2 : 0;
  if (s[0] >= 0xE0 && s[0] <= 0xEF) {
    if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80) return 0;
    if (s[0] == 0xE0 && s[1] < 0xA0) return 0;
    if (s[0] == 0xED && s[1] >= 0xA0) return 0;
    return 3;
  }
  if (s[0] >= 0xF0 && s[0] <= 0xF4) {
    if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80 || (s[3] & 0xC0) != 0x80) return 0;
    if (s[0] == 0xF0 && s[1] < 0x90) return 0;
    if (s[0] == 0xF4 && s[1] >= 0x90) return 0;
    return 4;
  }
  return 0;
}

void rc_buf_json_str(rc_buf* b, const char* s) {
  static const char hex[] = "0123456789abcdef";
  rc_buf_putc(b, '"');
  if (s) {
    const unsigned char* p = (const unsigned char*)s;
    while (*p) {
      unsigned char c = *p;
      if (c == '"' || c == '\\') {
        char e[2] = {'\\', (char)c};
        rc_buf_append(b, e, 2);
        p++;
      } else if (c < 0x20) {
        switch (c) {
          case '\n': rc_buf_puts(b, "\\n"); break;
          case '\r': rc_buf_puts(b, "\\r"); break;
          case '\t': rc_buf_puts(b, "\\t"); break;
          default: {
            char e[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            rc_buf_append(b, e, 6);
          }
        }
        p++;
      } else if (c < 0x80) {
        rc_buf_putc(b, (char)c);
        p++;
      } else {
        int n = utf8_seq(p);
        if (n) {
          rc_buf_append(b, p, (size_t)n);
          p += n;
        } else {
          rc_buf_putc(b, '?');
          p++;
        }
      }
    }
  }
  rc_buf_putc(b, '"');
}

void rc_buf_json_i64(rc_buf* b, int64_t v) { rc_buf_printf(b, "%" PRId64, v); }

void rc_buf_json_f64(rc_buf* b, double v) {
  char tmp[40];
  if (!(v == v) || v > 1.7e308 || v < -1.7e308) {
    rc_buf_putc(b, '0');
    return;
  }
  snprintf(tmp, sizeof(tmp), "%.15g", v);
  if (strtod(tmp, NULL) != v) snprintf(tmp, sizeof(tmp), "%.17g", v);
  for (char* c = tmp; *c; c++)
    if (*c == ',') *c = '.'; /* locale decimal separator */
  rc_buf_puts(b, tmp);
}

/* ---- JSON parser ---- */

typedef struct {
  const char* p;
  const char* end;
  int depth;
} jp;

static int parse_value(jp* j, rj* out);

static void skip_ws(jp* j) {
  while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}

static void put_utf8(rc_buf* b, uint32_t cp) {
  char o[4];
  if (cp < 0x80) {
    o[0] = (char)cp;
    rc_buf_append(b, o, 1);
  } else if (cp < 0x800) {
    o[0] = (char)(0xC0 | (cp >> 6));
    o[1] = (char)(0x80 | (cp & 63));
    rc_buf_append(b, o, 2);
  } else if (cp < 0x10000) {
    o[0] = (char)(0xE0 | (cp >> 12));
    o[1] = (char)(0x80 | ((cp >> 6) & 63));
    o[2] = (char)(0x80 | (cp & 63));
    rc_buf_append(b, o, 3);
  } else {
    o[0] = (char)(0xF0 | (cp >> 18));
    o[1] = (char)(0x80 | ((cp >> 12) & 63));
    o[2] = (char)(0x80 | ((cp >> 6) & 63));
    o[3] = (char)(0x80 | (cp & 63));
    rc_buf_append(b, o, 4);
  }
}

static int hex4(const char* p, uint32_t* v) {
  uint32_t r = 0;
  for (int i = 0; i < 4; i++) {
    char c = p[i];
    r <<= 4;
    if (c >= '0' && c <= '9') r |= (uint32_t)(c - '0');
    else if (c >= 'a' && c <= 'f') r |= (uint32_t)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') r |= (uint32_t)(c - 'A' + 10);
    else return 0;
  }
  *v = r;
  return 1;
}

static char* parse_string(jp* j) {
  rc_buf b;
  rc_buf_init(&b);
  j->p++; /* opening quote */
  while (j->p < j->end && *j->p != '"') {
    unsigned char c = (unsigned char)*j->p;
    if (c == '\\') {
      j->p++;
      if (j->p >= j->end) goto fail;
      switch (*j->p) {
        case 'n': rc_buf_putc(&b, '\n'); break;
        case 't': rc_buf_putc(&b, '\t'); break;
        case 'r': rc_buf_putc(&b, '\r'); break;
        case 'b': rc_buf_putc(&b, '\b'); break;
        case 'f': rc_buf_putc(&b, '\f'); break;
        case '/': case '\\': case '"': rc_buf_putc(&b, *j->p); break;
        case 'u': {
          uint32_t cp, lo;
          if (j->end - j->p < 5 || !hex4(j->p + 1, &cp)) goto fail;
          j->p += 4;
          if (cp >= 0xD800 && cp <= 0xDBFF && j->end - j->p >= 7 && j->p[1] == '\\' &&
              j->p[2] == 'u' && hex4(j->p + 3, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            j->p += 6;
          } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
          }
          put_utf8(&b, cp);
          break;
        }
        default: goto fail;
      }
      j->p++;
    } else {
      rc_buf_putc(&b, (char)c);
      j->p++;
    }
  }
  if (j->p >= j->end || b.oom) goto fail;
  j->p++; /* closing quote */
  rc_buf_cstr(&b); /* allocate even when empty */
  if (!b.p) goto fail;
  return b.p;
fail:
  rc_buf_free(&b);
  return NULL;
}

static int parse_number(jp* j, rj* out) {
  const char* p = j->p;
  int neg = 0, digits = 0, frac = 0;
  double v = 0;
  uint64_t iv = 0;
  int overflow = 0;
  if (p < j->end && *p == '-') {
    neg = 1;
    p++;
  }
  while (p < j->end && *p >= '0' && *p <= '9') {
    int d = *p - '0';
    v = v * 10 + d;
    if (iv > (UINT64_MAX - (uint64_t)d) / 10) overflow = 1;
    else iv = iv * 10 + (uint64_t)d;
    digits++;
    p++;
  }
  if (!digits) return 0;
  if (p < j->end && *p == '.') {
    double scale = 0.1;
    frac = 1;
    p++;
    while (p < j->end && *p >= '0' && *p <= '9') {
      v += (*p - '0') * scale;
      scale /= 10;
      p++;
    }
  }
  if (p < j->end && (*p == 'e' || *p == 'E')) {
    int eneg = 0, e = 0;
    frac = 1;
    p++;
    if (p < j->end && (*p == '+' || *p == '-')) eneg = *p++ == '-';
    while (p < j->end && *p >= '0' && *p <= '9') {
      if (e < 400) e = e * 10 + (*p - '0');
      p++;
    }
    while (e-- > 0) v = eneg ? v / 10 : v * 10;
  }
  out->t = RJ_NUM;
  out->num = neg ? -v : v;
  if (!frac && !overflow && iv <= (uint64_t)INT64_MAX) {
    out->is_int = 1;
    out->i = neg ? -(int64_t)iv : (int64_t)iv;
  } else {
    out->i = (int64_t)out->num;
  }
  j->p = p;
  return 1;
}

static int kids_push(rj* parent, rj** slot) {
  rj* nk = (rj*)realloc(parent->kids, (parent->n + 1) * sizeof(rj));
  if (!nk) return 0;
  parent->kids = nk;
  memset(&nk[parent->n], 0, sizeof(rj));
  *slot = &nk[parent->n++];
  return 1;
}

static int match(jp* j, const char* lit) {
  size_t n = strlen(lit);
  if ((size_t)(j->end - j->p) < n || memcmp(j->p, lit, n) != 0) return 0;
  j->p += n;
  return 1;
}

static int parse_value(jp* j, rj* out) {
  skip_ws(j);
  if (j->p >= j->end || j->depth > 32) return 0;
  char c = *j->p;
  if (c == '{' || c == '[') {
    int obj = c == '{';
    out->t = obj ? RJ_OBJ : RJ_ARR;
    j->p++;
    j->depth++;
    skip_ws(j);
    if (j->p < j->end && *j->p == (obj ? '}' : ']')) {
      j->p++;
      j->depth--;
      return 1;
    }
    for (;;) {
      rj* kid;
      char* key = NULL;
      skip_ws(j);
      if (obj) {
        if (j->p >= j->end || *j->p != '"' || !(key = parse_string(j))) return 0;
        skip_ws(j);
        if (j->p >= j->end || *j->p++ != ':') {
          free(key);
          return 0;
        }
      }
      if (!kids_push(out, &kid)) {
        free(key);
        return 0;
      }
      kid->key = key;
      if (!parse_value(j, kid)) return 0;
      skip_ws(j);
      if (j->p >= j->end) return 0;
      if (*j->p == ',') {
        j->p++;
        continue;
      }
      if (*j->p == (obj ? '}' : ']')) {
        j->p++;
        j->depth--;
        return 1;
      }
      return 0;
    }
  }
  if (c == '"') {
    out->s = parse_string(j);
    out->t = RJ_STR;
    return out->s != NULL;
  }
  if (match(j, "true")) {
    out->t = RJ_BOOL;
    out->b = 1;
    return 1;
  }
  if (match(j, "false")) {
    out->t = RJ_BOOL;
    return 1;
  }
  if (match(j, "null")) {
    out->t = RJ_NULL;
    return 1;
  }
  return parse_number(j, out);
}

static void free_members(rj* v) {
  free(v->s);
  free(v->key);
  for (size_t i = 0; i < v->n; i++) free_members(&v->kids[i]);
  free(v->kids);
}

void rj_free(rj* v) {
  if (!v) return;
  free_members(v);
  free(v);
}

rj* rj_parse(const char* text, size_t len) {
  if (!text) return NULL;
  rj* root = (rj*)calloc(1, sizeof(rj));
  if (!root) return NULL;
  jp j = {text, text + len, 0};
  if (!parse_value(&j, root)) {
    rj_free(root);
    return NULL;
  }
  skip_ws(&j);
  if (j.p != j.end) { /* tolerate trailing NULs only */
    while (j.p < j.end && *j.p == 0) j.p++;
    if (j.p != j.end) {
      rj_free(root);
      return NULL;
    }
  }
  return root;
}

void rj_dump(const rj* v, rc_buf* b) {
  switch (v ? v->t : RJ_NULL) {
    case RJ_BOOL: rc_buf_puts(b, v->b ? "true" : "false"); break;
    case RJ_NUM:
      if (v->is_int) rc_buf_json_i64(b, v->i);
      else rc_buf_json_f64(b, v->num);
      break;
    case RJ_STR: rc_buf_json_str(b, v->s); break;
    case RJ_ARR:
    case RJ_OBJ:
      rc_buf_putc(b, v->t == RJ_ARR ? '[' : '{');
      for (size_t i = 0; i < v->n; i++) {
        if (i) rc_buf_putc(b, ',');
        if (v->t == RJ_OBJ) {
          rc_buf_json_str(b, v->kids[i].key);
          rc_buf_putc(b, ':');
        }
        rj_dump(&v->kids[i], b);
      }
      rc_buf_putc(b, v->t == RJ_ARR ? ']' : '}');
      break;
    default: rc_buf_puts(b, "null"); break;
  }
}

const rj* rj_get(const rj* obj, const char* key) {
  if (!obj || obj->t != RJ_OBJ) return NULL;
  for (size_t i = 0; i < obj->n; i++)
    if (obj->kids[i].key && strcmp(obj->kids[i].key, key) == 0) return &obj->kids[i];
  return NULL;
}

const char* rj_str(const rj* obj, const char* key, const char* dflt) {
  const rj* v = rj_get(obj, key);
  return v && v->t == RJ_STR ? v->s : dflt;
}

int64_t rj_int(const rj* obj, const char* key, int64_t dflt) {
  const rj* v = rj_get(obj, key);
  return v && v->t == RJ_NUM ? v->i : dflt;
}

double rj_num(const rj* obj, const char* key, double dflt) {
  const rj* v = rj_get(obj, key);
  return v && v->t == RJ_NUM ? v->num : dflt;
}

int rj_bool(const rj* obj, const char* key, int dflt) {
  const rj* v = rj_get(obj, key);
  if (!v) return dflt;
  if (v->t == RJ_BOOL) return v->b;
  if (v->t == RJ_NUM) return v->num != 0;
  return dflt;
}

/* ---- base64 ---- */

static const char b64chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t rc_b64_encoded_len(size_t n) { return (n + 2) / 3 * 4; }

size_t rc_b64_encode(const uint8_t* in, size_t n, char* out) {
  char* o = out;
  size_t i = 0;
  for (; i + 2 < n; i += 3) {
    uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8 | in[i + 2];
    *o++ = b64chars[v >> 18];
    *o++ = b64chars[(v >> 12) & 63];
    *o++ = b64chars[(v >> 6) & 63];
    *o++ = b64chars[v & 63];
  }
  if (i < n) {
    uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0);
    *o++ = b64chars[v >> 18];
    *o++ = b64chars[(v >> 12) & 63];
    *o++ = i + 1 < n ? b64chars[(v >> 6) & 63] : '=';
    *o++ = '=';
  }
  return (size_t)(o - out);
}

size_t rc_b64_decode(const char* in, size_t n, uint8_t* out) {
  uint32_t acc = 0;
  int bits = 0;
  size_t o = 0, pad = 0;
  if (n % 4) return (size_t)-1;
  for (size_t i = 0; i < n; i++) {
    char c = in[i];
    const char* q;
    if (c == '=') {
      if (++pad > 2) return (size_t)-1;
      continue;
    }
    if (pad) return (size_t)-1;
    q = c ? strchr(b64chars, c) : NULL;
    if (!q) return (size_t)-1;
    acc = acc << 6 | (uint32_t)(q - b64chars);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out[o++] = (uint8_t)(acc >> bits);
    }
  }
  return o;
}
