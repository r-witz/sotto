// Loading, cache and downloads of music files; the declarations are in stream.h. An entry is one file: the list of the
// parts that are here, up to two requests, and any number of readers.
// The thread of so_net_turn starts and stops requests (tick), the thread of the host writes what comes in, and a worker
// thread puts finished files in their place. One lock covers everything. It is given back while music is read from or
// written to the disk and while the network or a callback is called. Only short work on files, such as opening or
// deleting one, is done with the lock, and so is fetch_now in manual mode.
#include "stream.h"
#include "files.h"
#include "pieces.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#define UNKNOWN AE_UNKNOWN
#if defined(SO_TEST)
u32 so_stream_test_k = 1024;  // tests make this small, and with it all the sizes below
#define SO_STREAM_K so_stream_test_k
#else
#define SO_STREAM_K 1024
#endif
#define SMALL (256u * SO_STREAM_K)     // the first request after a jump: often only a few bytes are wanted there
#define SOON (512u * SO_STREAM_K)      // a reader waits for a running request that is no further than this from the wanted byte
#define SETTLED (64u * SO_STREAM_K)    // after this many bytes read in a row the reader has settled, and the main request moves to it
#define BLOCK (256u * SO_STREAM_K)     // size of a block in memory, used when the disk cannot take the data
#define MOST_MEMORY (256u * 1024 * SO_STREAM_K)
#define SAVE_EACH (8u * 1024 * SO_STREAM_K) // the map of a download is saved after this much, so a power cut loses no more
#define LATER 300000          // ms until a download that failed for lack of a connection or of space gets one more try
#define PATIENCE 60000        // ms that a read waits without any progress
#define JUST_NOW 3000         // ms after a failed request in which other files are not asked for, if the server is known to be away
#define UNUSED 8              // how many unfinished files without readers are kept, in case somebody comes back to them

typedef struct range { u64 from, to; } range;
typedef struct entry entry;
typedef struct line {         // a request
    entry *of;
    u64 id, from, at, to;     // at: where the next byte goes; to: the end, UNKNOWN for whatever comes
    u64 had;                  // bytes of the file that were here when it began
    u32 version, renewed;
    double since;             // when it began
    i32 problem;
    bool begun, again;        // again: the server ignored the range and sends the whole file, so the bytes that we have must match
    so_pieces *pieces;        // set instead of id for a file that comes in pieces
    bool open_end;            // the server did not say how long the answer is, so an answer that was cut off looks complete
} line;

struct entry {
    entry *next, *same;       // next: in the list of all entries; same: in the same slot of the hash table
    so_streams *home;
    u64 name;
    so_stream_from from;
    // size: UNKNOWN until the server has told it; got: bytes that are here; saved: how many of them the map on the disk
    // knows.
    u64 size, got, saved;
    char tag[128];            // ETag or Last-Modified of this version of the file on the server
    // version goes up when the file has changed on the server, as bytes of two versions must never be mixed. mapped:
    // the version that the map on the disk belongs to.
    u32 version, mapped;
    u64 shown;                // got while the entry is closed, for display
    intptr_t file;
    range *have; u32 ranges, room; // sorted, never touching
    u8 **memory; u32 blocks;  // blocks that are not on the disk; NULL for the others
    line *main, *side;
    u64 cut;                  // the length of a download that may have ended too early
    u64 pos, row;             // pos: where the last read ended; row: bytes read in a row up to there
    double progress, retry_at, used, again_at; // again_at: when a failed download gets one more try
    double mute;              // manual mode: fetch_now does not try before this time
    double wanted;            // manual mode: until this time somebody without a reader waits for the file and will ask again
    u32 readers, waiting, fails;
    i32 problem;
    bool seen, open, whole, kept; // seen: we know what the disk has of it; whole: under its final name; kept: in the folder of downloads
    bool keep, prefetch, gone; // gone: its file was deleted, and only readers still use it
    bool dropped;             // dropped while the worker was putting it in its place
    bool old;                 // the bytes are from before a restart: usable only if the server still has the same file
    bool ranges_work, no_ranges, unsure, working, stuck, tell;
};

struct so_streams {
    const so_stream_disk *disk;
    so_net *net;
    char *cache, *keep;
    u64 most;
    bool manual, metered, poked, closing, started, tidy; // tidy: the cache may be too large
    so_mutex lock;
    so_cond news, work;       // news: for readers; work: for the worker thread
    so_thread thread;
    // all: in the order in which they were asked for; end: where the next one goes; slots: a hash table by name with
    // mask + 1 slots.
    entry *all, **end, **slots;
    u32 count, mask;
    u64 poke, timer;
    u32 renewed;              // counts the calls of so_streams_retry: a refusal of an older request is then ignored
    void (*changed)(void *user, u64 name);
    void (*answer)(void *user, bool answered, double silent);
    void *user, *answer_user;
    bool lost;                // the server cannot be reached, see so_streams_connected
    double failed_at;         // when a request last got no answer
    double asked_at;          // the last call of so_streams_ask
};

#if defined(SO_TEST)
void (*so_stream_test_wait)(void *user);
void *so_stream_test_user;
void (*so_stream_test_poke)(void);
extern double so_test_skip; extern bool so_test_still;
#define so_now() ((so_test_still ? 0 : so_now()) + so_test_skip)
#endif

static void tick(void *user);
// Only this function clears the mark. A tick of the timer may come while this call still waits; if that cleared the
// mark, there would be two.
static void poked(void *user) {
    so_streams *s = user;
    so_lock(&s->lock);
    s->poked = false;
    so_unlock(&s->lock);
    tick(s);
}
// Starts a tick soon. From any thread, without the lock.
static void poke(so_streams *s) {
    so_lock(&s->lock);
    bool first = !s->poked && !s->closing;
    s->poked |= first;
    so_unlock(&s->lock);
    if (!first) return;
    u64 id = so_net_later(s->net, 0, poked, s);
#if defined(SO_TEST)
    if (so_stream_test_poke) so_stream_test_poke();
#endif
    so_lock(&s->lock);
    if (id) s->poke = SO_MAX(s->poke, id); else s->poked = false; // two threads may be here at once; the later call is the one that still has to run
    so_unlock(&s->lock);
}

// ---- Which bytes are here ----
static u32 range_after(const entry *e, u64 at) { // the first range that ends after `at`
    u32 low = 0, high = e->ranges;
    while (low < high) { u32 mid = (low + high) / 2; if (e->have[mid].to > at) high = mid; else low = mid + 1; }
    return low;
}
static u64 here(const entry *e, u64 at) { // how many bytes in a row are here from `at` on
    if (e->whole) return at < e->size ? e->size - at : 0;
    u32 i = range_after(e, at);
    return i < e->ranges && e->have[i].from <= at ? e->have[i].to - at : 0;
}
// Returns the end of the gap that contains `at`, a missing byte.
static u64 gap_end(const entry *e, u64 at) { u32 i = range_after(e, at); return i < e->ranges ? e->have[i].from : e->size; }
static bool complete(const entry *e) { return e->got == e->size; }
static u64 missing(const entry *e, u64 at) { // the first missing byte from `at` on, else from the start on; UNKNOWN: none
    if (complete(e)) return UNKNOWN;
    at += here(e, at);
    if (at < e->size) return at;
    at = here(e, 0);
    return at < e->size ? at : UNKNOWN;
}
static bool add_range(entry *e, u64 from, u64 to) { // false: no memory, and the bytes do not count as here
    u32 first = 0;
    while (first < e->ranges && e->have[first].to < from) first++;
    u32 last = first;
    range r = { from, to };
    u64 old = 0;
    for (; last < e->ranges && e->have[last].from <= to; last++) {
        r.from = SO_MIN(r.from, e->have[last].from);
        r.to = SO_MAX(r.to, e->have[last].to);
        old += e->have[last].to - e->have[last].from;
    }
    if (last == first && !so_reserve(&e->have, &e->room, (u64)e->ranges + 1)) return false;
    memmove(e->have + first + 1, e->have + last, (size_t)(e->ranges - last) * sizeof *e->have);
    e->have[first] = r;
    e->ranges += first + 1 - last;
    e->got += r.to - r.from - old;
    return true;
}

