// A small world for stream.c in one thread: a server whose files change, a connection that breaks, a disk that is full
// or loses power, and a clock that the test moves. The input bytes decide what happens; they come from the fuzzer, or
// are random in the tests. Everything that is read is compared with what the server has.
#ifndef STREAM_SIM_H
#define STREAM_SIM_H
#include "../src/stream.h"
#include <stdio.h>
#include <stdlib.h>

#define FAIL(...) do { fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); abort(); } while (0)
enum { NAMES = 4, VERSIONS = 6, MOST_SIZE = 20000, FILES = 64, ASKS = 32, READERS = 4, MOST_CACHED = 30000 };
extern double so_test_skip;
extern bool so_test_still;

static const u8 *input; static size_t input_left;
static u32 draw(u32 most) { // 0 to most
    u32 n = 0;
    if (!most) return 0;
    for (u32 i = most; i && input_left; i >>= 8) { n = n << 8 | *input++; input_left--; }
    return n % (most + 1);
}

// ---- The server ----
typedef struct truth { u32 size[VERSIONS]; u32 version; bool ranges, length, chunked, there; u32 tag; /* 0 none, 1 ETag, 2 Last-Modified */ } truth;
static truth truths[NAMES];
static u8 true_byte(u32 name, u32 version, u64 at) {
    u64 x = (at + 1) * 0x9e3779b97f4a7c15u ^ (name * 977 + version * 131 + 7) * 0xc2b2ae3d27d4eb4fu;
    return (u8)((x ^ x >> 29) * 0xbf58476d1ce4e5b9u >> 56);
}

typedef struct ask { u64 id; u32 name, version; u64 from, to, at; bool used, begun, whole, background; } ask;
static ask asks[ASKS];
static so_net *net;
static so_streams *streams;
static bool fair; // nothing goes wrong any more
static bool blind; // a browser without http_now: a track plays only when all of it is here
// A browser, where nothing can wait: a read requests missing data itself (http_now), and most headers of the answers
// are hidden.
static bool browser;
// Now and then there is no memory, and a map file (which parts are here) is damaged when the power fails.
static bool scarce;
static bool trace;
#define TRACE(...) do { if (trace) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void sim_http(void *user, const sotto_request *r) {
    (void)user;
    ask *a = asks;
    while (a < asks + ASKS && a->used) a++;
    if (a == asks + ASKS) FAIL("too many requests at once");
    const char *range = "";
    for (const char *const *h = r->headers; *h; h += 2) if (!strcmp(h[0], "Range")) range = h[1];
    unsigned long long from = 0, to = UINT64_MAX;
    if (sscanf(range, "bytes=%llu-%llu", &from, &to) < 1) FAIL("bad range %s", range);
    if (to != UINT64_MAX && to < from) FAIL("bad range %s", range);
    *a = (ask){ .id = r->id, .name = (u32)atoi(r->url + 9), .used = true, .background = r->background, .from = from, .to = to == UINT64_MAX ? to : to + 1 };
    a->version = truths[a->name].version;
    TRACE("ask %d: track %u version %u, %s", (int)r->id, a->name, a->version, range);
}
static void sim_cancel(void *user, uint64_t id) {
    (void)user;
    TRACE("cancel %d", (int)id);
    for (u32 i = 0; i < ASKS; i++) if (asks[i].used && asks[i].id == id) asks[i].used = false;
}

