// Tests pictures.c with a picture format that holds a single number, and with a cache and a server in memory that fail
// at random. Every request must be answered in the end, and nobody may get a wrong picture.
#include "../src/pictures.h"
#include "../src/tags.h"
#include "../src/color.h"
#include "test.h"
#include <unistd.h>

static __thread u64 seed;
static u32 any(u32 n) { seed = seed * 6364136223846793005u + 1442695040888963407u; return (u32)((seed >> 33) % n); }

// ---- Stand-ins. A picture is "P" and its number. All its pixels have that number; in a large picture only the first
// and the last ones ----
typedef struct file { char tag; u8 pad[3]; u32 number; } file;
static u32 failing; // one operation in this many fails; 0: never
static bool fails(void) { u32 f = __atomic_load_n(&failing, __ATOMIC_RELAXED); return f && !any(f); }
static u32 made[1000][4], doubles; // made: pictures being decoded now, by number and kind; doubles: the same one twice at once
i32 so_image_decode_until(const void *bytes, size_t size, u32 side, const bool *stop, so_image *out) {
    file f;
    if (stop && __atomic_load_n(stop, __ATOMIC_RELAXED)) return SOTTO_NOT_FOUND;
    if (size != sizeof f) return SOTTO_BAD_FILE;
    memcpy(&f, bytes, sizeof f);
    if (f.tag != 'P' || fails()) return SOTTO_BAD_FILE;
    out->width = out->height = side ? side : f.pad[0] | f.pad[1] << 8;
    size_t count = (size_t)out->width * out->width;
    out->rgba = so_alloc(count, 4);
    if (!out->rgba) return SOTTO_NO_MEMORY;
    for (size_t i = 0; i < count; i = i < 70000 ? i + 1 : count - 1 > i ? count - 1 : count) memcpy(out->rgba + i * 4, &f.number, 4);
    return SOTTO_OK;
}
i32 so_image_decode(const void *bytes, size_t size, u32 side, so_image *out) { return so_image_decode_until(bytes, size, side, NULL, out); }
i32 so_image_jpeg(const so_image *in, u32 quality, u8 **out, size_t *size) {
    (void)quality;
    file f = { 'P', { (u8)in->width, (u8)(in->width >> 8), 0 }, 0 };
    memcpy(&f.number, in->rgba, 4);
    if (!(*out = so_alloc(1, sizeof f))) return SOTTO_NO_MEMORY;
    memcpy(*out, &f, *size = sizeof f);
    return SOTTO_OK;
}
struct so_cache { so_mutex lock; struct { u64 key; u32 variant; u8 bytes[sizeof(file)]; } at[4096]; };
static so_cache cache;
bool so_cache_get(so_cache *c, u64 key, u32 variant, u8 **out, size_t *size) {
    u32 i = (u32)(key * 31 + variant * 7) & 4095;
    so_lock(&c->lock);
    bool found = c->at[i].key == key && c->at[i].variant == variant && !fails();
    if (found && (*out = so_alloc(1, sizeof(file)))) memcpy(*out, c->at[i].bytes, *size = sizeof(file)); else found = false;
    so_unlock(&c->lock);
    return found;
}
u32 so_cache_above(so_cache *c, u64 key, u32 variant, u32 most) {
    u32 best = 0;
    so_lock(&c->lock);
    for (u32 i = 0; i < 4096; i++) if (c->at[i].key == key && c->at[i].variant > variant && c->at[i].variant <= (best ? best : most)) best = c->at[i].variant;
    so_unlock(&c->lock);
    return best;
}
i32 so_cache_put(so_cache *c, u64 key, u32 variant, const void *bytes, size_t size) {
    u32 i = (u32)(key * 31 + variant * 7) & 4095;
    if (size != sizeof(file) || fails()) return SOTTO_NO_SPACE;
    so_lock(&c->lock);
    c->at[i].key = key; c->at[i].variant = variant; memcpy(c->at[i].bytes, bytes, size);
    so_unlock(&c->lock);
    return SOTTO_OK;
}
void so_cache_forget(so_cache *c, u64 key) {
    so_lock(&c->lock);
    for (u32 i = 0; i < 4096; i++) if (c->at[i].key == key) c->at[i].key = 0;
    so_unlock(&c->lock);
}
i32 so_cache_clear(so_cache *c) {
    so_lock(&c->lock);
    memset(c->at, 0, sizeof c->at);
    so_unlock(&c->lock);
    return SOTTO_OK;
}
bool so_cache_given(so_cache *c, u64 key, u32 variant, const char *ending, char *out, size_t room) {
    u32 i = (u32)(key * 31 + variant * 7) & 4095;
    so_lock(&c->lock);
    bool found = c->at[i].key == key && c->at[i].variant == variant;
    so_unlock(&c->lock);
    if (found) snprintf(out, room, "%llu-%u%s", (unsigned long long)key, variant, ending);
    return found;
}
bool so_cache_path(so_cache *c, u64 key, u32 variant, const char *ending, char *out, size_t room) { return so_cache_given(c, key, variant, ending, out, room); }
i32 so_tags_read(const so_reader *r, so_tags *t) { memset(t, 0, sizeof *t); t->picture_size = r->size; return fails() ? SOTTO_BAD_FILE : SOTTO_OK; }
void so_tags_free(so_tags *t) { (void)t; }
i32 so_tags_picture(const so_reader *r, const so_tags *t, size_t most, u8 **out, size_t *size) {
    (void)t; (void)most;
    if (!(*out = so_alloc(1, *size = r->size))) return SOTTO_NO_MEMORY;
    if (r->read(r->user, 0, *out, r->size) == (i64)r->size) return SOTTO_OK;
    so_free(*out); *out = NULL;
    return SOTTO_BAD_FILE;
}
static void *f_open(void *u, const char *path, u64 *size) {
    (void)u;
    if (fails() || !strcmp(path, "away")) return NULL;
    file *f = calloc(1, sizeof *f);
    *f = (file){ 'P', { 0 }, (u32)atoi(path) };
    *size = sizeof *f;
    if (__atomic_fetch_add(&made[f->number][0], 1, __ATOMIC_SEQ_CST) > 5) __atomic_add_fetch(&doubles, 1, __ATOMIC_RELAXED);
    return f;
}
static i64 f_read(void *u, void *file_, u64 at, void *to, size_t n) {
    (void)u;
    if (fails()) return -6;
    if (at >= sizeof(file)) return 0;
    n = SO_MIN(n, sizeof(file) - at);
    memcpy(to, (u8 *)file_ + at, n);
    return (i64)n;
}
static void f_close(void *u, void *file_) { (void)u; __atomic_sub_fetch(&made[((file *)file_)->number][0], 1, __ATOMIC_SEQ_CST); free(file_); }
static const sotto_files files = { NULL, f_open, f_read, f_close };

