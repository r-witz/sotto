// Makes covers and looks on worker threads, and keeps them in memory and in the cache on disk. It does not decode
// pictures (image*.c), choose colours (color.c) or talk to servers: the caller fetches for it.

#include "pictures.h"
#include "tags.h"
#include "color.h"

// Each request is an entry: wanted, waiting to be fetched, being fetched, being made, ready or failed. All entries are
// in one list, with the last one asked for in front. Threads take the first wanted entry, and memory is freed from the
// end. So there is no second queue to keep in step, and the same picture cannot be made twice at once.

#define ENTRIES 512
// More than fit on a screen: what was asked for before those has scrolled past.
#define WANTED_MOST 128
#define SIDE_MOST 2048
// Looks are made from a picture of this side that is kept as a file, so that they are the same every time.
#define LOOK_SIDE 256
#define QUALITY 92
#define LARGEST_FILE (64u << 20)
#define TRY_AGAIN 10000         // ms after a problem that may pass
// Milliseconds after a token was refused. After a few refusals, Navidrome lets nobody in for a while, not even someone who signs in again.
#define TRY_LATER 300000
#define NONE UINT16_MAX
// Milliseconds that a picture stays after it was made or asked for, whatever keep_bytes says. An app that asks ahead while it scrolls asks again in
// every frame: without this, the pictures would push each other out and be made again and again.
#define HOLD 250

// Fetches at once. More would queue in front of the music, and could not be taken back once their covers have scrolled past.
#define FETCHES 4
typedef enum { FREE, WANTED, LATER /* has to be fetched, but FETCHES are already running */, FETCHING, MAKING, READY, FAILED } so_state;
// What an entry is for: a cover of this side, or one of the values below; AS_FILE is added to a side. The cache uses
// the side as the variant, and a picture as it came from a server has ORIGINAL added to its side.
// HOPELESS: a byte in the cache which says that the file is not a picture, and that finding this out took longer than LONG.
enum { LOOK_DARK = 0x10000, LOOK_LIGHT = 0x20000, AS_FILE = 0x40000, ORIGINAL = 0x80000, HOPELESS = 0x100000 };
#define LONG 100                // ms

// A picture or a look, shared by its entry and everyone who holds the picture.
typedef struct so_block { u32 refs; size_t bytes; so_image image; color_engine_look *look; } so_block;
// A file from a server, shared by the entries that waited for it. whole: it was not cut off.
typedef struct so_original { u32 refs; bool whole; size_t size; u8 bytes[]; } so_original;
typedef struct so_wish {
    so_picture_ask ask;             // from is our own copy
    u32 what;
    so_state state;
    i32 problem;
    double failed_at, seen;     // seen: when it was last asked for or made
    so_block *block;
    so_original *original;
    bool quiet;             // the source has changed: ready is not called
    bool taken;             // the picture was given to somebody
    u32 renewed;            // so_pictures.renewed when the fetch was decided
    u16 before, after;      // in the list of all entries
    u16 next;               // the next entry with the same hash
} so_wish;

struct so_pictures {
    so_pictures_env env;
    so_mutex lock;
    so_cond more;
    so_thread threads[8];
    u32 thread_count, threads_wanted;
    bool stop;
    bool missed;            // a wanted entry was dropped: ready(0) must still be called
    so_wish wishes[ENTRIES];
    u16 bucket[ENTRIES];
    u16 first, last, free;
    u32 wanted, later, fetches, cleared;
    // Counts the calls of so_pictures_again. When a fetch was decided before the last one, a refusal of it does not count.
    u32 renewed;
    size_t bytes, keep_bytes, most_bytes;
};

static char *copy_text(const char *text) {
    size_t n = strlen(text) + 1;
    char *t = so_alloc(n, 1);
    if (t) memcpy(t, text, n);
    return t;
}

