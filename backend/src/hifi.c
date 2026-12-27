// hifi-api: a small server that lets Sotto search and play all of Tidal with the account of its owner. Developed against
// hifi-api 0.2 (https://github.com/r-witz/hifi-api). The token of the login is the key of this device, or empty.
// There is nothing to sync. What a search finds goes into the library, and so does the rest of an album or artist when it
// is opened. Likes, playlists and plays stay on this device.
#include "server_own.h"

static bool make_headers(const so_login *g, const char **headers, char **held) {
    headers[0] = NULL;
    if (!*g->token) return true;
    so_line l = { 0 };
    so_line_add(&l, "Bearer ");
    so_line_add(&l, g->token);
    char *key = so_line_take(&l);
    if (!key) return false;
    so_forget_text(held[0]);
    held[0] = key;
    headers[0] = "Authorization"; headers[1] = key; headers[2] = NULL;
    return true;
}
static bool open(so_server *v) { return make_headers(&v->login, v->headers, v->held); }

static char *address(const so_login *g, const char *path, const char *value, const char *more) {
    so_line l = { 0 };
    so_line_add(&l, g->address);
    so_line_add(&l, path);
    so_line_url(&l, so_str_of(value));
    so_line_add(&l, more);
    return so_line_take(&l);
}

// ---- Entries ----
typedef struct song { so_item i; so_str version, quality; i32 ready; bool fine; } song;
#define ROOM(v) (&(so_room){ (v)->room, sizeof (v)->room })
#define S(name, how, field) { SO_STR(name), how, offsetof(song, field), NULL }

static void into_artist(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = { S("id", SO_TEXT, i.t.artist_key), S("name", SO_TEXT, i.t.artist) };
    so_read(j, fields, SO_LEN(fields), to, room);
}
static void into_artists(void *to, so_json *j, so_room *room) { ((song *)to)->i.t.artists = so_read_names(j, room, SO_STR("name")); }
static void into_date(void *to, so_json *j, so_room *room) {
    song *s = to;
    char text[40];
    so_str date = so_json_string(j, text, sizeof text);
    i64 at = so_read_date(date);
    (void)room;
    if (!at) return;
    // The library calls this "added". The day of the release is better than the day on which somebody searched for it.
    s->i.t.added = SO_MAX(at, 1);
    s->i.t.year = (u32)((date.at[0] - '0') * 1000 + (date.at[1] - '0') * 100 + (date.at[2] - '0') * 10 + date.at[3] - '0');
}
static void into_album(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = { S("id", SO_TEXT, i.t.album_key), S("title", SO_TEXT, i.t.album), S("cover", SO_TEXT, i.t.cover),
        { SO_STR("releaseDate"), SO_INTO, 0, into_date } };
    so_read(j, fields, SO_LEN(fields), to, room);
}
static void into_media(void *to, so_json *j, so_room *room) { // {"tags": ["LOSSLESS", "HIRES_LOSSLESS"]}
    so_str key;
    (void)room;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (!so_str_same(key, SO_STR("tags")) || !so_json_array(j)) { if (!so_str_same(key, SO_STR("tags"))) so_json_skip(j); continue; }
        while (so_json_item(j)) ((song *)to)->fine |= so_str_same(so_json_string(j, NULL, 0), SO_STR("HIRES_LOSSLESS"));
    }
}
static void into_song(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = {
        S("id", SO_TEXT, i.t.key), S("title", SO_TEXT, i.t.title), S("version", SO_TEXT, version), S("duration", SO_SECONDS, i.t.length_ms),
        S("trackNumber", SO_INT, i.t.number), S("volumeNumber", SO_INT, i.t.disc), S("replayGain", SO_FLOAT, i.t.track_gain), S("peak", SO_FLOAT, i.t.track_peak),
        S("audioQuality", SO_TEXT, quality), S("streamReady", SO_YES, ready),
        { SO_STR("artist"), SO_INTO, 0, into_artist }, { SO_STR("artists"), SO_INTO, 0, into_artists }, { SO_STR("album"), SO_INTO, 0, into_album },
        { SO_STR("mediaMetadata"), SO_INTO, 0, into_media }, { SO_STR("item"), SO_INTO, 0, into_song }, // {"item": {track}, "type": "track"}
    };
    so_read(j, fields, SO_LEN(fields), to, room);
}
static song read_song(so_json *j, so_room *room) {
    song s = { .i = so_item_new(), .ready = true };
    so_track_in *t = &s.i.t;
    into_song(&s, j, room);
    if (s.version.size && s.version.size + t->title.size + 3 < room->left) { // "Title (Version)"
        char *at = room->at;
        memcpy(at, t->title.at, t->title.size);
        memcpy(at + t->title.size, " (", 2);
        memcpy(at + t->title.size + 2, s.version.at, s.version.size);
        at[t->title.size + 2 + s.version.size] = ')';
        t->title = (so_str){ at, t->title.size + s.version.size + 3 };
        room->at += t->title.size;
        room->left -= t->title.size;
    }
    bool aac = so_str_same(s.quality, SO_STR("HIGH")) || so_str_same(s.quality, SO_STR("LOW"));
    // Only the track itself tells how fine a master is.
    if (!s.fine && !aac) { t->format.bits = 16; t->format.rate = 44100; }
    so_codec(&t->format, aac ? SO_STR("aac") : SO_STR("flac"));
    t->format.channels = 2;
    t->lyrics_elsewhere = true;
    return s;
}