static void answer(ask *a) { // sends one piece of an answer
    const truth *t = &truths[a->name];
    u32 size = t->size[a->version], luck = fair ? 100 : draw(60);
    u64 id = a->id;
    if (luck < 8) TRACE("answer %d: luck %u", (int)id, luck);
    if (luck == 0) { a->used = false; so_net_done(net, id, SOTTO_NO_CONNECTION); return; }
    if (!a->begun) {
        a->begun = true;
        static const char *const json[] = { "Content-Type", "application/json", NULL };
        if (!t->there || luck == 1) {
            a->used = false; so_net_head(net, id, 404, t->there ? NULL : json); so_net_body(net, id, "gone", 4); so_net_done(net, id, 0); return;
        }
        // the token was revoked
        if (luck == 8) { a->used = false; so_net_head(net, id, 401, NULL); so_net_done(net, id, 0); return; }
        if (luck == 2) { a->used = false; so_net_head(net, id, 503, NULL); so_net_done(net, id, 0); return; }
        if (luck == 3) {
            a->used = false;
            so_net_head(net, id, 200, (const char *const[]){ "Content-Type", "application/json", NULL });
            so_net_body(net, id, "{}", 2);
            so_net_done(net, id, 0);
            return;
        }
        bool partly = t->ranges && luck != 4; // sometimes a server that supports ranges ignores them
        char all[32], tag[32];
        snprintf(all, sizeof all, "bytes */%u", size);
        snprintf(tag, sizeof tag, "\"%u-%u\"", a->name, a->version);
        if (partly && a->from >= size) {
            a->used = false;
            so_net_head(net, id, 416, (const char *const[]){ "Content-Range", all, t->tag == 1 ? "ETag" : t->tag ? "Last-Modified" : "X", tag, NULL });
            so_net_done(net, id, 0);
            return;
        }
        if (!partly) { a->from = 0; a->to = size; a->whole = true; }
        a->to = SO_MIN(a->to, (u64)size);
        char range[80], length[32];
        u32 lie = luck == 5 ? 1 + draw(3) : 0; // answers with another range than the requested one
        snprintf(range, sizeof range, "bytes %llu-%llu/%u", (unsigned long long)(a->from + (lie == 1)),
            (unsigned long long)(a->to - 1 - (lie == 2 && a->to > a->from + 1)), lie == 3 ? 0 : size);
        if (luck == 6) snprintf(range, sizeof range, "bytes %llu-%llu/*", (unsigned long long)a->from, (unsigned long long)a->to - 1);
        snprintf(length, sizeof length, "%llu", (unsigned long long)(a->to - a->from));
        const char *h[16];
        u32 n = 0;
        h[n++] = "Content-Type"; h[n++] = "audio/flac";
        TRACE("answer %d: %s, %s", (int)id, partly ? range : "all", t->tag ? tag : "no tag");
        if (partly) { h[n++] = "Content-Range"; h[n++] = range; }
        if (!partly && t->length) { h[n++] = "content-length"; h[n++] = length; }
        if (!partly && t->ranges) { h[n++] = "Accept-Ranges"; h[n++] = "bytes"; }
        if (!partly && !t->length) { h[n++] = t->chunked ? "Transfer-Encoding" : "Connection"; h[n++] = t->chunked ? "chunked" : "close"; }
        if (t->tag) { h[n++] = t->tag == 1 ? "ETag" : "Last-Modified"; h[n++] = tag; }
        h[n] = NULL;
        if (browser) { // only the headers that fetch shows a page from another site
            static const char *const shown[] = { "Content-Type", "1", "Content-Length", "1", "Last-Modified", "1", NULL };
            for (u32 i = n = 0; h[i]; i += 2) if (*so_header(shown, h[i])) {
                h[n++] = h[i];
                h[n++] = h[i + 1];
            }
            if (partly) { h[n++] = "Content-Length"; h[n++] = length; }
            h[n] = NULL;
        }
        a->at = a->from;
        so_net_head(net, id, partly ? 206 : 200, h);
        return;
    }
    u32 piece = (u32)SO_MIN(a->to - a->at, (u64)(fair ? 700 : 1 + draw(1500)));
    u8 bytes[1600];
    for (u32 i = 0; i < piece; i++) bytes[i] = true_byte(a->name, a->version, a->at + i);
    a->at += piece;
    bool end = a->at == a->to;
    if (piece) so_net_body(net, id, bytes, piece); // this may cancel the request
    if (end && a->used && a->id == id) { a->used = false; so_net_done(net, id, 0); }
    // Cut short, and the host does not notice. It does notice with chunked answers.
    else if (luck == 7 && a->used && a->id == id && (t->length || t->chunked || t->ranges)) {
        a->used = false;
        so_net_done(net, id, a->whole && !t->length ? SOTTO_NO_CONNECTION : 0);
    }
}
static i64 sim_now(void *user, const sotto_request *r, void *buffer, size_t size) {
    const truth *t = &truths[atoi(r->url + 9)];
    const char *range = so_header(r->headers, "Range"), *same = so_header(r->headers, "If-Range");
    unsigned long long from, to;
    char tag[32];
    u32 v = t->version, luck = fair ? 100 : draw(20);
    (void)user;
    snprintf(tag, sizeof tag, "\"%u-%u\"", (u32)(t - truths), v);
    if (sscanf(range, "bytes=%llu-%llu", &from, &to) != 2 || to - from >= size) FAIL("bad range %s for %u bytes", range, (u32)size);
    TRACE("now: track %u version %u, %s, luck %u", (u32)(t - truths), v, range, luck);
    if (luck < 3 || !t->there) return luck == 1 ? SOTTO_NO_CONNECTION : SOTTO_SERVER;
    if (!t->ranges || from >= t->size[v] || (*same && strcmp(same, tag))) return SOTTO_SERVER; // the answer would not be 206
    u32 n = (u32)(SO_MIN((u64)to + 1, (u64)t->size[v]) - from);
    if (luck == 3) n = 1 + draw(n - 1); // cut short
    for (u32 i = 0; i < n; i++) ((u8 *)buffer)[i] = true_byte((u32)(t - truths), v, from + i);
    return n;
}
static u32 asks_open(void) {
    u32 n = 0, downloads = 0;
    for (u32 i = 0; i < ASKS; i++) { n += asks[i].used; downloads += asks[i].used && asks[i].background; }
    if (downloads > 2) FAIL("%u downloads at once", downloads);
    return n;
}
static void world_step(void) {
    so_test_skip += fair ? 30 : draw(3) ? 20 : draw(255) * 40;
    so_net_turn(net);
    u32 n = asks_open(), pick = n ? (fair ? 0 : draw(n - 1)) : 0;
    for (u32 i = 0; n && i < ASKS; i++) if (asks[i].used && !pick--) { answer(&asks[i]); break; }
    so_net_turn(net);
}