// ---- A server that answers later, from another thread ----
typedef struct world {
    so_pictures *p;
    so_mutex lock;
    so_cond more;
    struct {
        u64 key;
        u32 side, number;
    } asked[4096];
    u32 first, last;
    u32 ready[1000], all;
    bool over;
} world;
static void ready(void *user, sotto_id cover) {
    world *w = user;
    so_lock(&w->lock);
    if (cover) w->ready[cover]++;
    else w->all++;
    so_cond_all(&w->more);
    so_unlock(&w->lock);
}
static void fetch(void *user, const so_picture_ask *ask, u32 side) {
    world *w = user;
    CHECK(ask->remote && side >= 640 && atoi(ask->from) == (int)(ask->key & 0xffff));
    so_lock(&w->lock);
    CHECK(w->last - w->first < 4096);
    u32 i = w->last++ & 4095;
    w->asked[i].key = ask->key; w->asked[i].side = side; w->asked[i].number = (u32)atoi(ask->from);
    so_cond_all(&w->more);
    so_unlock(&w->lock);
}
static bool answer(world *w, bool wait) {
    so_lock(&w->lock);
    while (wait && !w->over && w->first == w->last) so_cond_wait(&w->more, &w->lock, -1);
    if (w->first == w->last) { so_unlock(&w->lock); return false; }
    u32 i = w->first++ & 4095, side = w->asked[i].side, number = w->asked[i].number;
    u64 key = w->asked[i].key;
    so_unlock(&w->lock);
    file f = { 'P', { 0 }, number };
    if (fails()) so_pictures_give(w->p, key, side, SOTTO_NO_CONNECTION, NULL, 0); else so_pictures_give(w->p, key, side, SOTTO_OK, &f, sizeof f);
    return true;
}
static void server(void *user) { seed = 99; while (answer(user, true)) {} }

