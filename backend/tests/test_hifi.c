// Uses a hifi-api server as the source, through sotto.h only: signing in with a key, searching, opening an album and an
// artist, playing what comes in pieces, and what stays on this device. The server and Tidal's file servers are inside
// this test.
#include "app.h"

#define KEY "a-key-of-this-device-0123456789abcdef"
// Album 1 has tracks 11 to 13, album 2 has 21 to 23, both by artist 5. Track 13 cannot be played.
// _Atomic: the server answers on the threads of the library.
static _Atomic u32 lost, leaked, writes, looks[2], pieces;
static _Atomic bool asleep, broken_piece;
static sotto *s;
static front f;

static void add(flac *to, const char *format, ...) {
    char t[1500];
    va_list v;
    va_start(v, format);
    flac_put(to, t, (size_t)vsnprintf(t, sizeof t, format, v));
    va_end(v);
}
static void add_track(flac *to, u32 id, bool wrapped) {
    add(to, "%s{\"id\":%u,\"title\":\"Far %u\",\"version\":%s,\"duration\":20,\"trackNumber\":%u,\"volumeNumber\":1,\"replayGain\":-7.5,\"peak\":0.9,\"streamReady\":true,"
        "\"audioQuality\":\"LOSSLESS\",\"mediaMetadata\":{\"tags\":[\"LOSSLESS\"]},\"artist\":{\"id\":5,\"name\":\"Somebody\"},\"artists\":[{\"id\":5,\"name\":\"Somebody\"},{\"id\":6,"
        "\"name\":\"Guest\"}],\"album\":{\"id\":%u,\"title\":\"Record %u\",\"cover\":\"ab-cd-%u\"}}%s",
        wrapped ? "{\"item\":" : "", id, id, id == 12 ? "\"Live\"" : "null", id % 10, id / 10, id / 10, id / 10, wrapped ? ",\"type\":\"track\"}" : "");
}
static void add_album(flac *to, u32 id) {
    add(to, "{\"id\":%u,\"title\":\"Record %u\",\"cover\":\"ab-cd-%u\",\"numberOfTracks\":3,\"numberOfVolumes\":1,\"releaseDate\":\"%u-05-17\",\"artist\":{\"id\":5,\"name\":\"Somebody\"}",
        id, id, id, 2010 + id);
}

// A FLAC file in the pieces of an MP4, as Tidal has them: piece 0 is the header, without the number of samples.
static void box(flac *to, const char *name, const void *bytes, size_t size) { flac_big(to, size + 8, 4); flac_put(to, name, 4); flac_put(to, bytes, size); }
static void piece_of(flac *to, u32 piece) {
    static flac music, blocks;
    flac_make(&music, (const char *[]){ "TITLE=x", NULL }, NULL, 0, 20);
    size_t at = 4, last;
    do { last = at; at += 4 + ((size_t)music.at[at + 1] << 16 | (size_t)music.at[at + 2] << 8 | music.at[at + 3]); } while (!(music.at[last] & 128));
    if (!piece) {
        blocks.size = 0;
        flac_big(&blocks, 0, 4);
        flac_put(&blocks, music.at + 4, at - 4);
        blocks.at[4 + 4 + 13] &= 0xf0;
        memset(blocks.at + 4 + 4 + 14, 0, 4);
        box(to, "ftyp", "iso6", 4);
        flac_big(to, blocks.size + 16, 4); flac_put(to, "moov", 4); // the boxes between the two do not matter here
        box(to, "dfLa", blocks.at, blocks.size);
        return;
    }
    size_t size = music.size - at, from = at + size * (piece - 1) / 5, end = at + size * piece / 5; // cut anywhere: together they are the frames
    box(to, "styp", "msdh", 4);
    box(to, "moof", "whatever", 8);
    box(to, "mdat", music.at + from, end - from);
}

