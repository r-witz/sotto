// libFuzzer: the whole library through sotto.h against the servers of tests/server_sim.h, all three kinds. The input
// chooses
// - what the user does
// - what somebody else changes on the server
// - which answers are late, cut short, wrong or lost
// - when the app is closed or killed, or finds one of its files damaged
// - when memory or disk space runs out
// Covered here and not by fuzz_sotto.c: signing in with a code, music that is stored in pieces, and a bad answer
// together with a damaged file.
// In the end, when nothing fails any more, the app must show what the server has, and every like and playlist of the
// user must be on the server. SHOW=1 prints everything that happens.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include "../tests/server_storm.h"
#include "../tests/world.h"

#define MUST(ok, ...)                                                                                                                                          \
    do {                                                                                                                                                       \
        if (!(ok)) {                                                                                                                                           \
            fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok);                                                                                            \
            fprintf(stderr, " " __VA_ARGS__);                                                                                                                  \
            fputc('\n', stderr);                                                                                                                               \
            abort();                                                                                                                                           \
        }                                                                                                                                                      \
    } while (0)
#define TELL(...) do { if (shows) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static bool shows;
extern u32 so_stream_test_k;

// ---- The clock, memory and the disk ----
static double clock_ms;
double __wrap_so_now(void) { return clock_ms += 0.02; } // every look at the clock takes a moment, so that work with a time limit ends
i64 __wrap_so_date(void) { return 1800000000 + (i64)(clock_ms / 1000); }
static i64 blocks; // in use, to find leaks
void *__real_malloc(size_t), *__real_calloc(size_t, size_t), *__real_realloc(void *, size_t), __real_free(void *);
void *__wrap_malloc(size_t n) { void *p = __real_malloc(n); blocks += p != NULL; return p; }
void *__wrap_calloc(size_t n, size_t size) { void *p = __real_calloc(n, size); blocks += p != NULL; return p; }
void *__wrap_realloc(void *old, size_t n) { void *p = __real_realloc(old, n); blocks += !old && p; return p; }
void __wrap_free(void *p) { blocks -= p != NULL; __real_free(p); }
char *__real_realpath(const char *path, char *out);
// the C library allocates the result itself when out is NULL
char *__wrap_realpath(const char *path, char *out) { char *p = __real_realpath(path, out); blocks += p && !out; return p; }
static u32 disk_good, disk_bad; // after disk_good more writes, disk_bad writes fail
static bool refused;            // a write failed since the last start
static bool full(void) {
    if (!disk_bad) return false;
    if (disk_good) { disk_good--; return false; }
    disk_bad--;
    refused = true;
    errno = ENOSPC;
    return true;
}
ssize_t __real_write(int, const void *, size_t), __real_pwrite(int, const void *, size_t, off_t);
int __real_fsync(int), __real_fdatasync(int), __real_ftruncate(int, off_t), __real_rename(const char *, const char *), __real_mkdir(const char *, mode_t);
ssize_t __wrap_write(int file, const void *p, size_t n) { return file > 2 && full() ? -1 : __real_write(file, p, n); }
ssize_t __wrap_pwrite(int file, const void *p, size_t n, off_t at) {
    return full() ? n > 1 && disk_bad & 1 ? __real_pwrite(file, p, n / 2, at) : -1 : __real_pwrite(file, p, n, at);
}
int __wrap_mkdir(const char *path, mode_t mode) { return full() ? -1 : __real_mkdir(path, mode); }
int __wrap_fsync(int file) { return full() ? -1 : __real_fsync(file); }
int __wrap_fdatasync(int file) { return full() ? -1 : __real_fdatasync(file); }
int __wrap_ftruncate(int file, off_t size) { return full() ? -1 : __real_ftruncate(file, size); }
int __wrap_rename(const char *from, const char *to) { return full() ? -1 : __real_rename(from, to); }

// ---- The host ----
enum { SONGS = 4 };
static flac songs[SONGS], picture;
typedef struct reply { sim_reply r; bool begun, ranged; u32 from, to, whole; } reply; // from, to: the range of a track, which is sent in pieces
static reply replies[600];
static u32 replied, twists;
static bool refusal;    // the server refused something that it had carried out
// Answers are wrong in any way. Changes of the user may then be lost, because the server seems to have refused them.
static bool wild;
static char secrets[SOTTO_SOURCE_PLEX + 1][1200];
static sotto *s;
static front f;