static so_picture_ask ask_of(u32 number, char *name) {
    sprintf(name, "%u", number);
    return (so_picture_ask){ .key = (u64)number << 32 | number, .cover = number, .from = name, .inside = number & 1, .remote = number % 4 == 2 };
}
static const u32 sides[] = { 16, 48, 100, 700 };
static i32 ask_one(so_pictures *p, u32 number, u32 kind, sotto_picture *held) {
    char name[20], path[100];
    so_picture_ask a = ask_of(number, name);
    if (kind < 4) {
        sotto_picture c;
        i32 r = so_pictures_cover(p, &a, sides[kind], &c);
        CHECK((r == 1) == (c.held != NULL));
        if (r == 1) {
            CHECK(c.width == sides[kind] && c.height == c.width && so_l32(c.rgba) == number && so_l32(c.rgba + (size_t)c.width * c.width * 4 - 4) == number);
            if (held) *held = c;
            else sotto_free_picture(&c);
        }
        return r;
    }
    if (kind < 6) {
        static __thread sotto_look look, want;
        i32 r = so_pictures_look(p, &a, kind & 1, &look);
        u32 pixel[1] = { number };
        color_engine_look_of((const u8 *)pixel, 1, 1, kind & 1, (color_engine_look *)&want);
        CHECK(r != 1 || !memcmp(look.backdrop, want.backdrop, sizeof look.backdrop));
        return r;
    }
    i32 r = so_pictures_file(p, &a, 48, path, sizeof path);
    CHECK(r != 1 || atoi(path) == (int)((u64)number << 32 | number) || strstr(path, "-48.jpg"));
    return r;
}
// Asks for each picture once, and again only when told to. In the end each picture is there or has a problem.
static void screen(world *w, u32 from, u32 count) {
    u32 seen[100] = { 0 }, all = 0;
    bool done[100] = { false };
    for (u32 left = count, first = 1; left; first = 0) {
        so_lock(&w->lock);
        double start = so_now();
        bool news = first;
        while (!news) {
            news = w->all != all;
            for (u32 i = 0; i < count; i++) if (!done[i] && w->ready[from + i] != seen[i]) news = true;
            if (!news && !so_cond_wait(&w->more, &w->lock, 5000) && so_now() - start > 4900) {
                CHECK(false, "%u pictures never came", left);
                so_unlock(&w->lock);
                return;
            }
        }
        bool every = first || w->all != all, one[100];
        all = w->all;
        for (u32 i = 0; i < count; i++) { one[i] = !done[i] && (every || w->ready[from + i] != seen[i]); seen[i] = w->ready[from + i]; }
        so_unlock(&w->lock);
        for (u32 i = 0; i < count; i++) if (one[i] && ask_one(w->p, from + i, (from + i) % 7, NULL)) { done[i] = true; left--; }
    }
}

typedef struct player { world *w; u32 number, rounds; } player;
static void play(void *user) {
    player *me = user;
    seed = me->number * 77 + 5;
    sotto_picture held[8] = { 0 };
    for (u32 i = 0; i < me->rounds; i++) {
        u32 k = any(200);
        if (k == 0) so_pictures_rest(me->w->p);
        else if (k == 1) { so_pictures_drop(me->w->p); ready(me->w, 0); }
        else if (k < 6) { u32 n = 100 + any(100); u32 base = 1 + any(500); for (u32 j = 0; j < n; j++) ask_one(me->w->p, base + j, any(4), NULL); }
        else { u32 h = any(8); sotto_free_picture(&held[h]); ask_one(me->w->p, 1 + any(600), any(7), any(2) ? &held[h] : NULL); }
        if (!any(50)) usleep(any(300));
        if (!any(100)) screen(me->w, 700 + me->number * 60, 60);
    }
    for (u32 i = 0; i < 8; i++) { if (held[i].held) CHECK(so_l32(held[i].rgba) == so_l32(held[i].rgba + 4)); sotto_free_picture(&held[i]); }
}

