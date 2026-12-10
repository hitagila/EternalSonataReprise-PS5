#include <stdlib.h>
#include <string.h>

#include "internal.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb/stb_image_write.h"

void rc_fit_dims(int w, int h, int max_dim, int* ow, int* oh) {
  int longest = w > h ? w : h;
  if (max_dim <= 0 || longest <= max_dim) {
    *ow = w;
    *oh = h;
    return;
  }
  double s = (double)max_dim / (double)longest;
  *ow = (int)(w * s + 0.5);
  *oh = (int)(h * s + 0.5);
  if (*ow < 1) *ow = 1;
  if (*oh < 1) *oh = 1;
  if (*ow > max_dim) *ow = max_dim;
  if (*oh > max_dim) *oh = max_dim;
}

typedef struct {
  int d0, d1;
  float w0, w1;
} span;

/* Source index i covers [i*dst/src, (i+1)*dst/src) in destination units. */
static void make_spans(span* sp, int src, int dst) {
  for (int i = 0; i < src; i++) {
    double t0 = (double)i * dst / src, t1 = (double)(i + 1) * dst / src;
    int d0 = (int)t0;
    if (d0 >= dst) d0 = dst - 1;
    double edge = d0 + 1;
    sp[i].d0 = d0;
    if (t1 <= edge || d0 + 1 >= dst) {
      sp[i].w0 = (float)(t1 - t0);
      sp[i].d1 = -1;
      sp[i].w1 = 0;
    } else {
      sp[i].w0 = (float)(edge - t0);
      sp[i].d1 = d0 + 1;
      sp[i].w1 = (float)(t1 - edge);
    }
  }
}

int rc_downscale(const uint8_t* src, int w, int h, int stride, int bpp, int ow, int oh, uint8_t* out) {
  if (!src || !out || w <= 0 || h <= 0 || ow <= 0 || oh <= 0 || ow > w || oh > h) return RCOMP_ERR_ARG;
  if (bpp != 3 && bpp != 4) return RCOMP_ERR_ARG;
  size_t pitch = (size_t)(stride < 0 ? -(long long)stride : stride);
  if (pitch < (size_t)w * (size_t)bpp) return RCOMP_ERR_ARG;

  span* xs = (span*)malloc((size_t)w * sizeof(span));
  span* ys = (span*)malloc((size_t)h * sizeof(span));
  float* acc = (float*)calloc((size_t)ow * (size_t)oh * 3, sizeof(float));
  float* row = (float*)malloc((size_t)ow * 3 * sizeof(float));
  if (!xs || !ys || !acc || !row) {
    free(xs);
    free(ys);
    free(acc);
    free(row);
    return RCOMP_ERR_NOMEM;
  }
  make_spans(xs, w, ow);
  make_spans(ys, h, oh);

  for (int y = 0; y < h; y++) {
    const uint8_t* r = src + (stride >= 0 ? (size_t)y * pitch : (size_t)(h - 1 - y) * pitch);
    memset(row, 0, (size_t)ow * 3 * sizeof(float));
    for (int x = 0; x < w; x++) {
      const uint8_t* px = r + (size_t)x * (size_t)bpp;
      const span* s = &xs[x];
      float* d = row + s->d0 * 3;
      d[0] += px[0] * s->w0;
      d[1] += px[1] * s->w0;
      d[2] += px[2] * s->w0;
      if (s->d1 >= 0) {
        d = row + s->d1 * 3;
        d[0] += px[0] * s->w1;
        d[1] += px[1] * s->w1;
        d[2] += px[2] * s->w1;
      }
    }
    const span* s = &ys[y];
    float* a = acc + (size_t)s->d0 * (size_t)ow * 3;
    for (int i = 0; i < ow * 3; i++) a[i] += row[i] * s->w0;
    if (s->d1 >= 0) {
      a = acc + (size_t)s->d1 * (size_t)ow * 3;
      for (int i = 0; i < ow * 3; i++) a[i] += row[i] * s->w1;
    }
  }
  for (size_t i = 0; i < (size_t)ow * (size_t)oh * 3; i++) {
    float v = acc[i] + 0.5f;
    out[i] = v >= 255.f ? 255 : (v <= 0.f ? 0 : (uint8_t)v);
  }
  free(xs);
  free(ys);
  free(acc);
  free(row);
  return RCOMP_OK;
}

