// The C side of the Dart binding. The library calls its host from its own threads, but Dart code can only run on the thread of its isolate. So host calls
// that need no answer (wake, http) become messages to a port of the isolate. Host calls that need an answer (files, secrets) are in android.c and ios.c.
//
// A port is safer here than NativeCallable.listener. A message to an isolate that has ended is refused, while a call into it never returns, and
// sotto_close would wait for it forever. A message is also a copy: another thread may call http_cancel, which ends the life of a request, before Dart
// has looked at it.
#include "sotto_dart.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// The part of Dart_CObject from dart_native_api.h that is used here. test/layout_test.dart compares the two.
enum { MESSAGE_NULL = 0, MESSAGE_INT64 = 3, MESSAGE_ARRAY = 6, MESSAGE_BYTES = 7, BYTES_UINT8 = 2 };
typedef struct message {
    int32_t type;
    union {
        int64_t number;
        struct { intptr_t count; struct message **at; } array;
        struct { int32_t type; intptr_t size; const uint8_t *at; } bytes;
        int64_t room[5];
    } as;
} message;

struct sotto_dart {
    sotto *s;              // lib/src/native.dart reads these two
    uint64_t room[1024];   // memory for the arguments and the answer of one call
    bool (*post)(int64_t port, message *m);
    int64_t port;
};

static void wake(void *user) {
    sotto_dart *d = user;
    d->post(d->port, &(message){ .type = MESSAGE_NULL });
}
static message bytes_of(const void *at, size_t size) {
    return (message){ .type = MESSAGE_BYTES, .as.bytes = { BYTES_UINT8, (intptr_t)size, size ? at : "" } };
}
static message text_of(const char *text) { return bytes_of(text, strlen(text)); }

// Sends a request to Dart as a list: [id, background, body, method, url, name, value, name, value ...]. All text is sent as bytes, because Dart refuses
// strings that are not valid UTF-8.
static void http(void *user, const sotto_request *r) {
    sotto_dart *d = user;
    size_t count = 5;
    while (r->headers && r->headers[count - 5]) count++;
    message *m = calloc(count, sizeof *m), **at = calloc(count, sizeof *at);
    bool sent = false;
    if (m && at) {
        m[0] = (message){ .type = MESSAGE_INT64, .as.number = (int64_t)r->id };
        m[1] = (message){ .type = MESSAGE_INT64, .as.number = r->background };
        m[2] = bytes_of(r->body, r->body_size);
        m[3] = text_of(r->method);
        m[4] = text_of(r->url);
        for (size_t i = 5; i < count; i++) m[i] = text_of(r->headers[i - 5]);
        for (size_t i = 0; i < count; i++) at[i] = &m[i];
        sent = d->post(d->port, &(message){ .type = MESSAGE_ARRAY, .as.array = { (intptr_t)count, at } });
    }
    free(m);
    free(at);
    if (!sent && d->s) sotto_http_done(d->s, r->id, SOTTO_NO_CONNECTION);
}
static void http_cancel(void *user, uint64_t id) {
    sotto_dart *d = user;
    d->post(d->port, &(message){ .type = MESSAGE_INT64, .as.number = (int64_t)id });
}

int32_t sotto_dart_open(const sotto_config *config, void *post, int64_t port, sotto_dart **out) {
    sotto_dart *d = *out = calloc(1, sizeof *d);
    if (!d) return SOTTO_NO_MEMORY;
    memcpy(&d->post, &post, sizeof post);
    d->port = port;
    sotto_host host = { .user = d, .wake = wake, .http = http, .http_cancel = http_cancel };
#if defined(__ANDROID__) || defined(__APPLE__)
    sotto_dart_phone(&host);
#endif
    sotto_config c = *config;
    c.host = &host;
    int32_t problem = sotto_open(&c, &d->s);
    if (problem) { free(d); *out = NULL; }
    return problem;
}

// ---- Commands from the lock screen, a headset and the system. They arrive on other threads, and may arrive after the library was closed ----
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static sotto_dart *shown;

void sotto_dart_show(sotto_dart *d) {
    pthread_mutex_lock(&lock);
    shown = d;
    pthread_mutex_unlock(&lock);
}
void sotto_dart_command(int32_t command, int64_t value) {
    pthread_mutex_lock(&lock);
    sotto *s = shown ? shown->s : NULL;
    if (s) switch (command) {
    case SOTTO_DART_PLAYING: sotto_set_playing(s, value != 0); break;
    case SOTTO_DART_NEXT: sotto_next(s); break;
    case SOTTO_DART_PREVIOUS: sotto_previous(s); break;
    case SOTTO_DART_SEEK: sotto_seek(s, value < 0 ? 0 : value > UINT32_MAX ? UINT32_MAX : (uint32_t)value); break;
    case SOTTO_DART_METERED: sotto_set_metered(s, value != 0); break;
    case SOTTO_DART_CHARGING: sotto_measure(s, value != 0); break;
    default: break;
    }
    pthread_mutex_unlock(&lock);
}

void sotto_dart_close(sotto_dart *d) {
    pthread_mutex_lock(&lock);
    if (shown == d) shown = NULL;
    pthread_mutex_unlock(&lock);
    sotto_close(d->s);
    free(d);
}
void sotto_dart_free_picture(void *held) { sotto_free_picture(&(sotto_picture){ .held = held }); }
