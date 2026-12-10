/* rcomp: recomp-companion game-side client. See docs/spec.md section 6 and docs/client.md.
 *
 * Thread-safe. Public calls only touch in-memory state under a mutex; a worker
 * thread performs all network and disk I/O. Strings are UTF-8 and copied. */
#ifndef RCOMP_H
#define RCOMP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RCOMP_ABI_VERSION 1
/* Additive revisions within ABI 1 (new functions only). 1: presence, requests, variants.
   2: breakdown stats, catalogue and server state fetch, ignored counts. 5: actors and flags. 6: game variant.
   7: screenshot UI layer. 8: inventory. 9: album. */
#define RCOMP_ABI_MINOR 9
#define RCOMP_VERSION_STRING "1.0.0"

#if defined(RCOMP_EXPORT_SYMBOLS)
#  if defined(_WIN32)
#    define RCOMP_API __declspec(dllexport)
#  else
#    define RCOMP_API __attribute__((visibility("default")))
#  endif
#else
#  define RCOMP_API
#endif

/* Errors are negative. */
#define RCOMP_OK 0
#define RCOMP_ERR_STATE (-1)       /* not initialised, already initialised, wrong state */
#define RCOMP_ERR_ARG (-2)         /* bad argument or id */
#define RCOMP_ERR_NOMEM (-3)
#define RCOMP_ERR_IO (-4)
#define RCOMP_ERR_LIMIT (-5)       /* too many definitions, buffer too small, image too large */
#define RCOMP_ERR_RATE (-6)        /* screenshot rate limit */
#define RCOMP_ERR_NO_TRANSPORT (-7)

#define RCOMP_SHOT_MANUAL 0
#define RCOMP_SHOT_AUTO 1

#define RCOMP_PAIR_NONE 0
#define RCOMP_PAIR_PENDING 1  /* code/url empty while the server is still being asked */
#define RCOMP_PAIR_PAIRED 2
#define RCOMP_PAIR_EXPIRED 3
#define RCOMP_PAIR_ERROR 4

#define RCOMP_LOG_DEBUG 0
#define RCOMP_LOG_INFO 1
#define RCOMP_LOG_WARN 2
#define RCOMP_LOG_ERROR 3

typedef struct rcomp_transport {
  /* Blocking POST of a JSON body; returns HTTP status (0 on transport error)
     and writes a malloc'd response body the library frees with free_body.
     Called from the worker thread only. */
  int (*post_json)(void* user, const char* url, const char* body, size_t len,
                   char** out_body, size_t* out_len);
  void (*free_body)(void* user, char* body);
  void* user;
} rcomp_transport;

typedef struct rcomp_config {
  uint32_t struct_size;      /* sizeof(rcomp_config) */
  const char* server_url;    /* "https://companion.example.com" */
  const char* game_id;
  const char* game_version;
  const char* platform;      /* "win-amd64", "android-arm64", ... */
  const char* device_name;   /* NULL: hostname */
  const char* data_dir;      /* writable; token + spool live here. NULL: no persistence */
  const rcomp_transport* transport; /* NULL: built-in (WinHTTP / libcurl) */
  void (*log)(void* user, int level, const char* msg); /* any thread; do not call rcomp from it */
  void* log_user;
  int shot_max_dim;          /* 0: 960 */
  int shot_max_bytes;        /* 0: 120 KiB */
  /* ABI minor 4, read only when struct_size covers them. The live location stream
     runs on its own thread and prefers these: post_json_timed gives it a short
     per call timeout (called from the live thread only), abort_live cancels a
     call in flight and may run on any thread. Both receive transport->user.
     Without them the stream uses the transport's post_json. */
  int (*post_json_timed)(void* user, const char* url, const char* body, size_t len,
                         int timeout_ms, char** out_body, size_t* out_len);
  void (*abort_live)(void* user);
} rcomp_config;

RCOMP_API int rcomp_abi_version(void);
RCOMP_API int rcomp_abi_minor(void);
/* The built-in transport (WinHTTP / libcurl), or NULL when none was compiled in.
   Lets a host wrap it, e.g. to use its own HTTPS client for https and this for http. */
RCOMP_API const rcomp_transport* rcomp_builtin_transport(void);
/* The built-in POST with an explicit timeout (ABI minor 4); 0 when no built-in transport exists. */
RCOMP_API int rcomp_builtin_post_timed(const char* url, const char* body, size_t len, int timeout_ms,
                                       char** out_body, size_t* out_len);