// What a track does not say about its album.
typedef struct record { const char *key, *artist; u32 year, discs; i64 added; } record;
typedef struct records { so_pool *pool; record *at; u32 count, room; } records;
static void free_records(records *r) { so_pool_free(r->pool); so_free(r->at); }
static void add_record(records *r, so_json *j, so_room *room) {
    static const so_field fields[] = { S("id", SO_TEXT, i.t.key), S("numberOfVolumes", SO_INT, i.t.discs), { SO_STR("artist"), SO_INTO, 0, into_artist },
        { SO_STR("artists"), SO_INTO, 0, into_artists }, { SO_STR("releaseDate"), SO_INTO, 0, into_date } };
    song s = { .i = so_item_new() };
    so_read(j, fields, SO_LEN(fields), &s, room);
    const so_track_in *t = &s.i.t;
    if (!t->key.size || (!r->pool && !(r->pool = so_pool_new())) || !so_reserve(&r->at, &r->room, (u64)r->count + 1)) return;
    record now = { so_pool_add(r->pool, t->key), so_pool_add(r->pool, t->artist.size ? t->artist : so_first_of(t->artists)), t->year, t->discs, t->added };
    if (now.key && now.artist) r->at[r->count++] = now;
}

// partial: these tracks say less about their album than those that came with it, so they do not replace what is known.
static void take_songs(so_server *v, so_json list, const records *r, bool partial) {
    if (so_json_array(&list)) while (so_json_item(&list)) {
        song s = read_song(&list, ROOM(v));
        so_track_in *t = &s.i.t;
        // A video has no album.
        if (!t->key.size || !t->album_key.size || !s.ready || (partial && v->env.knows && v->env.knows(v->env.user, t->key))) continue;
        for (u32 i = 0; i < r->count; i++) if (so_str_same(so_str_of(r->at[i].key), t->album_key)) {
            t->album_artist = so_str_of(r->at[i].artist);
            t->discs = r->at[i].discs;
            if (r->at[i].added) { t->year = r->at[i].year; t->added = r->at[i].added; }
            break;
        }
        v->env.tracks(v->env.user, t, 1);
    }
}
static bool enter(so_json *j, so_str name) { // goes to the value with this name
    so_str key;
    if (so_json_object(j)) while (so_json_key(j, &key)) { if (so_str_same(key, name)) return true; so_json_skip(j); }
    return false;
}

