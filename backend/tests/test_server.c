// Tests sign-in, sync and sending with the three kinds of servers. By default the servers are simulated by
// server_sim.h. To test against a real one:
// test_server live subsonic|jellyfin ADDRESS USER PASSWORD [TITLE OF AN ALBUM TRACK...]
#include "inputs.h"
#include "server_storm.h"
#include <unistd.h>
#include <sys/resource.h>

static client a, b;
static double turn(client *c) { i32 w = so_net_turn(c->net); return w < 0 ? 20 : w; }
#define UNTIL(what, ms) do { \
    double end_ = so_now() + (ms); \
    while (!(what) && so_now() < end_) { \
        double wait_ = turn(&a), other_ = turn(&b); \
        if (sim.type) so_test_skip += 20; else if (!(what)) usleep((unsigned)(SO_MIN(SO_MIN(wait_, other_), 2.0) * 1000)); \
    } \
    CHECK(what, "waited %d ms", (int)(ms)); } while (0)

static i32 sign_in(client *c, u32 type, const char *address, const char *user, const char *password, const char *id) {
    c->signed_in = false;
    so_sign_in *g = so_sign_in_new(c->net, type, address, user, password, "Test m\xc3\xbcsli \"1\"", id, on_code, on_signed_in, c);
    UNTIL(c->signed_in, 60000);
    so_sign_in_free(g);
    return c->sign_in;
}
static u32 synced(client *c, const char *mark, bool thorough) { // returns the number of requests
    char *last = strdup(mark ? mark : so_server_mark(c->server));
    u32 ends = c->ends, asked = c->asked;
    so_server_sync(c->server, last, thorough);
    UNTIL(c->ends > ends, 600000);
    free(last);
    return c->asked - asked;
}
static bool empty(client *c) { u8 *t; size_t n; if (so_server_waiting(c->server, &t, &n)) return false; bool e = n == 2; so_free(t); return e; }
static bool is_list(const playlist *p, const char *const *keys, u32 count) {
    if (!p || p->count != count) { fprintf(stderr, "%u tracks\n", p ? p->count : 9999); return false; }
    for (u32 i = 0; i < count; i++) if (strcmp(p->tracks[i], keys[i])) { fprintf(stderr, "differs at %u\n", i); return false; }
    return true;
}
typedef struct bytes { u64 size; bool done; i32 problem; char start[16]; } bytes;
static bool on_bytes(void *user, i32 status, const char *const *headers, const void *p, size_t size) {
    bytes *g = user;
    (void)status;
    (void)headers;
    if (!g->size) memcpy(g->start, p, SO_MIN(size, sizeof g->start));
    g->size += size;
    return true;
}
static void on_bytes_end(void *user, const so_answer *ans) { bytes *g = user; g->done = true; g->problem = ans->problem; }
static bytes fetch(client *c, char *url) { bytes g = { 0 }; CHECK(url);
    so_net_ask(c->net, &(so_ask){ .url = url, .headers = so_server_headers(c->server), .again = true, .part = on_bytes,
        .done = on_bytes_end, .user = &g }); so_free(url); UNTIL(g.done, 30000); return g; }

// Everything that a user does, with two devices, against any server.
static void everything(u32 type, const char *address, const char *user, const char *password, u32 expected) {
    if (type != SOTTO_SOURCE_PLEX) CHECK(sign_in(&a, type, address, user, "wrong", "id-a") == SOTTO_SIGN_IN, "%d", a.sign_in);
    CHECK(sign_in(&a, type, address, user, password, "id-a") == SOTTO_OK, "%d", a.sign_in);
    if (a.sign_in) return;
    char *text;
    so_login_write(&a.login, &text);
    CHECK(!*password || !strstr(text, password), "the password is kept");
    so_free(text);
    CHECK(sign_in(&b, type, address, user, password, "id-b") == SOTTO_OK);
    client_serve(&a);
    client_serve(&b);

    double t = so_now();
    u32 asked = synced(&a, "", false);
    CHECK(!a.problem && a.whole && a.count == expected, "problem %d, %u tracks", a.problem, a.count);
    if (!sim.type) fprintf(stderr, "first sync: %u tracks, %u albums, %u playlists, %u requests, %.0f ms\n", a.count, a.album_count, a.list_count, asked,
        so_now() - t);
    if (!a.count) return;
    synced(&b, "", false);
    u32 begins = a.begins;
    t = so_now();
    asked = synced(&a, NULL, false);
    CHECK(!a.problem && a.begins == begins && asked <= 4, "%u begins, %u requests", a.begins - begins, asked);
    if (!sim.type) fprintf(stderr, "second sync: %u requests, %.0f ms\n", asked, so_now() - t);
    char *mark = strdup(so_server_mark(a.server)); // the app is restarted
    so_server_free(a.server);
    client_serve(&a);
    synced(&a, mark, false);
    CHECK(!a.problem && a.begins == begins);
    free(mark);
    const track *x = &a.tracks[0];
    CHECK(*x->title && *x->artist && *x->album && *x->album_key && x->ms > 0 && x->number && x->codec && x->liked >= 0 && x->plays >= 0);
    u32 dsd = 0;
    for (u32 i = 0; i < a.count; i++) if (a.tracks[i].codec == SOTTO_CODEC_DSD) {
        dsd++;
        CHECK(a.tracks[i].bits == 1 && a.tracks[i].rate >= 2822400, "DSD as %u/%u", a.tracks[i].bits, a.tracks[i].rate);
    }
    if (sim.type == SOTTO_SOURCE_JELLYFIN) CHECK(dsd == 1, "%u", dsd);
    const char *k[10];
    for (u32 i = 0; i < 10; i++) k[i] = a.tracks[(u64)i * a.count / 10].key;

    // Likes, in both directions.
    so_server_like(b.server, SOTTO_TRACK, k[1], true);
    so_server_like(b.server, SOTTO_TRACK, k[2], false);
    so_server_like(b.server, SOTTO_TRACK, k[2], true);
    so_server_like(b.server, SOTTO_ALBUM, x->album_key, true);
    UNTIL(empty(&b), 20000);
    asked = synced(&a, NULL, false);
    CHECK(find_track(&a, k[1])->liked == 1 && find_track(&a, k[2])->liked == 1 && find_track(&a, k[3])->liked == 0 && find_album(&a, x->album_key)->liked == 1);
    CHECK(!a.whole, "likes made all tracks to be read again: %u requests", asked);
    so_server_like(a.server, SOTTO_TRACK, k[1], false);
    so_server_like(a.server, SOTTO_TRACK, k[2], false);
    so_server_like(a.server, SOTTO_ALBUM, x->album_key, false);
    UNTIL(empty(&a), 20000);
    synced(&b, NULL, false);
    CHECK(find_track(&b, k[1])->liked == 0 && find_track(&b, k[2])->liked == 0 && find_album(&b, x->album_key)->liked == 0);

    // A new playlist, changed before the server has answered.
    u32 made = a.made;
    so_server_playlist(a.server, "+1", "Test \"\xc3\xa4\" & 1", k, 5, NULL, NULL);
    const char *six[] = { k[0], k[1], k[2], k[3], k[4], type == SOTTO_SOURCE_JELLYFIN ? k[5] : k[1] }; // one track twice; Jellyfin removes the second one
    so_server_playlist(a.server, "+1", NULL, six, 6, NULL, NULL);
    UNTIL(empty(&a) && a.made > made, 20000);
    synced(&b, NULL, false);
    CHECK(is_list(find_list(&b, "Test \"\xc3\xa4\" & 1"), six, 6) && find_list(&b, "Test \"\xc3\xa4\" & 1")->can_edit);
    synced(&a, NULL, false);
    CHECK(is_list(find_list(&a, "Test \"\xc3\xa4\" & 1"), six, 6));
    char key[128];
    snprintf(key, sizeof key, "%s", a.made_key);
    begins = a.begins;
    synced(&a, NULL, false);
    CHECK(a.begins == begins);
    // Changed on both sides: while offline, a removes number 1 and adds 7; b removes 3 and adds 8.
    a.cut_off = true;
    const char *of_a[] = { k[0], k[2], k[3], k[4], six[5], k[7] }, *of_b[] = { k[0], k[1], k[2], k[4], six[5], k[8] };
    so_server_playlist(a.server, key, NULL, of_a, 6, NULL, NULL);
    so_server_played(a.server, k[0], so_date() - 100);
    so_server_played(a.server, k[0], so_date() - 86400);
    so_server_playlist(b.server, key, NULL, of_b, 6, NULL, NULL);
    UNTIL(empty(&b), 20000);
    CHECK(!empty(&a));
    u8 *waiting; size_t size; // the app closes before there is a connection
    CHECK(so_server_waiting(a.server, &waiting, &size) == SOTTO_OK);
    mark = strdup(so_server_mark(a.server));
    so_server_free(a.server);
    a.cut_off = false;
    client_serve(&a);
    i32 plays = find_track(&a, k[0])->plays;
    CHECK(so_server_resume(a.server, waiting, size) == SOTTO_OK);
    so_free(waiting);
    synced(&a, mark, false);
    free(mark);
    UNTIL(empty(&a), 20000);
    synced(&a, NULL, true);
    synced(&b, NULL, true);
    const char *of_both[] = { k[0], k[2], k[4], six[5], k[7], k[8] };
    CHECK(is_list(find_list(&a, "Test \"\xc3\xa4\" & 1"), of_both, 6));
    CHECK(is_list(find_list(&b, "Test \"\xc3\xa4\" & 1"), of_both, 6));
    CHECK(find_track(&a, k[0])->plays == plays + 2, "%d after %d", find_track(&a, k[0])->plays, plays);
    // A new order and a new name in one change.
    const char *turned[] = { k[8], k[7], six[5], k[4], k[2], k[0] };
    so_server_playlist(b.server, key, "Test 2", turned, 6, NULL, NULL);
    UNTIL(empty(&b), 20000);
    synced(&a, NULL, false);
    CHECK(is_list(find_list(&a, "Test 2"), turned, 6) && !find_list(&a, "Test \"\xc3\xa4\" & 1"));
    so_server_playlist(b.server, key, NULL, turned, 0, NULL, NULL);
    UNTIL(empty(&b), 20000);
    synced(&a, NULL, false);
    CHECK(is_list(find_list(&a, "Test 2"), turned, 0));
    so_server_playlist_gone(a.server, key);
    UNTIL(empty(&a), 20000);
    synced(&b, NULL, false);
    CHECK(!find_list(&b, "Test 2"));
    // A long one.
    const char **many = so_alloc(a.count, sizeof *many);
    u32 count = SO_MIN(a.count, 1000);
    for (u32 i = 0; i < count; i++) many[i] = a.tracks[(u64)i * 7 % a.count].key;
    so_server_playlist(a.server, NULL, "Long", many, count, NULL, NULL);
    UNTIL(empty(&a), 60000);
    synced(&b, NULL, false);
    CHECK(is_list(find_list(&b, "Long"), many, count));
    so_server_playlist_gone(a.server, a.made_key);
    UNTIL(empty(&a), 20000);
    so_free(many);

    // Lyrics, covers, music.
    u32 timed = 0, plain = 0;
    for (u32 i = 0; i < a.count && (!timed || !plain) && i < 400; i++) if (a.tracks[i].lyrics) {
        a.lrc_done = false;
        so_server_lyrics(a.server, a.tracks[i].key, on_lrc, &a);
        UNTIL(a.lrc_done, 20000);
        if (a.lrc_problem == SOTTO_NOT_FOUND) continue;
        CHECK(!a.lrc_problem && *a.lrc, "%d", a.lrc_problem);
        if (*a.lrc != '[') { plain++; }
        else if (!timed++) { CHECK(!strncmp(a.lrc, "[00:00.50]First line ", 21) && strstr(a.lrc, "[00:01.25]Second \"line\"\n"), "%s", a.lrc); }
    }
    if (expected == 300) CHECK(timed, "no lyrics");
    if (*x->cover) {
        bytes full = fetch(&a, so_server_cover_url(a.server, x->cover, 0)), little = fetch(&a, so_server_cover_url(a.server, x->cover, 100));
        CHECK(!full.problem && full.size > 100 && !little.problem && little.size > 100 &&
            little.size <= full.size, "%d %d, %d %d", full.problem, (int)full.size, little.problem, (int)little.size);
    } else CHECK(expected != 300, "no cover");
    for (u32 i = 0; i < a.count; i++) if (a.tracks[i].codec == SOTTO_CODEC_FLAC) {
        bytes whole = fetch(&a, so_server_track_url(a.server, a.tracks[i].key, 0)), small = fetch(&a, so_server_track_url(a.server, a.tracks[i].key, 64));
        CHECK(!whole.problem && !memcmp(whole.start, "fLaC", 4) && !small.problem && small.size > 1000 &&
            small.size < whole.size, "%d %d, %d %d", whole.problem, (int)whole.size, small.problem, (int)small.size);
        if (!sim.type) fprintf(stderr, "original %d bytes, small copy %d, begins with %.4s\n", (int)whole.size, (int)small.size, small.start);
        break;
    }

    // The token is revoked.
    char *right = a.login.token;
    a.login.token = strdup("tffffffffffffffffffffffffffffffff:00");
    so_server_free(a.server);
    client_serve(&a);
    synced(&a, "", false);
    CHECK(a.problem == SOTTO_SIGN_IN && a.count == expected, "%d", a.problem);
    so_free(right);
    // The connection is lost in the middle.
    b.cut_off = true;
    synced(&b, NULL, true);
    CHECK(b.problem == SOTTO_NO_CONNECTION && b.count == expected);
    b.cut_off = false;
}