RCOMP_API int rcomp_init(const rcomp_config* cfg);
RCOMP_API void rcomp_shutdown(void);   /* flushes one last delta sync (2 s budget) */

/* pairing */
RCOMP_API int rcomp_pair_begin(void);  /* RCOMP_ERR_STATE when already paired */
typedef struct rcomp_pair_info {
  int state;
  char code[16];        /* "XXXX-XXXX" */
  char url[512];
  char user_name[128];  /* when PAIRED */
  int expires_in;       /* seconds left while PENDING */
} rcomp_pair_info;
RCOMP_API int rcomp_pair_get(rcomp_pair_info* out);
RCOMP_API int rcomp_unpair(void);
RCOMP_API int rcomp_is_paired(void);

/* definitions (runtime catalogue). ids match ^[a-z0-9_.:-]{1,64}$ */
RCOMP_API int rcomp_define_category(const char* id, const char* title, int order);
RCOMP_API int rcomp_define_milestone(const char* id, const char* title, const char* desc,
                                     const char* category, int total, int secret, int order);
RCOMP_API int rcomp_define_stat(const char* id, const char* title, const char* unit,
                                const char* category, int order);
RCOMP_API int rcomp_define_achievement(const char* id, const char* title, const char* desc,
                                       int gamerscore, int secret);

/* state */
RCOMP_API int rcomp_set_milestone(const char* id, int done, int progress);
RCOMP_API int rcomp_set_stat_i64(const char* id, int64_t v);
RCOMP_API int rcomp_set_stat_f64(const char* id, double v);
RCOMP_API int rcomp_add_stat_i64(const char* id, int64_t delta);
RCOMP_API int rcomp_set_achievement(const char* id, int unlocked, int64_t unlocked_at); /* 0: now */
/* map_id NULL or "": label-only location (games without maps). */
RCOMP_API int rcomp_set_location(const char* map_id, double x, double y, const char* label);
/* Same, plus a facing in radians: direction (sin h, cos h) in the (x, y) space
   of the location. Must be finite. rcomp_set_location means "no heading". */
RCOMP_API int rcomp_set_location_heading(const char* map_id, double x, double y, double heading, const char* label);
/* Other moving things on the same map (ABI minor 5), in the location's (x, y)
   space; id is unique per actor (max 32 chars), kind e.g. "enemy". Replaces the
   whole list (count 0 means "none here"; never calling it means "not reported"),
   at most 96 are kept, strings are copied. Never
   blocks, no I/O. Streamed with the live location. */
typedef struct {
  const char* id;
  double x, y, heading; /* radians, like rcomp_set_location_heading */
  int has_heading;
  const char* kind;     /* may be NULL */
  const char* label;    /* may be NULL */
} rcomp_actor;
RCOMP_API int rcomp_set_actors(const rcomp_actor* actors, int count);
/* A bitset the PWA reads against the game's markers: bit i (LSB first in each
   byte) is flag first+i. At most 4096 bytes; byte_count 0 clears. Goes with the
   normal sync, only when it changed. ABI minor 5. */
RCOMP_API int rcomp_set_flags(int first, const uint8_t* bits, int byte_count);
/* What the player holds (ABI minor 8). Ids match the pack's equipment entries
   ([a-z0-9_.:-], at most 64 chars). `items`: loose stacks, entries with
   count <= 0 are dropped. `holders`: what each holder wears, in slot order,
   "0" or "" for an empty slot. At most 2048 items, 64 holders, 16 slots each.
   Replaces the whole inventory. Copied under the lock, no I/O, so the host can
   call it every poll: it only syncs when the content changed. */
typedef struct {
  const char* id;
  int64_t count;
} rcomp_item;
typedef struct {
  const char* holder;
  const char* const* slots;
  int slot_count;
} rcomp_holder;
RCOMP_API int rcomp_set_inventory(const rcomp_item* items, int item_count, const rcomp_holder* holders, int holder_count);
/* Tells the server the inventory is unknown (sends null). */
RCOMP_API int rcomp_clear_inventory(void);
/* An in-game album of pictures (ABI minor 9). `key` is the host's stable id for
   a picture ([a-z0-9_.:-], at most 64 chars), `taken_at` Unix seconds or 0, and
   `fields` up to 16 numbers the game reports per picture (ids like keys, no
   repeats, finite, at most 1e12 in size). What a field means, how it is shown
   and what it does to the picture is up to the pack's album page. Entries are in
   display order, at most 64. Replaces the whole album. Values are rounded to
   0.01 before comparing and sending, so a slowly changing value does not sync
   every tick. No I/O, safe to call every poll. */