static void add_base64(flac *to, const char *text) {
    static const char digit[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = strlen(text);
    for (size_t i = 0; i < n; i += 3) {
        u32 v = (u32)(u8)text[i] << 16 | (i + 1 < n ? (u32)(u8)text[i + 1] << 8 : 0) | (i + 2 < n ? (u32)(u8)text[i + 2] : 0);
        char c[4] = { digit[v >> 18], digit[v >> 12 & 63], i + 1 < n ? digit[v >> 6 & 63] : '=', i + 2 < n ? digit[v & 63] : '=' };
        flac_put(to, c, 4);
    }
}
static i32 answer(const char *path, flac *out) {
    const char *id = strstr(path, "id=");
    u32 n = id ? (u32)atoi(id + 3) : 0;
    if (!strcmp(path, "/")) add(out, "{\"version\":\"2.10\"}");
    else if (strstr(path, "/search/?s=many") || strstr(path, "/search/?s=late")) { // more tracks than the import can tell apart by their looks
        u32 first = strstr(path, "late") ? 3001 : 1001, count = first == 3001 ? 1 : 90;
        add(out, "{\"data\":{\"items\":[");
        for (u32 i = 0; i < count; i++) { if (i) add(out, ","); add_track(out, first + i, false); }
        add(out, "]}}");
    } else if (strstr(path, "/search/?s=")) { add(out, "{\"version\":\"2.10\",\"data\":{\"items\":["); add_track(out, 11, false); add(out, ","); add_track(out, 21, false); add(out, "]}}"); }
    else if (strstr(path, "/search/?al=")) { add(out, "{\"data\":{\"artists\":{\"items\":[]},\"albums\":{\"items\":["); add_album(out, 1); add(out, "}]}}}"); }
    else if (strstr(path, "/album/?id=")) {
        looks[0]++;
        add(out, "{\"data\":"); add_album(out, n); add(out, ",\"items\":[");
        for (u32 i = 1; i <= 3; i++) { if (i > 1) add(out, ","); add_track(out, n * 10 + i, true); }
        add(out, "]}}");
    } else if (strstr(path, "/artist/?f=5")) {
        looks[1]++;
        add(out, "{\"albums\":{\"items\":["); add_album(out, 1); add(out, "},"); add_album(out, 2); add(out, "}]},\"tracks\":[");
        for (u32 i = 0; i < 6; i++) { if (i) add(out, ","); add_track(out, 11 + i % 3 + i / 3 * 10, false); }
        add(out, "]}");
    } else if (strstr(path, "/lyrics/")) add(out, "{\"lyrics\":{\"lyrics\":\"plain\",\"subtitles\":\"[00:01.00] first\\n[00:02.00] second\"}}");
    else if (strstr(path, "/track/")) {
        if (n == 13) { add(out, "{\"detail\":\"Upstream API error\"}"); return 401; }
        add(out, "{\"data\":{\"trackId\":%u,\"manifestMimeType\":\"application/dash+xml\",\"manifest\":\"", n);
        add_base64(out, "<?xml version='1.0'?><MPD><Period><AdaptationSet><Representation id=\"0\" codecs=\"flac\"><SegmentTemplate timescale=\"44100\" "
            "initialization=\"https://cdn/p/0.mp4?a=1&amp;b=2\" media=\"https://cdn/p/$Number$.mp4?a=1&amp;b=2\" startNumber=\"1\"><SegmentTimeline>"
            "<S d=\"176400\" r=\"3\"/><S d=\"178880\"/></SegmentTimeline></SegmentTemplate></Representation></AdaptationSet></Period></MPD>");
        add(out, "\"}}");
    } else { lost++; add(out, "{\"detail\":\"Not Found\"}"); return 404; }
    return 200;
}
static void http(void *user, const sotto_request *r) { // answers at once, on the thread that asks
    static so_mutex lock;
    static bool made;
    static flac out;
    (void)user;
    if (!made) { so_mutex_init(&lock); made = true; }
    if (!s) return;
    const char *key = "", *host = strstr(r->url, "://") + 3, *path = host + strcspn(host, "/");
    for (const char *const *h = r->headers; h && h[0]; h += 2) if (!strcasecmp(h[0], "Authorization")) key = h[1];
    if (asleep) { sotto_http_done(s, r->id, SOTTO_NO_CONNECTION); return; }
    so_lock(&lock);
    out.size = 0;
    i32 status = 200;
    const char *type = "application/json";
    if (!strcmp(r->method, "GET")) {} else writes++;
    if (!strncmp(host, "cdn/", 4)) {
        leaked += *key != 0;
        pieces++;
        type = "audio/mp4";
        if (!strstr(path, "?a=1&b=2")) lost++;
        if (broken_piece && strstr(path, "/3.")) { broken_piece = false; status = 403; } else piece_of(&out, (u32)atoi(path + 3));
    } else if (!strncmp(host, "resources.tidal.com", 19)) {
        leaked += *key != 0;
        type = "image/png";
        if (!strstr(path, "/images/ab/cd/")) lost++;
        png_make(&out, 32, 0x406080);
    } else if (strcmp(key, "Bearer " KEY)) { status = 401; add(&out, "{\"detail\":\"Missing or wrong key\"}"); }
    else status = answer(path, &out);
    size_t size = out.size;
    u8 *bytes = malloc(size + 1);
    memcpy(bytes, out.at, size);
    so_unlock(&lock);
    sotto_http_head(s, r->id, status, (const char *const[]){ "Content-Type", type, NULL });
    sotto_http_body(s, r->id, bytes, size);
    sotto_http_done(s, r->id, SOTTO_OK);
    free(bytes);
}
static void http_cancel(void *user, u64 id) { (void)user; (void)id; }
static void host(sotto_host *h, sotto_config *c) { (void)c; h->http = http; h->http_cancel = http_cancel; }

static i32 signed_in(const char *key) {
    sotto_sign_in_state now;
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_HIFI, "http://music.invalid", "", key));
    WAIT(&f, 10000, (sotto_get_sign_in(s, &now), !now.running));
    return now.problem;
}
static u32 found(const char *text, u32 what) {
    sotto_results *r = sotto_search(s, text, 50);
    u32 n = 0;
    if (r) n = what == SOTTO_TRACK ? r->tracks.count : r->albums.count;
    sotto_free_results(r);
    return n;
}
static u32 tracks_of(u32 of, sotto_id id) {
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, of, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    u32 n = l ? l->count : 0;
    sotto_free_list(l);
    return n;
}
static sotto_id track_called(const char *title) {
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_track t;
    sotto_id id = 0;
    for (u32 i = 0; l && i < l->count; i++) if (sotto_get_tracks(s, &l->ids[i], 1, &t) && !strcmp(t.title, title)) id = t.id;
    sotto_free_list(l);
    CHECK(id, "%s", title);
    return id;
}
static sotto_player player(void) { sotto_player p; sotto_get_player(s, &p); return p; }