// ---- Answers written by hand ----
typedef struct reply { const char *part_of_url, *body; } reply;
static const reply *replies;
static void hand_http(void *user, const sotto_request *r) {
    const reply *p = replies;
    (void)user;
    while (p->part_of_url && !strstr(r->url, p->part_of_url)) p++;
    CHECK(p->part_of_url, "nothing for %s", r->url);
    so_net_head(a.net, r->id, p->part_of_url ? 200 : 404, (const char *const[]){ "Date", "Thu, 24 Dec 2026 08:47:09 GMT", NULL });
    if (p->part_of_url) so_net_body(a.net, r->id, p->body, strlen(p->body));
    so_net_done(a.net, r->id, SOTTO_OK);
}
static void hand_cancel(void *user, uint64_t id) { (void)user; (void)id; }
static void by_hand(u32 type, const reply *r) {
    char *text;
    a = (client){ 0 };
    replies = r;
    client_open(&a, &(sotto_host){ .http = hand_http, .http_cancel = hand_cancel });
    so_login g = { .type = type, .address = "http://s", .user = "u", .token = "t0:1", .user_id = "7", .name = "", .device_id = "d", .section = "",
        .others = "", .device = "x" };
    CHECK(so_login_write(&g, &text) == SOTTO_OK && so_login_read(text, &a.login) == SOTTO_OK);
    so_free(text);
    client_serve(&a);
}
static void lyrics_are(const char *wanted) {
    a.lrc_done = false;
    so_server_lyrics(a.server, "1", on_lrc, &a);
    for (u32 i = 0; i < 10 && !a.lrc_done; i++) so_net_turn(a.net);
    CHECK(a.lrc_done && !a.lrc_problem && !strcmp(a.lrc, wanted), "%d %s", a.lrc_problem, a.lrc ? a.lrc : "");
}

// SO_MAX evaluates its arguments twice. A number that was read inside it was read twice, and the second read returned
// the next value.
static void numbers_are_read_once(void) {
    by_hand(SOTTO_SOURCE_NAVIDROME, (const reply[]){ { "getLyricsBySongId",
        "{\"subsonic-response\":{\"status\":\"ok\",\"lyricsList\":{\"structuredLyrics\":[{\"synced\":true,\"line\":["
        "{\"start\":1500,\"value\":\"one\"},{\"start\":100,\"value\":\"two\"},{\"value\":\"three\",\"start\":62340}],\"offset\":250}]}}}" }, { NULL, NULL } });
    lyrics_are("[00:01.25]one\n[00:00.00]two\n[01:02.09]three\n");
    client_close(&a);
    by_hand(SOTTO_SOURCE_JELLYFIN, (const reply[]){
        { "/Lyrics", "{\"Metadata\":{},\"Lyrics\":[{\"Start\":5000000,\"Text\":\"one\"},{\"Text\":\"two\",\"Start\":623400000},{\"Text\":\"three\"}]}" },
        { "Limit=0", "{\"TotalRecordCount\":2,\"StartIndex\":9,\"Items\":[]}" }, { "isFavorite", "{\"TotalRecordCount\":0,\"Items\":[]}" },
            { "=Playlist", "{\"TotalRecordCount\":0,\"Items\":[]}" },
        { "=MusicAlbum", "{\"TotalRecordCount\":1,\"StartIndex\":9,\"Items\":[{\"Id\":\"A\",\"Name\":\"Album\"}]}" },
        { "StartIndex=0&Limit=500", "{\"TotalRecordCount\":2,\"StartIndex\":9,\"Items\":[{\"Id\":\"1\",\"Name\":\"One\",\"AlbumId\":\"A\"},{\"Id\":\"2\","
            "\"Name\":\"Two\",\"AlbumId\":\"A\"}]}" }, { NULL, NULL } });
    lyrics_are("[00:00.50]one\n[01:02.34]two\nthree\n");
    so_server_sync(a.server, "", false);
    for (u32 i = 0; i < 50 && !a.ends; i++) so_net_turn(a.net);
    CHECK(a.ends == 1 && !a.problem && a.count == 2 && a.asked == 10, "%u ends, problem %d, %u tracks, %u requests", a.ends, a.problem, a.count, a.asked);
    CHECK(strstr(so_server_mark(a.server), "2026-12-24T08:47:09Z|2\"") && strstr(so_server_mark(a.server), "\"tracks\":2"), "%s", so_server_mark(a.server));
    client_close(&a);
}