// ---- Files ----
static bool copy_text(char **to, const char *text) { so_line l = { 0 }; so_line_add(&l, text); return (*to = so_line_take(&l)) != NULL; }
static char *path_of(const so_streams *s, bool kept, u64 name, const char *end) {
    so_line l = { 0 };
    char t[20];
    so_line_add(&l, kept ? s->keep : s->cache);
    snprintf(t, sizeof t, "/%016llx", (unsigned long long)name);
    so_line_add(&l, t);
    so_line_add(&l, end);
    return so_line_take(&l);
}
static void remove_file(so_streams *s, bool kept, u64 name, const char *end) {
    char *path = path_of(s, kept, name, end);
    if (path) s->disk->remove(s->disk->user, path);
    so_free(path);
}
static i32 open_file(so_streams *s, bool kept, u64 name, const char *end, bool fresh, intptr_t *file, u64 *size) {
    char *path = path_of(s, kept, name, end);
    i32 r = path ? s->disk->open(s->disk->user, path, fresh, file, size) : SOTTO_NO_MEMORY;
    // Somebody deleted the cache, folder included.
    if (r == SOTTO_NOT_FOUND && fresh && !kept && s->disk == &so_system_stream_disk && !so_folder_make(s->cache))
        r = s->disk->open(s->disk->user, path, fresh, file, size);
    if (!r && !fresh && !*end && !kept) s->disk->touch(s->disk->user, path);
    so_free(path);
    return r;
}
static void close_file(entry *e) { if (e->open) e->home->disk->close(e->home->disk->user, e->file); e->open = false; }

// The map of an unfinished file: {"size": 1, "tag": "", "have": [0, 100, 200, 300]}, a line break and a checksum. It
// only lists bytes that were on the disk before the map was written.
static char *write_map(const entry *e, u32 *size) {
    so_line l = { 0 };
    so_line_add(&l, "{\"size\":");
    so_line_int(&l, (i64)e->size);
    so_line_add(&l, ",\"tag\":");
    so_line_json(&l, so_str_of(e->tag));
    so_line_add(&l, ",\"have\":[");
    for (u32 i = 0; i < e->ranges; i++) {
        if (i) so_line_add(&l, ",");
        so_line_int(&l, (i64)e->have[i].from);
        so_line_add(&l, ",");
        so_line_int(&l, (i64)e->have[i].to);
    }
    so_line_add(&l, "]}");
    u32 sum = so_crc32(0, l.at, l.size);
    so_line_add(&l, "\n");
    so_line_int(&l, sum);
    *size = l.size;
    return so_line_take(&l);
}
static bool read_map(entry *e, const char *text, u32 size, u64 on_disk) {
    const char *end = size ? memchr(text, '\n', size) : NULL;
    if (!end) return false;
    so_json j = so_json_open(end, (size_t)(text + size - end));
    if (so_json_int(&j) != so_crc32(0, text, (size_t)(end - text))) return false;
    j = so_json_open(text, (size_t)(end - text));
    so_str key;
    bool good = true;
    if (so_json_object(&j)) while (so_json_key(&j, &key)) {
        if (so_str_same(key, SO_STR("size"))) e->size = (u64)so_json_int(&j);
        else if (so_str_same(key, SO_STR("tag"))) {
            char room[sizeof e->tag];
            so_str t = so_json_string(&j, room, sizeof room - 1);
            snprintf(e->tag, sizeof e->tag, "%.*s", (int)t.size, t.at);
        }
        else if (so_str_same(key, SO_STR("have")) && so_json_array(&j)) while (so_json_item(&j)) {
            u64 from = (u64)so_json_int(&j), to = so_json_item(&j) ? (u64)so_json_int(&j) : 0;
            good = good && from < to && to <= on_disk && add_range(e, from, to);
        }
        else so_json_skip(&j);
    }
    if (!good || !so_json_done(&j) || !e->ranges || e->have[e->ranges - 1].to > e->size) return false;
    if (!complete(e)) return true;
    // Everything is here. One byte is asked for again, to learn whether the server still has the same file.
    range *last = &e->have[0];
    e->got--;
    return --last->to > last->from;
}

static void forget_bytes(entry *e) {
    for (u32 i = 0; i < e->blocks; i++) so_free(e->memory[i]);
    so_free(e->memory);
    e->memory = NULL;
    e->blocks = e->ranges = 0;
    e->got = e->saved = 0;
    e->size = UNKNOWN;
    e->tag[0] = 0;
    e->ranges_work = e->no_ranges = e->unsure = e->stuck = e->old = false;
}

// Finds the file on the disk and what is there of it. With the lock.
static void open_entry(entry *e) {
    so_streams *s = e->home;
    u64 size;
    if (e->seen) return;
    e->seen = true;
    e->size = UNKNOWN;
    if (e->mapped != e->version) { e->mapped = e->version; remove_file(s, false, e->name, ".map"); } // what the disk has belongs to an older version
    for (u32 kept = 2; kept--;) if (!open_file(s, kept, e->name, "", false, &e->file, &size)) {
        e->open = e->whole = true;
        e->kept = kept;
        e->size = e->got = size;
        return;
    }
    intptr_t map;
    if (!open_file(s, false, e->name, ".map", false, &map, &size)) {
        char *text = size && size < 1u << 20 ? so_alloc((size_t)size, 1) : NULL;
        u64 on_disk = 0;
        bool good = text && s->disk->read(s->disk->user, map, 0, text, (size_t)size);
        s->disk->close(s->disk->user, map);
        good = good && !open_file(s, false, e->name, ".part", false, &e->file, &on_disk);
        e->open = good;
        if (good && read_map(e, text, (u32)size, on_disk)) { so_free(text); e->saved = e->got; e->old = true; return; }
        so_free(text);
        close_file(e);
        forget_bytes(e);
    }
    // Also a map that could not be opened just now: it would list bytes that the new file does not have.
    remove_file(s, false, e->name, ".map");
    e->open = !open_file(s, false, e->name, ".part", true, &e->file, &size); // if this fails, the data goes to memory
}

static entry **slot_of(const so_streams *s, u64 name) { return &s->slots[(name * 0x9e3779b97f4a7c15u >> 32) & s->mask]; }
static entry *find(so_streams *s, u64 name) { for (entry *e = *slot_of(s, name); e; e = e->same) if (e->name == name && !e->gone) return e; return NULL; }
static bool more_slots(so_streams *s, u32 count) { // count is a power of two. false: no memory, and the old table stays in use
    entry **slots = so_alloc(count, sizeof *slots);
    if (!slots) return false;
    so_free(s->slots);
    s->slots = slots;
    s->mask = count - 1;
    for (entry *e = s->all, **at; e; e = e->next) { at = slot_of(s, e->name); e->same = *at; *at = e; }
    return true;
}
static void take_out(so_streams *s, entry **p) { // removes *p from the list and the table; the caller frees it
    entry *e = *p, **at = slot_of(s, e->name);
    while (*at != e) at = &(*at)->same;
    *at = e->same;
    if (!(*p = e->next)) s->end = p;
    s->count--;
}
static entry *get(so_streams *s, const so_stream_from *from) { // finds the entry or makes a new one; NULL: no memory
    entry *e = find(s, from->name);
    if (!e) {
        e = so_alloc(1, sizeof *e);
        if (!e) return NULL;
        e->home = s;
        e->name = from->name;
        e->size = UNKNOWN;
        *s->end = e;
        s->end = &e->next;
        entry **at = slot_of(s, e->name);
        e->same = *at;
        *at = e;
        if (++s->count > s->mask) more_slots(s, 2 * (s->mask + 1));
    }
    e->from = *from;
    e->used = so_now();
    if (e->used < e->wanted) return e; // somebody only asks again: the problem and the waiting time stay
    e->problem = 0;
    e->fails = 0;
    e->retry_at = 0;
    e->stuck = false;
    return e;
}

