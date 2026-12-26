// The host of the web build. JavaScript has no functions that C could call by address, so what the page does is
// imported by name from the module "sotto". Built only for wasm.
#include "sotto_in.h"
#if defined(__wasm__)
#define PAGE(name) __attribute__((import_module("sotto"), import_name(#name)))
PAGE(wake) void page_wake(void);
PAGE(http) void page_http(uint64_t id, const char *method, const char *url, const char *const *headers, const void *body, size_t body_size, int32_t background);
PAGE(http_cancel) void page_http_cancel(uint64_t id);
PAGE(http_now) int64_t page_http_now(const char *url, const char *const *headers, void *buffer, size_t size);
PAGE(secret_get) int32_t page_secret_get(const char *key, char *value, size_t size);
PAGE(secret_set) void page_secret_set(const char *key, const char *value);

static void wake(void *user) { (void)user; page_wake(); }
static void http(void *user, const sotto_request *r) { (void)user; page_http(r->id, r->method, r->url, r->headers, r->body, r->body_size, r->background); }
static void http_cancel(void *user, uint64_t id) { (void)user; page_http_cancel(id); }
static int64_t http_now(void *user, const sotto_request *r, void *buffer, size_t size) { (void)user; return page_http_now(r->url, r->headers, buffer, size); }
static int32_t secret_get(void *user, const char *key, char *value, size_t size) { (void)user; return page_secret_get(key, value, size); }
static void secret_set(void *user, const char *key, const char *value) { (void)user; page_secret_set(key, value); }

// sotto_open for a page, always in manual mode. data and cache are folders in the file system that the page gives to
// WASI.
__attribute__((visibility("default"))) int32_t sotto_web_open(const char *data, const char *cache, const char *device, uint64_t cache_bytes, uint64_t picture_memory,
    sotto **out) {
    sotto_host host = { .wake = wake, .http = http, .http_cancel = http_cancel, .http_now = http_now, .secret_get = secret_get, .secret_set = secret_set };
    return sotto_open(&(sotto_config){ .size = sizeof(sotto_config), .data_folder = data, .cache_folder = cache, .device_name = device,
        .host = &host, .manual = 1, .cache_bytes = cache_bytes, .picture_memory = picture_memory }, out);
}
// Called by bindings/web/worklet.js on the audio thread, where a second instance of this program runs in the same
// memory. So it allocates no memory and waits for nothing. Writes 48,000 frames a second, two channels. delay: seconds
// until the last frame is heard. rate: of the output.
__attribute__((visibility("default"))) int32_t sotto_web_render(sotto *s, float *out, int32_t frames, double delay, double rate) {
    return (int32_t)so_player_render_at(s->player, out, (size_t)frames, delay, rate);
}
#else
typedef int so_not_empty; // C does not allow an empty source file
#endif