static void key(void) {
    front_init(&f);
    CHECK((s = open_with(&f, at("data"), false, host)) != NULL);
    CHECK(signed_in("another-key") == SOTTO_SIGN_IN && signed_in("") == SOTTO_SIGN_IN && signed_in("two\r\nlines") == SOTTO_SIGN_IN);
    CHECK(source_of(s) == SOTTO_SOURCE_NONE);
    CHECK(!signed_in("  " KEY "\n")); // copied with spaces around it
    WAIT(&f, 10000, source_of(s) == SOTTO_SOURCE_HIFI && !scanning(s));
    sotto_source o;
    sotto_get_source(s, &o);
    CHECK(!strcmp(o.name, "hifi-api") && !strcmp(o.address, "http://music.invalid") && !*o.user && o.connected);
}
static void look_around(void) {
    sotto_track t;
    CHECK(!count_of(s, SOTTO_TRACK) && !found("far", SOTTO_TRACK));
    WAIT(&f, 10000, found("far", SOTTO_TRACK) == 4 && !scanning(s)); // two that were found, and the rest of record 1
    sotto_id far = track_called("Far 11"), other = track_called("Far 21");
    CHECK(sotto_get_tracks(s, &far, 1, &t) && !strcmp(t.artist_name, "Somebody") && t.length == 20000 && t.format.codec == SOTTO_CODEC_FLAC);
    track_called("Far 12 (Live)");
    sotto_album a;
    CHECK(sotto_get_albums(s, &t.album, 1, &a) && a.tracks == 3 && a.year == 2011 && !strcmp(a.title, "Record 1"));
    CHECK(sotto_get_tracks(s, &other, 1, &t) && sotto_get_albums(s, &t.album, 1, &a) && a.tracks == 1);
    CHECK(tracks_of(SOTTO_ALBUM, t.album) == 1); // asks for the rest
    WAIT(&f, 10000, tracks_of(SOTTO_ALBUM, t.album) == 3 && !scanning(s));
    CHECK(sotto_get_albums(s, &t.album, 1, &a) && a.year == 2012);
    CHECK(tracks_of(SOTTO_ARTIST, t.artist) == 6);
    for (u32 i = 0; i < 200 && looks[1] != 1; i++) { usleep(10000); front_read(&f); }
    for (u32 i = 0; i < 20; i++) { found("far", SOTTO_TRACK); tracks_of(SOTTO_ALBUM, t.album); tracks_of(SOTTO_ARTIST, t.artist); usleep(5000); front_read(&f); }
    CHECK(looks[0] == 2 && looks[1] == 1, "asked again: %u albums, %u artists", looks[0], looks[1]);
    sotto_lyrics w;
    WAIT(&f, 10000, sotto_get_lyrics(s, far, &w) == SOTTO_READY && w.count == 2);
    sotto_picture p;
    WAIT(&f, 10000, sotto_get_cover(s, t.cover, 64, &p) == SOTTO_READY);
    sotto_free_picture(&p);
}
static void stays_here(void) {
    sotto_id far = track_called("Far 11"), list = sotto_new_playlist(s, "Mine");
    CHECK(sotto_like(s, SOTTO_TRACK, far, 1) && list && sotto_playlist_add(s, list, SOTTO_TRACK, far));
    CHECK(!sotto_scan(s, 1));
    WAIT(&f, 10000, !scanning(s));
    CHECK(count_of(s, SOTTO_TRACK) == 6 && !writes);
    asleep = true;
    sotto_scan(s, 0);
    sotto_scan_state c;
    WAIT(&f, 20000, (sotto_get_scan(s, &c), !c.running && c.problem == SOTTO_NO_CONNECTION));
    asleep = false;
    sotto_scan(s, 0);
    WAIT(&f, 20000, (sotto_get_scan(s, &c), !c.running && !c.problem));
}
static void plays(void) {
    sotto_id bad = track_called("Far 13"), good = track_called("Far 11"), next = track_called("Far 21");
    broken_piece = true; // a link has expired: the whole file is asked for again
    CHECK(!sotto_play_tracks(s, (sotto_id[]){ good, next }, 2, 0, 0, SOTTO_NOTHING, 0));
    for (double end = so_now() + 20000; player().position <= 100 && so_now() < end;) { usleep(20000); front_read(&f); }
    CHECK(player().position > 100 && !broken_piece);
    for (double end = so_now() + 20000; pieces < 14 && so_now() < end;) { usleep(20000); front_read(&f); } // all of it, and the next track
    CHECK(player().length >= 19900 && player().length <= 20200, "%u ms", player().length);
    sotto_seek(s, 18500);
    for (double end = so_now() + 10000; player().track == good && so_now() < end;) { usleep(20000); front_read(&f); }
    CHECK(player().track == next, "the end of the first track leads to the next one");
    CHECK(!sotto_play_tracks(s, (sotto_id[]){ bad, good }, 2, 0, 0, SOTTO_NOTHING, 0));
    for (double end = so_now() + 20000; !(player().track == good && player().position > 100) && so_now() < end;) { usleep(20000); front_read(&f); }
    CHECK(player().track == good, "a track that cannot be played is passed over");
}
static void grows(void) { // what is found later gets in too, however much is there and however alike it is
    found("many", SOTTO_TRACK);
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 96 && !scanning(s));
    found("late", SOTTO_TRACK);
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 97 && !scanning(s));
    track_called("Far 3001");
}
static void again(void) { // after a restart
    front_read(&f);
    sotto_close(s);
    s = NULL;
    front_init(&f);
    CHECK((s = open_with(&f, at("data"), false, host)) != NULL);
    WAIT(&f, 10000, source_of(s) == SOTTO_SOURCE_HIFI && count_of(s, SOTTO_TRACK) == 6);
    CHECK(tracks_of(SOTTO_PLAYLIST, SOTTO_LIKED) == 1 && count_of(s, SOTTO_PLAYLIST) >= 1);
    CHECK(!leaked && !lost && !writes, "%u requests with the key to others, %u unknown requests, %u that change something", leaked, lost, writes);
    grows();
    sotto_sign_out(s, SOTTO_SOURCE_HIFI);
    WAIT(&f, 10000, source_of(s) == SOTTO_SOURCE_NONE);
    sotto_close(s);
}
static void all(void) { key(); look_around(); stays_here(); plays(); again(); }
int main(int argc, char **argv) { return run_parts("test_hifi", (const part[]){ { "hifi", all } }, 1, argc, argv); }