// ---- What comes in, on the thread of the host ----
// Writes to blocks in memory. Such a block is complete: what the disk has of it is copied in first.
static i32 to_memory(entry *e, u64 at, const u8 *bytes, size_t size) {
    const so_streams *s = e->home;
    if (at + size > MOST_MEMORY) return SOTTO_NO_SPACE;
    for (size_t n; size; at += n, bytes += n, size -= n) {
        u32 b = (u32)(at / BLOCK), in = (u32)(at % BLOCK);
        n = SO_MIN(size, BLOCK - in);
        if (b >= e->blocks) {
            u8 **more = so_resize(e->memory, (size_t)b + 1, sizeof *more);
            if (!more) return SOTTO_NO_MEMORY;
            memset(more + e->blocks, 0, (b + 1 - e->blocks) * sizeof *more);
            e->memory = more;
            e->blocks = b + 1;
        }
        if (!e->memory[b]) {
            u8 *block = so_alloc(BLOCK, 1);
            if (!block) return SOTTO_NO_MEMORY;
            u64 start = (u64)b * BLOCK, end = start + BLOCK;
            for (u32 i = range_after(e, start); i < e->ranges && e->have[i].from < end; i++) {
                u64 from = SO_MAX(e->have[i].from, start), to = SO_MIN(e->have[i].to, end);
                if (!e->open || !s->disk->read(s->disk->user, e->file, from, block + (from - start), (size_t)(to - from))) {
                    so_free(block);
                    return SOTTO_BAD_FILE;
                }
            }
            e->memory[b] = block;
        }
        memcpy(e->memory[b] + in, bytes, n);
    }
    return SOTTO_OK;
}

// Reads up to *size bytes that are here. The lock is given back while the disk works. false: they could not be read.
static bool fetch(entry *e, u64 at, void *bytes, size_t *size) {
    const so_streams *s = e->home;
    u32 b = (u32)SO_MIN(at / BLOCK, UINT32_MAX);
    if (e->blocks) *size = SO_MIN(*size, (size_t)(BLOCK - at % BLOCK));
    if (b < e->blocks && e->memory[b]) { memcpy(bytes, e->memory[b] + at % BLOCK, *size); return true; }
    if (!e->open) return false;
    so_unlock(&e->home->lock);
    bool good = s->disk->read(s->disk->user, e->file, at, bytes, *size);
    so_lock(&e->home->lock);
    return good;
}

static bool heard(const entry *e) { return e->readers || (e->wanted > 0 && so_now() < e->wanted); }
static bool final(i32 problem) { // asking again will not help
    return problem != SOTTO_NO_CONNECTION && problem != SOTTO_SERVER;
}
static void failed(entry *e, i32 problem) {
    static const u32 wait[] = { 200, 1000, 2000, 4000, 8000, 15000, 30000, 60000 };
    e->retry_at = so_now() + wait[SO_MIN(e->fails, e->waiting ? 3 : (u32)SO_LEN(wait) - 1)];
    e->fails++;
    if (final(problem) || (problem == SOTTO_SERVER && e->fails > 3 && !(e->got && e->readers)) || (!e->readers && e->fails > 10)) {
        e->problem = problem;
        e->tell = true;
    }
}

static void changed(entry *e) { // the file has changed on the server, so what we have is useless
    e->version++;
    e->pos = e->row = 0;
    forget_bytes(e);
    failed(e, SOTTO_NO_CONNECTION); // waits longer each time, in case a server gives every answer another tag
}

static u64 number(const char **at) { // reads the digits at *at; UNKNOWN: there are none
    u64 n = 0;
    const char *from = *at;
    for (; **at >= '0' && **at <= '9' && n < 1ull << 53; ++*at) n = n * 10 + (u64)(**at - '0');
    return *at == from ? UNKNOWN : n;
}
static bool starts(const char *text, const char *with) { return !strncasecmp(text, with, strlen(with)); }

static const char *tag_of(const char *const *headers) { const char *tag = so_header(headers, "ETag"); return *tag ? tag : so_header(headers, "Last-Modified"); }

static i64 code_in(so_json *j) { // {"subsonic-response": {"error": {"code": 40}}}
    so_str key;
    i64 code = 0;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("code"))) code = so_json_int(j);
        else if (so_json_peek(j) == SO_JSON_OBJECT) { i64 inside = code_in(j); if (inside) code = inside; }
        else so_json_skip(j);
    }
    return code;
}
// Subsonic reports its problems with status 200. Navidrome lets nobody in for 20 s after 5 wrong tokens, so a wrong
// token must not be tried again and again.
i32 so_told_in(const void *bytes, size_t size) {
    so_json j = so_json_open(bytes, size);
    i64 code = code_in(&j);
    return code >= 40 && code <= 44 ? SOTTO_SIGN_IN : code == 50 ? SOTTO_NOT_ALLOWED : code == 70 ? SOTTO_NOT_FOUND : SOTTO_SERVER;
}

static i32 begin(line *l, i32 status, const char *const *headers, const void *bytes, size_t size) {
    entry *e = l->of;
    const char *type = so_header(headers, "Content-Type"), *length = so_header(headers, "Content-Length");
    u64 total = UNKNOWN;
    if (strstr(type, "json")) return so_told_in(bytes, size);
    if (starts(type, "text/") || strstr(type, "xml") || strstr(type, "html")) return SOTTO_SERVER;
    if (*so_header(headers, "Content-Encoding") && strcasecmp(so_header(headers, "Content-Encoding"), "identity")) return SOTTO_SERVER;
    if (status == 206) {
        const char *r = so_header(headers, "Content-Range"); // "bytes 0-9/100"
        if (starts(r, "bytes ")) {
            r += 6;
            u64 from = number(&r), last = *r == '-' ? (r++, number(&r)) : UNKNOWN;
            if (from != l->from || last == UNKNOWN || last < from || *r++ != '/') return SOTTO_SERVER;
            if (*r != '*') total = number(&r);
            if (total != UNKNOWN && last >= total) return SOTTO_SERVER;
            l->to = SO_MIN(l->to, last + 1);
        } else { // A browser hides this header of another site. Then we trust that the answer is what we asked for if its length fits.
            u64 n = number(&length);
            if (*r || !n || n == UNKNOWN || (l->to != UNKNOWN && n > l->to - l->from)) return SOTTO_SERVER;
            if (l->to == UNKNOWN) total = l->from + n;
            l->to = l->from + n;
        }
        e->ranges_work = true;
    } else if (status == 200) {
        if (l->from) l->again = true;
        l->from = l->at = 0;
        l->to = total = number(&length);
        e->no_ranges = !starts(so_header(headers, "Accept-Ranges"), "bytes") || l->again;
        l->open_end = total == UNKNOWN && !starts(so_header(headers, "Transfer-Encoding"), "chunked") && starts(so_header(headers, "Connection"), "close");
        if (e->got) l->again = true;
    } else return SOTTO_SERVER;
    char now[sizeof e->tag];
    snprintf(now, sizeof now, "%s", tag_of(headers));
    bool same = !e->got || l->again; // with again, on_part compares the bytes instead
    if (*now && *e->tag) same = !strcmp(now, e->tag);
    else if (total != UNKNOWN && e->size != UNKNOWN) same = total == e->size && !e->old;
    if (!same || (total != UNKNOWN && e->size != UNKNOWN && total != e->size)) { changed(e); return SOTTO_OK; }
    if (*now) memcpy(e->tag, now, sizeof now);
    if (total != UNKNOWN) e->size = total;
    e->old = false;
    return SOTTO_OK;
}

