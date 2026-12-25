// A client of a music server for the tests: a host that counts requests and can be disconnected, and a small library
// that receives what a sync delivers.
#ifndef SERVER_CLIENT_H
#define SERVER_CLIENT_H
#include "../src/server.h"
extern double so_test_skip; extern bool so_test_still;
#include "test.h"
#include <math.h>

typedef struct track { const char *key, *title, *artist, *album, *album_key, *label, *cover, *genre; u32 number, disc, year, ms, codec, rate, bits, kbps;
    i32 liked, plays; bool lyrics; float gain; u64 round; } track;
typedef struct album { const char *key; i32 liked; } album;
typedef struct playlist { const char *key, *title; const char **tracks; u32 count, round; bool can_edit; } playlist;
typedef struct client {
    so_net *net;
    sotto_host real;           // the host below passes requests to this one
    bool cut_off;
    u32 asked, playing;
    so_server *server;
    so_pool *pool;
    track *tracks; u32 count, room, *slots, mask;
    album *albums; u32 album_count, album_room;
    playlist *lists; u32 list_count, list_room;
    u64 round;
    bool whole, began;
    u32 begins, ends, given, changes, made;
    i32 problem;
    bool listed, listed_new; u32 lists_told; char made_key[128];
    char details[300];         // of the last track
    char *lrc; i32 lrc_problem; bool lrc_done;
    so_login login; i32 sign_in; bool signed_in; char code[64], link[128];
} client;

static u32 slot_of(const client *c, so_str key) {
    u32 i = (u32)so_hash(key.at, key.size, 0) & c->mask;
    while (c->slots[i] && !so_str_same(so_str_of(c->tracks[c->slots[i] - 1].key), key)) i = (i + 1) & c->mask;
    return i;
}
static void index_tracks(client *c, u32 mask) {
    so_free(c->slots);
    c->mask = mask;
    c->slots = so_alloc((size_t)mask + 1, sizeof *c->slots);
    for (u32 i = 0; i < c->count; i++) c->slots[slot_of(c, so_str_of(c->tracks[i].key))] = i + 1;
}
static track *find_track(client *c, const char *key) { u32 s = c->slots[slot_of(c, so_str_of(key))]; return s ? &c->tracks[s - 1] : NULL; }
static album *find_album(client *c, const char *key) {
    for (u32 i = 0; i < c->album_count; i++) if (!strcmp(c->albums[i].key, key)) return &c->albums[i];
    return NULL;
}
static playlist *find_list(client *c, const char *title) {
    for (u32 i = 0; i < c->list_count; i++) if (!strcmp(c->lists[i].title, title)) return &c->lists[i];
    return NULL;
}