static void with_threads(u32 rounds, size_t keep_bytes) {
    static world w;
    memset(&w, 0, sizeof w);
    so_mutex_init(&w.lock); so_cond_init(&w.more);
    so_pictures_env env = { &w, &files, NULL, &cache, ready, fetch };
    w.p = so_pictures_new(&env, 3, keep_bytes, 32 << 20);
    so_thread t[4], s;
    player me[4];
    CHECK(so_thread_start(&s, server, &w, "server", SO_PRIORITY_NORMAL));
    for (u32 i = 0; i < 4; i++) { me[i] = (player){ &w, i, rounds }; CHECK(so_thread_start(&t[i], play, &me[i], "player", SO_PRIORITY_NORMAL)); }
    for (u32 i = 0; i < 4; i++) so_thread_join(&t[i]);
    sotto_picture kept;
    so_lock(&w.lock); w.over = true; so_cond_all(&w.more); so_unlock(&w.lock);
    so_thread_join(&s);
    __atomic_store_n(&failing, 0, __ATOMIC_RELAXED);
    i32 r = 0;
    for (u32 i = 0; i < 60000 && !(r = ask_one(w.p, 996, 1, &kept)); i++) usleep(1000);
    CHECK(r == 1, "%d", r);
    if (r != 1) exit(test_end("pictures"));
    so_pictures_free(w.p);
    CHECK(so_l32(kept.rgba) == 996);
    sotto_free_picture(&kept);
    sotto_free_picture(&kept);
    CHECK(!doubles);
    so_mutex_free(&w.lock); so_cond_free(&w.more);
}

static void by_hand(void) {
    static world w;
    memset(&w, 0, sizeof w);
    memset(cache.at, 0, sizeof cache.at);
    so_mutex_init(&w.lock); so_cond_init(&w.more);
    so_pictures_env env = { &w, &files, NULL, &cache, ready, fetch };
    w.p = so_pictures_new(&env, 0, 1 << 20, 16 << 20);
    // The last picture asked for is decoded first.
    ask_one(w.p, 1, 1, NULL); ask_one(w.p, 3, 1, NULL); ask_one(w.p, 5, 1, NULL); ask_one(w.p, 1, 1, NULL);
    CHECK(so_pictures_step(w.p) && w.ready[1] == 1 && so_pictures_step(w.p) && w.ready[5] == 1 && so_pictures_step(w.p) && w.ready[3] == 1 &&
        !so_pictures_step(w.p));
    CHECK(ask_one(w.p, 1, 1, NULL) == 1);
    // More pictures than there is room for: they stay until they are taken, and then for a new one.
    for (u32 i = 0; i < 3; i++) ask_one(w.p, 11 + i * 4, 3, NULL);
    while (so_pictures_step(w.p)) {}
    for (u32 i = 0; i < 3; i++) CHECK(ask_one(w.p, 11 + i * 4, 3, NULL) == 1, "%u", i);
    ask_one(w.p, 31, 3, NULL);
    so_pictures_step(w.p);
    CHECK(ask_one(w.p, 31, 3, NULL) == 1 && !ask_one(w.p, 11, 3, NULL) && so_pictures_step(w.p));
    // Too many requests: those that are dropped are told.
    for (u32 i = 0; i < 200; i++) ask_one(w.p, 100 + i, 0, NULL);
    CHECK(!w.all);
    for (u32 i = 0; !w.all && i < 200; i++) { CHECK(w.ready[299 - i] <= 1); so_pictures_step(w.p); answer(&w, false); } // but only when there is room again
    while (so_pictures_step(w.p) || answer(&w, false)) {}
    CHECK(w.all == 1, "%u", w.all);
    CHECK(!w.ready[101] && w.ready[299] && ask_one(w.p, 299, 0, NULL) == 1);
    // One request serves several sizes, and the answer is kept for later ones.
    u32 before = w.last;
    ask_one(w.p, 402, 0, NULL); ask_one(w.p, 402, 1, NULL); ask_one(w.p, 402, 4, NULL);
    while (so_pictures_step(w.p)) {}
    CHECK(w.last == before + 1);
    answer(&w, false);
    while (so_pictures_step(w.p)) {}
    CHECK(ask_one(w.p, 402, 0, NULL) == 1 && ask_one(w.p, 402, 1, NULL) == 1 && ask_one(w.p, 402, 4, NULL) == 1);
    ask_one(w.p, 402, 2, NULL);
    CHECK(so_pictures_step(w.p) && ask_one(w.p, 402, 2, NULL) == 1 && w.last == before + 1);
    ask_one(w.p, 402, 3, NULL); so_pictures_step(w.p);
    CHECK(w.last == before + 2 && w.asked[(w.last - 1) & 4095].side == 1280);
    // The source changes while a request is under way.
    so_pictures_drop(w.p);
    u32 told = w.ready[402];
    answer(&w, false);
    CHECK(!so_pictures_step(w.p) && w.ready[402] == told);
    // A file for the lock screen.
    CHECK(ask_one(w.p, 501, 6, NULL) == 0 && so_pictures_step(w.p) && w.ready[501] == 1 && ask_one(w.p, 501, 6, NULL) == 1);
    // The file is out of reach. A picture is made from the next larger one that was kept, and is not made without one.
    so_picture_ask away = { .key = 9000, .cover = 502, .from = "away" };
    for (u32 side = 8; side <= 500; side = side == 8 ? 60 : side + 440) {
        file kept = { 'P', { (u8)side, (u8)(side >> 8), 0 }, 1000 + side };
        so_cache_put(&cache, away.key, side, &kept, sizeof kept);
    }
    sotto_picture small;
    CHECK(!so_pictures_cover(w.p, &away, 20, &small) && !so_pictures_cover(w.p, &away, 501, &small));
    while (so_pictures_step(w.p)) {}
    CHECK(so_pictures_cover(w.p, &away, 501, &small) == SOTTO_NOT_FOUND && so_pictures_cover(w.p, &away, 20, &small) == 1 && small.width == 20 &&
        so_l32(small.rgba) == 1060);
    sotto_free_picture(&small);
    // A problem is reported once, and remembered for a while.
    failing = 1;
    ask_one(w.p, 601, 1, NULL); so_pictures_step(w.p);
    CHECK(w.ready[601] == 1 && ask_one(w.p, 601, 1, NULL) == SOTTO_NOT_FOUND && !so_pictures_step(w.p));
    ask_one(w.p, 605, 1, NULL); so_pictures_step(w.p); // on a drive that is not plugged in
    CHECK(ask_one(w.p, 605, 1, NULL) == SOTTO_NOT_FOUND);
    double gone = so_now();
    ask_one(w.p, 603, 6, NULL); // without a cache it cannot be a file
    so_pictures_step(w.p);
    CHECK(ask_one(w.p, 603, 6, NULL) < 0 && !so_pictures_step(w.p));
    failing = 0;
    while (so_now() - gone < 10100) usleep(100000);
    CHECK(ask_one(w.p, 605, 1, NULL) == 0 && so_pictures_step(w.p) && ask_one(w.p, 605, 1, NULL) == 1); // the drive is back
    sotto_look look;
    CHECK(so_pictures_look(w.p, NULL, false, &look) == 1 && look.fill == 0xffffff && so_pictures_look(w.p, NULL, true, &look) == 1 && look.fill == 0x0a0a0c,
        "%06x", look.fill);
    for (u64 n = 1; n < 40; n++) {
        so_fail_alloc(n);
        for (u32 k = 0; k < 7; k++) ask_one(w.p, 610 + (u32)n * 4 % 90, k, NULL);
        while (so_pictures_step(w.p) || answer(&w, false)) {}
        so_fail_alloc(0);
    }
    so_pictures_rest(w.p);
    so_pictures_free(w.p);
    so_mutex_free(&w.lock); so_cond_free(&w.more);
}

