// Shared by the tests, the benchmark and the fuzzer of the whole library: folders of generated music, pictures, and
// waiting for events.
#ifndef WORLD_H
#define WORLD_H
#include "../src/base.h"
#include "../include/sotto.h"
#include "flac.h"
#include "test.h"
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <utime.h>

// Makes a PNG of one colour, not compressed.
static inline void png_make(flac *f, u32 side, u32 rgb) {
    static const u8 head[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    size_t line = 1 + (size_t)side * 3, raw = line * side;
    u8 *data = malloc(raw + raw / 65535 * 5 + 64), *d = data, *pixels = malloc(raw);
    u32 table[256], a = 1, b = 0;
    for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1; table[i] = c; }
    for (size_t i = 0; i < raw; i++) {
        pixels[i] = i % line ? (u8)(rgb >> (16 - (i % line - 1) % 3 * 8)) : 0;
        a = (a + pixels[i]) % 65521;
        b = (b + a) % 65521;
    }
    *d++ = 0x78; *d++ = 1;
    for (size_t at = 0; at < raw;) {
        size_t n = SO_MIN(raw - at, (size_t)65535);
        *d++ = at + n == raw;
        *d++ = (u8)n;
        *d++ = (u8)(n >> 8);
        *d++ = (u8)~n;
        *d++ = (u8)(~n >> 8);
        memcpy(d, pixels + at, n);
        d += n;
        at += n;
    }
    *d++ = (u8)(b >> 8); *d++ = (u8)b; *d++ = (u8)(a >> 8); *d++ = (u8)a;
    f->size = 0;
    flac_put(f, head, 8);
    u8 info[13] = { (u8)(side >> 24), (u8)(side >> 16), (u8)(side >> 8), (u8)side, (u8)(side >> 24), (u8)(side >> 16), (u8)(side >> 8), (u8)side, 8, 2, 0, 0,
        0 };
    const struct { const char *name; const u8 *at; size_t size; } part[3] = { { "IHDR", info, 13 }, { "IDAT", data, (size_t)(d - data) }, { "IEND", NULL, 0 } };
    for (int i = 0; i < 3; i++) {
        flac_big(f, part[i].size, 4);
        size_t from = f->size;
        flac_put(f, part[i].name, 4); flac_put(f, part[i].at, part[i].size);
        u32 c = ~0u;
        for (size_t k = from; k < f->size; k++) c = table[(c ^ f->at[k]) & 255] ^ c >> 8;
        flac_big(f, ~c, 4);
    }
    free(data); free(pixels);
}

static inline void folder_make(const char *path) {
    char t[1000];
    snprintf(t, sizeof t, "%s", path);
    for (char *p = t + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(t, 0700);
            *p = '/';
        }
    mkdir(t, 0700);
}
static inline void file_make(const char *path, const void *bytes, size_t size, i64 age) { // age: seconds since the last change
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite(bytes, 1, size, f);
    fclose(f);
    struct utimbuf t = { (time_t)(so_date() - age), (time_t)(so_date() - age) };
    utime(path, &t);
}
// Album number a: a folder with 12 tracks of 3 minutes unless the caller says otherwise, and a cover of its own colour
// inside the files (even) or beside them (odd).
static inline u32 colour_of(u32 a) { return (a * 2654435761u >> 8 & 0x7f7f7f) + 0x202020; }
static void (*picture_make)(flac *f, u32 side, u32 a); // the benchmark uses other pictures than plain ones
static inline void album_make(const char *folder, u32 a, u32 tracks, u32 seconds, u32 picture_side) {
    static flac music, png;
    char path[1000], tag[8][200];
    snprintf(path, sizeof path, "%s/Artist %u/Album %u", folder, a / 3, a);
    folder_make(path);
    if (picture_side && picture_make) picture_make(&png, picture_side, a);
    else if (picture_side) png_make(&png, picture_side, colour_of(a));
    if (picture_side && a & 1) {
        snprintf(path, sizeof path, "%s/Artist %u/Album %u/cover.png", folder, a / 3, a);
        file_make(path, png.at, png.size, 90000 + a);
    }
    for (u32 t = 1; t <= tracks; t++) {
        snprintf(tag[0], 200, "TITLE=Song %u of %u", t, a); snprintf(tag[1], 200, "ARTIST=Artist %u", a / 3); snprintf(tag[2], 200, "ALBUM=Album %u", a);
        snprintf(tag[3], 200, "TRACKNUMBER=%u", t);
        snprintf(tag[4], 200, "DATE=%u", 1960 + a % 65);
        snprintf(tag[5], 200, "GENRE=%s", (const char *[]){ "Rock", "Jazz", "Ambient", "Folk" }[a % 4]);
        const char *tags[] = { tag[0], tag[1], tag[2], tag[3], tag[4], tag[5], t == 1 ? "LYRICS=[00:01.00]first words\n[00:03.50]second words" : NULL, NULL };
        bool inside = picture_side && !(a & 1);
        flac_make(&music, tags, inside ? png.at : NULL, inside ? png.size : 0, seconds);
        snprintf(path, sizeof path, "%s/Artist %u/Album %u/%02u - Song %u.flac", folder, a / 3, a, t, t);
        file_make(path, music.at, music.size, 100000 - a);
    }
}