static void on_begin(void *user, bool whole) {
    client *c = user;
    so_fail_alloc(0);
    CHECK(!c->began);
    c->began = true;
    c->begins++;
    c->whole = whole;
    c->round++;
}
static void on_tracks(void *user, const so_track_in *t, u32 count) {
    client *c = user;
    so_fail_alloc(0);
    CHECK(c->began);
    for (; count; t++, count--, c->given++) {
        CHECK(t->key.size);
        if ((u64)c->count * 2 >= c->mask) index_tracks(c, c->mask * 2 + 1);
        u32 s = slot_of(c, t->key);
        if (!c->slots[s]) {
            CHECK(so_reserve(&c->tracks, &c->room, (u64)c->count + 1));
            c->tracks[c->count++] = (track){ .key = so_pool_add(c->pool, t->key) };
            c->slots[s] = c->count;
        }
        track *o = &c->tracks[c->slots[s] - 1];
        if (getenv("TRACE")) fprintf(stderr, "%s track %s: liked %d, %d plays\n", c->login.device_id, o->key, t->liked, t->plays);
        #define TEXT(s) (int)(s).size, (s).at
        snprintf(c->details, sizeof c->details, "%.*s|%.*s|%.*s|%.*s|%.*s|%lld|%g %g %g %g", TEXT(t->artists), TEXT(t->genre), TEXT(t->artist_key),
            TEXT(t->mb_track), TEXT(t->mb_album), (long long)t->added, (double)t->track_gain, (double)t->track_peak,
            (double)t->album_gain, (double)t->album_peak);
        for (char *p = c->details; *p; p++) if (*p == '\x1f') *p = '+';
        #define KEEP(text) so_pool_intern(c->pool, text)
        *o = (track){ o->key, KEEP(t->title), KEEP(t->artist), KEEP(t->album), KEEP(t->album_key), KEEP(t->label), KEEP(t->cover), KEEP(t->genre), t->number,
            t->disc, t->year, t->length_ms,
            t->format.codec, t->format.rate, t->format.bits, t->format.kbps, t->liked, t->plays, t->lyrics_elsewhere, t->track_gain, c->round };
    }
}
static void on_album(void *user, so_str key, i32 liked, i64 added) {
    client *c = user;
    so_fail_alloc(0);
    (void)added;
    CHECK(c->began && key.size);
    const char *k = so_pool_intern(c->pool, key);
    album *a = find_album(c, k);
    if (!a) { CHECK(so_reserve(&c->albums, &c->album_room, (u64)c->album_count + 1)); a = &c->albums[c->album_count++]; a->key = so_pool_add(c->pool, key); }
    a->liked = liked;
}
static void on_playlist(void *user, so_str key, so_str title, const so_str *tracks, u32 count, bool can_edit) {
    client *c = user;
    so_fail_alloc(0);
    CHECK(c->began);
    if (getenv("TRACE")) fprintf(stderr, "%s LIST %.*s: %u\n", c->login.device_id, (int)title.size, title.at, count);
    playlist *p = NULL;
    for (u32 i = 0; i < c->list_count; i++) if (so_str_same(so_str_of(c->lists[i].key), key)) p = &c->lists[i];
    if (!p) {
        CHECK(so_reserve(&c->lists, &c->list_room, (u64)c->list_count + 1));
        p = &c->lists[c->list_count++];
        *p = (playlist){ .key = so_pool_add(c->pool, key) };
    }
    so_free(p->tracks);
    p->title = so_pool_add(c->pool, title);
    p->can_edit = can_edit;
    p->tracks = so_alloc(count, sizeof *p->tracks);
    p->count = count;
    p->round = (u32)c->round;
    for (u32 i = 0; i < count; i++) p->tracks[i] = so_pool_intern(c->pool, tracks[i]);
}
static void on_progress(void *user, u32 done, u32 total) { client *c = user; so_fail_alloc(0); CHECK(c->began && done <= total, "%u of %u", done, total); }
static void on_likes(void *user, u32 kind, const so_str *keys, u32 count) {
    client *c = user;
    so_fail_alloc(0);
    CHECK(c->began);
    if (kind == SOTTO_TRACK) { for (u32 i = 0; i < c->count; i++) c->tracks[i].liked = 0; } else for (u32 i = 0; i < c->album_count;
        i++) c->albums[i].liked = 0;
    for (u32 i = 0; i < count; i++) {
        const char *k = so_pool_intern(c->pool, keys[i]);
        if (kind == SOTTO_TRACK) { track *t = find_track(c, k); if (t) t->liked = 1; } else { album *a = find_album(c, k); if (a) a->liked = 1; }
    }
}
static void on_playlists(void *user, const so_str *keys, u32 count) {
    client *c = user;
    so_fail_alloc(0);
    CHECK(c->began);
    c->lists_told++;
    c->listed = c->made > 0; // the last report about playlists, if one was already made here
    c->listed_new = false;
    for (u32 k = 0; k < count; k++) c->listed_new |= so_str_same(keys[k], so_str_of(c->made_key));
    for (u32 i = 0; i < c->list_count;) {
        bool there = false;
        for (u32 k = 0; k < count; k++) there |= so_str_same(keys[k], so_str_of(c->lists[i].key));
        if (there) { i++; continue; }
        so_free(c->lists[i].tracks);
        c->lists[i] = c->lists[--c->list_count];
    }
}
static void on_made(void *user, so_str name, so_str key) {
    client *c = user;
    so_fail_alloc(0);
    (void)name;
    c->made++;
    snprintf(c->made_key, sizeof c->made_key, "%.*s", (int)key.size, key.at);
}
static void on_change(void *user) { ((client *)user)->changes++; }
static void on_end(void *user, i32 problem) {
    client *c = user;
    so_fail_alloc(0);
    if (c->began && c->whole && problem == SOTTO_OK) {
        u32 n = 0;
        for (u32 i = 0; i < c->count; i++) if (c->tracks[i].round == c->round) c->tracks[n++] = c->tracks[i];
        c->count = n;
        index_tracks(c, c->mask);
    }
    c->began = false;
    c->ends++;
    c->problem = problem;
}