// The largest size that a file may have: a server that never stops sending must not fill the disk.
static u64 most_of(const entry *e) {
    u64 mb = 1024 * (u64)SO_STREAM_K, known = e->from.size;
    return known && known < UNKNOWN / 4 ? SO_MAX(known * 4, 64 * mb) : 1024 * mb;
}
static bool on_part(void *user, i32 status, const char *const *headers, const void *bytes, size_t size) {
    line *l = user;
    entry *e = l->of;
    so_streams *s = e->home;
    const u8 *p = bytes;
    so_lock(&s->lock);
    if (!l->begun && l->version == e->version) l->problem = begin(l, status, headers, bytes, size);
    l->begun = true;
    u64 was_at = l->at;
    while (size && !l->problem && l->version == e->version && l->at < l->to) {
        size_t n = (size_t)SO_MIN((u64)size, l->to - l->at);
        if ((e->size == UNKNOWN ? l->at + n : e->size) > most_of(e)) { l->problem = SOTTO_BAD_FILE; break; }
        u64 old = here(e, l->at);
        if (l->again && old) {
            u8 was[4096];
            n = (size_t)SO_MIN(SO_MIN((u64)n, old), sizeof was);
            if (!fetch(e, l->at, was, &n)) l->problem = SOTTO_BAD_FILE;
            else if (l->version == e->version && memcmp(was, p, n)) changed(e);
            if (l->problem || l->version != e->version) break;
        } else {
            if (l->again) n = (size_t)SO_MIN((u64)n, gap_end(e, l->at) - l->at);
            i32 r = SOTTO_NO_SPACE;
            if (e->open && !e->blocks) {
                so_unlock(&s->lock);
                r = s->disk->write(s->disk->user, e->file, l->at, p, n);
                so_lock(&s->lock);
                if (l->version != e->version) break;
            }
            if (r && e->keep && !heard(e)) { l->problem = r; break; } // a download goes on when there is space again
            if (r) { s->tidy = true; r = to_memory(e, l->at, p, n); }
            if (!r && !add_range(e, l->at, l->at + n)) r = SOTTO_NO_MEMORY;
            if (r) { l->problem = r; break; }
        }
        l->at += n;
        p += n;
        size -= n;
    }
    if (l->at > was_at) e->progress = so_now(); // a wrong answer is no progress
    bool more = !l->problem && l->version == e->version && l->at < l->to;
    so_cond_all(&s->news);
    so_unlock(&s->lock);
    return more;
}

static void on_done(void *user, const so_answer *a) {
    line *l = user;
    entry *e = l->of;
    so_streams *s = e->home;
    so_lock(&s->lock);
    // After 429 the server only wants to be asked less often.
    bool failed_now = (a->problem == SOTTO_NO_CONNECTION && a->status != 429) || a->problem == SOTTO_NOT_TRUSTED, answered = !a->problem && l->begun;
    double silent = so_now() - SO_MAX(l->since, e->progress);
    // What loads in the background says nothing to somebody who presses play, nor does a request from before that.
    if (failed_now && heard(e) && l->since >= s->asked_at) s->failed_at = so_now();
    if (e->main == l) e->main = NULL; else e->side = NULL;
    if (l->version == e->version) {
        i32 problem = l->problem ? l->problem : a->problem;
        // This did not come from the music server, so the file may well be there.
        if ((a->problem == SOTTO_NOT_FOUND || a->problem == SOTTO_NOT_ALLOWED) && !so_from_server(a)) problem = SOTTO_SERVER;
        if (l->renewed != s->renewed && (problem == SOTTO_SIGN_IN || problem == SOTTO_NOT_ALLOWED)) problem = SOTTO_NO_CONNECTION;
        // Was the answer cut off? If the next try ends at the same place, that is the real end.
        if (!problem && l->begun && l->open_end && e->keep && l->at < e->from.size / 10 * 9 && l->at != e->cut) {
            e->cut = l->at;
            problem = SOTTO_NO_CONNECTION;
        }
        // Now we know how long the file is.
        if (!problem && l->begun && l->to == UNKNOWN && l->at) { e->size = l->to = l->at; e->unsure = l->open_end; }
        if (a->status == 416 && l->from) { // the server has nothing from there on: that was the end, or the file is shorter now
            const char *size = so_header(a->headers, "Content-Range"), *tag = tag_of(a->headers);
            bool the_end = e->size == UNKNOWN && here(e, 0) == e->got && starts(size, "bytes */") && strtoull(size + 8, NULL, 10) == e->got;
            if (the_end && *tag && !strcmp(tag, e->tag)) {
                e->size = l->to = l->at = e->got;
                e->old = false;
                problem = 0;
            }
            else changed(e);
        }
        if (e->got >= l->had + SETTLED) e->fails = 0;
        if (l->version != e->version) {}
        else if (problem || l->at != l->to) failed(e, problem ? problem : l->begun ? SOTTO_NO_CONNECTION : SOTTO_SERVER);
        else e->fails = 0;
    }
    so_free(l);
    so_cond_all(&s->news);
    so_unlock(&s->lock);
    if (s->answer && (failed_now || answered)) s->answer(s->answer_user, answered, silent);
    poke(s);
}

static void cancel(so_streams *s, line *l) { if (l->pieces) so_pieces_cancel(l->pieces); else so_net_cancel(s->net, l->id); }

// ---- What is to be done next ----
typedef struct action { enum { NOTHING, OPEN, SHUT, STOP, START, TELL, FREE, WORK } what; entry *e; line *l; u64 from, to; bool side; } action;

static bool brings(const line *l, u64 at) { return l && l->at <= at && at < l->to && at - l->at <= SOON; }
static bool runs(const entry *e) { return e->main || e->side; }
// The rest of this answer may still show that the file has changed.
static bool compares(const entry *e, const line *l) { return l && l->again && l->version == e->version; }
static bool loads(const entry *e) { return !e->whole && !e->problem && !e->gone && (!complete(e) || compares(e, e->main) || compares(e, e->side)); }