static u32 song_of(const char *path, const char *q) { // which track is requested
    char id[60] = "";
    u32 n = 0;
    if (sim.type == SOTTO_SOURCE_NAVIDROME) param(q, "id", 0, id, sizeof id);
    else if (sim.type == SOTTO_SOURCE_JELLYFIN) sscanf(path, "/Audio/%39[^/?]", id);
    else if (sscanf(path, "/library/parts/%u", &n) == 1) return n;
    return *id ? (u32)atoi(id + 1) : 0;
}
// The server has done what was requested, but the answer is damaged on the way.
static void upset(reply *a) {
    sim_reply *r = &a->r;
    if (!twists || r->problem) return;
    twists--;
    if (wild && !a->ranged) {
        twist(r);
        refusal |= r->status >= 400 && r->status < 500;
        TELL("      twisted: %d %d %.*s", r->problem, r->status, (int)SO_MIN(r->size, 300), r->body ? (const char *)r->body : "");
        return;
    }
    static const i32 status[] = { 500, 502, 503, 504 };
    switch (pick(4)) {
    case 0: r->problem = SOTTO_NO_CONNECTION; break;
    case 1: r->status = status[pick(3)]; a->ranged = false; r->size = 0; break;
    case 2: if (!a->ranged) r->size /= 2; break;
    case 3: if (!a->ranged) r->size = 0; break;
    default: if (a->ranged) a->ranged = a->begun = false; // the server supports no ranges
    }
    TELL("      upset: %d %d, %u bytes", r->problem, r->status, r->size);
}
static void ask(const sotto_request *q, reply *a) {
    char host[200] = "";
    so_line l = { 0 };
    *a = (reply){ .r = { .id = q->id, .status = 200, .type = "application/json" } };
    sscanf(q->url, "%*[a-z]://%199[^/?]", host);
    const char *path = strstr(q->url, "://") + 3 + strlen(host), *query = strchr(path, '?'), *range = so_header(q->headers, "Range");
    query = query ? query + 1 : "";
    if (sim.away) a->r.problem = SOTTO_NO_CONNECTION;
    else if (sim.refuse) a->r.status = sim.refuse;
    else if (sim.type == SOTTO_SOURCE_NAVIDROME) sub_answer(q, path, query, &a->r, &l);
    else if (sim.type == SOTTO_SOURCE_JELLYFIN) jf_answer(q, path, query, &a->r, &l);
    else px_answer(q, host, path, query, &a->r, &l);
    bool sound = l.size > 4 && (!memcmp(l.at, "fLaC", 4) || !memcmp(l.at, "OggS", 4) || !memcmp(l.at, "ID30", 4));
    if (sound) {
        const flac *m = &songs[song_of(path, q->body_size ? q->body : query) % SONGS];
        unsigned long long from = 0, to = m->size - 1;
        a->ranged = *range && sscanf(range, "bytes=%llu-%llu", &from, &to) >= 1;
        a->whole = (u32)m->size;
        a->from = (u32)SO_MIN(from, (unsigned long long)m->size);
        a->to = (u32)SO_MIN(to + 1, (unsigned long long)m->size);
        a->r.type = "audio/flac";
    }
    if (sound || (l.size > 4 && !memcmp(l.at, "JPEG", 4))) {
        const flac *m = sound ? &songs[song_of(path, q->body_size ? q->body : query) % SONGS] : &picture;
        l.size = 0;
        so_line_str(&l, (so_str){ (const char *)m->at, (u32)m->size });
        if (!sound) a->r.type = "image/png";
    }
    a->r.size = l.size;
    a->r.body = so_line_take(&l);
    TELL("   %s %.140s %.120s: %d %d, %u bytes", q->method, q->url, q->body_size ? (const char *)q->body : "", a->r.problem, a->r.status, a->r.size);
}
// the next like arrives in the middle of a turn of the library, as from another thread
static bool in_between;
static void like(void);
static void app_http(void *user, const sotto_request *q) {
    (void)user;
    so_fail_alloc(0); // the server does not share the memory of the app
    if (in_between && s) { in_between = false; like(); }
    MUST(replied < SO_LEN(replies), "too many requests");
    reply *a = &replies[replied++];
    ask(q, a);
    upset(a);
}
static void drop_reply(u32 i) { so_free(replies[i].r.body); memmove(replies + i, replies + i + 1, (--replied - i) * sizeof *replies); }
static void app_cancel(void *user, uint64_t id) { (void)user; for (u32 i = 0; i < replied; i++) if (replies[i].r.id == id) { drop_reply(i); return; } }
static i64 app_now(void *user, const sotto_request *q, void *buffer, size_t size) {
    (void)user;
    reply a;
    so_fail_alloc(0);
    ask(q, &a);
    upset(&a);
    i64 n = a.r.problem ? a.r.problem : a.ranged && a.from < a.to ? (i64)SO_MIN((size_t)(a.to - a.from), size) : SOTTO_SERVER;
    if (n > 0) memcpy(buffer, a.r.body + a.from, (size_t)n);
    so_free(a.r.body);
    return n;
}
static void give(u32 i) { // delivers an answer, or a piece of music
    reply a = replies[i];
    char date[40], length[20], range[60];
    if (a.r.problem) { drop_reply(i); sotto_http_done(s, a.r.id, a.r.problem); return; }
    snprintf(date, sizeof date, "Thu, 24 Dec 2026 08:%02u:%02u GMT", sim.library / 60 % 60, sim.library % 60);
    if (a.ranged) {
        u32 n = SO_MIN(a.to - a.from, 700u);
        snprintf(length, sizeof length, "%u", a.to - a.from);
        snprintf(range, sizeof range, "bytes %u-%u/%u", a.from, a.to - 1, a.whole);
        replies[i].begun = true;
        replies[i].from += n;
        if (!a.begun)
            sotto_http_head(
                s, a.r.id, 206, (const char *const[]){ "Content-Type", a.r.type, "Content-Length", length, "Content-Range", range, "ETag", "\"1\"", NULL });
        if (n) sotto_http_body(s, a.r.id, a.r.body + a.from, n);
        for (i = 0; i < replied && replies[i].r.id != a.r.id; i++) {}
        if (i == replied || replies[i].from < replies[i].to) return;
        drop_reply(i);
        sotto_http_done(s, a.r.id, SOTTO_OK);
        return;
    }
    memmove(replies + i, replies + i + 1, (--replied - i) * sizeof *replies);
    snprintf(length, sizeof length, "%u", a.r.size);
    sotto_http_head(s, a.r.id, a.r.status, (const char *const[]){ "Content-Type", a.r.type, "Date", date, a.whole ? "Content-Length" : NULL, length, NULL });
    u32 first = a.r.size > 200 ? a.r.size / 2 : a.r.size; // short answers, such as a refusal, arrive in one piece
    if (first) sotto_http_body(s, a.r.id, a.r.body, first);
    if (first < a.r.size) sotto_http_body(s, a.r.id, a.r.body + first, a.r.size - first);
    sotto_http_done(s, a.r.id, SOTTO_OK);
    so_free(a.r.body);
}
static u32 kind_of(const char *key) {
    return !strcmp(key, "navidrome") ? SOTTO_SOURCE_NAVIDROME : !strcmp(key, "jellyfin") ? SOTTO_SOURCE_JELLYFIN : SOTTO_SOURCE_PLEX;
}
static i32 secret_get(void *user, const char *key, char *value, size_t size) {
    (void)user;
    return *secrets[kind_of(key)] ? snprintf(value, size, "%s", secrets[kind_of(key)]) : -1;
}
static void secret_set(void *user, const char *key, const char *value) {
    (void)user;
    snprintf(secrets[kind_of(key)], sizeof *secrets, "%s", value ? value : "");
}