// ---- Events: a front end that only looks when it is woken ----
// EXPECT is for each event or call, whose number varies, so only a failure counts as a check.
#define EXPECT(ok, ...) do { if (!(ok)) CHECK(!"expected", #ok " " __VA_ARGS__); } while (0)
static u32 events_read;
typedef struct front {
    struct fake *fake;
    so_mutex lock;
    so_cond more;
    bool woken;
    u32 wakes;
    sotto *s;
    u32 count[SOTTO_EVENT_COVERS + 1];
    sotto_event last[SOTTO_EVENT_COVERS + 1];
} front;
static inline void front_wake(void *user) {
    front *f = user;
    so_lock(&f->lock);
    EXPECT(!f->woken, "woken twice");
    f->woken = true;
    f->wakes++;
    so_cond_signal(&f->more);
    so_unlock(&f->lock);
}
static inline void front_read(front *f) {
    sotto_event e;
    so_lock(&f->lock); bool woken = f->woken; f->woken = false; so_unlock(&f->lock);
    if (!woken) return;
    while (sotto_next_event(f->s, &e)) {
        EXPECT(e.type > 0 && e.type <= SOTTO_EVENT_COVERS);
        __atomic_add_fetch(&events_read, 1, __ATOMIC_RELAXED);
        f->count[e.type]++;
        f->last[e.type] = e;
    }
}
static inline bool front_wait(front *f, double end) { // waits for the next wake-up
    so_lock(&f->lock);
    while (!f->woken && so_now() < end) so_cond_wait(&f->more, &f->lock, (i64)(end - so_now()) + 1);
    bool woken = f->woken;
    so_unlock(&f->lock);
    front_read(f);
    return woken;
}
// Waits until something is true, and looks again only after an event. If it becomes true but no event reported it, that
// is a failure too.
#define WAIT(f, ms, so) do { \
    double end_ = so_now() + (ms); \
    bool so_, late_ = false; \
    front_read(f); \
    while (!(so_ = (so)) && !late_) late_ = !front_wait(f, end_) && so_now() >= end_; \
    CHECK(so_ && !late_, "%s %d ms: %s", so_ ? "no event told it for" : "still not after", (int)(ms), #so); \
} while (0)
static inline void front_init(front *f) { memset(f, 0, sizeof *f); so_mutex_init(&f->lock); so_cond_init(&f->more); }
static inline bool scanning(sotto *s) { sotto_scan_state t; sotto_get_scan(s, &t); return t.running; }
static inline u32 count_of(sotto *s, u32 what) {
    sotto_list *l = sotto_get_list(s, what, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    u32 n = l ? l->count : 0;
    sotto_free_list(l);
    return n;
}
static inline sotto_id first_of(sotto *s, u32 what, u32 of, sotto_id id) {
    sotto_list *l = sotto_get_list(s, what, of, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    sotto_id r = l && l->count ? l->ids[0] : 0;
    sotto_free_list(l);
    return r;
}
// The folder of a test is deleted when the test ends, also after a failure, a sanitizer report or a signal.
static char work_folder[700];
static pid_t work_owner;
static inline void clean_up(void) {
    char c[800];
    if (*work_folder && getpid() == work_owner) {
        snprintf(c, sizeof c, "rm -rf '%s'", work_folder);
        if (system(c)) {}
    }
    *work_folder = 0;
}
static inline void stopped(int number) { clean_up(); signal(number, SIG_DFL); raise(number); }
extern void __sanitizer_set_death_callback(void (*call)(void)) __attribute__((weak));
static inline const char *work_make(const char *name) {
    snprintf(work_folder, sizeof work_folder, "%s/%s_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", name);
    if (!mkdtemp(work_folder)) { *work_folder = 0; abort(); }
    work_owner = getpid();
    atexit(clean_up);
    static const int ends[] = { SIGABRT, SIGINT, SIGTERM, SIGHUP };
    for (u32 i = 0; i < SO_LEN(ends); i++) signal(ends[i], stopped);
    if (__sanitizer_set_death_callback) __sanitizer_set_death_callback(clean_up);
    return work_folder;
}
static inline void delete_tree(const char *path) { char c[1100]; snprintf(c, sizeof c, "rm -rf '%s'", path); if (system(c)) CHECK(false, "%s", c); }
#endif
