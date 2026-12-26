// For tests that use the library as an app does, through sotto.h only.
#ifndef APP_H
#define APP_H
#include <stdarg.h>
#include "world.h"
#include "fake_server.h"

static char base[500];
static inline const char *at(const char *name) {
    static _Thread_local char p[8][900];
    static _Thread_local int i;
    i = (i + 1) & 7;
    snprintf(p[i], sizeof p[i], "%s/%s", base, name);
    return p[i];
}

// change: adjusts the host or the configuration before the library is opened.
static inline sotto *open_with(front *f, const char *data, bool manual, void (*change)(sotto_host *, sotto_config *)) {
    sotto_host host = { .user = f, .wake = front_wake };
    if (f->fake) { host.http = fake_http; host.http_cancel = fake_cancel; host.secret_get = fake_secret; host.secret_set = fake_keep_secret; }
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = data, .host = &host, .silent = 1, .manual = manual };
    if (change) change(&host, &c);
    sotto *s = NULL;
    f->woken = false;
    i32 r = sotto_open(&c, &s);
    if (!s) { CHECK(false, "open: %s", sotto_problem_text(r)); return NULL; }
    f->s = s;
    if (f->fake) fake_opened(f->fake, s);
    return s;
}
static inline u32 source_of(sotto *s) { sotto_source o; sotto_get_source(s, &o); return o.type; }
static inline void use_files(front *f) { CHECK(!sotto_use_files(f->s)); WAIT(f, 5000, source_of(f->s) == SOTTO_SOURCE_LOCAL); }
static inline void sign_in_far(front *f) {
    CHECK(!sotto_sign_in(f->s, SOTTO_SOURCE_NAVIDROME, "http://far", "me", "password"));
    WAIT(f, 10000, source_of(f->s) == SOTTO_SOURCE_NAVIDROME);
    WAIT(f, 10000, count_of(f->s, SOTTO_TRACK) == FAR_TRACKS && !scanning(f->s));
}
static inline void say(const char *format, ...) { va_list v; va_start(v, format); vprintf(format, v); va_end(v); putchar('\n'); fflush(stdout); }
// Runs one part, or all of them. Each part has its own folder.
typedef struct part { const char *name; void (*run)(void); } part;
static inline int run_parts(const char *program, const part *all, u32 count, int argc, char **argv) {
    const char *room = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
    for (u32 i = 0; i < count; i++) {
        if (argc > 1 && strcmp(argv[1], all[i].name)) continue;
        snprintf(base, sizeof base, "%s/sotto_app_XXXXXX", room);
        if (!mkdtemp(base)) abort();
        unsigned long before = test_failures;
        double start = so_now();
        all[i].run();
        say("%-14s %s  %.1f s", all[i].name, test_failures == before ? "ok" : "FAILED", (so_now() - start) / 1000);
        delete_tree(base);
    }
    return test_end(program);
}
#endif