// ---- The app ----
static char base[200], spare[220];
static bool waits;      // reading may wait for the server: http_now
static bool dry;        // memory may have run out in this call
static bool code_seen;
// A file was damaged. An older state of the library may not know that the server has a playlist, and shows it once
// more.
static bool harmed;
// A sign-out was requested and is still to come. Everything done until then is lost with it.
static bool leaving;
static void nothing_is_sure(const char *why);
static u32 opened; // how often the library was opened: the number of a change is not valid after the next opening
static void open_it(void) {
    opened++;
    sotto_host host = { .user = &f,
        .wake = front_wake,
        .http = app_http,
        .http_cancel = app_cancel,
        .http_now = waits ? app_now : NULL,
        .secret_get = secret_get,
        .secret_set = secret_set };
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = base, .host = &host, .silent = 1, .manual = 1 };
    f.woken = false;
    i32 r = sotto_open(&c, &s);
    if (r && dry) { MUST(!s); so_fail_alloc(0); r = sotto_open(&c, &s); }
    MUST(!r && s, "%s", sotto_problem_text(r));
    f.s = s;
    refused = disk_bad != 0;
}
static void close_it(void) { sotto_close(s); s = f.s = NULL; while (replied) drop_reply(replied - 1); }
static void read_events(void) {
    sotto_event e;
    f.woken = false;
    while (sotto_next_event(s, &e)) {
        MUST(e.type > 0 && e.type <= SOTTO_EVENT_COVERS && e.problem <= 0, "%d %d", e.type, e.problem);
        if (e.problem) TELL("event %u, problem %d", e.type, e.problem);
        sotto_source o;
        // The event can also be an older one, of the source that is being left.
        if (e.type == SOTTO_EVENT_SOURCE && leaving && (sotto_get_source(s, &o), o.type != sim.type)) { nothing_is_sure("signed out now"); leaving = false; }
        if (e.type != SOTTO_EVENT_SIGN_IN) continue;
        sotto_sign_in_state g;
        sotto_get_sign_in(s, &g);
        TELL("sign in: running %d, problem %d, code %s", g.running, g.problem, g.code);
        code_seen |= *g.code != 0;
    }
}
// The token is no longer valid: the next track is tried again every 15 s, so the library never rests.
static bool shut_out;
static void settle(void) { // until nothing is due any more
    for (u32 i = 0; i < 30000; i++) {
        if (shut_out && i > 1000) return;
        while (replied) give(0);
        i32 wait = sotto_pump(s, 20);
        read_events();
        if (wait < 0 && !replied && !f.woken) return;
        if (!replied) clock_ms += wait < 0 ? 1 : SO_MIN(SO_MAX(wait, 1), 600000);
    }
    sotto_scan_state t;
    sotto_get_scan(s, &t);
    MUST(false, "it never rests: scanning %d, %u asks, it wants to be called in %d ms", t.running, replied, sotto_pump(s, 20));
}
static u32 source_now(void) { sotto_source o; sotto_get_source(s, &o); return o.type; }
static char address[200]; // where the user signed in
static void ask_sign_in(bool by_code, bool right) {
    const char *password = !right ? "wrong" : sim.type == SOTTO_SOURCE_NAVIDROME ? sim.token : "secret-pw";
    by_code |= sim.type == SOTTO_SOURCE_PLEX;
    if (sim.type == SOTTO_SOURCE_NAVIDROME) by_code = false;
    // A login is renewed where it was made. Without a port the app looks for the server and may find it at another
    // address, which would make it another account.
    sotto_source o;
    sotto_get_source(s, &o);
    if (o.type == sim.type && o.address[0]) snprintf(address, sizeof address, "%s", o.address);
    else if (!address[0]) snprintf(address, sizeof address, "http://sim.invalid");
    sotto_sign_in(s, sim.type, address, by_code ? "" : "admin", by_code ? "" : password);
}