static action plan(entry *e, double now, double *until) { // the next action for an entry that may load
    line *m = e->main, *x = e->side;
    if (!e->seen) return (action){ .what = OPEN, .e = e };
    if (now < e->retry_at) { *until = SO_MIN(*until, e->retry_at); return (action){ .what = NOTHING }; }
    if (e->no_ranges && m && x) return (action){ .what = STOP, .e = e, .l = x }; // both bring the whole file
    if (e->no_ranges) return m || x ? (action){ .what = NOTHING } : (action){ .what = START, .e = e, .to = UNKNOWN };
    u64 at = missing(e, e->readers ? e->pos : 0), next = at;
    if (at == UNKNOWN) return (action){ .what = NOTHING };
    if (brings(x, at)) {
        next = missing(e, x->to);
        if (next == at || (next < x->to && next >= x->at)) next = UNKNOWN; // nothing is missing except what x is bringing
    }
    if (next != UNKNOWN && !m) return (action){ .what = START, .e = e, .from = next, .to = gap_end(e, next) };
    if (next != UNKNOWN && e->row >= SETTLED && e->readers && !brings(m, next)) return (action){ .what = STOP, .e = e, .l = m };
    if (e->waiting && !brings(m, at) && !brings(x, at)) {
        if (x) return (action){ .what = STOP, .e = e, .l = x };
        return (action){ .what = START, .e = e, .from = at, .to = SO_MIN(at + SMALL, gap_end(e, at)), .side = true };
    }
    return (action){ .what = NOTHING };
}

static bool in_memory(const entry *e) { return e->blocks || !e->open; } // new bytes go to memory: the disk was full, or there is no file
static bool has_work(const entry *e) { // is there something to do for the worker thread?
    if (!e->seen || e->working || e->gone || e->stuck) return false;
    if (in_memory(e)) return e->keep && !runs(e) && (complete(e) || !heard(e));
    if (e->whole) return e->keep && !e->kept;
    if (e->old) return false;
    return complete(e) ? !runs(e) && (!e->unsure || e->keep) : e->keep && *e->tag && e->got - e->saved >= (runs(e) ? SAVE_EACH : 1);
}

// A download that nobody listens to may only load to the disk, not to memory.
static bool may_load(const entry *e) { return loads(e) && !(e->seen && in_memory(e) && (e->working || (e->keep && !heard(e)))); }

static void free_entry(so_streams *s, entry *e) { // for an entry that is no longer in the list
    close_file(e);
    if (!e->whole && !e->gone && !(e->keep && (e->saved || !e->seen))) { remove_file(s, false, e->name, ".part"); remove_file(s, false, e->name, ".map"); }
    forget_bytes(e);
    so_free(e->have);
    so_free(e);
}

static action next_action(so_streams *s, double *until) {
    double now = so_now();
    bool playing = false, next = false, work = s->tidy;
    u32 downloads = 0, unused = 0;
    entry *oldest = NULL;
    for (entry *e = s->all; e; e = e->next) {
        playing |= heard(e) && loads(e);
        next |= e->prefetch && loads(e);
    }
    for (entry **p = &s->all, *e; (e = *p);) {
        bool may = may_load(e) && (heard(e) || (e->prefetch && !playing) || (e->keep && !playing && !next && !s->metered && downloads < 2));
        downloads += may && !heard(e) && !e->prefetch;
        line *old = e->main && (!may || e->main->version != e->version) ? e->main : e->side && (!may || e->side->version != e->version) ? e->side : NULL;
        if (old) return (action){ .what = STOP, .e = e, .l = old };
        if (!e->keep || (e->problem != SOTTO_NO_CONNECTION && e->problem != SOTTO_SERVER && e->problem != SOTTO_NO_SPACE)) e->again_at = 0;
        else if (!e->again_at) e->again_at = now + LATER;
        else if (now >= e->again_at) {
            e->problem = 0;
            e->fails = 10;
            e->retry_at = e->again_at = 0;
            e->stuck = false;
            e->tell = true;
            p = &s->all;
            downloads = unused = 0;
            oldest = NULL;
            continue;
        }
        if (e->again_at) *until = SO_MIN(*until, e->again_at);
        if (e->tell) { e->tell = false; if (s->changed) return (action){ .what = TELL, .from = e->name }; }
        if (may) { action a = plan(e, now, until); if (a.what) return a; }
        if (may && e->keep && s->changed) *until = SO_MIN(*until, now + 500); // to report the progress
        work |= has_work(e);
        // Thousands of downloads may wait, so their files are closed.
        if (e->keep && !may && e->open && !e->readers && !e->working && !runs(e) && !e->whole && e->got == e->saved &&
            !has_work(e)) return (action){ .what = SHUT, .e = e };
        if (now < e->wanted) *until = SO_MIN(*until, e->wanted);
        if (heard(e) || e->working || (e->prefetch && !e->whole && !e->problem) || (e->keep && !(e->whole && e->kept)) || runs(e) ||
            has_work(e)) { p = &e->next; continue; }
        if (e->gone || e->whole || e->blocks || (!e->seen && !e->problem)) { take_out(s, p); free_entry(s, e); continue; } // nobody comes back to this one
        p = &e->next;
        unused++;
        if (!oldest || e->used < oldest->used) oldest = e;
    }
    if (unused > UNUSED) return (action){ .what = FREE, .e = oldest };
    return (action){ .what = work ? WORK : NOTHING };
}

static void start_line(so_streams *s, const action *a) {
    entry *e = a->e;
    so_lock(&s->lock);
    so_stream_from from = e->from;
    u32 version = e->version;
    bool background = !heard(e), ready = e->mapped == version, open = e->open;
    so_unlock(&s->lock);
    if (!ready) { // the file has changed: remove what is left of the old version
        intptr_t file;
        u64 size;
        remove_file(s, false, from.name, ".map");
        ready = !open_file(s, false, from.name, ".part", true, &file, &size); // this also empties the file that e->file has open
        if (ready) s->disk->close(s->disk->user, file);
        ready |= !open; // without an open file everything goes to memory first
    }
    line *l = ready ? so_alloc(1, sizeof *l) : NULL;
    char *url = l ? from.url(from.user) : NULL, text[64];
    const char *headers[40] = { "Accept-Encoding", "identity", "Range", text };
    u32 n = 4;
    if (a->to == UNKNOWN) snprintf(text, sizeof text, "bytes=%llu-", (unsigned long long)a->from);
    else snprintf(text, sizeof text, "bytes=%llu-%llu", (unsigned long long)a->from, (unsigned long long)a->to - 1);
    for (const char *const *h = from.headers; h && h[0] && n < 38; h += 2) { headers[n++] = h[0]; headers[n++] = h[1]; }
    if (url) {
        so_lock(&s->lock);
        e->mapped = version;
        *l = (line){ .of = e, .from = a->from, .at = a->from, .to = a->to, .had = e->got, .version = e->version, .renewed = s->renewed, .since = so_now() };
        *(a->side ? &e->side : &e->main) = l;
        so_unlock(&s->lock);
        if (from.pieces) l->pieces = so_pieces_ask(s->net, url, from.headers, background, on_part, on_done, l);
        u64 id = from.pieces ? 0 : so_net_ask(s->net, &(so_ask){ .url = url, .headers = headers, .direct = true, .once = true, .background = background, .patience = 12000,
            .part = on_part, .done = on_done, .user = l });
        so_forget_text(url);
        if (from.pieces && l->pieces) return;
        if (id) { l->id = id; return; }
        so_lock(&s->lock);
        *(a->side ? &e->side : &e->main) = NULL;
        so_unlock(&s->lock);
    }
    so_free(l);
    so_lock(&s->lock);
    failed(e, SOTTO_NO_CONNECTION);
    so_unlock(&s->lock);
}

// ---- Finished files: on the worker thread, or inside tick in manual mode ----
static i32 copy_file(entry *e, const char *to) { // used when the downloads are on another disk, where renaming fails
    const so_stream_disk *d = e->home->disk;
    u8 *bytes = so_alloc(BLOCK, 1);
    char *path = path_of(e->home, true, e->name, ".new");
    intptr_t file;
    u64 size;
    i32 r = bytes && path ? d->open(d->user, path, true, &file, &size) : SOTTO_NO_MEMORY;
    if (!r) {
        for (u64 at = 0; !r && at < e->size; at += BLOCK) {
            size_t n = (size_t)SO_MIN(e->size - at, (u64)BLOCK);
            r = d->read(d->user, e->file, at, bytes, n) ? d->write(d->user, file, at, bytes, n) : SOTTO_BAD_FILE;
        }
        if (!r) r = d->sync(d->user, file);
        d->close(d->user, file);
        if (!r) r = d->rename(d->user, path, to);
        if (r) d->remove(d->user, path);
    }
    so_free(bytes);
    so_free(path);
    return r;
}