// ---- Shared blocks ----
static so_block *block_new(void) {
    so_block *b = so_alloc(1, sizeof *b);
    if (b) b->refs = 1;
    return b;
}
static void block_release(so_block *b) {
    if (!b || __atomic_sub_fetch(&b->refs, 1, __ATOMIC_ACQ_REL)) return;
    so_free(b->image.rgba);
    so_free(b->look);
    so_free(b);
}
static void original_release(so_original *o) { if (o && !__atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL)) so_free(o); }

// ---- The list. Called with the lock held ----
static u32 bucket_of(u64 key, u32 what) { return (u32)(key ^ key >> 32 ^ what * 0x9e3779b1u) % ENTRIES; }
static void take_out(so_pictures *p, u16 i) {
    so_wish *w = &p->wishes[i];
    if (w->before != NONE) p->wishes[w->before].after = w->after; else p->first = w->after;
    if (w->after != NONE) p->wishes[w->after].before = w->before; else p->last = w->before;
}
static void put_first(so_pictures *p, u16 i) {
    so_wish *w = &p->wishes[i];
    w->before = NONE;
    w->after = p->first;
    if (p->first != NONE) p->wishes[p->first].before = i; else p->last = i;
    p->first = i;
}
static void change(so_pictures *p, so_wish *w, so_state state) {
    p->wanted += (state == WANTED) - (w->state == WANTED);
    p->later += (state == LATER) - (w->state == LATER);
    w->state = state;
}
static void give_up(so_pictures *p, u16 i) {
    so_wish *w = &p->wishes[i];
    u16 *at = &p->bucket[bucket_of(w->ask.key, w->what)];
    while (*at != i) at = &p->wishes[*at].next;
    *at = w->next;
    take_out(p, i);
    change(p, w, FREE);
    if (w->block) p->bytes -= w->block->bytes;
    block_release(w->block);
    original_release(w->original);
    so_free((void *)w->ask.from);
    *w = (so_wish){ .next = p->free };
    p->free = i;
}
static u16 find(so_pictures *p, u64 key, u32 what) {
    u16 i = p->bucket[bucket_of(key, what)];
    while (i != NONE && (p->wishes[i].ask.key != key || p->wishes[i].what != what)) i = p->wishes[i].next;
    return i;
}
// The entry in this state that was asked for longest ago (FREE: any that nobody is working on). NONE: there is none.
static u16 oldest(so_pictures *p, so_state state) {
    u16 i = p->last;
    while (i != NONE && (state == FREE ? p->wishes[i].state == MAKING || p->wishes[i].state == FETCHING : p->wishes[i].state != state)) i = p->wishes[i].before;
    return i;
}
// Frees the ready pictures used longest ago until the rest fit in keep_bytes. Those of the last moment stay as long as all fit in most_bytes, and the
// first entry of the list always does. Without threads, whoever asks takes the picture in the same step, so only those that nobody has taken stay. Returns
// after how many milliseconds there is more to free; -1: nothing.
static i32 trim(so_pictures *p) {
    i32 wait = -1;
    double now = so_now();
    for (u16 i = p->last, before; p->bytes > p->keep_bytes && i != p->first; i = before) {
        so_wish *w = &p->wishes[i];
        before = w->before;
        if (w->state != READY) continue;
        double left = w->seen + HOLD - now;
        if (left <= 0 || p->bytes > p->most_bytes || (w->taken && !p->threads_wanted)) give_up(p, i);
        else if (wait < 0) wait = (i32)left + 1;
    }
    return wait;
}

// ---- Making pictures. Called without the lock ----
typedef struct so_open { const so_pictures_env *env; void *file; } so_open;
static i64 read_open(void *user, u64 offset, void *buffer, size_t size) {
    so_open *o = user;
    return o->env->files->read(o->env->files_user, o->file, offset, buffer, size);
}