// ---- The disk ----
typedef struct file { char path[64]; u8 *live, *safe; u32 size, safe_size, room; bool used, linked; u32 open; i64 used_at; } file;
static file files[FILES];
static u32 disk_room; static bool disk_dead; static i64 disk_time;
static bool disk_new; // something was written or renamed since disk_check
static u32 disk_used(void) { u32 n = 0; for (u32 i = 0; i < FILES; i++) if (files[i].used) n += files[i].size; return n; }
static file *disk_find(const char *path) {
    for (u32 i = 0; i < FILES; i++) if (files[i].used && files[i].linked && !strcmp(files[i].path, path)) return &files[i];
    return NULL;
}
static void disk_let_go(file *f) { if (f->linked || f->open) return; free(f->live); free(f->safe); *f = (file){ 0 }; }
static i32 sim_open(void *user, const char *path, bool fresh, intptr_t *out, u64 *size) {
    (void)user;
    if (disk_dead) return SOTTO_BAD_FILE;
    file *f = disk_find(path);
    if (!f && !fresh) return SOTTO_NOT_FOUND;
    if (!f) {
        if (disk_room == 0) return SOTTO_NO_SPACE;
        for (f = files; f < files + FILES && f->used; f++) {}
        if (f == files + FILES) FAIL("too many files");
        *f = (file){ .used = true, .linked = true };
        snprintf(f->path, sizeof f->path, "%s", path);
    }
    if (fresh) f->size = 0;
    f->open++;
    f->used_at = ++disk_time;
    *out = f - files + 1;
    *size = f->size;
    TRACE("  open %s%s: %u bytes", path, fresh ? ", new" : "", f->size);
    return SOTTO_OK;
}
static file *disk_at(intptr_t at) { if (at < 1 || at > FILES || !files[at - 1].open) FAIL("file is not open"); return &files[at - 1]; }
static void sim_close(void *user, intptr_t at) { file *f = disk_at(at); (void)user; f->open--; disk_let_go(f); }
static bool sim_read(void *user, intptr_t at, u64 from, void *bytes, size_t size) {
    file *f = disk_at(at);
    (void)user;
    if (disk_dead || from + size > f->size) return false;
    memcpy(bytes, f->live + from, size);
    return true;
}
static i32 sim_write(void *user, intptr_t at, u64 from, const void *bytes, size_t size) {
    file *f = disk_at(at);
    (void)user;
    if (disk_dead) return SOTTO_BAD_FILE;
    disk_new |= strlen(f->path) == 19;
    u64 end = from + size;
    u32 grows = end > f->size ? (u32)(end - f->size) : 0;
    if (disk_used() + grows > disk_room) return SOTTO_NO_SPACE;
    if (end > f->room) { f->room = (u32)end * 2; f->live = realloc(f->live, f->room); f->safe = realloc(f->safe, f->room); }
    if (from > f->size) memset(f->live + f->size, 0, from - f->size);
    memcpy(f->live + from, bytes, size);
    f->size += grows;
    TRACE("  write %s: %llu to %llu", f->path, (unsigned long long)from, (unsigned long long)end);
    return SOTTO_OK;
}
static i32 sim_sync(void *user, intptr_t at) {
    file *f = disk_at(at);
    (void)user;
    if (disk_dead) return SOTTO_BAD_FILE;
    if (f->size) memcpy(f->safe, f->live, f->size);
    f->safe_size = f->size;
    TRACE("  sync %s", f->path);
    return SOTTO_OK;
}
static void sim_remove(void *user, const char *path) {
    file *f = disk_find(path);
    (void)user;
    if (!f || disk_dead) return;
    TRACE("  remove %s", path);
    f->linked = false;
    disk_let_go(f);
}
static i32 sim_rename(void *user, const char *from, const char *to) {
    file *f = disk_find(from);
    if (disk_dead) return SOTTO_BAD_FILE;
    if (!f) return SOTTO_NOT_FOUND;
    if (from[1] != to[1] && !fair && draw(1)) return SOTTO_BAD_FILE; // now and then the two folders are on different disks
    sim_remove(user, to);
    snprintf(f->path, sizeof f->path, "%s", to);
    disk_new = true;
    TRACE("  rename %s to %s", from, to);
    return SOTTO_OK;
}
static void sim_touch(void *user, const char *path) { file *f = disk_find(path); (void)user; if (f) f->used_at = ++disk_time; }
static i32 sim_list(void *user, const char *folder, sotto_file_add add, void *to) {
    (void)user;
    for (u32 i = 0; i < FILES; i++) if (files[i].used && files[i].linked &&
        !strncmp(files[i].path, folder, strlen(folder))) add(to, files[i].path, 0, files[i].size, files[i].used_at);
    return SOTTO_OK;
}
static void disk_check(void) { // files with a final name must be complete and correct
    if (!disk_new) return;
    disk_new = false;
    for (u32 i = 0; i < FILES; i++) {
        const file *f = &files[i];
        if (!f->used || !f->linked || strlen(f->path) != 19) continue;
        u32 name = (u32)strtoul(f->path + 3, NULL, 16), v = 0;
        for (; v < VERSIONS; v++) {
            u32 k = 0;
            if (f->size != truths[name].size[v]) continue;
            while (k < f->size && f->live[k] == true_byte(name, v, k)) k++;
            if (k == f->size) break;
        }
        if (v == VERSIONS) FAIL("%s is not what the server has: %u bytes", f->path, f->size);
    }
}
static void power_fails(void) {
    TRACE("power fails");
    // Names stay, but bytes that were not synced are lost: the file has its size, with something else in it.
    disk_new = true;
    for (u32 i = 0; i < FILES; i++) if (files[i].used) {
        file *f = &files[i];
        if (f->size) memset(f->live, 0xee, f->size);
        if (f->safe_size) memcpy(f->live, f->safe, SO_MIN(f->safe_size, f->size));
        if (scarce && f->size && strstr(f->path, ".map") && disk_time % 4 == 0) f->live[disk_time % f->size] ^= 1u << disk_time / 4 % 8;
    }
}