// ---- The state as text: likes, plays, playlists by name ----
static u32 number_in(sotto_id id) {
    sotto_track t;
    u32 n = 0;
    return sotto_get_tracks(s, &id, 1, &t) == 1 && sscanf(t.title, "Track \"%u\"", &n) == 1 ? n : 9999;
}
static sotto_id ids_of[SIM_TRACKS]; // the ids in the app of the tracks of the server; 0: not here
static void find_tracks(void) {
    memset(ids_of, 0, sizeof ids_of);
    sotto_list *l = source_now() == sim.type ? sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "") : NULL;
    for (u32 i = 0; l && i < l->count; i++) { u32 n = number_in(l->ids[i]); if (n < SIM_TRACKS) ids_of[n] = l->ids[i]; }
    sotto_free_list(l);
}
typedef struct lists_text { char at[400][900]; u32 count; } lists_text;
static int by_text(const void *a, const void *b) { return strcmp(a, b); }
static void put(char *to, size_t room, const char *form, ...) {
    size_t n = strlen(to);
    va_list v;
    va_start(v, form);
    vsnprintf(to + n, room - n, form, v);
    va_end(v);
}
static void show_app(char *to, size_t room, lists_text *t) {
    *to = 0;
    t->count = 0;
    find_tracks();
    for (u32 i = sim.first; i < SIM_TRACKS; i++) {
        sotto_track x = { 0 };
        if (!ids_of[i] || !sotto_get_tracks(s, &ids_of[i], 1, &x)) put(to, room, " no %u", i);
        else if (x.liked || x.plays) put(to, room, " %u%s(%u)", i, x.liked ? "*" : "", x.plays);
    }
    for (u32 i = 0; i < sim.first; i++) if (ids_of[i]) put(to, room, " still %u", i);
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count && t->count < SO_LEN(t->at); i++) {
        sotto_playlist p;
        if (!sotto_get_playlists(s, &l->ids[i], 1, &p) || p.id == SOTTO_LIKED) continue;
        char *text = t->at[t->count++];
        snprintf(text, sizeof *t->at, "\"%s\"", p.title);
        sotto_list *in = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, p.id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
        for (u32 k = 0; in && k < in->count; k++) put(text, sizeof *t->at, " %u", number_in(in->ids[k]));
        sotto_free_list(in);
    }
    sotto_free_list(l);
    qsort(t->at, t->count, sizeof *t->at, by_text);
    for (u32 i = 0; i < t->count; i++) put(to, room, "; %s", t->at[i]);
}
// compares two texts written by the functions here, without the plays
static bool same_hearts(const char *a, const char *b) {
    for (;;) {
        const char *x = strchr(a, '*'), *y = strchr(b, '*');
        if (!x || !y) return !x == !y;
        const char *p = x, *q = y;
        while (p > a && p[-1] != ' ') p--;
        while (q > b && q[-1] != ' ') q--;
        if (x - p != y - q || memcmp(p, q, (size_t)(x - p))) return false;
        a = x + 1;
        b = y + 1;
    }
}
static void show_server(char *to, size_t room, lists_text *t) {
    *to = 0;
    t->count = 0;
    for (u32 i = sim.first; i < SIM_TRACKS; i++) if (sim.liked[i] || sim.plays[i]) put(to, room, " %u%s(%u)", i, sim.liked[i] ? "*" : "", sim.plays[i]);
    for (u32 i = 0; i < SIM_LISTS && t->count < SO_LEN(t->at); i++) if (sim.lists[i].id) {
        char *text = t->at[t->count++];
        snprintf(text, sizeof *t->at, "\"%s\"", sim.lists[i].title);
        for (u32 k = 0; k < sim.lists[i].count; k++) put(text, sizeof *t->at, " %u", sim.lists[i].at[k].track);
    }
    qsort(t->at, t->count, sizeof *t->at, by_text);
    for (u32 i = 0; i < t->count; i++) put(to, room, "; %s", t->at[i]);
}

// ---- What the user did, and must not be lost ----
enum { UNKNOWN_YET, LIKED, NOT_LIKED };
static u8 hearts[SIM_TRACKS];
static struct own { bool made, known; u32 count, tracks[40]; } own[6]; // playlists "Own 0" ...
// A new playlist stays only in the app when there was no memory or disk space to tell the server about it: the library
// cannot know that it was not refused.
static bool poor;
// Playlists "Both 0" ... change on both sides: the app changes the tracks with an even number, and the server the odd
// ones, as if by another device. So the expected result is known, whichever change comes first.
static struct both {
    bool made, known, named /* another name */, in[SIM_TRACKS];
    u32 undo, undo_of /* `opened` then */, undo_track;
    bool undo_in, undo_name;
} both[3];
static void nothing_is_sure(const char *why) {
    for (u32 i = 0; i < SO_LEN(both); i++) both[i].known = false;
    TELL("not sure any more: %s", why);
    poor |= dry || refused || disk_bad;
    memset(hearts, 0, sizeof hearts);
    for (u32 i = 0; i < SO_LEN(own); i++) own[i].known = false;
}
static u32 list_here(const char *title, sotto_id *out) { // how many have this name
    u32 n = 0;
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_playlist p;
        if (sotto_get_playlists(s, &l->ids[i], 1, &p) == 1 && !strcmp(p.title, title)) {
            *out = p.id;
            n++;
        }
    }
    sotto_free_list(l);
    return n;
}
static void like(void) {
    u32 t = some_track(), how = pick(3);
    find_tracks();
    if (!ids_of[t]) return;
    u8 before = hearts[t];
    u32 n = sotto_like(s, SOTTO_TRACK, ids_of[t], how & 1);
    TELL("like %u: %u, %u", t, how & 1, n);
    if (n) hearts[t] = how & 1 ? LIKED : NOT_LIKED;
    if (n && how & 2) {
        i32 undone = sotto_undo(s, n);
        MUST(!undone || dry, "undo: %d", undone);
        hearts[t] = undone || before == UNKNOWN_YET ? UNKNOWN_YET : how & 1 ? NOT_LIKED : LIKED;
    }
}
static void own_list(void) {
    u32 i = pick(SO_LEN(own) - 1), what = pick(5);
    struct own *o = &own[i];
    char title[20];
    sotto_id id = 0;
    snprintf(title, sizeof title, "Own %u", i);
    find_tracks();
    if (!o->made) {
        if (source_now() != sim.type || !(id = sotto_new_playlist(s, title))) return;
        *o = (struct own){ .made = true, .known = !dry };
        TELL("new playlist %s: %u", title, id);
    } else if (list_here(title, &id) != 1) { if (id) o->known = false; return; } // there twice, or not here now
    sotto_list *in = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    bool same = in && in->count == o->count;
    for (u32 k = 0; same && k < in->count; k++) same = number_in(in->ids[k]) == o->tracks[k];
    // A track may be gone, or an older answer is shown until the next sync.
    if (!same && o->known) { TELL("%s is not as it was left: %u tracks, %u", title, in ? in->count : 0, o->count); o->known = false; }
    if (what < 3) for (u32 n = pick(3) + 1; n--;) {
        u32 t = some_track();
        bool there = !ids_of[t] || o->count == SO_LEN(o->tracks);
        for (u32 k = 0; k < o->count; k++) there |= o->tracks[k] == t; // Jellyfin keeps a track only once
        if (there || !sotto_playlist_add(s, id, SOTTO_TRACK, ids_of[t])) continue;
        o->tracks[o->count++] = t;
        TELL("%s: +%u", title, t);
    } else if (what == 3 && same && o->count) {
        u32 k = pick(o->count - 1);
        if (sotto_playlist_remove(s, id, k, 1)) {
            memmove(o->tracks + k, o->tracks + k + 1, (o->count - k - 1) * sizeof *o->tracks);
            o->count--;
            TELL("%s: without place %u", title, k);
        }
    } else if (what == 4 && same && o->count > 1) {
        u32 k = pick(o->count - 1), to = pick(o->count - 1), t = o->tracks[k];
        if (sotto_playlist_move(s, id, k, to)) {
            memmove(o->tracks + k, o->tracks + k + 1, (o->count - k - 1) * sizeof *o->tracks);
            memmove(o->tracks + to + 1, o->tracks + to, (o->count - 1 - to) * sizeof *o->tracks);
            o->tracks[to] = t;
            TELL("%s: place %u to %u", title, k, to);
        }
    } else if (what == 5) {
        u32 n = sotto_delete_playlist(s, id);
        TELL("%s: deleted, %u", title, n);
        if (n && pick(1)) { i32 undone = sotto_undo(s, n); MUST(!undone || dry, "undo: %d", undone); TELL("%s: and back: %d", title, undone); }
        // the name is not used again, because the playlist may come back when the answer was lost
        else if (n) *o = (struct own){ .made = true };
    }
    if (dry) o->known = false;
    sotto_free_list(in);
}