static i32 load_original(so_pictures *p, const so_picture_ask *ask, u8 **out, size_t *size) {
    u64 n = 0;
    so_open o = { &p->env, p->env.files->open(p->env.files_user, ask->from, &n) };
    if (!o.file) return SOTTO_NOT_FOUND;
    i32 r;
    if (ask->inside) {
        so_tags t = { 0 };
        so_reader reader = { &o, read_open, n };
        r = so_tags_read(&reader, &t);
        if (!r) r = t.picture_size ? so_tags_picture(&reader, &t, LARGEST_FILE, out, size) : SOTTO_NOT_FOUND;
        so_tags_free(&t);
    } else {
        r = !n || n > LARGEST_FILE ? SOTTO_BAD_FILE : (*out = so_alloc((size_t)n, 1)) ? SOTTO_OK : SOTTO_NO_MEMORY;
        while (!r && *size < n) {
            i64 got = read_open(&o, *size, *out + *size, (size_t)n - *size);
            if (got <= 0 || (u64)got > n - *size) r = SOTTO_BAD_FILE; else *size += (size_t)got;
        }
    }
    p->env.files->close(p->env.files_user, o.file);
    return r;
}

static bool cached(so_pictures *p, u64 key, u32 variant, u8 **out, size_t *size) { return p->env.cache && so_cache_get(p->env.cache, key, variant, out, size); }
static u32 side_to_fetch(u32 side) { return side <= 640 ? 640 : side <= 1280 ? 1280 : SIDE_MOST; }

// Returned by make_image: the picture has to be fetched from the server first.
#define FETCH_IT 1
// Makes the picture of a side, from the cache or from the original. in_cache: set when it came from the cache, so that
// it need not be written there.
static i32 make_image(so_pictures *p, const so_picture_ask *ask, const so_original *given, u32 side, so_image *out, bool *in_cache) {
    u8 *bytes = NULL;
    size_t size = 0;
    if (cached(p, ask->key, side, &bytes, &size)) {
        i32 r = so_image_decode(bytes, size, 0, out);
        so_free(bytes);
        bytes = NULL;
        size = 0;
        if (!r) { *in_cache = true; return SOTTO_OK; }
    }
    if (cached(p, ask->key, HOPELESS, &bytes, &size)) { so_free(bytes); return SOTTO_BAD_FILE; }
    i32 r = SOTTO_OK;
    if (!given && ask->remote) {
        bool found = false;
        for (u32 s = side_to_fetch(side); s <= SIDE_MOST && !(found = cached(p, ask->key, ORIGINAL + s, &bytes, &size));
            s = s == 640 ? 1280 : s == 1280 ? SIDE_MOST : SIDE_MOST + 1) {}
        if (!found) return FETCH_IT;
    } else if (!given && (r = load_original(p, ask, &bytes, &size)) && p->env.cache) {
        // The file is out of reach, for example on a drive that is not plugged in. A larger picture that was kept will do.
        u8 *kept;
        size_t n;
        u32 larger = so_cache_above(p->env.cache, ask->key, side, SIDE_MOST);
        if (larger && cached(p, ask->key, larger, &kept, &n)) { so_free(bytes); bytes = kept; size = n; r = SOTTO_OK; }
    }
    double begun = so_now();
    if (!r) r = so_image_decode_until(given ? given->bytes : bytes, given ? given->size : size, side, &p->stop, out);
    if (r == SOTTO_BAD_FILE && so_now() - begun > LONG && p->env.cache) so_cache_put(p->env.cache, ask->key, HOPELESS, "", 1);
    so_free(bytes);
    return r;
}
// Writes a picture to the cache as JPEG. If out is given, it also returns the bytes, which the caller frees.
static void keep(so_pictures *p, const so_picture_ask *ask, u32 variant, const so_image *image, u8 **out, size_t *size) {
    u8 *bytes = NULL;
    size_t n = 0;
    if (!so_image_jpeg(image, QUALITY, &bytes, &n) && p->env.cache) so_cache_put(p->env.cache, ask->key, variant, bytes, n);
    if (out) { *out = bytes; *size = n; } else so_free(bytes);
}
// A look is always made from the small file, even the first time, so that it never changes.
static i32 make_look(so_pictures *p, const so_picture_ask *ask, const so_original *given, bool light, so_block *b) {
    so_image image = { 0 };
    bool in_cache = false;
    i32 r = make_image(p, ask, given, LOOK_SIDE, &image, &in_cache);
    if (!r && !in_cache) {
        u8 *bytes = NULL;
        size_t size = 0;
        if (!given || given->whole) keep(p, ask, LOOK_SIDE, &image, &bytes, &size); else so_image_jpeg(&image, QUALITY, &bytes, &size);
        so_free(image.rgba);
        image.rgba = NULL;
        r = bytes ? so_image_decode(bytes, size, 0, &image) : SOTTO_NO_MEMORY;
        so_free(bytes);
    }
    if (!r && !(b->look = so_alloc(1, sizeof *b->look))) r = SOTTO_NO_MEMORY;
    if (!r && !color_engine_look_of(image.rgba, image.width, image.height, light, b->look)) r = SOTTO_BAD_FILE;
    so_free(image.rgba);
    b->bytes = sizeof *b->look;
    return r;
}