// Writes the blocks in memory to the disk, which may have space by now. The lock is given back while the disk works,
// but nothing new comes in meanwhile (see may_load).
static i32 memory_to_disk(entry *e) {
    so_streams *s = e->home;
    u64 size;
    i32 r = e->open ? SOTTO_OK : open_file(s, false, e->name, ".part", true, &e->file, &size);
    if (!r) e->open = true;
    for (u32 b = 0; !r && b < e->blocks; b++) if (e->memory[b]) {
        u64 start = (u64)b * BLOCK, end = start + BLOCK;
        for (u32 i = range_after(e, start); !r && i < e->ranges && e->have[i].from < end; i++) {
            u64 from = SO_MAX(e->have[i].from, start), to = SO_MIN(e->have[i].to, end);
            so_unlock(&s->lock);
            r = s->disk->write(s->disk->user, e->file, from, e->memory[b] + (from - start), (size_t)(to - from));
            so_lock(&s->lock);
        }
    }
    for (u32 i = 0; !r && i < e->blocks; i++) so_free(e->memory[i]);
    if (!r) e->blocks = 0;
    return r;
}

static void put_in_place(entry *e) { // gives a finished file its final name; the lock is given back meanwhile
    so_streams *s = e->home;
    bool kept = e->keep, was_whole = e->whole;
    char *from = path_of(s, false, e->name, was_whole ? "" : ".part"), *to = path_of(s, kept, e->name, "");
    so_unlock(&s->lock);
    i32 r = !from || !to ? SOTTO_NO_MEMORY : was_whole ? SOTTO_OK : s->disk->sync(s->disk->user, e->file);
    if (!r && (r = s->disk->rename(s->disk->user, from, to)) && kept && !(r = copy_file(e, to))) s->disk->remove(s->disk->user, from);
    if (!r) remove_file(s, false, e->name, ".map");
    so_free(from);
    so_free(to);
    so_lock(&s->lock);
    e->tell = true;
    if (r) { e->stuck = true; if (kept) e->problem = r; return; }
    e->whole = true;
    e->kept = kept;
    s->tidy = true;
    if ((kept && !e->keep) || e->dropped) { // dropped meanwhile, and perhaps wanted again since
        bool again = e->keep;
        remove_file(s, kept, e->name, "");
        e->gone = true;
        e->keep = e->dropped = false;
        entry *n = again ? get(s, &e->from) : NULL;
        if (n) n->keep = true;
    }
}

static void save_map(entry *e) {
    so_streams *s = e->home;
    const so_stream_disk *d = s->disk;
    u32 size = 0, version = e->version;
    u64 got = e->got, was;
    char *text = write_map(e, &size), *path = path_of(s, false, e->name, ".new"), *to = path_of(s, false, e->name, ".map");
    intptr_t file;
    so_unlock(&s->lock);
    if (text && path && to && !d->sync(d->user, e->file) && !d->open(d->user, path, true, &file, &was)) {
        i32 r = d->write(d->user, file, 0, text, size);
        if (!r) r = d->sync(d->user, file);
        d->close(d->user, file);
        if (r || d->rename(d->user, path, to)) d->remove(d->user, path);
    }
    so_free(text);
    so_free(path);
    so_free(to);
    so_lock(&s->lock);
    if (version == e->version) e->saved = got; // also when saving has failed: it is tried again when more has come in
    else { remove_file(s, false, e->name, ".map"); }
}

typedef struct old_file { char *path; const char *name; u64 size; i64 used; } old_file;
typedef struct old_files { old_file *at; u32 count, room; } old_files;
static void add_old(void *to, const char *path, i32 is_folder, u64 size, i64 modified) {
    old_files *o = to;
    old_file f = { .size = size, .used = modified };
    if (is_folder || !so_reserve(&o->at, &o->room, (u64)o->count + 1) || !copy_text(&f.path, path)) return;
    const char *name = strrchr(f.path, '/');
    f.name = name ? name + 1 : f.path;
    o->at[o->count++] = f;
}
static int by_use(const void *a, const void *b) { const old_file *x = a, *y = b; return (x->used > y->used) - (x->used < y->used); }

// Deletes what a crash has left and, while the cache is too large, the files that were not used for the longest time.
static void tidy(so_streams *s) {
    old_files o = { 0 };
    u64 sum = 0;
    so_unlock(&s->lock);
    s->disk->list(s->disk->user, s->cache, add_old, &o);
    if (o.count) qsort(o.at, o.count, sizeof *o.at, by_use);
    so_lock(&s->lock);
    for (u32 i = 0; i < o.count; i++) { // unfinished downloads do not count
        char *end;
        const entry *e = find(s, strtoull(o.at[i].name, &end, 16));
        if (!(e && e->keep && *end)) sum += o.at[i].size;
    }
    for (u32 i = 0; i < o.count; i++) {
        old_file *f = &o.at[i];
        char *end;
        u64 name = strtoull(f->name, &end, 16);
        bool named = end == f->name + 16, part = named && !strcmp(end, ".part"), half = part || (named && !strcmp(end, ".map")), waste = !named || *end;
        for (u32 k = 0; waste && half && k < o.count; k++) // a .part or a .map is useless without the other
            waste = strncmp(o.at[k].name, f->name, 16) || strcmp(o.at[k].name + 16, part ? ".map" : ".part");
        intptr_t file;
        u64 size;
        // And both are useless beside the finished file.
        for (u32 kept = 0; !waste && half && kept < 2; kept++) if (!open_file(s, kept, name, "", false, &file, &size)) {
            s->disk->close(s->disk->user, file);
            waste = true;
        }
        entry *e = find(s, name);
        bool in_use = e && (e->seen || (e->keep && !waste));
        if ((waste || sum > s->most) && !in_use) { s->disk->remove(s->disk->user, f->path); sum -= f->size; }
    }
    for (u32 i = 0; i < o.count; i++) so_free(o.at[i].path);
    so_free(o.at);
}

static bool work(so_streams *s) { // does one thing, with the lock; false: there was nothing to do
    if (s->tidy) { s->tidy = false; tidy(s); return true; }
    entry *e = s->all;
    while (e && !has_work(e)) e = e->next;
    if (!e) return false;
    e->working = true;
    if (in_memory(e)) {
        i32 r = memory_to_disk(e);
        if (r) { e->stuck = e->tell = true; e->problem = r; }
    }
    else if (e->whole || complete(e)) put_in_place(e);
    else save_map(e);
    e->working = false;
    return true;
}
static void worker(void *user) {
    so_streams *s = user;
    so_lock(&s->lock);
    while (!s->closing) {
        if (!work(s)) { so_cond_wait(&s->work, &s->lock, -1); continue; }
        so_unlock(&s->lock);
        poke(s);
        so_lock(&s->lock);
    }
    so_unlock(&s->lock);
}