// Of several lyrics, translations are skipped, and those with times come before those without.
static void the_right_lyrics(void) {
#define ONE_LYRICS(kind, line) "{" kind "\"line\":[{" line "}]}"
#define PLAIN ONE_LYRICS("\"kind\":\"main\",", "\"value\":\"plain\"")
#define TIMED ONE_LYRICS("", "\"start\":0,\"value\":\"timed\"")
#define FOREIGN ONE_LYRICS("\"kind\":\"translation\",", "\"start\":0,\"value\":\"other\"")
    static const char *const cases[][2] = {
        { PLAIN "," TIMED "," FOREIGN, "[00:00.00]timed\n" }, { TIMED "," PLAIN, "[00:00.00]timed\n" }, { FOREIGN "," PLAIN, "plain\n" }, { FOREIGN, NULL },
        { TIMED "," ONE_LYRICS("", "\"start\":0,\"value\":\"second\""), "[00:00.00]timed\n" } };
    for (u32 i = 0; i < SO_LEN(cases); i++) {
        char text[1024];
        snprintf(text, sizeof text, "{\"subsonic-response\":{\"status\":\"ok\",\"lyricsList\":{\"structuredLyrics\":[%s]}}}", cases[i][0]);
        by_hand(SOTTO_SOURCE_NAVIDROME, (const reply[]){ { "getLyricsBySongId", text }, { NULL, NULL } });
        if (cases[i][1]) lyrics_are(cases[i][1]);
        else {
            so_server_lyrics(a.server, "1", on_lrc, &a);
            for (u32 k = 0; k < 10 && !a.lrc_done; k++) so_net_turn(a.net);
            CHECK(a.lrc_done && a.lrc_problem == SOTTO_NOT_FOUND, "%d", a.lrc_problem);
        }
        client_close(&a);
    }
}

// ---- A new token ----
enum { ASKED = 64 };
// r: the request exactly as the host got it, because it may be read until it is done
static struct { sotto_request r; char *url, *let_in; bool open; } asked[ASKED];
static u32 asked_count;
static void slow_http(void *user, const sotto_request *r) {
    (void)user;
    CHECK(asked_count < ASKED);
    asked[asked_count++] = (typeof(asked[0])){ *r, strdup(r->url), strdup(so_header(r->headers, "Authorization")), true };
}
static void slow_cancel(void *user, uint64_t id) { (void)user; for (u32 i = 0; i < asked_count; i++) if (asked[i].r.id == id) asked[i].open = false; }
static void slow_answer(u32 i, i32 status, const char *body) {
    // Still open, and still with the old headers.
    CHECK(asked[i].open && !strcmp(asked[i].let_in, so_header(asked[i].r.headers, "Authorization")) && !strcmp(asked[i].url, asked[i].r.url));
    asked[i].open = false;
    so_net_head(a.net, asked[i].r.id, status, NULL);
    so_net_body(a.net, asked[i].r.id, body, strlen(body));
    so_net_done(a.net, asked[i].r.id, SOTTO_OK);
    so_net_turn(a.net);
}
static void slow_open(u32 type, so_login *g) {
    char *text;
    a = (client){ 0 };
    client_open(&a, &(sotto_host){ .http = slow_http, .http_cancel = slow_cancel });
    *g = (so_login){ .type = type, .address = "http://one", .user = type == SOTTO_SOURCE_PLEX ? "" : "Ann", .token = type == SOTTO_SOURCE_NAVIDROME ?
        "toldtoldtoldtold:1" : "oldoldold",
        .user_id = type == SOTTO_SOURCE_NAVIDROME ? "" : "7", .name = "", .device_id = "d", .section = "", .server = type == SOTTO_SOURCE_NAVIDROME ? "" :
            "S", .others = "", .device = "x" };
    CHECK(so_login_write(g, &text) == SOTTO_OK && so_login_read(text, &a.login) == SOTTO_OK);
    so_free(text);
    client_serve(&a);
}
static void slow_close(void) {
    client_close(&a);
    for (u32 i = 0; i < asked_count; i++) { free(asked[i].url); free(asked[i].let_in); }
    asked_count = 0;
}
static bool refused(const so_login *g) { // returns true when the login is refused and changes nothing
    char *before = so_server_track_url(a.server, "1/2.flac", 0), *let_in = strdup(so_header(so_server_headers(a.server), "Authorization"));
    i32 r = so_server_login(a.server, g);
    char *after = so_server_track_url(a.server, "1/2.flac", 0);
    bool same = r == SOTTO_BAD_ARGUMENT && !strcmp(before, after) && !strcmp(let_in, so_header(so_server_headers(a.server), "Authorization"));
    so_free(before);
    so_free(after);
    free(let_in);
    return same;
}
static void new_token(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    so_login g;
    for (u32 i = 0; i < 3; i++) {
        slow_open(types[i], &g);
        const char *const *headers = so_server_headers(a.server);
        g.token = i ? "newnewnew" : "tnewtnewtnewtnew:2";
        so_login other = g; // other logins are refused
        other.type = types[(i + 1) % 3];
        CHECK(refused(&other));
        other = g; if (i) other.user_id = "8"; else other.user = "Bob";
        CHECK(refused(&other));
        other = g; other.server = "T"; other.address = "http://two";
        if (i) CHECK(refused(&other));
        u32 nth = 1; // memory runs out at each place in turn
        for (;; nth++) {
            so_fail_alloc(nth);
            i32 r = so_server_login(a.server, &g);
            so_fail_alloc(0);
            char *url = so_server_track_url(a.server, "1/2.flac", 0);
            const char *token = i == 0 ? url : so_header(headers, i == 1 ? "Authorization" : "X-Plex-Token");
            CHECK(strstr(token, r ? (i ? "oldoldold" : "toldtold") : i ? "newnewnew" : "tnewtnew") && !strstr(token, r ? "tnew" : "told") &&
                so_server_headers(a.server) == headers, "%s", token);
            so_free(url);
            if (r == SOTTO_OK) break;
            CHECK(r == SOTTO_NO_MEMORY);
        }
        CHECK(nth > 10, "%u", nth);
        other = g; other.user = i ? "Ann II" : "ANN"; other.address = "http://two"; // the same id with a new name; another address
        CHECK(!so_server_login(a.server, &other));
        char *url = so_server_track_url(a.server, "1/2.flac", 0);
        CHECK(!strncmp(url, "http://two/", 11), "%s", url);
        so_free(url);
        slow_close();
    }

    // The date of an old play.
    slow_open(SOTTO_SOURCE_JELLYFIN, &g);
    static const struct { i64 when; const char *text; } dates[] = { { 0, "1970-01-01T00:00:00Z" }, { 951868799, "2000-02-29T23:59:59Z" },
        { 951868800, "2000-03-01T00:00:00Z" }, { 1735689599, "2024-12-31T23:59:59Z" }, { 1767225600, "2026-01-01T00:00:00Z" } };
    for (u32 i = 0; i < SO_LEN(dates); i++) {
        so_server_played(a.server, "1", dates[i].when);
        CHECK(asked_count == i + 1 && strstr(asked[i].url, dates[i].text), "%s", asked[i].url);
        slow_answer(i, 200, "{}");
    }
    slow_close();

    // What is under way and what waits, with Jellyfin.
    slow_open(SOTTO_SOURCE_JELLYFIN, &g);
    so_server_like(a.server, SOTTO_TRACK, "1", true);
    CHECK(asked_count == 1 && strstr(asked[0].let_in, "oldoldold"));
    slow_answer(0, 401, ""); // the token was revoked: the change waits, and is not retried for ever
    so_test_skip += 1e7;
    so_net_turn(a.net);
    CHECK(asked_count == 1 && !empty(&a));
    so_server_sync(a.server, "", false);
    u32 of_sync = asked_count;
    CHECK(of_sync > 2);
    g.token = "newnewnew";
    g.address = "http://two";
    CHECK(!so_server_login(a.server, &g) && a.ends == 0);
    for (u32 i = 1; i < of_sync; i++) CHECK(!asked[i].open || strstr(asked[i].url, "/UserFavoriteItems") ||
        strstr(asked[i].url, "/FavoriteItems"), "%s", asked[i].url);
    for (u32 i = 1; i < of_sync; i++) if (asked[i].open) slow_answer(i, 401, ""); // sent with the old token just before
    so_net_turn(a.net);
    CHECK(asked_count > of_sync && strstr(asked[asked_count - 1].let_in, "newnewnew"), "%u after %u", asked_count, of_sync);
    slow_answer(asked_count - 1, 200, "{}");
    CHECK(empty(&a));
    for (u32 i = 0; i < asked_count; i++) CHECK(!strstr(asked[i].let_in, "newnewnew") == !strncmp(asked[i].url, "http://one/", 11), "%s with %s", asked[i].url,
        asked[i].let_in);
    u32 n = asked_count;
    so_server_sync(a.server, "", false);
    CHECK(asked_count > n);
    slow_close();
}