bool so_pictures_step(so_pictures *p) {
    so_lock(&p->lock);
    u16 i = p->first;
    while (i != NONE && p->wishes[i].state != WANTED && !(p->wishes[i].state == LATER && p->fetches < FETCHES)) i = p->wishes[i].after;
    if (i == NONE || p->stop) { so_unlock(&p->lock); return false; }
    // The entry stays in its place, and its request does not change, while it is being made.
    so_wish *w = &p->wishes[i];
    const so_picture_ask *ask = &w->ask;
    so_original *given = w->original;
    u32 what = w->what, side = what & 0xffff, cleared = __atomic_load_n(&p->cleared, __ATOMIC_ACQUIRE);
    u64 key = ask->key;
    w->original = NULL;
    change(p, w, MAKING);
    so_unlock(&p->lock);

    so_block *b = block_new();
    bool in_cache = false;
    i32 r = !b ? SOTTO_NO_MEMORY : side ? make_image(p, ask, given, side, &b->image, &in_cache) : make_look(p, ask, given, what == LOOK_LIGHT, b);
    bool sure = !given || given->whole;
    original_release(given);
    // The entry is only ready when the file is there.
    if (!r && what & AS_FILE) {
        char path[4096];
        if (!in_cache) keep(p, ask, side, &b->image, NULL, NULL);
        if (!p->env.cache || !so_cache_path(p->env.cache, ask->key, side, ".jpg", path, sizeof path)) r = SOTTO_NO_SPACE;
        in_cache = true;
        so_free(b->image.rgba);
        b->image = (so_image){ 0 };
    }
    if (!r && b->image.rgba) b->bytes = (size_t)b->image.width * b->image.height * 4;
    bool write = !r && side && !in_cache && sure && p->env.cache;
    if (write) __atomic_add_fetch(&b->refs, 1, __ATOMIC_RELAXED); // the picture is shown first and written to the cache after that

    so_lock(&p->lock);
    so_picture_ask copy = { .key = ask->key, .cover = ask->cover, .remote = ask->remote, .source = ask->source };
    bool quiet = w->quiet, fetch = r == FETCH_IT;
    if (fetch && !(copy.from = copy_text(ask->from))) { fetch = false; r = SOTTO_NO_MEMORY; }
    if (fetch) {
        // Another entry with this key may already be waiting for a picture that is large enough.
        for (u16 j = p->first; j != NONE; j = p->wishes[j].after)
            if (p->wishes[j].state == FETCHING && p->wishes[j].ask.key == ask->key && side_to_fetch(p->wishes[j].what & 0xffff) >= side_to_fetch(side))
                fetch = false;
        fetch &= !quiet;
        bool later = fetch && p->fetches >= FETCHES;
        change(p, w, quiet ? FAILED : later ? LATER : FETCHING);
        fetch &= !later;
        p->fetches += fetch;
        w->renewed = p->renewed;
    } else {
        w->problem = r;
        w->seen = so_now();
        w->failed_at = r ? w->seen : 0;
        change(p, w, r ? FAILED : READY);
        if (!r) { w->block = b; p->bytes += b->bytes; b = NULL; }
    }
    so_block *shown = write ? w->block : NULL;
    trim(p);
    // Whoever still waits for a dropped entry has to ask again, but only when there is room. At once, it would just
    // push out other entries, without end.
    bool room = p->missed && p->wanted + p->later < WANTED_MOST / 2;
    p->missed &= !room;
    so_unlock(&p->lock);
    block_release(b);
    if (fetch) p->env.fetch(p->env.user, &copy, side_to_fetch(side));
    else if (r != FETCH_IT && !quiet) p->env.ready(p->env.user, copy.cover);
    if (room) p->env.ready(p->env.user, 0);
    if (write) { keep(p, &copy, side, &shown->image, NULL, NULL); block_release(shown); }
    // The cache was cleared in the meantime, and this picture may have been written after that.
    if (p->env.cache && cleared != __atomic_load_n(&p->cleared, __ATOMIC_ACQUIRE)) so_cache_forget(p->env.cache, key);
    so_free((void *)copy.from);
    return true;
}