// ---- Searching, and opening what was found ----
static void on_look(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    records r = { 0 };
    (void)a;
    if (problem) { so_look_failed(v, op->arg); return; }
    v->env.begin(v->env.user, false);
    if (op->step == SOTTO_ALBUM) { // {"data": {album, "items": [...]}}
        so_json album = *rest;
        if (enter(&album, SO_STR("data"))) {
            so_json items = album;
            add_record(&r, &album, ROOM(v));
            if (enter(&items, SO_STR("items"))) take_songs(v, items, &r, false);
        }
    } else { // {"albums": {"items": [...]}, "tracks": [...]}
        so_json albums = *rest, tracks = *rest;
        if (enter(&albums, SO_STR("albums")) && enter(&albums, SO_STR("items")) && so_json_array(&albums)) while (so_json_item(&albums)) add_record(&r, &albums, ROOM(v));
        if (enter(&tracks, SO_STR("tracks"))) take_songs(v, tracks, &r, false);
    }
    free_records(&r);
    v->env.end(v->env.user, SOTTO_OK);
}
static bool look(so_server *v, u32 kind, const char *key, char *name) {
    char *url = kind == SOTTO_ALBUM ? address(&v->login, "/album/?id=", key, "&limit=500") : address(&v->login, "/artist/?f=", key, "");
    return so_op_go(&v->ops, &(so_op){ .owner = v, .arg = name, .step = kind, .end = on_look }, "GET", url, NULL, NULL);
}

static void on_songs(so_op *op, i32 problem, so_json *rest, const so_answer *a) { // {"data": {"items": [...]}}
    so_server *v = op->owner;
    (void)a;
    if (problem) { so_set(&v->find, SO_STR("")); return; } // the same text may be searched for again
    v->env.begin(v->env.user, false);
    if (enter(rest, SO_STR("data")) && enter(rest, SO_STR("items"))) take_songs(v, *rest, &(records){ 0 }, true);
    v->env.end(v->env.user, SOTTO_OK);
}
static void on_albums(so_op *op, i32 problem, so_json *rest, const so_answer *a) { // {"data": {"albums": {"items": [...]}}}
    so_server *v = op->owner;
    records r = { 0 };
    (void)a;
    if (!problem && enter(rest, SO_STR("data")) && enter(rest, SO_STR("albums")) && enter(rest, SO_STR("items")) && so_json_array(rest))
        while (so_json_item(rest)) add_record(&r, rest, ROOM(v));
    // An album is in the library when its tracks are.
    for (u32 i = 0; i < r.count && i < 6; i++) so_server_look(v, SOTTO_ALBUM, r.at[i].key);
    free_records(&r);
}
static bool find(so_server *v, const char *text) {
    return so_op_go(&v->find_ops, &(so_op){ .owner = v, .end = on_songs }, "GET", address(&v->login, "/search/?s=", text, "&limit=50"), NULL, NULL) &&
        so_op_go(&v->find_ops, &(so_op){ .owner = v, .end = on_albums }, "GET", address(&v->login, "/search/?al=", text, "&limit=6"), NULL, NULL);
}

// ---- The rest ----
static void on_check(so_op *op, i32 problem, so_json *rest, const so_answer *a) { (void)rest; (void)a; so_sync_ended(op, problem, 0); }
static bool check(so_server *v) { // only whether the server is there and still knows the key
    v->sync.open = 1;
    return so_op_go(&v->sync_ops, &(so_op){ .owner = v, .end = on_check }, "GET", address(&v->login, "/", "", ""), NULL, NULL);
}