static void small_servers(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 3; i++) {
        sim_begin(types[i]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        u32 failed = test_failures;
        everything(types[i], i == 2 ? "" : i ? "http://sim/under/a/proxy/" : "http://sim", i == 2 ? "" : "admin", i == 2 ? "" : "secret-pw", 300);
        static const char *const details[] = { "One+Two|Rock+Pop|x9|mb||1767225600|-6.5 0.5 -7.25 1",
            "Artist 9+Two|Rock+Pop|x|mb|mb-a|1767225600|-6.5 nan nan nan", "|Rock+Pop|109|||1760000000|nan nan nan nan" };
        CHECK(!strcmp(a.details, details[i]), "%s", a.details);
        if (test_failures > failed) fprintf(stderr, "with server %u\n", types[i]);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// Something else answers in the place of the server for hours. The changes of the user are kept. A change that a
// working server keeps refusing is dropped after a while, and the next one is sent.
static void bad_gateway(sim_reply *r) { r->status = 502; }
static void not_trusted(sim_reply *r) { r->problem = SOTTO_NOT_TRUSTED; }
static void hotel(sim_reply *r) {
    static const char page[] = "<html>Sign in to the network</html>";
    so_free(r->body);
    r->body = so_alloc(sizeof page, 1);
    memcpy(r->body, page, r->size = sizeof page - 1);
}
static void takes_nothing(sim_reply *r) { if (r->size < 130 && !strstr(r->body, "scanStatus")) r->status = 500; }
static void nothing_is_lost(void) {
    static void (*const wrong[])(sim_reply *) = { bad_gateway, not_trusted, hotel, takes_nothing };
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 10; i++) {
        bool plex = i % 3 == 2, lost = i == 9;
        if (plex && wrong[i / 3] == hotel) continue; // Plex is only contacted over https
        sim_begin(types[i % 3]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        CHECK(sign_in(&a, types[i % 3], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        CHECK(a.count == 300);
        sim.twist = wrong[i / 3];
        so_server_like(a.server, SOTTO_TRACK, a.tracks[5].key, true);
        so_server_played(a.server, a.tracks[6].key, so_date());
        for (u32 hour = 0; hour < 8; hour++) {
            for (u32 k = 0; k < 50; k++) { so_test_skip += 20000; turn(&a); }
            synced(&a, NULL, false);
        }
        CHECK(empty(&a) == lost, "with %u", i);
        sim.twist = NULL;
        synced(&a, NULL, false);
        UNTIL(empty(&a), 600000);
        i32 liked = 0, plays = 0;
        for (u32 t = 0; t < 300; t++) { liked += sim.liked[t]; plays += sim.plays[t]; }
        CHECK(lost || (liked == 1 && plays == 1), "with %u: %d likes, %d plays", i, liked, plays);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// Memory runs out at each place in turn during a sync or a change of a playlist. Nothing may look deleted because of
// that.
static void turns_without_memory(u32 n) {
    sim.hold = true;
    for (u32 i = 0; i < 60; i++) { // one answer after the other, and one of them arrives when there is no memory
        if (i == n % 17) so_fail_alloc(1 + n / 17);
        if (sim.held) sim_give(0);
        turn(&a);
        so_fail_alloc(0);
        so_test_skip += 20;
    }
    sim.hold = false;
    while (sim.held) sim_give(0);
}
static void memory_runs_out(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 3; i++) {
        sim_begin(types[i]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        for (u32 l = 0; l < 3; l++) {
            sim_list *p = list_new((const char *[]){ "One", "Two", "Three" }[l]);
            for (u32 t = 0; t < 4; t++) list_add(p, l * 10 + t);
        }
        for (u32 t = 0; t < 5; t++) sim.liked[t * 7] = 1;
        CHECK(sign_in(&a, types[i], i == 2 ? "" : "http://sim", i == 2 ? "" : "admin", i == 2 ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        char key[128];
        const char *tracks[5];
        for (u32 t = 0; t < 5; t++) tracks[t] = find_list(&a, "One")->tracks[t % 4]; // from the pool, so they stay valid
        snprintf(key, sizeof key, "%s", find_list(&a, "One")->key);
        u32 failed = test_failures;
        for (u32 n = 0; n < 500 && test_failures == failed; n++) {
            sim.library++;
            char *mark = strdup(so_server_mark(a.server));
            so_server_sync(a.server, mark, n % 2);
            free(mark);
            turns_without_memory(n);
            so_server_cancel(a.server);
            a.began = false;
            i32 liked = 0;
            u32 labels = 0;
            for (u32 t = 0; t < a.count; t++) { liked += a.tracks[t].liked; labels += !strcmp(a.tracks[t].label, "Label"); }
            CHECK(a.count == 300 && a.list_count == 3 && liked == 5, "type %u, without number %u: %u tracks, %u lists, %d likes", types[i], n, a.count,
                a.list_count, liked);
            for (u32 l = 0; l < 3; l++) CHECK(a.lists[l].count == 4, "type %u, without number %u: %u tracks in a list", types[i], n, a.lists[l].count);
            CHECK(a.problem || labels == a.count, "%u labels, and all is said to be well", labels);
            for (u32 count = 3; count < 5; count++) { // the last track is removed and comes back
                so_server_playlist(a.server, key, NULL, tracks, count, NULL, NULL);
                if (count == 3) turns_without_memory(n);
                UNTIL(empty(&a), 600000);
                CHECK(sim.lists[0].count == count && sim.lists[1].count == 4, "type %u, without number %u: %u tracks, not %u", types[i], n,
                    sim.lists[0].count, count);
            }
            synced(&a, NULL, false);
        }
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// A removed track stays removed: right after the list was made, in a very long list, and when the list changed on the
// server meanwhile.
static void taken_out(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 6; i++) {
        bool plex = i % 3 == 2;
        u32 count = i < 3 ? 5 : 250;
        sim_begin(types[i % 3]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        CHECK(sign_in(&a, types[i % 3], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        const char *tracks[250];
        for (u32 t = 0; t < count; t++) tracks[t] = a.tracks[t].key;
        so_server_playlist(a.server, "+1", "New", tracks, count, NULL, NULL);
        UNTIL(empty(&a), 600000);
        char key[128];
        snprintf(key, sizeof key, "%s", a.made_key);
        for (u32 round = 0; round < 3; round++) { // before the first sync, then after one, then twice
            so_server_playlist(a.server, key, NULL, tracks, --count, NULL, NULL);
            UNTIL(empty(&a), 600000);
            CHECK(sim.lists[0].count == count, "type %u, round %u: %u tracks, not %u", types[i % 3], round, sim.lists[0].count, count);
            if (!round) synced(&a, NULL, false);
        }
        tracks[count] = a.tracks[299].key; // a removed track comes back
        so_server_playlist(a.server, key, NULL, tracks, count + 1, NULL, NULL);
        so_server_playlist(a.server, key, NULL, tracks, count, NULL, NULL);
        UNTIL(empty(&a), 600000);
        CHECK(sim.lists[0].count == count);
        const u32 other = i < 3 ? 200 : 280;
        // Another device adds a track that this app has not seen yet. That track stays, and the removed ones go.
        {
            list_add(&sim.lists[0], other);
            so_server_playlist(a.server, key, NULL, tracks, --count, NULL, NULL);
            UNTIL(empty(&a), 600000);
            CHECK(sim.lists[0].count == count + 1 && sim.lists[0].at[count].track == other, "type %u: %u tracks", types[i % 3], sim.lists[0].count);
            so_server_playlist(a.server, key, NULL, tracks, --count, NULL, NULL);
            UNTIL(empty(&a), 600000);
            CHECK(sim.lists[0].count == count + 1 && sim.lists[0].at[count].track == other, "type %u: %u tracks", types[i % 3], sim.lists[0].count);
        }
        client_close(&a);
        client_close(&b);
        sim_end();
    }
    // A list of 6,000 tracks, changed on both sides at once. Navidrome only: the others do not allow a track twice, and
    // the simulator has only 300.
    enum { LONG = 6000 };
    static const char *tracks[LONG];
    sim_begin(SOTTO_SOURCE_NAVIDROME);
    a = b = (client){ 0 };
    sotto_host ha = sim_host(&a), hb = sim_host(&b);
    client_open(&a, &ha);
    client_open(&b, &hb);
    CHECK(sign_in(&a, SOTTO_SOURCE_NAVIDROME, "http://sim", "admin", "secret-pw", "id-a") == SOTTO_OK);
    client_serve(&a);
    synced(&a, "", false);
    for (u32 t = 0; t < LONG; t++) tracks[t] = a.tracks[t % 200].key;
    so_server_playlist(a.server, "+1", "Long", tracks, LONG, NULL, NULL);
    UNTIL(empty(&a), 600000);
    char key[128];
    snprintf(key, sizeof key, "%s", a.made_key);
    CHECK(sim.lists[0].count == LONG, "%u", sim.lists[0].count);
    synced(&a, NULL, false);
    list_add(&sim.lists[0], 250);
    list_changed(&sim.lists[0]);
    so_server_playlist(a.server, key, NULL, tracks, LONG - 10, NULL, NULL);
    UNTIL(empty(&a), 600000);
    CHECK(sim.lists[0].count == LONG - 9 && sim.lists[0].at[LONG - 10].track == 250, "taken out of a long list that changed over there too: %u tracks",
        sim.lists[0].count);
    client_close(&a);
    client_close(&b);
    sim_end();
}

// A list is made and then changed, at each moment of a sync.
static void made_during_a_sync(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 3; i++) for (u32 moment = 0; moment < 24; moment++) {
        sim_begin(types[i]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        CHECK(sign_in(&a, types[i], i == 2 ? "" : "http://sim", i == 2 ? "" : "admin", i == 2 ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        const char *tracks[4];
        for (u32 t = 0; t < 4; t++) tracks[t] = a.tracks[t].key;
        for (u32 l = 0; l < 2; l++) for (u32 t = 0; t < 4; t++) if (!t) list_new(l ? "Gone" : "Other"); else list_add(&sim.lists[l], t);
        synced(&a, NULL, true);
        CHECK(a.list_count == 2);
        char gone[128];
        snprintf(gone, sizeof gone, "%s", find_list(&a, "Gone")->key);
        u32 step = 0;
        track *liked = &a.tracks[9], *also = &a.tracks[8];
        sim.library++;
        sim.liked[20] = 1; // the likes are reported again
        sim.hold = true;
        u32 ends = a.ends;
        char *mark = strdup(so_server_mark(a.server));
        so_server_sync(a.server, mark, true);
        free(mark);
        a.made = 0;
        bool made = false, less = false;
        for (u32 n = 0; n < 500 && (a.ends == ends || !less || !empty(&a)); n++) {
            if (n >= moment && !made) { made = true; so_server_playlist(a.server, "+1", "New", tracks, 4, NULL, NULL); }
            // Liked and unliked, changed and deleted: each time the last action counts.
            if (a.ends == ends && n >= moment && !step) { 
                step = 1;
                so_server_like(a.server, SOTTO_TRACK, liked->key, true);
                so_server_like(a.server, SOTTO_TRACK, also->key, true);
                liked->liked = also->liked = 1;
            }
            if (a.ends == ends && step == 1 && n >= moment + 4) {
                step = 2;
                so_server_like(a.server, SOTTO_TRACK, liked->key, false);
                liked->liked = 0;
                so_server_playlist(a.server, gone, NULL, tracks, 2, NULL, NULL);
            }
            if (a.ends == ends && step == 2 && n >= moment + 9) { step = 3; so_server_playlist_gone(a.server, gone); }
            if (a.made && !less) { less = true; so_server_playlist(a.server, a.made_key, NULL, tracks, 3, NULL, NULL); }
            if (sim.held) sim_give(0);
            turn(&a);
            so_test_skip += 20;
        }
        sim.hold = false;
        const sim_list *p = &sim.lists[step == 3 ? 1 : 2];
        for (u32 l = 0; l < SIM_LISTS; l++) if (sim.lists[l].id && !strcmp(sim.lists[l].title, "New")) p = &sim.lists[l];
        CHECK(less && a.ends > ends && !a.problem && p->count == 3, "type %u, moment %u: %u tracks", types[i], moment, p->count);
        CHECK(step < 2 || !liked->liked, "type %u, moment %u: liked again", types[i], moment);
        CHECK(!step || also->liked, "type %u, moment %u: the like is gone", types[i], moment);
        CHECK(step < 3 || !find_list(&a, "Gone"), "type %u, moment %u: the list is back", types[i], moment);
        CHECK(!a.listed || a.listed_new, "type %u, moment %u: the new list is said to be gone", types[i], moment);
        so_server_playlist(a.server, a.made_key, NULL, tracks, 2, NULL, NULL);
        UNTIL(empty(&a), 600000);
        CHECK(p->count == 2, "type %u, moment %u: %u tracks, not 2", types[i], moment, p->count);
        synced(&a, NULL, false);
        CHECK(a.list_count == (step == 3 ? 2 : 3) && find_list(&a, "New")->count == 2 && liked->liked == sim.liked[9]);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// The connection is lost in the middle of a sync, for longer than net.c retries. The sync then continues with the same
// page.
static u32 to_lose;
static void lose(sim_reply *r) { if (a.began && to_lose) { to_lose--; r->problem = SOTTO_NO_CONNECTION; } }
static void lost_pages(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 6; i++) {
        sim_begin(types[i % 3]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        bool plex = i % 3 == 2;
        CHECK(sign_in(&a, types[i % 3], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        sim.twist = lose;
        to_lose = i < 3 ? 7 : 1000;
        synced(&a, "", false);
        if (i < 3) CHECK(!a.problem && a.count == 300 && !to_lose, "type %u: problem %d, %u tracks", types[i], a.problem, a.count);
        if (i > 2) CHECK(a.problem == SOTTO_NO_CONNECTION && to_lose > 900, "type %u: problem %d, %u asked", types[i % 3], a.problem, 1000 - to_lose);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// ---- Texts of any length ----
// Whatever the server sends, nothing is written out of bounds (the address sanitizer checks this), and no track is
// lost.
static void with_long_texts(u32 type) {
    bool plex = type == SOTTO_SOURCE_PLEX;
    sim_begin(type);
    a = b = (client){ 0 };
    sotto_host ha = sim_host(&a), hb = sim_host(&b);
    client_open(&a, &ha);
    client_open(&b, &hb);
    sim.twist = make_long;
    if (sign_in(&a, type, plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK) {
        client_serve(&a);
        synced(&a, "", false);
        CHECK(a.problem || a.count == 300 || (plex && strstr("ratingKey", long_name)), "%u %s way %u: %u tracks", type, long_name, long_way, a.count);
        for (u32 i = 0; i < 2 && a.count > 1; i++) {
            a.lrc_done = false;
            so_server_lyrics(a.server, a.tracks[i].key, on_lrc, &a);
            UNTIL(a.lrc_done, 600000);
            so_server_like(a.server, SOTTO_TRACK, a.tracks[i].key, true);
            so_server_played(a.server, a.tracks[i].key, so_date());
        }
        if (a.count > 1) so_server_playlist(a.server, NULL, "A list", (const char *const[]){ a.tracks[0].key, a.tracks[1].key }, 2, NULL, NULL);
        for (u32 i = 0; i < 100; i++) { so_test_skip += 1000; turn(&a); }
        synced(&a, NULL, false);
        for (u32 i = 0; i < a.list_count; i++) if (a.lists[i].count) {
            so_server_playlist(a.server, a.lists[i].key, "Another name", a.lists[i].tracks, a.lists[i].count - 1, NULL, NULL);
            break;
        }
        synced(&a, NULL, false);
    }
    client_close(&a);
    client_close(&b);
    sim_end();
}
static void long_texts(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 3; i++) {
        name_count = 0;
        *long_name = 0;
        with_long_texts(types[i]); // the first run only collects the names
        CHECK(name_count > 20 && name_count < SO_LEN(names), "%u", name_count);
        for (u32 n = 0; n < name_count; n++) for (long_way = 0; long_way < 3; long_way++) {
            strcpy(long_name, names[n]);
            with_long_texts(types[i]);
        }
    }
}

// Many likes go in one request. When it is refused because of one of them, the others must still arrive.
static void one_of_many(void) {
    sim_begin(SOTTO_SOURCE_NAVIDROME);
    sim.strict = true;
    a = b = (client){ 0 };
    sotto_host ha = sim_host(&a), hb = sim_host(&b);
    client_open(&a, &ha);
    client_open(&b, &hb);
    // A name and a password in the address would be stored and displayed with it. Such an address is refused before any
    // request.
    CHECK(sign_in(&a, SOTTO_SOURCE_NAVIDROME, "http://admin:secret-pw@sim", "admin", "secret-pw", "id-a") == SOTTO_BAD_ARGUMENT, "%d", a.sign_in);
    CHECK(sign_in(&a, SOTTO_SOURCE_NAVIDROME, "http://sim", "admin", "secret-pw", "id-a") == SOTTO_OK);
    client_serve(&a);
    synced(&a, "", false);
    sim.away = true;
    for (u32 i = 0; i < 9; i++) {
        so_server_like(a.server, SOTTO_TRACK, i == 4 ? "t9999" : a.tracks[i].key, true);
        so_server_played(a.server, i == 4 ? "t9999" : a.tracks[i].key, so_date() - 9000 + i);
    }
    for (u32 i = 20; i < 40; i++) so_server_like(a.server, SOTTO_TRACK, i == 25 ? "t9998" : a.tracks[i].key, true);
    for (u32 i = 20; i < 40; i++) so_server_played(a.server, i == 25 ? "t9998" : a.tracks[i].key, so_date() - 8000 + i);
    sim.away = false;
    u32 before = a.asked;
    UNTIL(empty(&a), 6000000);
    for (u32 i = 0; i < 40; i++) {
        bool sent = (i < 9 || i >= 20) && i != 4 && i != 25;
        CHECK(sim.liked[i] == sent && sim.plays[i] == sent, "track %u: liked %d, %d plays", i, sim.liked[i], sim.plays[i]);
    }
    CHECK(a.asked - before < 80, "%u requests", a.asked - before);
    client_close(&a);
    client_close(&b);
    sim_end();
}

// A change that the server refuses for good is dropped, and the next ordinary sync brings back the state of the server.
static void refused_for_good(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < 3; i++) {
        sim_begin(types[i]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        for (u32 l = 0; l < 2; l++) { sim_list *p = list_new(l ? "Two" : "One"); for (u32 t = 0; t < 4; t++) list_add(p, t); }
        CHECK(sign_in(&a, types[i], i == 2 ? "" : "http://sim", i == 2 ? "" : "admin", i == 2 ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        char first[128], second[128];
        snprintf(first, sizeof first, "%s", find_list(&a, "One")->key);
        snprintf(second, sizeof second, "%s", find_list(&a, "Two")->key);
        const char *track = a.tracks[9].key;
        sim.refuse = 404;
        so_server_like(a.server, SOTTO_TRACK, track, true);
        so_server_playlist(a.server, first, NULL, &track, 1, NULL, NULL);
        so_server_playlist_gone(a.server, second);
        UNTIL(empty(&a), 600000);
        sim.refuse = 0;
        a.tracks[9].liked = 1; // as the app shows it
        for (u32 l = 0; l < 2; l++) a.lists[l].count = 0;
        synced(&a, NULL, false);
        CHECK(!a.problem && !a.tracks[9].liked, "type %u: a like that is not there, problem %d", types[i], a.problem);
        CHECK(a.list_count == 2 && a.lists[0].count == 4 && a.lists[1].count == 4, "type %u: %u and %u tracks", types[i], a.lists[0].count, a.lists[1].count);
        // A new list that is refused: the app is told which lists exist.
        sim.refuse = 404;
        so_server_playlist(a.server, "+5", "New", &track, 1, NULL, NULL);
        UNTIL(empty(&a), 600000);
        sim.refuse = 0;
        a.lists_told = 0;
        synced(&a, NULL, false);
        CHECK(!a.problem && a.lists_told == 1 && a.list_count == 2, "type %u: told %u times", types[i], a.lists_told);
        synced(&a, NULL, false);
        CHECK(!a.problem && a.lists_told == 1, "type %u: told %u times", types[i], a.lists_told);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// The server is stopped or has moved, and a proxy or another program answers in its place. No change made meanwhile may
// be lost or applied twice.
static void somebody_else_answers(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    static const struct { i32 status; const char *page; } ways[] = {
        { 404, "404 page not found\n" }, { 404, "" }, { 403, "<html><body>Sorry, you have been blocked</body></html>" }, { 410, "gone" }, { 500, "oh" },
        { 502, "<html>Bad Gateway</html>" }, { 200, "<html><body>Sign in to the network</body></html>" }, { 200, "" },
        { 41, NULL }, { 40, NULL } }; // Subsonic: another way to sign in is required
    for (u32 i = 0; i < 3; i++) for (u32 way = 0; way < SO_LEN(ways); way++) for (u32 what = 0; what < 5; what++) {
        if (types[i] == SOTTO_SOURCE_PLEX && ways[way].status == 200 && !*ways[way].page) continue; // an empty 200 is how Plex itself confirms a change
        if (types[i] != SOTTO_SOURCE_NAVIDROME && !ways[way].page) continue;
        sim_begin(types[i]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        for (u32 l = 0; l < 2; l++) { sim_list *p = list_new(l ? "Two" : "One"); for (u32 t = 0; t < 4; t++) list_add(p, t); }
        CHECK(sign_in(&a, types[i], i == 2 ? "" : "http://sim", i == 2 ? "" : "admin", i == 2 ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        char list[128];
        snprintf(list, sizeof list, "%s", find_list(&a, what == 4 ? "Two" : "One")->key);
        const char *track = a.tracks[9].key;
        sim.refuse = ways[way].status;
        sim.page = ways[way].page;
        if (what == 0) so_server_like(a.server, SOTTO_TRACK, track, true);
        else if (what == 1) so_server_played(a.server, track, so_date() - 9000);
        else if (what == 2) so_server_playlist(a.server, list, NULL, &track, 1, NULL, NULL);
        else if (what == 3) so_server_playlist(a.server, "+5", "New", &track, 1, NULL, NULL);
        else so_server_playlist_gone(a.server, list);
        for (u32 n = 0; n < 700; n++) { turn(&a); so_test_skip += 1000; } // twelve minutes
        for (u32 n = 0; n < 6; n++) { synced(&a, NULL, false); CHECK(a.problem < 0, "type %u, way %u: %d", types[i], way, a.problem); }
        CHECK(!empty(&a), "type %u, way %u: %u is forgotten", types[i], way, what);
        sim.refuse = 0;
        sim.page = NULL;
        synced(&a, NULL, false);
        UNTIL(empty(&a), 6000000);
        u32 lists = 0;
        for (u32 l = 0; l < SIM_LISTS; l++) lists += sim.lists[l].id != 0;
        CHECK(sim.liked[9] == (what == 0) && sim.plays[9] == (what == 1) && sim.lists[0].count == (what == 2 ? 1 : 4) &&
            lists == (what == 3 ? 3u : what == 4 ? 1u : 2u),
            "type %u, way %u, %u: liked %d, %d plays, %u tracks, %u lists", types[i], way, what, sim.liked[9], sim.plays[9], sim.lists[0].count, lists);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// A change of a playlist is cut off at each of its requests. The server carried it out, but the answer did not arrive;
// then there is no connection, and the app closes. No wanted track may be lost. After the next start the list must be
// as the user wants it, even when it was changed again or undone meanwhile.
static u32 answers, cut_at, shorter; static bool cut;
static u32 kept_all; // the tracks that must be there at every moment, as bits
static struct { u8 *text; size_t size; char *mark; u32 changes; } kept; // what the app saved when on_change was last called
static void keep(void) {
    if (kept.text && kept.changes == a.changes) return;
    so_free(kept.text);
    free(kept.mark);
    CHECK(!so_server_waiting(a.server, &kept.text, &kept.size));
    kept.mark = strdup(so_server_mark(a.server));
    kept.changes = a.changes;
}
static void keep_nothing(void) { so_free(kept.text); free(kept.mark); memset(&kept, 0, sizeof kept); }
static void cut_off(sim_reply *r) {
    if (cut) { r->problem = SOTTO_NO_CONNECTION; return; }
    keep(); // before the server carries out the request
    for (u32 t = 1; kept_all && t <= 6; t++) if (kept_all & 1u << t) {
        bool there = false;
        for (u32 k = 0; k < sim.lists[0].count; k++) there |= sim.lists[0].at[k].track == t;
        shorter += !there;
    }
    if (++answers == cut_at) { cut = true; r->problem = SOTTO_NO_CONNECTION; }
}
static void set_list(const char *key, const char *title, const char *numbers);
static void set_twice(const char *key, const char *numbers) {
    set_list(key, "New name", numbers);
    so_server_playlist(a.server, key, "Newer name", NULL, 0, NULL, NULL);
}
// Restarts with the changes that were waiting and the mark of the last sync. killed: uses what was saved instead of the
// state at closing. numbers: the list is changed again before there is a connection.
static void start_again(bool killed, const char *key, const char *numbers) {
    u8 *text = NULL;
    size_t size = 0;
    char *mark = strdup(killed ? kept.mark : so_server_mark(a.server));
    so_server_quiet(a.server);
    CHECK(!so_server_waiting(a.server, &text, &size));
    if (killed) { so_free(text); text = kept.text; size = kept.size; kept.text = NULL; }
    so_server_free(a.server);
    a.server = NULL;
    a.began = false;
    client_serve(&a);
    cut = numbers;
    CHECK(!so_server_resume(a.server, text, size));
    so_free(text);
    for (u32 n = 0; numbers && n < 30; n++) { turn(&a); so_test_skip += 1000; } // still no connection
    if (numbers) set_twice(key, numbers);
    cut = false;
    sim.twist = NULL;
    synced(&a, mark, false);
    free(mark);
    UNTIL(empty(&a), 600000);
}
static void set_list(const char *key, const char *title, const char *numbers) { // numbers: for example "1 2 3"
    char keys[20][16];
    const char *tracks[20];
    u32 n = 0;
    for (const char *p = numbers; *p; p += strcspn(p, " "), p += *p == ' ', n++) {
        snprintf(keys[n], sizeof keys[n], "%s", a.tracks[atoi(p)].key);
        tracks[n] = keys[n];
    }
    so_server_playlist(a.server, key, title, tracks, n, NULL, NULL);
}
static const char *list_text(const sim_list *p) {
    static char text[200];
    *text = 0;
    for (u32 k = 0; k < p->count; k++) snprintf(text + strlen(text), sizeof text - strlen(text), k ? " %u" : "%u", p->at[k].track);
    return text;
}
static void cut_in_the_middle(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    static const struct { const char *first, *then; } cases[] = {
        { "2 3 4 5 1 6", NULL }, { "6 1 2 3 4 5", NULL }, { "3 4 5 6", NULL }, { "1 2 7 3 4 5 6", NULL }, { "7 6 5 4 3 2 1", NULL }, { "2 8 4 1 9", NULL },
        { "2 3 4 5 1 6", "1 2 3 4 5 6" }, { "2 3 4 5 6", "1 2 3 4 5 6" }, { "1 2 7 3 4 5 6", "1 2 3 4 5 6" }, { "1 2 3 4 5 6 7", "1 2 3 4 5 6" },
        { "1 3 5", "1 3 5 2" }, { "", "1 2 3 4 5 6" }, { "", NULL } };
    for (u32 type = 0; type < 3; type++) for (u32 c = 0; c < SO_LEN(cases); c++) for (u32 way = 0; way < 8; way++) for (cut_at = 1; cut_at < 60; cut_at++) {
        // ^other: another device adds a track; told: the app already knows that sending failed; killed: the app does
        // not close but is killed.
        bool plex = type == 2, other = way & 1, told = way & 2, killed = way & 4;
        sim_begin(types[type]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        for (u32 t = 1; t <= 6; t++) if (t == 1) list_add(list_new("One"), t); else list_add(&sim.lists[0], t);
        CHECK(sign_in(&a, types[type], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        char key[128];
        snprintf(key, sizeof key, "%s", find_list(&a, "One")->key);
        answers = shorter = kept_all = 0;
        for (const char *p = cases[c].first; *p; p += strcspn(p, " "), p += *p == ' ') if (atoi(p) <= 6) kept_all |= 1u << atoi(p);
        cut = false;
        sim.twist = cut_off;
        keep_nothing();
        set_list(key, NULL, cases[c].first);
        keep();
        for (u32 n = 0; n < 200 && !cut && !empty(&a); n++) { turn(&a); so_test_skip += 100; }
        bool whole = !cut; // no request was left to cut off: this is the last round
        kept_all = 0;
        CHECK(!shorter, "type %u, case %u, cut at %u: a track was away", type, c, cut_at);
        cut = !whole;
        if (told && !whole && cases[c].then) set_list(key, NULL, cases[c].first); // while the first change is under way
        if (told) keep();
        for (u32 n = 0; told && !whole && n < 30; n++) { turn(&a); keep(); so_test_skip += 1000; }
        if (cases[c].then && (whole || !killed)) set_twice(key, cases[c].then); // without a connection
        if (other) { list_add(&sim.lists[0], 200); list_changed(&sim.lists[0]); }
        cut = false;
        if (!whole) start_again(killed, key, killed ? cases[c].then : NULL); else { sim.twist = NULL; UNTIL(empty(&a), 600000); }
        char wanted[200];
        const char *last = cases[c].then ? cases[c].then : cases[c].first;
        snprintf(wanted, sizeof wanted, "%s%s", last, other ? *last ? " 200" : "200" : "");
        CHECK(!strcmp(list_text(&sim.lists[0]), wanted) || (other && !cases[c].then && whole), "type %u, case %u, way %u, cut at %u: %s, not %s", type, c, way,
            cut_at, list_text(&sim.lists[0]), wanted);
        CHECK(!cases[c].then || !strcmp(sim.lists[0].title, "Newer name"), "type %u: %s", type, sim.lists[0].title);
        client_close(&a);
        client_close(&b);
        sim_end();
        if (whole) break;
    }
    keep_nothing();
}

// With many changes at once, Plex empties the list and fills it again.
static void cut_while_empty(void) {
    u32 empty_seen = 0;
    for (u32 again = 0; again < 3; again++) for (cut_at = 1; cut_at < 60; cut_at++) {
        sim_begin(SOTTO_SOURCE_PLEX);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        list_new("One");
        for (u32 t = 1; t <= 50; t++) list_add(&sim.lists[0], t);
        CHECK(sign_in(&a, SOTTO_SOURCE_PLEX, "", "", "", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        const char *tracks[50];
        char key[128];
        snprintf(key, sizeof key, "%s", find_list(&a, "One")->key);
        for (u32 i = 0; i < 49; i++) tracks[i] = a.tracks[49 - i].key; // in reverse order, and without number 50
        answers = kept_all = 0;
        cut = false;
        sim.twist = cut_off;
        keep_nothing();
        so_server_playlist(a.server, key, NULL, tracks, 49, NULL, NULL);
        for (u32 n = 0; n < 300 && !cut && !empty(&a); n++) { turn(&a); so_test_skip += 100; }
        bool whole = !cut;
        empty_seen += sim.lists[0].count == 0;
        for (u32 n = 0; again == 1 && !whole && n < 30; n++) { turn(&a); so_test_skip += 1000; }
        if (!whole) start_again(again == 2, NULL, NULL); // 2: killed
        bool right = sim.lists[0].count == 49;
        for (u32 i = 0; right && i < 49; i++) right = sim.lists[0].at[i].track == 49 - i;
        CHECK(right, "cut at %u: %u tracks", cut_at, sim.lists[0].count);
        client_close(&a);
        client_close(&b);
        sim_end();
        if (whole) break;
    }
    keep_nothing();
    CHECK(empty_seen == 3, "%u", empty_seen);
}

// Several changes wait. The newest of each kind counts, for a new list too.
static void three_changes(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 type = 0; type < 3; type++) for (u32 again = 0; again < 2; again++) {
        bool plex = type == 2;
        sim_begin(types[type]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        CHECK(sign_in(&a, types[type], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        sim.away = true;
        set_list("+7", "List 7", "1");
        set_list("+7", NULL, "1 2"); // while the first is under way
        for (u32 n = 0; n < 20; n++) { turn(&a); so_test_skip += 100; }
        set_list("+7", NULL, "1 2 3");
        set_list("+7", NULL, "2 1 3");
        sim.away = false;
        if (again) start_again(false, NULL, NULL);
        so_test_skip += 1e6;
        UNTIL(empty(&a), 600000);
        CHECK(!strcmp(sim.lists[0].title, "List 7") && !strcmp(list_text(&sim.lists[0]), "2 1 3") && !sim.lists[1].id, "type %u: %s, %s", type,
            sim.lists[0].title, list_text(&sim.lists[0]));
        synced(&a, NULL, false);
        char key[128];
        snprintf(key, sizeof key, "%s", find_list(&a, "List 7")->key);
        sim.away = true;
        so_server_playlist(a.server, key, "Eight", NULL, 0, NULL, NULL);
        set_list(key, NULL, "2 1");
        for (u32 n = 0; n < 20; n++) { turn(&a); so_test_skip += 100; }
        set_list(key, NULL, "2");
        sim.away = false;
        so_test_skip += 1e6;
        UNTIL(empty(&a), 600000);
        CHECK(!strcmp(sim.lists[0].title, "Eight") && !strcmp(list_text(&sim.lists[0]), "2"), "type %u: %s, %s", type, sim.lists[0].title,
            list_text(&sim.lists[0]));
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// Two lists wait. What is known about one says nothing about the other.
static void two_lists(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 type = 0; type < 3; type++) for (u32 again = 0; again < 2; again++) {
        bool plex = type == 2;
        sim_begin(types[type]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        for (u32 t = 1; t <= 3; t++) if (t == 1) list_add(list_new("One"), t); else list_add(&sim.lists[0], t);
        for (u32 t = 4; t <= 6; t++) if (t == 4) list_add(list_new("Two"), t); else list_add(&sim.lists[1], t);
        CHECK(sign_in(&a, types[type], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        sim.away = true;
        char first[128], second[128];
        snprintf(first, sizeof first, "%s", find_list(&a, "One")->key);
        snprintf(second, sizeof second, "%s", find_list(&a, "Two")->key);
        set_list(first, NULL, "1 3 7");
        set_list(second, NULL, "4 6 8");
        list_add(&sim.lists[1], 200); // by another device
        list_changed(&sim.lists[1]);
        sim.away = false;
        if (again) start_again(false, NULL, NULL);
        so_test_skip += 1e6;
        UNTIL(empty(&a), 600000);
        CHECK(!strcmp(list_text(&sim.lists[0]), "1 3 7"), "type %u: %s", type, list_text(&sim.lists[0]));
        CHECK(!strcmp(list_text(&sim.lists[1]), "4 6 8 200"), "type %u: %s", type, list_text(&sim.lists[1]));
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// A new list is deleted, and the deletion is undone, while the request that creates it is under way.
static void gone_and_back(void) {
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 type = 0; type < 3; type++) {
        bool plex = type == 2;
        sim_begin(types[type]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        CHECK(sign_in(&a, types[type], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        sim.hold = true;
        set_list("+5", "Five", "1 2");
        CHECK(sim.held == 1);
        so_server_playlist_gone(a.server, "+5");
        set_list("+5", "Five", "1 2 3");
        sim.hold = false;
        sim_give(0);
        UNTIL(empty(&a), 600000);
        u32 lists = 0;
        const sim_list *p = NULL;
        for (u32 i = 0; i < SIM_LISTS; i++) if (sim.lists[i].id) { lists++; p = &sim.lists[i]; }
        CHECK(lists == 1 && !strcmp(p->title, "Five") && !strcmp(list_text(p), "1 2 3") && !strcmp(a.made_key, key_of('p', p->id)), "type %u: %u lists",
            type, lists);
        synced(&a, NULL, false);
        CHECK(a.list_count == 1 && a.lists[0].count == 3);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// Jellyfin saves an older state right after the new name was set.
static void old_name(sim_reply *r) {
    (void)r;
    if (!strcmp(sim.lists[0].title, "New") && !cut) { cut = true; snprintf(sim.lists[0].title, sizeof sim.lists[0].title, "One"); }
}
static void lost_name(void) {
    for (u32 with = 0; with < 2; with++) {
        sim_begin(SOTTO_SOURCE_JELLYFIN);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        for (u32 t = 1; t <= 3; t++) if (t == 1) list_add(list_new("One"), t); else list_add(&sim.lists[0], t);
        CHECK(sign_in(&a, SOTTO_SOURCE_JELLYFIN, "http://sim", "admin", "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        char key[128];
        snprintf(key, sizeof key, "%s", find_list(&a, "One")->key);
        cut = !with; // alone: the simulator loses the first change of a new list; with tracks: only the name is lost
        sim.lists[0].fresh = !with;
        sim.twist = old_name;
        if (with) set_list(key, "New", "3 1"); else so_server_playlist(a.server, key, "New", NULL, 0, NULL, NULL);
        UNTIL(empty(&a), 600000);
        CHECK(cut && !strcmp(sim.lists[0].title, "New") && sim.lists[0].count == (with ? 2 : 3), "%s", sim.lists[0].title);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

static void closing(void) { // so_server_quiet: changes made while closing are kept, and sent once by the next start
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 i = 0; i < SO_LEN(types); i++) {
        so_login g;
        slow_open(types[i], &g);
        const char *const tracks[] = { "1", "2" };
        so_server_quiet(a.server);
        so_server_like(a.server, SOTTO_TRACK, "1", true);
        so_server_played(a.server, "1", 1000);
        so_server_playlist(a.server, NULL, "new", tracks, 2, NULL, NULL);
        so_net_turn(a.net);
        CHECK(asked_count == 0, "%u: %u were sent", i, asked_count);
        u8 *text = NULL;
        size_t size = 0;
        CHECK(!so_server_waiting(a.server, &text, &size) && strstr((char *)text, "\"what\":0") && strstr((char *)text, "\"what\":1") &&
            strstr((char *)text, "\"what\":2"));
        u8 *again = NULL; // the next start has all of it, including the time of a play
        size_t again_size = 0;
        CHECK(!so_server_resume(a.server, text, size) && !so_server_waiting(a.server, &again, &again_size) && again_size == 2 * size - 1);
        CHECK(!memcmp(again, text, size - 1) && !memcmp(again + size, text + 1, size - 1), "%s", (char *)again);
        so_free(again);
        so_free(text);
        slow_close();
    }
}

static void left_the_house(void) { // Plex: tries one address after the other until one works. The simulator checks where the token is sent
    sim_begin(SOTTO_SOURCE_PLEX);
    a = b = (client){ 0 };
    sotto_host ha = sim_host(&a), hb = sim_host(&b);
    client_open(&a, &ha);
    client_open(&b, &hb);
    CHECK(sign_in(&a, SOTTO_SOURCE_PLEX, "", "", "", "id-a") == SOTTO_OK && !strstr(a.login.others, "other.plex.direct") && strstr(a.login.others, "relay."));
    client_serve(&a);
    synced(&a, "", false);
    sim.home_gone = true;
    a.count = 0;
    index_tracks(&a, 1023);
    synced(&a, "", false);
    CHECK(!a.problem && a.count == 300, "%d", a.problem);
    client_close(&a);
    client_close(&b);
    sim_end();
}

static void signing_in(void) {
    static const struct { u32 type; const char *address, *user, *password; i32 problem; const char *code, *token; } ways[] = {
        { SOTTO_SOURCE_NAVIDROME, "http://sim/", "", "key-1", SOTTO_OK, "", "kkey-1" },
            { SOTTO_SOURCE_NAVIDROME, "http://sim", "", "key-2", SOTTO_SIGN_IN, "", NULL },
        { SOTTO_SOURCE_JELLYFIN, "http://sim", "", "", SOTTO_OK, "123456", "good-token-1" },
            { SOTTO_SOURCE_PLEX, "", "", "", SOTTO_OK, "ABCD", "good-token-1" },
    };
    for (u32 i = 0; i < SO_LEN(ways); i++) {
        sim_begin(ways[i].type);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        CHECK(sign_in(&a, ways[i].type, ways[i].address, ways[i].user, ways[i].password, "id-a") == ways[i].problem &&
            !strcmp(a.code, ways[i].code), "way %u: %d, code %s", i, a.sign_in, a.code);
        if (!ways[i].problem) CHECK(!strcmp(a.login.token, ways[i].token) && !strcmp(a.login.user, "admin"), "way %u: %s", i, a.login.user);
        if (ways[i].type == SOTTO_SOURCE_PLEX) CHECK(!strcmp(a.login.address, "https://home.plex.direct:32400") && !strcmp(a.login.server, "machine-1") &&
            strstr(a.link, "ABCD"), "%s %s %s", a.login.address, a.login.server, a.link);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

// The password and the tokens are erased wherever they were stored, once the sign-in and the server are freed.
static const char *mark_of; static u32 marked; static bool unclean;
static void look(const char *p, size_t size, bool cleared) {
    size_t n = strlen(mark_of);
    if (cleared) { for (size_t i = 0; i < size; i++) unclean |= p[i] != 0; return; }
    for (size_t i = 0; i + n <= size; i++) if (!memcmp(p + i, mark_of, n)) { marked++; return; }
}
static void cleared(void) {
    static const struct { u32 type; const char *user, *password, *mark; u32 blocks; } cases[] = {
        { SOTTO_SOURCE_NAVIDROME, "admin", "secret-pw", "secret-pw", 2 }, { SOTTO_SOURCE_NAVIDROME, "", "key-1", "key-1", 19 },
        { SOTTO_SOURCE_JELLYFIN, "admin", "secret-pw", "secret-pw", 2 }, { SOTTO_SOURCE_JELLYFIN, "admin", "secret-pw", "good-token-1", 18 },
        { SOTTO_SOURCE_PLEX, "", "", "good-token-1", 20 }, { SOTTO_SOURCE_JELLYFIN, "", "", "hush", 17 } };
    for (u32 i = 0; i < SO_LEN(cases); i++) {
        bool plex = cases[i].type == SOTTO_SOURCE_PLEX;
        sim_begin(cases[i].type);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        mark_of = cases[i].mark;
        marked = 0;
        so_test_forget = look;
        CHECK(sign_in(&a, cases[i].type, plex ? "" : "http://sim", cases[i].user, cases[i].password, "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        CHECK(!so_server_login(a.server, &a.login)); // as when the user signed in again
        client_close(&a);
        so_test_forget = NULL;
        CHECK(marked == cases[i].blocks && !unclean, "%u: %u blocks", i, marked);
        client_close(&b);
        sim_end();
    }
}

static void likes_known(void) { // something is liked on the server, and the app is restarted; when nothing changed since, there is no new round of requests
    static const u32 types[] = { SOTTO_SOURCE_NAVIDROME, SOTTO_SOURCE_JELLYFIN, SOTTO_SOURCE_PLEX };
    for (u32 type = 0; type < 3; type++) for (u32 t = 0; t < 40; t++) {
        bool plex = type == 2;
        sim_begin(types[type]);
        a = b = (client){ 0 };
        sotto_host ha = sim_host(&a), hb = sim_host(&b);
        client_open(&a, &ha);
        client_open(&b, &hb);
        sim.liked[t] = true;
        CHECK(sign_in(&a, types[type], plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw", "id-a") == SOTTO_OK);
        client_serve(&a);
        synced(&a, "", false);
        u32 begins = a.begins;
        synced(&a, NULL, false);
        synced(&a, NULL, false);
        CHECK(a.begins == begins, "type %u, like of %u: %u rounds more", type, t, a.begins - begins);
        client_close(&a);
        client_close(&b);
        sim_end();
    }
}

int main(int argc, char **argv) {
    if (argc > 5 && !strcmp(argv[1], "live")) {
        so_curl *ca = so_curl_new(), *cb = so_curl_new();
        sotto_host ha = { 0 }, hb = { 0 };
        so_curl_host(ca, &ha);
        so_curl_host(cb, &hb);
        client_open(&a, &ha);
        client_open(&b, &hb);
        so_curl_answers(ca, a.net);
        so_curl_answers(cb, b.net);
        u32 type = !strcmp(argv[2], "jellyfin") ? SOTTO_SOURCE_JELLYFIN : SOTTO_SOURCE_NAVIDROME;
        everything(type, argv[3], argv[4], argv[5], argc > 6 ? (u32)atoi(argv[6]) : 300);
        client_close(&a);
        client_close(&b);
        so_curl_free(ca);
        so_curl_free(cb);
        struct rusage u;
        getrusage(RUSAGE_SELF, &u);
        fprintf(stderr, "most memory: %ld MB\n", u.ru_maxrss / 1024);
    }
    else {
        likes_known();
        numbers_are_read_once();
        the_right_lyrics();
        new_token();
        small_servers();
        signing_in();
        cleared();
        closing();
        cut_in_the_middle();
        cut_while_empty();
        three_changes();
        two_lists();
        gone_and_back();
        lost_name();
        left_the_house();
        nothing_is_lost();
        taken_out();
        refused_for_good();
        somebody_else_answers();
        one_of_many();
        lost_pages();
        long_texts();
        made_during_a_sync();
        memory_runs_out();
        every_input("server", 300, 700, storm_run);
    }
    return test_end("server");
}