// ---- The user ----
typedef struct reader_of { ae_io io; u32 name, versions; bool open; } reader_of; // versions: a bit for each version that matches everything read so far
static reader_of readers[READERS];
static volatile bool stop;
static u32 waits;
static u64 read_at[READERS];
static bool kept[NAMES]; // to be kept as a download
static void sim_wait(void *user) { (void)user; world_step(); if (++waits > (fair ? 5000 : 400)) stop = true; }
static char *sim_url(void *user) {
    char *u = so_alloc(24, 1);
    if (u) snprintf(u, 24, "http://s/%u", (u32)((u8 *)user - (u8 *)truths) / (u32)sizeof(truth));
    return u;
}
static so_stream_from from_of(u32 name) { static const char *const none[] = { NULL }; return (so_stream_from){ name, sim_url, none, &truths[name], 0 }; }
static void sim_wake(void *user) { (void)user; }

static const so_stream_disk sim_disk = { NULL, sim_open, sim_close, sim_read, sim_write, sim_sync, sim_rename, sim_remove, sim_touch, sim_list };
static void app_starts(void) {
    if (so_streams_open_on(&sim_disk, net, "/c", "/k", MOST_CACHED, true, &streams)) FAIL("not opened");
    for (u32 i = 0; i < NAMES; i++) if (kept[i] && !so_stream_kept(streams, i, NULL, 0)) { so_stream_from f = from_of(i); so_stream_keep(streams, &f); }
}
static void reader_close(reader_of *r) { if (r->open) r->io.close(r->io.user); r->open = false; }
static void reader_open(reader_of *r, u32 name) {
    reader_close(r);
    so_stream_from f = from_of(name);
    waits = 0; stop = false;
    i32 problem = so_stream_io(streams, &f, &stop, &r->io);
    for (u32 n = 0; browser && fair && problem == SO_STREAM_NOT_YET && n < 5000; n++) { world_step(); problem = so_stream_io(streams, &f, &stop, &r->io); }
    if (problem == SO_STREAM_NOT_YET && !browser) FAIL("it can wait");
    r->open = !problem;
    r->name = name;
    r->versions = (1u << VERSIONS) - 1;
    TRACE("open track %u: %d, size %lld", name, problem, problem ? -2 : (long long)r->io.size);
    if (fair && problem) FAIL("%u cannot be opened: %d", name, problem);
}
static i64 reader_read(reader_of *r, u64 at, u32 size) {
    static u8 bytes[MOST_SIZE + 1];
    waits = 0; stop = false;
    memset(bytes, 0x55, size);
    i64 n = r->io.read(r->io.user, at, bytes, size);
    TRACE("read track %u at %llu: %lld of %u, waited %u", r->name, (unsigned long long)at, (long long)n, size, waits);
    if (n < -1 || n > (i64)size) FAIL("%lld bytes", (long long)n);
    u32 before = r->versions;
    for (u32 v = 0; n >= 0 && size && v < VERSIONS; v++) {
        if (n == 0 && at < truths[r->name].size[v]) r->versions &= ~(1u << v);
        if (n > 0 && at + (u64)n > truths[r->name].size[v]) r->versions &= ~(1u << v);
        for (i64 i = 0; i < n && r->versions >> v & 1; i++) if (bytes[i] != true_byte(r->name, v, at + (u64)i)) r->versions &= ~(1u << v);
    }
    for (i64 i = 0, from = 0; !r->versions && i <= n; i++) { // finds out which versions it is a mix of
        #define OF(i) ({ u32 v_ = 0; while (v_ < VERSIONS && bytes[i] != true_byte(r->name, v_, at + (u64)(i))) v_++; v_; })
        if (i == n || OF(i) != OF(from)) {
            if (i - from > 4) fprintf(stderr, "%lld to %lld: version %u, %02x\n", (long long)from, (long long)i, OF(from), bytes[from]);
            from = i;
        }
    }
    if (!r->versions) FAIL("wrong bytes: track %u at %llu, %lld of %u, versions %x", r->name, (unsigned long long)at, (long long)n, size, before);
    return n;
}
static bool has_tag(const truth *t) { return t->tag > (browser ? 1 : 0); }
static void app_ends(bool power) {
    for (u32 i = 0; i < READERS; i++) reader_close(&readers[i]);
    disk_dead = power;
    so_streams_close(streams);
    disk_dead = false;
    if (power) power_fails();
    disk_check();
}

