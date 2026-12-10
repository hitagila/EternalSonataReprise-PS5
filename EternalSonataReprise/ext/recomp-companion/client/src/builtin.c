#include "internal.h"

static volatile int g_timeout_ms = 15000;

void rc_builtin_set_timeout_ms(int ms) { g_timeout_ms = ms; }
int rc_builtin_timeout_ms(void) { return g_timeout_ms; }

int rc_builtin_post(void* user, const char* url, const char* body, size_t len, char** out_body, size_t* out_len) {
  (void)user;
  return rc_builtin_post_ms(url, body, len, g_timeout_ms, out_body, out_len);
}

#if defined(RCOMP_HAVE_CURL) || defined(RCOMP_HAVE_WINHTTP)
static const rcomp_transport g_builtin = {rc_builtin_post, rc_builtin_free, NULL};
const rcomp_transport* rc_builtin_transport(void) { return &g_builtin; }
#else
const rcomp_transport* rc_builtin_transport(void) { return NULL; }
int rc_builtin_post_ms(const char* url, const char* body, size_t len, int timeout_ms, char** out_body, size_t* out_len) {
  (void)url; (void)body; (void)len; (void)timeout_ms; (void)out_body; (void)out_len;
  return 0;
}
void rc_builtin_free(void* user, char* body) { (void)user; (void)body; }
#endif