static void on_lyrics(so_op *op, i32 problem, so_json *rest, const so_answer *a) { // {"lyrics": {"lyrics": "...", "subtitles": "[00:01.00] ..."}}
    so_server *v = op->owner;
    so_str key;
    static const so_field fields[] = { { SO_STR("lyrics"), SO_TEXT, 0, NULL }, { SO_STR("subtitles"), SO_TEXT, sizeof(so_str), NULL } };
    so_str both[2] = { SO_STR(""), SO_STR("") }; // without and with times
    void *ask = op->arg;
    (void)a;
    op->arg = NULL;
    if (!problem && so_json_object(rest)) while (so_json_key(rest, &key)) {
        if (so_str_same(key, SO_STR("lyrics"))) so_read(rest, fields, 2, both, ROOM(v)); else so_json_skip(rest);
    }
    so_lyrics_got(ask, problem, both[1].size ? both[1] : both[0]);
}
static bool lyrics(so_server *v, const char *track, void *ask) {
    return so_op_go(&v->ops, &(so_op){ .owner = v, .arg = ask, .end = on_lyrics }, "GET", address(&v->login, "/lyrics/?id=", track, ""), NULL, NULL);
}

// The answer is a manifest, see pieces.h.
static char *track_url(so_server *v, const char *track, u32 kbps) {
    return address(&v->login, "/track/?id=", track, !kbps ? "&quality=HI_RES_LOSSLESS" : kbps > 96 ? "&quality=HIGH" : "&quality=LOW");
}
// Covers lie on Tidal's own servers: the id "ab-cd" is the folder ab/cd.
static char *cover_url(so_server *v, const char *cover, u32 side) {
    static const u32 sides[] = { 80, 160, 320, 640, 1280 };
    u32 k = 0;
    so_line l = { 0 };
    (void)v;
    while (k < SO_LEN(sides) - 1 && (!side || sides[k] < side)) k++;
    so_line_add(&l, "https://resources.tidal.com/images/");
    for (const char *c = cover; *c; c++) if (*c == '-') so_line_add(&l, "/"); else so_line_url(&l, (so_str){ c, 1 });
    so_line_add(&l, "/"); so_line_int(&l, sides[k]); so_line_add(&l, "x"); so_line_int(&l, sides[k]); so_line_add(&l, ".jpg");
    return so_line_take(&l);
}

const so_protocol so_hifi = { .online = true, .open = open, .check = check, .find = find, .look = look, .track_url = track_url, .cover_url = cover_url, .lyrics = lyrics };

// ---- Sign-in ----
static void on_signed_in(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_sign_in *g = op->owner;
    (void)rest; (void)a;
    if (!problem && !so_set(&g->login.name, SO_STR("hifi-api"))) problem = SOTTO_NO_MEMORY;
    so_sign_in_end(g, problem);
}
static void found(so_sign_in *g) {
    so_str key = so_str_of(g->password);
    while (key.size && (u8)*key.at <= ' ') { key.at++; key.size--; }
    while (key.size && (u8)key.at[key.size - 1] <= ' ') key.size--;
    for (u32 i = 0; i < key.size; i++) if ((u8)key.at[i] <= ' ' || (u8)key.at[i] > 126) { so_sign_in_end(g, SOTTO_SIGN_IN); return; } // it would break the header
    bool good = so_set(&g->login.token, key) && make_headers(&g->login, g->headers, g->held);
    so_sign_in_wipe(g);
    if (!good || !so_op_go(&g->ops, &(so_op){ .owner = g, .end = on_signed_in }, "GET", address(&g->login, "/", "", ""), NULL, NULL)) so_sign_in_end(g, SOTTO_NO_MEMORY);
}
// {"version": "2.10"}, or with 401 {"detail": "Missing or wrong key"}: the first request goes out without the key.
static bool is_server(so_sign_in *g, so_json *j, const so_answer *a) {
    so_json again = *j;
    (void)g;
    if (a->problem == SOTTO_OK) return enter(j, SO_STR("version"));
    return enter(&again, SO_STR("detail")) && so_str_same(so_json_string(&again, NULL, 0), SO_STR("Missing or wrong key"));
}
void so_hifi_start(so_sign_in *g) {
    g->probe = "/";
    g->locked = true;
    g->is_server = is_server;
    g->found = found;
    so_sign_in_look(g);
}