static void both_title(char *to, size_t room, u32 i, bool named) { snprintf(to, room, named ? "Both %u, renamed" : "Both %u", i); }
static sim_list *both_there(u32 i) { // the playlist on the server
    char a[40], b[40];
    both_title(a, sizeof a, i, false);
    both_title(b, sizeof b, i, true);
    for (u32 k = 0; k < SIM_LISTS; k++) if (sim.lists[k].id && (!strcmp(sim.lists[k].title, a) || !strcmp(sim.lists[k].title, b))) return &sim.lists[k];
    return NULL;
}
static void both_sides(void) {
    u32 i = pick(SO_LEN(both) - 1), what = pick(9), t = some_track();
    struct both *o = &both[i];
    char title[40], other[40];
    sotto_id id = 0;
    if (dry) return;
    if (what < 4) { // another device
        sim_list *p = both_there(i);
        t |= 1;
        if (!p || t < sim.first || t >= SIM_TRACKS) return;
        u32 at = 0;
        while (at < p->count && p->at[at].track != t) at++;
        if (at < p->count) list_out(p, at); else list_add(p, t);
        o->in[t] = false;
        for (u32 k = 0; k < p->count; k++) o->in[t] |= p->at[k].track == t;
        list_changed(p);
        TELL("Both %u: %u is %s over there", i, t, o->in[t] ? "in" : "out");
        return;
    }
    if (source_now() != sim.type) return;
    both_title(title, sizeof title, i, o->named);
    both_title(other, sizeof other, i, !o->named);
    find_tracks();
    t &= ~1u;
    if (t < sim.first || !ids_of[t]) return;
    if (!o->made) {
        if (both_there(i) || !(id = sotto_new_playlist(s, title))) return;
        *o = (struct both){ .made = true, .known = !dry, .named = o->named };
        TELL("new playlist %s: %u", title, id);
    // there twice, or an older answer is shown until the next sync
    } else if (list_here(title, &id) != 1) return;
    if (what == 9) {
        o->undo = sotto_rename_playlist(s, id, other);
        o->undo_of = opened;
        o->undo_track = 0;
        o->undo_name = o->named;
        if (o->undo) o->named = !o->named;
        TELL("%s is renamed: %u", title, o->undo);
        return;
    }
    if (what == 8 && o->undo && o->undo_of == opened) { // perhaps a long time later
        i32 r = sotto_undo(s, o->undo);
        TELL("%s: undone, %d", title, r);
        if (!r && o->undo_track) o->in[o->undo_track] = o->undo_in;
        else if (!r) o->named = o->undo_name;
        o->undo = 0;
        return;
    }
    sotto_list *in = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    u32 at = 0;
    while (in && at < in->count && in->ids[at] != ids_of[t]) at++;
    if (in && (at < in->count) == o->in[t]) {
        u32 n = at < in->count ? sotto_playlist_remove(s, id, at, 1) : sotto_playlist_add(s, id, SOTTO_TRACK, ids_of[t]);
        TELL("%s: %u is %s here, %u", title, t, o->in[t] ? "out" : "in", n);
        if (n) { o->undo = n; o->undo_of = opened; o->undo_track = t; o->undo_in = o->in[t]; o->in[t] = !o->in[t]; }
    }
    sotto_free_list(in);
}
static void both_right(void) {
    for (u32 i = 0; i < SO_LEN(both); i++) if (both[i].made && both[i].known) {
        char title[40];
        both_title(title, sizeof title, i, both[i].named);
        sim_list *p = both_there(i);
        MUST(p, "%s is lost", title);
        MUST(harmed || !strcmp(p->title, title), "\"%s\" should be \"%s\"", p->title, title);
        for (u32 t = sim.first; t < SIM_TRACKS; t++) {
            bool in = false;
            for (u32 k = 0; k < p->count; k++) in |= p->at[k].track == t;
            // After damage the library may have forgotten what the server had. Then nothing is removed.
            MUST(in == both[i].in[t] || (harmed && in), "%s: %u is %s", title, t, in ? "still there" : "lost");
        }
    }
}
// The app was killed in the middle of something. The last changes may be lost, or be only on the server. But everything
// that the app still shows as the user left it must be on the server in the end.
static void as_it_is_now(void) {
    find_tracks();
    for (u32 t = sim.first; t < SIM_TRACKS; t++) {
        sotto_track x = { 0 };
        if (!hearts[t] || !ids_of[t] || sotto_get_tracks(s, &ids_of[t], 1, &x) != 1 || !x.liked != (hearts[t] == NOT_LIKED)) hearts[t] = UNKNOWN_YET;
    }
    for (u32 i = 0; i < SO_LEN(own) + SO_LEN(both); i++) {
        struct own *o = i < SO_LEN(own) ? &own[i] : NULL;
        struct both *b = o ? NULL : &both[i - SO_LEN(own)];
        char title[40];
        sotto_id id = 0;
        if (o) snprintf(title, sizeof title, "Own %u", i); else { both_title(title, sizeof title, i - SO_LEN(own), b->named); b->undo = 0; }
        if (o ? !o->made : !b->made) continue;
        sotto_list *in = list_here(title, &id) == 1 ? sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "") : NULL;
        bool same = in && (!o || in->count == o->count);
        if (o) for (u32 k = 0; same && k < in->count; k++) same = number_in(in->ids[k]) == o->tracks[k];
        else for (u32 t = sim.first + (sim.first & 1); same && t < SIM_TRACKS; t += 2) {
            bool there = false;
            for (u32 k = 0; k < in->count; k++) there |= in->ids[k] == ids_of[t];
            same = there == b->in[t];
        }
        if (!same) { if (o) o->known = false; else b->known = false; }
        sotto_free_list(in);
    }
}