// so_fail_alloc is meant for allocations of the library only, so each call into this client turns it off.
// ---- The host ----
static void host_http(void *user, const sotto_request *r) {
    client *c = user;
    so_fail_alloc(0);
    c->asked++;
    if (getenv("TRACE")) fprintf(stderr, "%s %s %s %.*s\n", (char *)c->login.device_id, r->method, r->url, (int)SO_MIN(r->body_size, 300), r->body ?
        (const char *)r->body : "");
    if (c->cut_off) so_net_done(c->net, r->id, SOTTO_NO_CONNECTION); else c->real.http(c->real.user, r);
}
static void host_cancel(void *user, uint64_t id) { client *c = user; if (!c->cut_off) c->real.http_cancel(c->real.user, id); }

static void client_open(client *c, const sotto_host *real) {
    c->real = *real;
    c->pool = so_pool_new();
    index_tracks(c, 1023);
    sotto_host h = *real;
    h.user = c; h.http = host_http; h.http_cancel = host_cancel;
    c->net = so_net_new(&h, NULL, NULL);
}
static void client_serve(client *c) { // as at the start of the app
    so_server_env env = { c, on_begin, on_tracks, on_album, on_playlist, on_progress, on_end, on_likes, on_playlists, on_made, on_change, NULL };
    c->server = so_server_new(c->net, &c->login, &env);
    CHECK(c->server);
}
static void client_close(client *c) {
    so_server_free(c->server);
    so_net_free(c->net);
    so_pool_free(c->pool);
    for (u32 i = 0; i < c->list_count; i++) so_free(c->lists[i].tracks);
    so_free(c->tracks); so_free(c->slots); so_free(c->albums); so_free(c->lists); so_free(c->lrc);
    so_login_free(&c->login);
}
static void on_code(void *user, const char *code, const char *link) {
    client *c = user;
    snprintf(c->code, sizeof c->code, "%s", code);
    snprintf(c->link, sizeof c->link, "%s", link);
}
static void on_signed_in(void *user, i32 problem, const so_login *g) {
    client *c = user;
    so_fail_alloc(0);
    CHECK(!c->signed_in && (problem == SOTTO_OK) == (g != NULL));
    c->signed_in = true;
    c->sign_in = problem;
    char *text = NULL;
    so_login_free(&c->login);
    if (g) { CHECK(so_login_write(g, &text) == SOTTO_OK && so_login_read(text, &c->login) == SOTTO_OK); so_free(text); }
}
static void on_lrc(void *user, i32 problem, so_str lrc) {
    client *c = user;
    so_fail_alloc(0);
    so_free(c->lrc);
    c->lrc = so_alloc((size_t)lrc.size + 1, 1);
    memcpy(c->lrc, lrc.at, lrc.size);
    c->lrc_problem = problem;
    c->lrc_done = true;
}
#endif