typedef struct rcomp_album_field {
  const char* id;
  double value;
} rcomp_album_field;
typedef struct rcomp_album_entry {
  const char* key;
  int64_t taken_at;
  const rcomp_album_field* fields;
  int field_count;
} rcomp_album_entry;
RCOMP_API int rcomp_set_album(const rcomp_album_entry* entries, int count);
/* Tells the server the album is unknown (sends null). */
RCOMP_API int rcomp_clear_album(void);
/* 1 when the server has no image for `key` and none is queued, so the host
   only reads and converts pixels when needed. 0 when unpaired. The server's
   sync reply lists keys it lost, which makes this 1 again. */
RCOMP_API int rcomp_album_wants_image(const char* key);
/* Queues the picture of one album entry: RGBA8 (negative stride: bottom-up),
   downscaled to the screenshot size limit and uploaded as a JPEG by the worker,
   spooled to disk so it survives being offline. Any thread, never blocks on the
   network. RCOMP_ERR_STATE when unpaired. */
RCOMP_API int rcomp_submit_album_image_rgba(const char* key, const uint8_t* rgba, int w, int h, int stride);
RCOMP_API int rcomp_set_session_label(const char* label);
/* Which release of the game this is ("pc", "console"): [a-z0-9_-], at most 16
   chars, NULL or "" clears it. The pack's catalogue entries that carry
   `variants` show only for a matching one. Not the same as the screenshot
   capture variants below. ABI minor 6. */
RCOMP_API int rcomp_set_variant(const char* variant);

/* screenshots: capture must happen on the host's render thread, so the host
   polls rcomp_poll_capture_request() each frame and, when it returns 1,
   reads back the frame and hands RGBA8 to rcomp_submit_screenshot_rgba.
   A negative stride means rows are stored bottom-up (first row in memory is
   the bottom row; |stride| is the pitch), as returned by glReadPixels. */
RCOMP_API int rcomp_request_screenshot(int kind, const char* trigger, const char* caption);
RCOMP_API int rcomp_poll_capture_request(int* kind, char* trigger, size_t tlen,
                                         char* caption, size_t clen);
RCOMP_API int rcomp_submit_screenshot_rgba(const uint8_t* rgba, int w, int h, int stride,
                                           int kind, const char* trigger, const char* caption);

/* Variant-aware forms (ABI minor 1). `variant` is a host-defined capture
   flavour matching ^[a-z0-9_-]{1,16}$ (e.g. "full", "no_ui"); NULL or "" for
   none, anything else is RCOMP_ERR_ARG. The plain functions above pass NULL.
   The _ex poll also reports the variant a remote screenshot request asked for
   (variant may be NULL / vlen 0 to ignore it). */
RCOMP_API int rcomp_request_screenshot_ex(int kind, const char* trigger, const char* caption,
                                          const char* variant);
RCOMP_API int rcomp_poll_capture_request_ex(int* kind, char* trigger, size_t tlen,
                                            char* caption, size_t clen, char* variant, size_t vlen);
RCOMP_API int rcomp_submit_screenshot_rgba_ex(const uint8_t* rgba, int w, int h, int stride,
                                              int kind, const char* trigger, const char* caption,
                                              const char* variant);

/* One shot in two layers (ABI minor 7): `rgba` is the game image without the
   UI, `ui_rgba` the UI alone over transparency, straight (not premultiplied)
   alpha, same w and h, with its own stride. It is uploaded as a PNG next to
   the JPEG and shown stacked over it. A NULL ui_rgba behaves like the _ex
   call; a layer that does not fit the UI byte budget is dropped and the shot
   kept. */
RCOMP_API int rcomp_submit_screenshot_layers(const uint8_t* rgba, int stride, const uint8_t* ui_rgba,
                                             int ui_stride, int w, int h, int kind, const char* trigger,
                                             const char* caption, const char* variant);

/* Presence and requests (ABI minor 1).
   The worker pings the server every next_ping_in seconds (30, or 3 while a
   viewer is watching) and receives requests {id, type, params} from the
   PWA. Built in: "state", "location", "screenshot" (params.variant). Others go
   to a host handler, registered per type (<= 32 chars of [a-z0-9_.:-]); NULL
   fn removes it, and a host handler overrides a built-in of the same name. May
   be called before rcomp_init (handlers survive shutdown). Unhandled types are
   answered {"error":"unsupported"}.
   The handler runs on the WORKER thread: it must not block, must not touch
   game state that needs the game thread (answer from a snapshot, or hand the
   work over and call rcomp_respond later from any thread), and must not call
   rcomp_shutdown. request_id and params_json are valid only during the call. */