// ---- Copies of files, and missing files ----
static int delete_one(const char *path, const struct stat *t, int what, struct FTW *w) { (void)t; (void)what; (void)w; return remove(path); }
static int copy_one(const char *path, const struct stat *t, int what, struct FTW *w) { // copies from base to spare
    (void)w; (void)t;
    char to[500], some[16384];
    snprintf(to, sizeof to, "%s%s", spare, path + strlen(base));
    if (what == FTW_D) return __real_mkdir(to, 0700);
    int in = open(path, O_RDONLY), out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    MUST(in >= 0 && out >= 0);
    for (ssize_t n; (n = read(in, some, sizeof some)) > 0;) MUST(__real_write(out, some, (size_t)n) == n);
    close(in); close(out);
    return 0;
}
static void kill_it(bool rested) { // only what is in the files now remains
    char before[sizeof secrets];
    if (rested) sotto_rest(s);
    bool sure = !refused && !disk_bad;
    if (!sure) nothing_is_sure("killed");
    disk_bad = 0;
    TELL("killed");
    memcpy(before, secrets, sizeof secrets);
    nftw(base, copy_one, 8, FTW_PHYS);
    bool away = sim.away;
    sim.away = true; // what the library still sends while closing was never sent
    close_it();
    sim.away = away;
    memcpy(secrets, before, sizeof secrets);
    nftw(base, delete_one, 8, FTW_DEPTH | FTW_PHYS);
    MUST(!__real_rename(spare, base) || errno == ENOENT);
    open_it();
    if (rested || !sure) return;
    // another source is in use, so its state cannot be checked
    if (source_now() == sim.type) as_it_is_now(); else nothing_is_sure("killed");
}
static char found_files[40][300];
static u32 found_count;
static int find_one(const char *path, const struct stat *t, int what, struct FTW *w) {
    (void)t; (void)w;
    if (what == FTW_F && !strstr(path, "/cache/") && !strstr(path, "/files/") && found_count < SO_LEN(found_files))
        snprintf(found_files[found_count++], sizeof *found_files, "%s", path);
    return 0;
}
// Damages one file between two starts. Likes, playlists and changes not yet sent to the server are stored in two files.
static void damage(void) {
    static u8 all[1 << 22];
    harmed = true;
    if (refused || disk_bad) nothing_is_sure("damage after a full disk");
    disk_bad = 0;
    if (pick(1)) sotto_rest(s);
    close_it();
    found_count = 0;
    nftw(base, find_one, 8, FTW_PHYS);
    qsort(found_files, found_count, sizeof *found_files, by_text);
    if (found_count) {
        const char *path = found_files[pick(found_count - 1)];
        u32 way = pick(5);
        int in = open(path, O_RDONLY);
        ssize_t n = in < 0 ? 0 : read(in, all, sizeof all);
        if (in >= 0) close(in);
        u32 at = n > 0 ? pick((u32)n - 1) : 0;
        TELL("damage: %s, way %u, at %u of %zd", path, way, at, n);
        if (way == 0) unlink(path);
        else {
            if (way == 1) n = 0;
            else if (way == 2) n = at;
            else if (way == 3) memset(all + at, 0, SO_MIN((size_t)n - at, (size_t)4096));
            else if (n > 0) all[at] ^= (u8)(1u << pick(7));
            int out = open(path, O_WRONLY | O_TRUNC);
            MUST(out >= 0 && __real_write(out, all, (size_t)n) == n);
            close(out);
        }
    }
    open_it();
}
static int check_file(const char *path, const struct stat *t, int what, struct FTW *w) { // a download with its final name must be complete
    static u8 bytes[1 << 20];
    const char *name = strrchr(path, '/') + 1;
    (void)w;
    if (what != FTW_F || strlen(name) != 16 || !(strstr(path, "/files/") || strstr(path, "/heard/"))) return 0;
    int in = open(path, O_RDONLY);
    ssize_t n = read(in, bytes, sizeof bytes);
    close(in);
    bool good = false;
    for (u32 i = 0; i < SONGS; i++) good |= n == (ssize_t)songs[i].size && !memcmp(bytes, songs[i].at, songs[i].size);
    MUST(good, "%s: %lld bytes, and no song is so", path, (long long)t->st_size);
    return 0;
}