static void run(void *user) {
    so_pictures *p = user;
    for (;;) {
        while (so_pictures_step(p)) {}
        so_lock(&p->lock);
        while (!p->stop && !p->wanted && !(p->later && p->fetches < FETCHES)) so_cond_wait(&p->more, &p->lock, trim(p));
        bool stop = p->stop;
        so_unlock(&p->lock);
        if (stop) return;
    }
}

// ---- Asking ----
// Called with the lock held. Returns the entry, moved to the front of the list; a new one is wanted. NULL: no memory,
// or all entries are being worked on. dropped: set when a wanted entry had to go.
static so_wish *wish(so_pictures *p, const so_picture_ask *ask, u32 what, bool *dropped) {
    u16 i = find(p, ask->key, what);
    if (i != NONE) {
        so_wish *w = &p->wishes[i];
        take_out(p, i);
        put_first(p, i);
        w->seen = so_now();
        w->quiet = false;
        // Two albums share this picture. If it is not finished yet, both have to be told: cover 0.
        if (w->ask.cover != ask->cover) w->ask.cover = w->state == READY || w->state == FAILED ? ask->cover : 0;
        // Whether the problem may pass: a drive may be back, for example.
        bool passes = w->problem != SOTTO_BAD_FILE && (w->problem != SOTTO_NOT_FOUND || !w->ask.remote);
        i32 wait = w->problem == SOTTO_SIGN_IN ? TRY_LATER : TRY_AGAIN;
        if (w->state == FAILED && passes && so_now() - w->failed_at > wait) { w->problem = SOTTO_OK; change(p, w, WANTED); so_cond_signal(&p->more); }
        return w;
    }
    if (p->wanted >= WANTED_MOST) { give_up(p, oldest(p, WANTED)); *dropped = true; }
    if (p->later >= WANTED_MOST) { give_up(p, oldest(p, LATER)); *dropped = true; }
    if (p->free == NONE) {
        u16 old = oldest(p, FREE);
        if (old == NONE) return NULL;
        *dropped |= p->wishes[old].state == WANTED || p->wishes[old].state == LATER;
        give_up(p, old);
    }
    char *from = copy_text(ask->from);
    if (!from) return NULL;
    i = p->free;
    so_wish *w = &p->wishes[i];
    p->free = w->next;
    u16 *bucket = &p->bucket[bucket_of(ask->key, what)];
    *w = (so_wish){ .ask = *ask, .what = what, .next = *bucket };
    w->ask.from = from;
    *bucket = i;
    put_first(p, i);
    change(p, w, WANTED);
    while (p->thread_count < p->threads_wanted && p->thread_count < p->wanted)
        if (!so_thread_start(&p->threads[p->thread_count], run, p, "sotto pictures", SO_PRIORITY_NORMAL)) break; else p->thread_count++;
    so_cond_signal(&p->more);
    return w;
}
// When this returns 1, the lock is still held.
static i32 ask_for(so_pictures *p, const so_picture_ask *ask, u32 what, so_wish **out) {
    bool dropped = false;
    so_lock(&p->lock);
    so_wish *w = *out = wish(p, ask, what, &dropped);
    i32 r = !w ? SOTTO_NO_MEMORY : w->state == READY ? 1 : w->state == FAILED ? w->problem : 0;
    if (r == 1) w->taken = true;
    p->missed |= dropped;
    if (r != 1) so_unlock(&p->lock);
    return r;
}