typedef void (*rcomp_request_fn)(void* user, const char* request_id, const char* type,
                                 const char* params_json);
RCOMP_API int rcomp_set_request_handler(const char* type, rcomp_request_fn fn, void* user);
/* Answers a request; any thread, before the server's 60 s expiry. data_json is
   one JSON value (NULL means null), at most 4000 bytes; a larger or invalid
   value is answered ok:false {"error":"too_large"} and RCOMP_ERR_LIMIT is
   returned (RCOMP_ERR_ARG for invalid JSON, nothing queued). The answer rides
   on the next ping or sync, and an immediate ping is triggered. */
RCOMP_API int rcomp_respond(const char* request_id, int ok, const char* data_json);
/* The host says whether it is in gameplay (1) or in menus/loading (0). Shown
   as presence; defaults to 1 after init. */
RCOMP_API int rcomp_set_playing(int playing);
/* live: a PWA is watching, so pings and syncs run fast. Either pointer may be NULL. */
RCOMP_API int rcomp_get_live(int* live, int* playing);

/* QR helper for the host's pairing UI (nayuki qrcodegen, vendored).
   Writes size*size bytes row-major (1 = dark, no quiet zone) and sets
   *out_size. `modules` must hold max_size*max_size bytes. Returns
   RCOMP_ERR_LIMIT (with *out_size set) when the code needs a larger side. */
RCOMP_API int rcomp_qr_encode(const char* text, uint8_t* modules, int max_size, int* out_size);

/* status for an overlay */
typedef struct rcomp_status {
  int paired;
  int online;
  int64_t last_sync;     /* unix seconds of the last acknowledged sync, 0 if none */
  int pending_shots;
  int auto_left;         /* from the last sync reply, -1 unknown (informational) */
  int manual_left;
  char last_error[128];
} rcomp_status;
RCOMP_API int rcomp_get_status(rcomp_status* out); /* new fields go through rcomp_get_live */

/* Breakdown stats, catalogue and server state (ABI minor 2).
   A stat id is either scalar (rcomp_set_stat_*) or a breakdown; mixing the two
   on one id is RCOMP_ERR_ARG. `key` is "name" or "group/name" (one '/' at most),
   each part matching the id regex; at most 1000 keys per stat (RCOMP_ERR_LIMIT).
   A full sync sends the whole object, a delta only the changed keys. */
RCOMP_API int rcomp_set_stat_breakdown(const char* id, const char* key, double value);
RCOMP_API int rcomp_add_stat_breakdown(const char* id, const char* key, double delta);

/* Asynchronous: the worker POSTs /api/v1/device/catalogue or /state. Both need a
   pairing (RCOMP_ERR_STATE otherwise). The catalogue is also cached in
   data_dir/catalogue.json and loaded at init, and refetched by itself when the
   server's catalogue_version moves away from the one held. */
RCOMP_API int rcomp_fetch_catalogue(void);
RCOMP_API int rcomp_fetch_server_state(void);
/* Copies the last fetched reply (a JSON object). RCOMP_ERR_STATE until one
   arrived; RCOMP_ERR_LIMIT when len is too small, with *needed (may be NULL)
   set to the full length including the NUL so the caller can retry. A NULL buf
   only queries the length. */
RCOMP_API int rcomp_get_catalogue_json(char* buf, size_t len, size_t* needed);
RCOMP_API int rcomp_get_server_state_json(char* buf, size_t len, size_t* needed);
/* Version (16 hex chars) of the catalogue returned by rcomp_get_catalogue_json. */
RCOMP_API int rcomp_get_catalogue_version(char* buf, size_t len);
/* what: 0 catalogue, 1 server state. Called on the WORKER thread after each
   fetch attempt, with no library lock held (the getters are safe to call), and
   must not call rcomp_shutdown. May be set before rcomp_init; NULL clears it. */
typedef void (*rcomp_fetch_fn)(void* user, int what, int ok);
RCOMP_API int rcomp_set_fetch_callback(rcomp_fetch_fn fn, void* user);
/* Counts of milestones, stats and achievements the server dropped from the last
   successful sync because the game's authoritative pack does not list them.
   Any pointer may be NULL. */
RCOMP_API int rcomp_get_ignored(int* milestones, int* stats, int* achievements);

#ifdef __cplusplus
}
#endif
#endif