static void timed(void *user) { ((so_streams *)user)->timer = 0; tick(user); }
static void tick(void *user) {
    so_streams *s = user;
    double until;
    so_lock(&s->lock);
    for (;;) {
        until = 1e300;
        action a = next_action(s, &until);
        if (a.what == NOTHING) break;
        if (a.what == WORK) {
            if (!s->manual && !s->started) s->started = so_thread_start(&s->thread, worker, s, "sotto files", SO_PRIORITY_LOW);
            if (s->started) { so_cond_signal(&s->work); break; }
            if (!work(s)) break;
            continue;
        }
        if (a.what == FREE) { entry **p = &s->all; while (*p != a.e) p = &(*p)->next; take_out(s, p); free_entry(s, a.e); continue; }
        if (a.what == OPEN) { open_entry(a.e); a.e->tell = a.e->keep; continue; }
        if (a.what == SHUT) {
            entry *e = a.e;
            close_file(e);
            u64 size = e->size;
            e->shown = e->got;
            forget_bytes(e);
            e->size = size;
            e->seen = false;
            continue;
        }
        if (a.what == STOP) { if (a.e->main == a.l) a.e->main = NULL; else a.e->side = NULL; }
        so_unlock(&s->lock);
        if (a.what == STOP) { cancel(s, a.l); so_free(a.l); } // waits until the host has left on_part
        if (a.what == START) start_line(s, &a);
        if (a.what == TELL) s->changed(s->user, a.from);
        so_lock(&s->lock);
    }
    for (entry *e = s->all; e; e = e->next) if (e->keep && runs(e)) e->tell = until < 1e299 && s->changed;
    so_unlock(&s->lock);
    if (s->timer) so_net_cancel(s->net, s->timer);
    double wait = until - so_now();
    s->timer = until < 1e299 ? so_net_later(s->net, (u32)SO_MAX(SO_MIN(wait, 3600000.0), 1.0), timed, s) : 0;
}

// ---- Readers ----
typedef struct reader { entry *of; u32 version; const volatile bool *stop; bool interrupted; } reader;

static bool can_wait(const so_streams *s) {
#if defined(SO_TEST)
    if (so_stream_test_wait) return true;
#endif
    return !s->manual;
}
// Waits until something may have changed. false: the reader was stopped, or nothing has come for too long.
static bool wait_for_news(reader *r, double since) {
    entry *e = r->of;
    so_streams *s = e->home;
    if (r->interrupted || (r->stop && __atomic_load_n(r->stop, __ATOMIC_RELAXED)) || so_now() - SO_MAX(since, e->progress) > PATIENCE) return false;
    e->waiting++;
    so_unlock(&s->lock);
    poke(s);
    so_lock(&s->lock);
#if defined(SO_TEST)
    if (so_stream_test_wait) { so_unlock(&s->lock); so_stream_test_wait(so_stream_test_user); so_lock(&s->lock); }
    else
#endif
    so_cond_wait(&s->news, &s->lock, r->stop ? 20 : 5000);
    e->waiting--;
    return true;
}

// The server is away, and that was seen just now: whoever opens a file need not wait. If it was seen some time ago, a
// new request finds out.
static bool away(const so_streams *s) { return s->lost && s->failed_at && so_now() - s->failed_at < JUST_NOW; }

// For manual mode with a host that has http_now: gets a few bytes at once. With the lock.
static bool fetch_now(entry *e, u64 at) {
    so_streams *s = e->home;
    double begun = so_now();
    if (begun < e->mute) return false;
    u64 to = SO_MIN(at + SMALL, gap_end(e, at));
    char *url = e->ranges_work && at < to && to != UNKNOWN ? e->from.url(e->from.user) : NULL, text[64];
    u8 *bytes = url ? so_alloc(SMALL, 1) : NULL;
    const char *headers[40] = { "Accept-Encoding", "identity", "Range", text };
    u32 n = 4;
    bool good = false;
    // so_net_now gives SOTTO_SERVER if the file has changed.
    if (*e->tag && !starts(e->tag, "W/")) { headers[n++] = "If-Range"; headers[n++] = e->tag; }
    snprintf(text, sizeof text, "bytes=%llu-%llu", (unsigned long long)at, (unsigned long long)to - 1);
    for (const char *const *h = e->from.headers; h && h[0] && n < 38; h += 2) { headers[n++] = h[0]; headers[n++] = h[1]; }
    if (bytes) {
        i64 got = so_net_now(s->net, url, headers, bytes, (size_t)(to - at));
        if (got > 0 && (u64)got <= to - at) {
            i32 r = e->open && !e->blocks ? s->disk->write(s->disk->user, e->file, at, bytes, (size_t)got) : SOTTO_NO_SPACE;
            if (r) r = to_memory(e, at, bytes, (size_t)got);
            good = !r && add_range(e, at, at + (u64)got);
        }
    }
    so_free(bytes);
    so_forget_text(url);
    // Everything stands still while we wait, so a server that does not answer is not asked again at once.
    if (!good && so_now() - begun > 1000) e->mute = so_now() + 15000;
    return good;
}

static int64_t io_read(void *user, uint64_t at, void *bytes, size_t size) {
    reader *r = user;
    entry *e = r->of;
    so_streams *s = e->home;
    double since = so_now();
    i64 result = -1;
    so_lock(&s->lock);
    if (at > e->pos + SETTLED || at + SETTLED < e->pos) e->row = 0;
    e->pos = at;
    while (!r->interrupted && !(r->stop && __atomic_load_n(r->stop, __ATOMIC_RELAXED)) && r->version == e->version) {
        u64 n = e->old ? 0 : here(e, at);
        if (n) {
            size_t part = (size_t)SO_MIN(n, (u64)size);
            bool good = fetch(e, at, bytes, &part);
            if (!good || r->version != e->version) break;
            bool settles = e->row < SETTLED && e->row + part >= SETTLED && !e->whole;
            e->row += part;
            e->pos = at + part;
            e->used = so_now();
            result = (i64)part;
            if (settles) { so_unlock(&s->lock); poke(s); return result; }
            break;
        }
        if (!size || (at >= e->size && !e->old)) { result = 0; break; }
        // The token is no longer valid. A new one may come soon (so_streams_retry), and until then what is here plays
        // on.
        if (e->problem && !(can_wait(s) && (e->problem == SOTTO_SIGN_IN || e->problem == SOTTO_NOT_ALLOWED))) break;
        if (r->stop && away(s)) break; // it is still being opened
        if (can_wait(s) ? !wait_for_news(r, since) : !fetch_now(e, at)) break;
    }
    so_unlock(&s->lock);
    return result;
}
static void io_interrupt(void *user, int on) {
    reader *r = user;
    so_lock(&r->of->home->lock);
    r->interrupted = on;
    so_cond_all(&r->of->home->news);
    so_unlock(&r->of->home->lock);
}
static void io_close(void *user) {
    reader *r = user;
    entry *e = r->of;
    so_streams *s = e->home;
    so_lock(&s->lock);
    e->readers--;
    so_unlock(&s->lock);
    so_free(r);
    poke(s);
}

void so_stream_opened(const ae_io *io) {
    reader *r = io->user;
    so_lock(&r->of->home->lock);
    r->stop = NULL;
    so_unlock(&r->of->home->lock);
}