i32 so_pictures_cover(so_pictures *p, const so_picture_ask *ask, u32 side, sotto_picture *out) {
    so_wish *w;
    *out = (sotto_picture){ 0 };
    if (!side) return SOTTO_BAD_ARGUMENT;
    i32 r = ask_for(p, ask, SO_MIN(side, SIDE_MOST), &w);
    if (r != 1) return r;
    __atomic_add_fetch(&w->block->refs, 1, __ATOMIC_RELAXED);
    *out = (sotto_picture){ w->block->image.width, w->block->image.height, w->block->image.rgba, w->block };
    so_unlock(&p->lock);
    return 1;
}
SOTTO_API void sotto_free_picture(sotto_picture *picture) {
    if (!picture) return;
    block_release(picture->held);
    *picture = (sotto_picture){ 0 };
}

_Static_assert(sizeof(sotto_look) == sizeof(color_engine_look) && SOTTO_BACKDROP_SIDE == COLOR_ENGINE_SIDE &&
        offsetof(sotto_look, backdrop) == offsetof(color_engine_look, backdrop),
    "sotto.h");
i32 so_pictures_look(so_pictures *p, const so_picture_ask *ask, bool light, sotto_look *out) {
    so_wish *w;
    // This is rare, and takes less than a millisecond.
    if (!ask) { color_engine_look_of((const u8[4]){ 128, 128, 128, 255 }, 1, 1, light, (color_engine_look *)out); return 1; }
    i32 r = ask_for(p, ask, light ? LOOK_LIGHT : LOOK_DARK, &w);
    if (r != 1) return r;
    memcpy(out, w->block->look, sizeof *out);
    so_unlock(&p->lock);
    return 1;
}

i32 so_pictures_file(so_pictures *p, const so_picture_ask *ask, u32 side, char *path, size_t room) {
    so_wish *w;
    if (!side || !p->env.cache) return side ? SOTTO_NOT_SUPPORTED : SOTTO_BAD_ARGUMENT;
    side = SO_MIN(side, SIDE_MOST);
    if (so_cache_given(p->env.cache, ask->key, side, ".jpg", path, room)) return 1;
    i32 r = ask_for(p, ask, AS_FILE | side, &w);
    if (r != 1) return r;
    so_unlock(&p->lock);
    if (so_cache_given(p->env.cache, ask->key, side, ".jpg", path, room)) return 1; // made a moment ago
    // The file was made but is not there: 16 others came since, or someone deleted it. Make it once more.
    so_lock(&p->lock);
    u16 i = find(p, ask->key, AS_FILE | side);
    if (i != NONE && p->wishes[i].state == READY) {
        w = &p->wishes[i];
        change(p, w, WANTED);
        block_release(w->block); // its size is 0, so p->bytes stays the same
        w->block = NULL;
        so_cond_signal(&p->more);
    }
    so_unlock(&p->lock);
    return 0;
}