// An app that asks ahead in every frame, for more than keep_bytes. Each picture is made once, and the memory is freed afterwards although nobody asks.
static void ahead(void) {
    static world w;
    memset(&w, 0, sizeof w);
    memset(cache.at, 0, sizeof cache.at);
    so_mutex_init(&w.lock); so_cond_init(&w.more);
    so_pictures_env env = { &w, &files, NULL, &cache, ready, fetch };
    w.p = so_pictures_new(&env, 2, 100000, 8 << 20);
    u32 times = 0, there = 0;
    for (u32 frame = 0; frame < 60; frame++) {
        there = 0;
        for (u32 i = 0; i < 30; i++) there += ask_one(w.p, 801 + i * 4, 2, NULL) == 1; // 40 KB each
        usleep(10000);
    }
    so_lock(&w.lock);
    for (u32 i = 0; i < 30; i++) times += w.ready[801 + i * 4];
    so_unlock(&w.lock);
    CHECK(there == 30 && times < 45, "%u there, made %u times", there, times); // 30, if this computer never stops for a quarter of a second
    usleep(800000);
    there = 0;
    for (u32 i = 30; i--;) there += ask_one(w.p, 801 + i * 4, 2, NULL) == 1;
    CHECK(there >= 1 && there <= 2, "%u are still in memory", there);
    so_pictures_free(w.p);
    so_mutex_free(&w.lock); so_cond_free(&w.more);
}

int main(int argc, char **argv) {
    u32 rounds = argc > 1 ? (u32)atoi(argv[1]) : 3000;
    so_mutex_init(&cache.lock);
    by_hand();
    ahead();
    with_threads(rounds, 32 << 20);
    failing = 20;
    with_threads(rounds, 1 << 20);
    return test_end("pictures");
}