// ---- One step ----
static void somebody_else(void) {
    u32 what = pick(7), t = some_track(), lists = 0;
    if (dry) return; // the lack of memory is meant for the library, not for the server
    for (u32 i = 0; i < SIM_LISTS; i++) lists += sim.lists[i].id != 0;
    if (what < 2) { sim.liked[t] = !sim.liked[t]; hearts[t] = UNKNOWN_YET; }
    else if (what == 2) sim.plays[t]++;
    else if (what == 3) { if (sim.first < SIM_TRACKS - 6) forget_track(); }
    else if (what == 4) { if (lists < 40) list_new("Theirs"); } // no more than can be shown at the end
    else for (u32 i = 0; i < SIM_LISTS; i++) if (sim.lists[i].id && !strncmp(sim.lists[i].title, "Theirs", 6)) {
        sim_list *p = &sim.lists[i];
        if (what == 5) {
            bool there = false;
            for (u32 k = 0; k < p->count; k++) there |= p->at[k].track == t;
            if (!there) list_add(p, t);
        } else if (what == 6) list_out(p, 0);
        else { list_free(p); break; }
        list_changed(p);
        break;
    }
}
static void look_at(void) { // pages as an app draws them: everything they refer to must exist
    find_tracks();
    u32 t = some_track(), what = pick(6);
    sotto_id id = ids_of[t];
    sotto_track x = { 0 };
    if (id) MUST(sotto_get_tracks(s, &id, 1, &x) == 1 || dry);
    if (what == 0) { sotto_picture p; i32 r = sotto_get_cover(s, x.cover, 64, &p); MUST((r == 1) == (p.held != NULL)); sotto_free_picture(&p); }
    else if (what == 1) { sotto_lyrics w; i32 r = sotto_get_lyrics(s, id, &w); MUST(r != 1 || (w.count && w.lines)); }
    else if (what == 2) sotto_free_results(sotto_search(s, "track", 10));
    else if (what == 3) sotto_free_list(sotto_home(s, pick(4), 10));
    else if (what == 4) { sotto_path p; sotto_get_path(s, &p); }
    else if (what == 5) { sotto_pin(s, SOTTO_ALBUM, x.album, 1); sotto_free_list(sotto_pins(s)); }
    else { sotto_download_state d; sotto_get_download(s, SOTTO_EVERYTHING, 0, &d); MUST(d.done <= d.tracks && d.bytes_done <= d.bytes + 1000000); }
    sotto_player p;
    sotto_get_player(s, &p);
    MUST(p.position >= 0 && (!p.playing || p.track));
}
static void play(void) {
    sotto_id some[6];
    u32 n = 0, what = pick(9);
    find_tracks();
    if (what < 4) {
        for (u32 i = 0; i < 6; i++) { sotto_id id = ids_of[some_track()]; if (id) some[n++] = id; }
        if (n) sotto_play_tracks(s, some, n, 0, what == 3, SOTTO_NOTHING, 0);
    } else if (what == 4) sotto_next(s);
    else if (what == 5) sotto_seek(s, pick(3000));
    else if (what == 6) sotto_set_playing(s, (i32)pick(1));
    else if (what == 7) { sotto_sound d; sotto_get_sound(s, &d); d.quality = pick(1) ? 128 : 0; d.crossfade = pick(3) * 200; sotto_set_sound(s, &d); }
    else if (what == 8) sotto_previous(s);
    else sotto_set_metered(s, (i32)pick(1));
}
static void step(bool scarce, bool small_disk, bool harm) {
    u32 what = pick(63);
    if (scarce && !pick(12)) { so_fail_alloc(1 + pick(600)); dry = true; }
    if (shows) fprintf(stderr, "%u: %zu left, at %.0f%s\n", what, storm_left, clock_ms, dry ? ", little memory" : "");
    switch (what) {
    case 0: case 1: case 2: case 3: case 4: case 5: like(); break;
    case 6: case 7: case 8: case 9: case 10: case 11: own_list(); break;
    case 12: case 13: case 14: case 15: somebody_else(); break;
    case 16: case 17: case 18: play(); break;
    case 19: case 20: look_at(); break;
    case 21:
    case 22: {
        find_tracks();
        u32 t = some_track();
        if (ids_of[t]) sotto_download(s, pick(3) ? SOTTO_TRACK : SOTTO_EVERYTHING, ids_of[t], pick(3) != 0);
        break;
    }
    case 23: sim.away = !sim.away; TELL("away %d", sim.away); break;
    case 24: case 25: case 26: twists = 1 + pick(6); break;
    case 27: sotto_scan(s, 0); break;
    case 28: sotto_scan(s, 1); break;
    case 29: close_it(); if (refused || disk_bad) nothing_is_sure("closed with a full disk"); open_it(); break;
    case 30: kill_it(pick(3) != 0); break;
    case 31: case 32: if (harm) damage(); break;
    case 33: if (pick(1)) { sotto_use_files(s); } else sotto_use_server(s, sim.type); break;
    case 34: sotto_use_server(s, sim.type); break;
    case 35: ask_sign_in(pick(1), pick(3) != 0); break;
    case 36: sotto_cancel_sign_in(s); break;
    case 37: if (!pick(3)) { TELL("sign out"); sotto_sign_out(s, sim.type); leaving = true; } break;
    // whoever is signed in must sign in again
    case 38: snprintf(sim.token, sizeof sim.token, "token-%u", pick(9)); TELL("the token is another"); break;
    case 39: sim.home_gone = pick(1); break;
    case 40: if (small_disk) { disk_good = pick(40); disk_bad = 1 + pick(60); } break;
    case 41: sotto_rest(s); break;
    case 42: sim.strict = !sim.strict; break;
    case 43: read_events(); break;
    case 44: clock_ms += pick(255) * 1000.0; break;
    // The answer has arrived but was not read yet, so what is done now comes in between.
    case 45: if (replied) give(pick(replied - 1)); break;
    case 46: in_between = true; break;
    case 47: case 48: case 49: case 50: case 51: case 52: both_sides(); break;
    default: // time passes, and an answer arrives
        for (u32 n = 1 + pick(5); n--;) {
            if (replied) give(pick(replied - 1));
            clock_ms += pick(63);
            sotto_pump(s, (i32)pick(20));
        }
    }
    if (dry) { so_fail_alloc(0); nothing_is_sure("little memory"); dry = false; }
    if (leaving) nothing_is_sure("signing out");
    MUST(!test_failures);
}