int rc_downscale_rgba(const uint8_t* src, int w, int h, int stride, int ow, int oh, uint8_t* out) {
  if (!src || !out || w <= 0 || h <= 0 || ow <= 0 || oh <= 0 || ow > w || oh > h) return RCOMP_ERR_ARG;
  size_t pitch = (size_t)(stride < 0 ? -(long long)stride : stride);
  if (pitch < (size_t)w * 4) return RCOMP_ERR_ARG;

  span* xs = (span*)malloc((size_t)w * sizeof(span));
  span* ys = (span*)malloc((size_t)h * sizeof(span));
  float* acc = (float*)calloc((size_t)ow * (size_t)oh * 4, sizeof(float));
  float* row = (float*)malloc((size_t)ow * 4 * sizeof(float));
  if (!xs || !ys || !acc || !row) {
    free(xs);
    free(ys);
    free(acc);
    free(row);
    return RCOMP_ERR_NOMEM;
  }
  make_spans(xs, w, ow);
  make_spans(ys, h, oh);

  for (int y = 0; y < h; y++) {
    const uint8_t* r = src + (stride >= 0 ? (size_t)y * pitch : (size_t)(h - 1 - y) * pitch);
    memset(row, 0, (size_t)ow * 4 * sizeof(float));
    for (int x = 0; x < w; x++) {
      const uint8_t* px = r + (size_t)x * 4;
      const float a = px[3];
      const span* s = &xs[x];
      for (int k = 0; k < 2; k++) {
        int d = k ? s->d1 : s->d0;
        float wt = k ? s->w1 : s->w0;
        if (d < 0) continue;
        float* o = row + d * 4;
        o[0] += px[0] * a * wt;
        o[1] += px[1] * a * wt;
        o[2] += px[2] * a * wt;
        o[3] += a * wt;
      }
    }
    const span* s = &ys[y];
    float* a = acc + (size_t)s->d0 * (size_t)ow * 4;
    for (int i = 0; i < ow * 4; i++) a[i] += row[i] * s->w0;
    if (s->d1 >= 0) {
      a = acc + (size_t)s->d1 * (size_t)ow * 4;
      for (int i = 0; i < ow * 4; i++) a[i] += row[i] * s->w1;
    }
  }
  for (size_t i = 0; i < (size_t)ow * (size_t)oh; i++) {
    const float* p = acc + i * 4;
    uint8_t* o = out + i * 4;
    float alpha = p[3];
    if (alpha <= 0.f) {
      memset(o, 0, 4);
      continue;
    }
    for (int c = 0; c < 3; c++) {
      float v = p[c] / alpha + 0.5f;
      o[c] = v >= 255.f ? 255 : (v <= 0.f ? 0 : (uint8_t)v);
    }
    float v = alpha + 0.5f;
    o[3] = v >= 255.f ? 255 : (uint8_t)v;
  }
  free(xs);
  free(ys);
  free(acc);
  free(row);
  return RCOMP_OK;
}

static void jpg_sink(void* ctx, void* data, int size) { rc_buf_append((rc_buf*)ctx, data, (size_t)size); }

int rc_png_encode(const uint8_t* rgba, int w, int h, uint8_t** png, size_t* png_len) {
  rc_buf b;
  if (!rgba || w <= 0 || h <= 0 || !png || !png_len) return RCOMP_ERR_ARG;
  rc_buf_init(&b);
  if (!stbi_write_png_to_func(jpg_sink, &b, w, h, 4, rgba, w * 4) || b.oom) {
    rc_buf_free(&b);
    return RCOMP_ERR_NOMEM;
  }
  *png = (uint8_t*)b.p;
  *png_len = b.len;
  return RCOMP_OK;
}

int rc_jpeg_fit(const uint8_t* rgb, int w, int h, int max_bytes, uint8_t** jpg, size_t* jpg_len, int* ow, int* oh) {
  uint8_t* cur = NULL; /* owned halved copy, NULL while using rgb */
  const uint8_t* img = rgb;
  int cw = w, ch = h, rc = RCOMP_ERR_LIMIT;
  if (!rgb || w <= 0 || h <= 0 || max_bytes <= 0) return RCOMP_ERR_ARG;
  for (int pass = 0; pass < 4; pass++) {
    for (int q = 72; q >= 40; q -= 8) {
      rc_buf b;
      rc_buf_init(&b);
      if (!stbi_write_jpg_to_func(jpg_sink, &b, cw, ch, 3, img, q) || b.oom) {
        rc_buf_free(&b);
        rc = RCOMP_ERR_NOMEM;
        goto done;
      }
      if (b.len <= (size_t)max_bytes) {
        *jpg = (uint8_t*)b.p;
        *jpg_len = b.len;
        if (ow) *ow = cw;
        if (oh) *oh = ch;
        rc = RCOMP_OK;
        goto done;
      }
      rc_buf_free(&b);
    }
    int nw = (cw + 1) / 2, nh = (ch + 1) / 2;
    if (nw < 16 || nh < 16) break;
    uint8_t* next = (uint8_t*)malloc((size_t)nw * (size_t)nh * 3);
    if (!next) {
      rc = RCOMP_ERR_NOMEM;
      goto done;
    }
    if (rc_downscale(img, cw, ch, cw * 3, 3, nw, nh, next) != RCOMP_OK) {
      free(next);
      goto done;
    }
    free(cur);
    cur = next;
    img = next;
    cw = nw;
    ch = nh;
  }
done:
  free(cur);
  return rc;
}