static void sim_run(const u8 *bytes, size_t size) {
    input = bytes; input_left = size;
    trace = getenv("TRACE");
    memset(asks, 0, sizeof asks);
    memset(kept, 0, sizeof kept);
    memset(readers, 0, sizeof readers);
    fair = false;
    disk_room = 200000;
    // The same input must always do the same: nothing here may depend on the time of day or on earlier runs.
    so_test_skip = 1e6;
    so_test_still = true;
    disk_time = 0;
    memset(read_at, 0, sizeof read_at);
    if (getenv("START")) for (u32 i = 0, seed = (u32)atoi(getenv("START")); i < READERS;
        i++) read_at[i] = ((seed = seed * 1103515245 + 12345) >> 8) % (MOST_SIZE + 1);
    scarce = size && bytes[0] & 128;
    browser = draw(3) == 0;
    blind = browser && size && bytes[0] & 64;
    for (u32 i = 0; i < NAMES; i++) {
        truth *t = &truths[i];
        u32 kind = draw(255);
        *t = (truth){ .ranges = kind % 4 != 0, .length = kind / 4 % 4 != 0, .chunked = kind / 16 % 2, .there = kind / 32 % 8 != 0, .tag = draw(2) };
        for (u32 v = 0; v < VERSIONS; v++) t->size[v] = v && (has_tag(t) && draw(1)) ? t->size[v - 1] : 1 + draw(draw(1) ? MOST_SIZE - 1 : 700) % MOST_SIZE;
        // Without a tag, versions of the same size could not be told apart.
        for (u32 v = 1; v < VERSIONS && !has_tag(t); v++) for (u32 w = 0; w < v; w++) if (t->size[v] == t->size[w]) {
            t->size[v] = t->size[v] % MOST_SIZE + 1;
            w = UINT32_MAX;
        }
    }
    so_stream_test_wait = browser ? NULL : sim_wait;
    so_stream_test_k = 1;
    net = so_net_new(&(sotto_host){ .http = sim_http, .http_cancel = sim_cancel, .http_now = browser && !blind ? sim_now : NULL }, sim_wake, NULL);
    app_starts();
    while (input_left) {
        u32 what = draw(31), name = draw(NAMES - 1);
        reader_of *r = &readers[draw(READERS - 1)];
        so_stream_from f = from_of(name);
        so_stream_state state;
        if (what < 14) TRACE("do %u with track %u", what, name);
        u32 luck = scarce ? (u32)(input_left * 2654435761u >> 16) : UINT32_MAX;
        bool poor = what != 9 && luck % 32 == 0;
        if (poor) so_fail_alloc(1 + luck / 32 % 20); // one allocation fails
        switch (what) {
        case 0: case 1: reader_open(r, name); break;
        case 2: reader_close(r); break;
        case 3: so_stream_prefetch(streams, &f); break;
        case 4: case 5: { bool good = !so_stream_keep(streams, &f); if (!good && !poor) FAIL("keep"); kept[name] |= good; break; }
        case 6: so_stream_drop(streams, name); kept[name] = false; if (!poor && so_stream_kept(streams, name, NULL, 0)) FAIL("dropped, and still there"); break;
        // http_now cannot notice a new file without a tag.
        case 7: if (truths[name].version + 1 < VERSIONS && (!browser || has_tag(&truths[name]))) truths[name].version++;
            else truths[name].there = false; // half of it may be here
            break;
        case 8: disk_room = draw(1) ? 200000 : disk_used() + draw(3000); break;
        case 9: app_ends(draw(1)); app_starts(); break;
        case 10: so_streams_metered(streams, draw(1)); break;
        case 11: so_streams_retry(streams); break;
        case 12: so_stream_get(streams, name, &state);
            if (state.done > state.size && state.size) FAIL("%llu of %llu", (unsigned long long)state.done, (unsigned long long)state.size); break;
        case 13: if (r->open) r->io.interrupt(r->io.user, (int)draw(1)); break;
        case 14: case 15: case 16: case 17: case 18: case 19: case 20: case 21: for (u32 n = 1 + draw(15); n--;) world_step(); break;
        default: if (r->open) { // jump, or go on from the last place
            u64 *p = &read_at[r - readers];
            if (what > 28) *p = draw(MOST_SIZE);
            u32 want = 1 + draw(3000);
            for (u32 n = 1 + draw(3); n--;) { i64 got = reader_read(r, *p, want); if (got <= 0) break; *p += (u64)got; }
        } }
        so_fail_alloc(0);
        disk_check();
    }
    // The storm is over. Everything that was requested must be there in the end and playable, and then nothing may be
    // left to do.
    fair = true;
    TRACE("---- fair");
    disk_room = 1000000;
    for (u32 i = 0; i < READERS; i++) reader_close(&readers[i]);
    for (u32 i = 0; i < NAMES; i++) if (!truths[i].there) { // this must be reported, not waited for
        so_stream_from f = from_of(i);
        ae_io io;
        i32 problem = SO_STREAM_NOT_YET;
        waits = 0; stop = false;
        // A refused address is requested again, with a new one.
        for (u32 n = 0; n < 1000 && (problem == SO_STREAM_NOT_YET || problem == SOTTO_SIGN_IN); n++) {
            problem = so_stream_io(streams, &f, &stop, &io);
            world_step();
        }
        if (!problem) io.close(io.user);
        else if (problem != SOTTO_NOT_FOUND) FAIL("track %u is gone, and what we hear is %d", i, problem);
    }
    for (u32 i = 0; i < NAMES; i++) truths[i].there = true;
    so_streams_metered(streams, false);
    so_streams_retry(streams);
    for (u32 i = 0; i < NAMES; i++) {
        u32 again = 0; // it may still have to find out that the file has changed
        reader_open(&readers[0], i);
        for (u64 at = 0;;) {
            i64 n = reader_read(&readers[0], at, 999);
            if (n < 0) {
                if (again++ >= 4) FAIL("%u cannot be read at %llu", i, (unsigned long long)at);
                for (u32 k = 0; browser && k < 100; k++) world_step();
                reader_open(&readers[0], i);
                at = 0;
                continue;
            }
            if (!n) break;
            at += (u64)n;
        }
        reader_close(&readers[0]);
    }
    for (u32 n = 0; n < 5000 && !(so_net_turn(net) == -1 && !asks_open()); n++) world_step();
    for (u32 i = 0; i < NAMES; i++) if (kept[i] && !so_stream_kept(streams, i, NULL, 0)) {
        so_stream_state x;
        so_stream_get(streams, i, &x);
        FAIL("%u was not downloaded: %llu of %llu, problem %d, running %d", i, (unsigned long long)x.done, (unsigned long long)x.size, x.problem, x.running);
    }
    i32 wait = so_net_turn(net);
    if (wait != -1) FAIL("something is still to be done in %d ms", wait);
    disk_check();
    app_ends(false);
    app_starts(); // looks at what is on the disk: no half-finished files, and no more than allowed
    for (u32 n = 0; n < 5000 && !(so_net_turn(net) == -1 && !asks_open()); n++) world_step();
    u32 cached = 0;
    for (u32 i = 0; i < FILES; i++) if (files[i].used && files[i].linked) {
        if (strchr(files[i].path, '.')) FAIL("%s is left", files[i].path);
        cached += files[i].path[1] == 'c' ? files[i].size : 0;
    }
    if (cached > MOST_CACHED) FAIL("%u bytes in the cache", cached);
    app_ends(false);
    so_net_free(net);
    for (u32 i = 0; i < FILES; i++) {
        if (files[i].open) FAIL("%s is still open", files[i].path);
        files[i].linked = false;
        if (files[i].used) disk_let_go(&files[i]);
    }
    so_stream_test_wait = NULL;
    so_stream_test_k = 1024;
    so_test_skip = 0;
    so_test_still = false;
}
#endif