// False when an answer without a length was cut off. Such a picture is shown as far as it goes, but not kept.
static bool is_whole(const u8 *b, size_t size) {
    bool jpeg = size > 2 && b[0] == 0xff && b[1] == 0xd8, png = size > 4 && !memcmp(b, "\x89PNG", 4);
    size_t end = jpeg ? 2 : 4;
    if (!jpeg && !png) return true;
    for (size_t i = size - end, k = 0; k < 4096; i--, k++) { if (!memcmp(b + i, jpeg ? "\xff\xd9" : "IEND", end)) return true; if (!i) break; }
    return false;
}
void so_pictures_give(so_pictures *p, u64 key, u32 side, i32 problem, const void *bytes, size_t size) {
    so_original *o = NULL;
    if (!problem && (!size || size > LARGEST_FILE)) problem = SOTTO_BAD_FILE;
    if (!problem && !(o = so_resize(NULL, 1, sizeof *o + size))) problem = SOTTO_NO_MEMORY;
    if (o) {
        o->refs = 1;
        o->size = size;
        o->whole = is_whole(bytes, size);
        memcpy(o->bytes, bytes, size);
        if (p->env.cache && o->whole) so_cache_put(p->env.cache, key, ORIGINAL + side, bytes, size);
    }
    sotto_id cover = 0;
    u32 failed = 0;
    so_lock(&p->lock);
    for (u16 i = p->first; i != NONE; i = p->wishes[i].after) {
        so_wish *w = &p->wishes[i];
        if (w->state != FETCHING || w->ask.key != key || side_to_fetch(w->what & 0xffff) > side) continue;
        if (problem) {
            w->problem = problem == SOTTO_SIGN_IN && w->renewed != p->renewed ? SOTTO_NO_CONNECTION : problem;
            w->failed_at = so_now();
            change(p, w, FAILED);
            if (!w->quiet) {
                cover = w->ask.cover;
                failed++;
            }
        } else {
            __atomic_add_fetch(&o->refs, 1, __ATOMIC_RELAXED);
            w->original = o;
            change(p, w, WANTED);
        }
    }
    p->fetches--;
    so_cond_all(&p->more);
    so_unlock(&p->lock);
    original_release(o);
    if (failed) p->env.ready(p->env.user, cover);
}

// ---- The rest ----
void so_pictures_drop(so_pictures *p) {
    so_lock(&p->lock);
    for (u16 i = p->first, after; i != NONE; i = after) {
        after = p->wishes[i].after;
        if (p->wishes[i].state == WANTED || p->wishes[i].state == LATER || p->wishes[i].state == FETCHING) give_up(p, i); else p->wishes[i].quiet = true;
    }
    so_unlock(&p->lock);
}
void so_pictures_again(so_pictures *p) {
    so_lock(&p->lock);
    p->renewed++;
    for (u16 i = p->first; i != NONE; i = p->wishes[i].after) if (p->wishes[i].problem == SOTTO_SIGN_IN) p->wishes[i].failed_at = -TRY_LATER;
    so_unlock(&p->lock);
}
void so_pictures_rest(so_pictures *p) {
    so_lock(&p->lock);
    for (u16 i; (i = oldest(p, READY)) != NONE;) give_up(p, i);
    so_unlock(&p->lock);
}

void so_pictures_clear(so_pictures *p) {
    so_pictures_rest(p);
    __atomic_add_fetch(&p->cleared, 1, __ATOMIC_ACQ_REL);
    if (p->env.cache) so_cache_clear(p->env.cache); // what cannot be deleted now is not given out, and is deleted by a later call
}

so_pictures *so_pictures_new(const so_pictures_env *env, u32 threads, size_t keep_bytes, size_t most_bytes) {
    so_pictures *p = so_alloc(1, sizeof *p);
    if (!p) return NULL;
    p->env = *env;
    p->keep_bytes = keep_bytes;
    p->most_bytes = SO_MAX(keep_bytes, most_bytes);
    p->threads_wanted = SO_MIN(threads, (u32)SO_LEN(p->threads));
    p->first = p->last = NONE;
    for (u32 i = 0; i < ENTRIES; i++) { p->bucket[i] = NONE; p->wishes[i].next = i + 1 < ENTRIES ? (u16)(i + 1) : NONE; }
    so_mutex_init(&p->lock);
    so_cond_init(&p->more);
    return p;
}
void so_pictures_free(so_pictures *p) {
    if (!p) return;
    so_lock(&p->lock);
    __atomic_store_n(&p->stop, true, __ATOMIC_RELAXED); // decoders read it without the lock
    so_cond_all(&p->more);
    so_unlock(&p->lock);
    for (u32 i = 0; i < p->thread_count; i++) so_thread_join(&p->threads[i]);
    while (p->first != NONE) give_up(p, p->first);
    so_cond_free(&p->more);
    so_mutex_free(&p->lock);
    so_free(p);
}