static void run(const u8 *bytes, size_t size) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    static char here[400000], there[400000];
    static lists_text here_lists, there_lists;
    nftw(base, delete_one, 8, FTW_DEPTH | FTW_PHYS);
    nftw(spare, delete_one, 8, FTW_DEPTH | FTW_PHYS);
    storm_at = bytes; storm_left = size;
    clock_ms = 1e6;
    so_test_skip = 0;
    so_test_still = false;
    sim_begin(types[pick(2)]);
    u32 how = pick(255);
    sim.first = SIM_TRACKS - 8 - (how & 7) * 5;
    so_test_page = 2 + (how >> 3 & 7) * 3;
    waits = how & 64;
    so_stream_test_k = how & 128 ? 1 : 1024;
    how = pick(255);
    wild = how & 1;
    bool scarce = (how & 6) == 6, small_disk = (how & 24) == 24, harm = how & 32, kept = how & 64;
    dry = refused = refusal = code_seen = leaving = poor = harmed = in_between = false;
    disk_good = disk_bad = twists = 0;
    memset(secrets, 0, sizeof secrets);
    memset(hearts, 0, sizeof hearts);
    memset(own, 0, sizeof own);
    memset(both, 0, sizeof both);
    long_way = name_count = 0;
    front_init(&f);
    open_it();
    ask_sign_in(how & 128, true);
    for (u32 i = 0; i < 6 && source_now() != sim.type; i++) settle();
    settle();
    find_tracks();
    MUST(source_now() == sim.type && ids_of[SIM_TRACKS - 1], "not signed in to kind %u", sim.type);
    MUST(code_seen == (sim.type == SOTTO_SOURCE_PLEX || (sim.type == SOTTO_SOURCE_JELLYFIN && how & 128)));
    if (kept) sotto_download(s, SOTTO_TRACK, ids_of[SIM_TRACKS - 1], 1);
    for (u32 i = 0; storm_left && i < 300; i++) step(scarce, small_disk, harm);

    // Nothing fails any more.
    TELL("== calm");
    so_fail_alloc(0);
    disk_bad = twists = 0;
    sim.away = sim.home_gone = false;
    sotto_set_playing(s, 0);
    if (scarce) { close_it(); open_it(); }
    shut_out = true;
    settle();
    shut_out = false;
    ask_sign_in(false, true); // the token may have changed
    for (u32 i = 0; i < 6; i++) settle();
    MUST(source_now() == sim.type, "not signed in");
    // the first one may send waiting changes while it reads
    for (u32 i = 0; i < 2; i++) { sotto_scan(s, 1); settle(); }
    sotto_scan_state t;
    sotto_get_scan(s, &t);
    MUST(!t.running && !t.problem, "problem %d", t.problem);
    show_app(here, sizeof here, &here_lists);
    show_server(there, sizeof there, &there_lists);
    TELL("app:   %s\nserver:%s", here, there);
    bool same = !strcmp(here, there);
    if (!same && (poor || refused || harmed || refusal)) {
        // a play that could not be noted for the server because there was no memory is counted only here
        same = same_hearts(here, there);
        for (u32 i = 0; i < there_lists.count; i++) {
            bool found = false;
            for (u32 k = 0; k < here_lists.count; k++) found |= !strcmp(there_lists.at[i], here_lists.at[k]);
            same &= found;
        }
    }
    MUST(same, "the app and the server are not the same\napp:   %s\nserver:%s", here, there);
    for (u32 i = sim.first; i < SIM_TRACKS && !wild; i++)
        MUST(!hearts[i] || sim.liked[i] == (hearts[i] == LIKED), "the heart of %u is lost: it was %s", i, hearts[i] == LIKED ? "liked" : "not liked");
    for (u32 i = 0; i < SO_LEN(own) && !wild; i++) if (own[i].made && own[i].known) {
        char text[900];
        bool found = false;
        snprintf(text, sizeof text, "\"Own %u\"", i);
        for (u32 k = 0; k < own[i].count; k++) if (own[i].tracks[k] >= sim.first) put(text, sizeof text, " %u", own[i].tracks[k]);
        for (u32 k = 0; k < there_lists.count; k++) {
            const char *is = there_lists.at[k], *head = strstr(text, "\" ");
            // After damage the library may have forgotten what the server had. Then nothing is removed, but nothing may
            // be missing.
            bool all = harmed && !strncmp(is, text, head ? (size_t)(head - text) + 1 : strlen(text));
            for (u32 n = 0; all && n < own[i].count; n++)
                if (own[i].tracks[n] >= sim.first) {
                    char one[12];
                    snprintf(one, sizeof one, " %u", own[i].tracks[n]);
                    all = strstr(is, one);
                }
            found |= all || !strcmp(is, text);
        }
        MUST(found, "a playlist is lost: %s\nserver:%s", text, there);
    }
    if (!wild) both_right();
    close_it();
    nftw(base, check_file, 8, FTW_PHYS);
    sim_end();
    so_cond_free(&f.more);
    so_mutex_free(&f.lock);
    MUST(!test_failures);
}
int LLVMFuzzerInitialize(int *argc, char ***argv);
int LLVMFuzzerInitialize(int *argc, char ***argv) {
    (void)argc; (void)argv;
    shows = getenv("SHOW");
    address[0] = 0;
    snprintf(base, sizeof base, "%s/fuzz_sources_%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    snprintf(spare, sizeof spare, "%s_copy", base);
    for (u32 i = 0; i < SONGS; i++) {
        char title[20];
        snprintf(title, sizeof title, "TITLE=%u", i);
        flac_make(&songs[i], (const char *[]){ title, NULL }, NULL, 0, 20 + 20 * i);
    } // 3 to 14 KB
    png_make(&picture, 40, colour_of(3));
    return 0;
}
int LLVMFuzzerTestOneInput(const u8 *data, size_t size);
int LLVMFuzzerTestOneInput(const u8 *data, size_t size) {
    i64 before = blocks;
    run(data, size);
    if (blocks == before) return 0;
    before = blocks; // the test itself keeps some memory the first time
    run(data, size);
    MUST(blocks == before, "%lld blocks of memory are lost", (long long)(blocks - before));
    return 0;
}