i32 so_stream_io(so_streams *s, const so_stream_from *from, const volatile bool *stop, ae_io *out) {
    reader *r = so_alloc(1, sizeof *r);
    if (!r) return SOTTO_NO_MEMORY;
    so_lock(&s->lock);
    entry *e = get(s, from);
    if (!e) { so_unlock(&s->lock); so_free(r); return SOTTO_NO_MEMORY; }
    open_entry(e);
    if (!e->readers++) e->pos = e->row = 0;
    *r = (reader){ .of = e, .version = e->version, .stop = stop };
    i32 problem = SOTTO_OK;
    double since = so_now();
    while (!e->whole && (e->old || (e->size == UNKNOWN && !e->got))) { // the first answer tells how long the file is
        r->version = e->version;
        if (e->problem) { problem = e->problem; break; }
        if (away(s)) { problem = SOTTO_NO_CONNECTION; break; }
        if (!can_wait(s)) { problem = SO_STREAM_NOT_YET; break; }
        if (!wait_for_news(r, since)) { problem = SOTTO_NO_CONNECTION; break; }
    }
    if (!problem && !can_wait(s) && !e->whole && !complete(e) && !(e->ranges_work && so_net_can_now(s->net)))
        problem = e->problem ? e->problem : SO_STREAM_NOT_YET;
    e->wanted = problem == SO_STREAM_NOT_YET ? so_now() + 10000 : 0;
    r->version = e->version;
    *out = (ae_io){ .user = r, .read = io_read, .size = e->size, .close = io_close, .interrupt = io_interrupt };
    so_unlock(&s->lock);
    if (problem) io_close(r); else poke(s);
    return problem;
}

// ---- The rest ----
void so_stream_prefetch(so_streams *s, const so_stream_from *from) {
    so_lock(&s->lock);
    entry *e = get(s, from);
    for (entry *o = s->all; o; o = o->next) o->prefetch = o == e;
    so_unlock(&s->lock);
    poke(s);
}

i32 so_stream_keep(so_streams *s, const so_stream_from *from) {
    bool here = so_stream_kept(s, from->name, NULL, 0);
    so_lock(&s->lock);
    entry *e = here ? find(s, from->name) : get(s, from);
    if (e) e->keep = true;
    so_unlock(&s->lock);
    if (here && !e) return SOTTO_OK;
    if (!e) return SOTTO_NO_MEMORY;
    poke(s);
    return SOTTO_OK;
}
void so_stream_drop(so_streams *s, u64 name) {
    so_lock(&s->lock);
    entry *e = find(s, name);
    if (e) { e->keep = false; e->dropped = e->working && (e->whole || complete(e)); }
    if (e && e->whole && e->kept) e->gone = true;
    remove_file(s, true, name, "");
    remove_file(s, false, name, ".map");
    if (!e || !e->seen) remove_file(s, false, name, ".part");
    so_unlock(&s->lock);
    poke(s);
}
void so_stream_stale(so_streams *s, u64 name) {
    so_lock(&s->lock);
    entry *e = find(s, name);
    if (e && e->working && (e->whole || complete(e))) e->dropped = true;
    else if (!e || !e->seen || e->whole) { // for a file that is still loading, the server is asked anyway
        if (e && e->seen) { e->gone = true; e->keep = false; }
        remove_file(s, true, name, "");
        remove_file(s, false, name, "");
    }
    so_unlock(&s->lock);
    poke(s);
}
i32 so_stream_look(so_streams *s, u64 name) {
    intptr_t file;
    u64 size;
    i32 r = open_file(s, true, name, "", false, &file, &size);
    if (!r) s->disk->close(s->disk->user, file);
    return r;
}
bool so_stream_kept(so_streams *s, u64 name, char *path, size_t room) {
    if (so_stream_look(s, name)) return false;
    char *at = room ? path_of(s, true, name, "") : NULL;
    bool fits = !room || (at && (size_t)snprintf(path, room, "%s", at) < room);
    so_free(at);
    return fits;
}
void so_stream_get(so_streams *s, u64 name, so_stream_state *out) {
    *out = (so_stream_state){ 0 };
    so_lock(&s->lock);
    const entry *e = find(s, name);
    intptr_t file;
    if (e) *out = (so_stream_state){ e->keep && !e->problem && !(e->whole && e->kept), e->size == UNKNOWN ? 0 : e->size, e->seen ? e->got :
        e->shown, e->problem, e->whole && e->kept };
    if ((!e || (!e->seen && !e->keep)) && !open_file(s, true, name, "", false, &file, &out->size)) { // we have not looked at the disk yet
        s->disk->close(s->disk->user, file);
        out->done = out->size;
        out->kept = true;
    }
    so_unlock(&s->lock);
}
void so_streams_on_change(so_streams *s, void (*changed_file)(void *user, u64 name), void *user) {
    so_lock(&s->lock);
    s->changed = changed_file;
    s->user = user;
    so_unlock(&s->lock);
}
void so_streams_on_answer(so_streams *s, void (*answer)(void *user, bool answered, double silent), void *user) { s->answer = answer; s->answer_user = user; }
void so_streams_connected(so_streams *s, bool on) {
    so_lock(&s->lock);
    s->lost = !on;
    so_cond_all(&s->news);
    so_unlock(&s->lock);
    if (on) so_streams_retry(s);
}
void so_streams_ask(so_streams *s) { so_lock(&s->lock); s->failed_at = 0; s->asked_at = so_now(); so_unlock(&s->lock); }
void so_streams_metered(so_streams *s, bool on) { so_lock(&s->lock); s->metered = on; so_unlock(&s->lock); poke(s); }
void so_streams_retry(so_streams *s) {
    so_lock(&s->lock);
    s->renewed++;
    for (entry *e = s->all; e; e = e->next) { e->retry_at = 0; e->fails = 0; e->problem = 0; e->stuck = false; }
    so_unlock(&s->lock);
    poke(s);
}

i32 so_streams_open(so_net *net, const char *cache, const char *keep, u64 most, bool manual, so_streams **out) {
    i32 r = so_folder_make(cache); // without a cache, music stays in memory; without the other folder, there are no downloads
    if (r == SOTTO_NO_MEMORY) return r;
    so_folder_make(keep);
    return so_streams_open_on(&so_system_stream_disk, net, cache, keep, most, manual, out);
}
i32 so_streams_open_on(const so_stream_disk *disk, so_net *net, const char *cache, const char *keep, u64 most, bool manual, so_streams **out) {
    so_streams *s = so_alloc(1, sizeof *s);
    *out = NULL;
    if (!s || !copy_text(&s->cache, cache) || !copy_text(&s->keep, keep) || !more_slots(s, 64)) {
        if (s) { so_free(s->cache); so_free(s->keep); }
        so_free(s);
        return SOTTO_NO_MEMORY;
    }
    s->disk = disk;
    s->net = net;
    s->most = most;
    s->manual = manual;
    s->tidy = true;
    s->end = &s->all;
    so_mutex_init(&s->lock);
    so_cond_init(&s->news);
    so_cond_init(&s->work);
    *out = s;
    poke(s);
    return SOTTO_OK;
}
void so_streams_close(so_streams *s) {
    if (!s) return;
    so_lock(&s->lock);
    s->closing = true;
    so_cond_all(&s->work);
    so_unlock(&s->lock);
    if (s->started) so_thread_join(&s->thread);
    if (s->poke) so_net_cancel(s->net, s->poke);
    if (s->timer) so_net_cancel(s->net, s->timer);
    for (entry *e = s->all; e; e = e->next) for (u32 i = 0; i < 2; i++) {
        line *l = i ? e->side : e->main;
        if (l) cancel(s, l);
        so_free(l);
    }
    so_lock(&s->lock);
    for (entry *e = s->all; e; e = e->next) e->main = e->side = NULL;
    while (work(s)) {}
    for (entry *e; (e = s->all);) { s->all = e->next; free_entry(s, e); }
    so_free(s->slots);
    so_unlock(&s->lock);
    so_cond_free(&s->work);
    so_cond_free(&s->news);
    so_mutex_free(&s->lock);
    so_free(s->cache);
    so_free(s->keep);
    so_free(s);
}
