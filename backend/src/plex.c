// The protocol of Plex Media Server, written from its documentation (developer.plex.tv, API 1.2.5). It has not been
// tried against a real server, as that needs an account.
// The key of a track is "RATINGKEY/PARTID.flac": the first part names the track, the second its file.
#include "server_own.h"
#include <stdio.h>
#include <stdlib.h>

#define PLEX_TV "https://clients.plex.tv/api/v2"
#define LIBRARY "com.plexapp.plugins.library"

static bool make_headers(const so_login *g, const char **headers) {
    const char *const all[] = { "Accept", "application/json", "X-Plex-Product", SO_CLIENT, "X-Plex-Version", SO_CLIENT_VERSION, "X-Plex-Client-Identifier",
        g->device_id, "X-Plex-Device-Name", g->device,
        "X-Plex-Token", g->token };
    u32 n = SO_LEN(all) - (*g->token ? 0 : 2);
    for (u32 i = 0; i < n; i++) headers[i] = all[i];
    headers[n] = NULL;
    return true;
}
static bool open(so_server *v) { return make_headers(&v->login, v->headers); }

static so_str rating_key(const char *track) { return (so_str){ track, (u32)strcspn(track, "/") }; }

// Takes over the text in more.
static bool ask(so_ops *all, const char *base, const char *method, const char *path, so_line *more, const so_op *how) {
    so_line l = { 0 };
    char *rest = so_line_take(more);
    so_line_add(&l, base);
    so_line_add(&l, path);
    so_line_add(&l, rest ? rest : "");
    char *url = so_line_take(&l);
    if (!rest) { so_free(url); url = NULL; }
    so_free(rest);
    return so_op_go(all, how, method, url, NULL, NULL);
}

// ---- Entries ----
#define ROOM(v) (&(so_room){ (v)->room, sizeof (v)->room })
#define ITEM(name, how, field) { SO_STR(name), how, offsetof(so_item, field), NULL }
static void into_tags(void *to, so_json *j, so_room *room) { *(so_str *)to = so_read_names(j, room, SO_STR("tag")); }
static void into_file(void *to, so_json *j, so_room *room) { // uses the first part of the first medium
    static const so_field fields[] = { ITEM("id", SO_TEXT, part), ITEM("key", SO_TEXT, image), ITEM("size", SO_LONG, t.size) };
    so_item *i = to;
    if (so_json_array(j)) while (so_json_item(j)) { if (i->part.size) so_json_skip(j); else so_read(j, fields, SO_LEN(fields), i, room); }
}
static void into_media(void *to, so_json *j, so_room *room) {
    typedef struct medium { so_str codec; u32 kbps, channels; so_item *item; } medium;
    static const so_field fields[] = { { SO_STR("audioCodec"), SO_TEXT, offsetof(medium, codec), NULL },
        { SO_STR("bitrate"), SO_INT, offsetof(medium, kbps), NULL }, { SO_STR("audioChannels"), SO_INT, offsetof(medium, channels), NULL } };
    so_item *i = to;
    if (so_json_array(j)) while (so_json_item(j)) {
        if (i->part.size) { so_json_skip(j); continue; }
        medium m = { 0 };
        so_json again = *j;
        so_read(j, fields, SO_LEN(fields), &m, room);
        so_read(&again, (so_field[]){ { SO_STR("Part"), SO_INTO, 0, into_file } }, 1, to, room);
        i->t.format = (sotto_format){ .kbps = m.kbps, .channels = m.channels };
        so_codec(&i->t.format, m.codec);
    }
}

static so_str ending(so_str path) { // ".flac"
    u32 i = path.size;
    while (i && path.at[i - 1] != '.' && path.at[i - 1] != '/') i--;
    return i && path.at[i - 1] == '.' && path.size - i < 8 ? (so_str){ path.at + i - 1, path.size - i + 1 } : SO_STR("");
}

static so_item read_item(so_json *j, so_room *room, bool track) {
    typedef struct entry { so_item i; float rating; } entry;
    static const so_field fields[] = {
        ITEM("ratingKey", SO_TEXT, t.key), ITEM("title", SO_TEXT, t.title), ITEM("titleSort", SO_TEXT, t.sort_title),
        ITEM("originalTitle", SO_TEXT, t.artist), ITEM("grandparentTitle", SO_TEXT, t.album_artist), ITEM("parentTitle", SO_TEXT, t.album),
        ITEM("parentRatingKey", SO_TEXT, t.album_key), ITEM("grandparentRatingKey", SO_TEXT, t.artist_key), ITEM("index", SO_INT, t.number),
        ITEM("parentIndex", SO_INT, t.disc), ITEM("duration", SO_INT, t.length_ms), ITEM("addedAt", SO_LONG, t.added), ITEM("viewCount", SO_INT, t.plays),
        ITEM("lastViewedAt", SO_LONG, t.last_played), ITEM("thumb", SO_TEXT, t.cover), ITEM("studio", SO_TEXT, t.label), ITEM("year", SO_INT, t.year),
        ITEM("updatedAt", SO_TEXT, changed), ITEM("leafCount", SO_INT, count), ITEM("smart", SO_YES, fixed), ITEM("playlistItemID", SO_TEXT, entry),
        { SO_STR("userRating"), SO_FLOAT, offsetof(entry, rating), NULL }, { SO_STR("Genre"), SO_INTO, offsetof(so_item, t.genre), into_tags },
        { SO_STR("Media"), SO_INTO, 0, into_media },
    };
    entry e = { .i = so_item_new() };
    so_item *i = &e.i;
    i->t.plays = 0;
    size_t kept = SO_MIN(room->left, 1024); // kept for the key below, however long the other texts are
    room->left -= kept;
    so_read(j, fields, SO_LEN(fields), &e, room);
    room->left += kept;
    i->t.liked = e.rating >= 10; // five stars, or the heart
    if (!track) return e.i;
    if (!i->t.artist.size) i->t.artist = i->t.album_artist;
    const so_str text[] = { i->t.key, SO_STR("/"), i->part, ending(i->image) };
    char *at = room->at;
    for (u32 k = 0; k < SO_LEN(text); k++) {
        if (room->left < text[k].size || (k < 3 && !text[k].size)) { i->t.key = SO_STR(""); return e.i; } // without a file there is nothing to play
        memcpy(room->at, text[k].at, text[k].size);
        room->at += text[k].size;
        room->left -= text[k].size;
    }
    i->t.key = (so_str){ at, (u32)(room->at - at) };
    return e.i;
}

// ---- Sync ----
static void on_album(so_op *op, so_str array, so_json *j) {
    so_item i = read_item(j, ROOM((so_server *)op->owner), false);
    (void)array;
    i.t.sort_album = i.t.sort_title;
    so_sync_album(op->owner, &i);
}
static void on_track(so_op *op, so_str array, so_json *j) {
    so_item i = read_item(j, ROOM((so_server *)op->owner), true);
    (void)array;
    i.t.lyrics_elsewhere = true; // the server does not say whether there are lyrics: we ask when they are wanted
    so_sync_track(op, &i);
}
static void on_liked(so_op *op, so_str array, so_json *j) {
    so_server *v = op->owner;
    so_item i = read_item(j, ROOM(v), !op->from);
    (void)array;
    if (i.t.key.size) so_keys_add(&v->sync.liked[op->from], i.t.key);
}
static void on_list(so_op *op, so_str array, so_json *j) {
    so_item i = read_item(j, ROOM((so_server *)op->owner), false);
    (void)array;
    so_sync_playlist(op, &i);
}

// Every answer looks like {"MediaContainer": {"size": 3, "totalSize": 5, "Metadata": [...]}}. false: this one does not.
static bool container(so_json *j, void (*inside)(void *to, so_str key, so_json *j), void *to) {
    so_str key;
    bool found = false;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (!so_str_same(key, SO_STR("MediaContainer"))) { so_json_skip(j); continue; }
        found = so_json_peek(j) == SO_JSON_OBJECT;
        if (so_json_object(j)) while (so_json_key(j, &key)) { if (inside) inside(to, key, j); else so_json_skip(j); }
    }
    return found;
}
static void inside_total(void *to, so_str key, so_json *j) { if (so_str_same(key, SO_STR("totalSize"))) *(i64 *)to = so_json_int(j); else so_json_skip(j); }
static void on_page(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    i64 total = 0;
    if (problem == SOTTO_OK && !container(rest, inside_total, &total)) problem = SOTTO_SERVER;
    if (!total) total = strtoll(so_header(a->headers, "X-Plex-Container-Total-Size"), NULL, 10);
    so_sync_ended(op, problem, (u32)SO_MIN(SO_MAX(total, 0), SO_MOST_ROWS));
}

typedef struct sections { so_server *v; so_line text; } sections;
static void inside_sections(void *to, so_str key, so_json *j) {
    typedef struct section { so_str key, type; i64 content, updated; } section;
    static const so_field fields[] = { { SO_STR("key"), SO_TEXT, offsetof(section, key), NULL }, { SO_STR("type"), SO_TEXT, offsetof(section, type), NULL },
        { SO_STR("contentChangedAt"), SO_LONG, offsetof(section, content), NULL }, { SO_STR("updatedAt"), SO_LONG, offsetof(section, updated), NULL } };
    sections *s = to;
    if (!so_str_same(key, SO_STR("Directory")) || !so_json_array(j)) { so_json_skip(j); return; }
    while (so_json_item(j)) {
        section e = { 0 };
        so_read(j, fields, SO_LEN(fields), &e, ROOM(s->v));
        if (!so_str_same(e.type, SO_STR("artist"))) continue;
        so_line_str(&s->text, e.key);
        so_line_add(&s->text, ":");
        so_line_int(&s->text, e.content ? e.content : e.updated);
        so_line_add(&s->text, " ");
    }
}
static void on_sections(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    sections s = { op->owner, { 0 } };
    (void)a;
    if (problem == SOTTO_OK && !container(rest, inside_sections, &s)) problem = SOTTO_SERVER;
    if (problem == SOTTO_OK) so_sync_library(op->owner, (so_str){ s.text.at ? s.text.at : "", s.text.size }, 0);
    so_free(so_line_take(&s.text));
    so_sync_ended(op, problem, 0);
}

static bool lists(so_server *v, so_ops *all) {
    so_line none = { 0 };
    return ask(all, v->login.address, "GET", "/playlists?playlistType=audio&type=15", &none,
        &(so_op){ .owner = v, .names = "Metadata\0", .row = on_list, .end = on_page });
}
static bool check(so_server *v) {
    const char *base = v->login.address;
    so_line none = { 0 };
    v->sync.open = 4;
    return ask(&v->sync_ops, base, "GET", "/library/sections/all", &none, &(so_op){ .owner = v, .end = on_sections }) &&
        ask(&v->sync_ops, base, "GET", "/library/all?type=10&userRating%3E%3E=9", &none,
            &(so_op){ .owner = v, .names = "Metadata\0", .row = on_liked, .end = on_page }) &&
        ask(&v->sync_ops, base, "GET", "/library/all?type=9&userRating%3E%3E=9", &none,
            &(so_op){ .owner = v, .from = 1, .names = "Metadata\0", .row = on_liked, .end = on_page }) &&
        lists(v, &v->sync_ops);
}

static void on_entry(so_op *op, so_str array, so_json *j) {
    so_server *v = op->owner;
    so_item i = read_item(j, ROOM(v), true);
    (void)array;
    if (!i.t.key.size) return;
    if (op->all == &v->ops && !so_keys_add(&v->now_entries, i.entry)) return;
    so_keys_add(&op->keys, i.t.key);
}
static void on_playlist(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK && !container(rest, NULL, NULL)) problem = SOTTO_SERVER;
    if (problem == SOTTO_OK) so_sync_entries(op->owner, op->from, &op->keys);
    so_sync_ended(op, problem, 0);
}
static bool entries(so_ops *all, const so_login *g, const char *key, const so_op *how) {
    so_line l = { 0 };
    so_line_url(&l, so_str_of(key));
    so_line_add(&l, "/items");
    return ask(all, g->address, "GET", "/playlists/", &l, how);
}

static bool page(so_server *v, so_step step, u32 from, u32 count) {
    so_op how = { .owner = v, .step = step, .from = from, .count = count, .names = "Metadata\0", .row = step == SO_STEP_ALBUMS ? on_album :
        on_track, .end = on_page };
    if (step == SO_STEP_PLAYLISTS) { how.row = on_entry; how.end = on_playlist; return entries(&v->sync_ops, &v->login, v->sync.playlists.at[from].key, &how); }
    so_line l = { 0 };
    so_line_add(&l, step == SO_STEP_ALBUMS ? "9" : "10");
    so_line_add(&l, "&sort=id&X-Plex-Container-Start=");
    so_line_int(&l, from);
    so_line_add(&l, "&X-Plex-Container-Size=");
    so_line_int(&l, count);
    return ask(&v->sync_ops, v->login.address, "GET", "/library/all?type=", &l, &how);
}

// ---- Lyrics: a stream of the track, fetched with a request of its own ----
static void give_lyrics(so_op *op, i32 problem, so_str text) { void *to = op->arg; op->arg = NULL; so_lyrics_got(to, problem, text); }

static void inside_words(void *to, so_str key, so_json *j) { // {"Lyrics": [{"Line": [{"Span": [{"text": "", "startOffset": ms}]}]}]}
    char room[2048]; // for a part with escapes
    so_line line = { 0 };
    if (so_str_same(key, SO_STR("Lyrics")) && so_json_array(j)) while (so_json_item(j)) {
        if (so_json_object(j)) while (so_json_key(j, &key)) {
            if (!so_str_same(key, SO_STR("Line")) || !so_json_array(j)) { so_json_skip(j); continue; }
            while (so_json_item(j)) {
                i64 start = -1;
                line.size = 0;
                if (so_json_object(j)) while (so_json_key(j, &key)) {
                    if (!so_str_same(key, SO_STR("Span")) || !so_json_array(j)) { so_json_skip(j); continue; }
                    while (so_json_item(j)) if (so_json_object(j)) while (so_json_key(j, &key)) {
                        if (so_str_same(key, SO_STR("text"))) so_line_str(&line, so_json_string(j, room, sizeof room));
                        else if (so_str_same(key, SO_STR("startOffset"))) { i64 at = so_json_int(j); if (start < 0) start = SO_MAX(at, 0); }
                        else so_json_skip(j);
                    }
                }
                so_lrc_line(to, start, (so_str){ line.at, line.size });
            }
        }
    }
    else so_json_skip(j);
    if (line.bad) ((so_line *)to)->bad = true;
    so_free(line.at);
}
static void on_words(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    // The lyrics file itself.
    if (a->problem == SOTTO_OK && a->size && *a->body != '{') { give_lyrics(op, SOTTO_OK, (so_str){ a->body, (u32)a->size }); return; }
    so_line l = { 0 };
    if (problem == SOTTO_OK && !container(j, inside_words, &l)) problem = SOTTO_SERVER;
    u32 size = l.size;
    char *text = so_line_take(&l);
    if (!text && problem == SOTTO_OK) problem = SOTTO_NO_MEMORY;
    give_lyrics(op, problem, (so_str){ text ? text : "", text ? size : 0 });
    so_free(text);
}

typedef struct found_words { char *key; so_room room; } found_words;
static void into_streams(void *to, so_json *j, so_room *room) {
    typedef struct stream { u32 type; so_str key; } stream;
    static const so_field fields[] = { { SO_STR("streamType"), SO_INT, offsetof(stream, type), NULL },
        { SO_STR("key"), SO_TEXT, offsetof(stream, key), NULL } };
    if (so_json_array(j)) while (so_json_item(j)) {
        stream s = { 0 };
        so_read(j, fields, SO_LEN(fields), &s, room);
        if (s.type == 4 && s.key.size && *s.key.at == '/' && !**(char **)to) so_set(to, s.key);
    }
}
static void into_part(void *to, so_json *j, so_room *room) {
    if (so_json_array(j)) while (so_json_item(j)) so_read(j, (so_field[]){ { SO_STR("Stream"), SO_INTO, 0, into_streams } }, 1, to, room);
}
static void into_medium(void *to, so_json *j, so_room *room) {
    if (so_json_array(j)) while (so_json_item(j)) so_read(j, (so_field[]){ { SO_STR("Part"), SO_INTO, 0, into_part } }, 1, to, room);
}
static void on_track_of_words(so_op *op, so_str array, so_json *j) {
    so_server *v = op->owner;
    (void)array;
    so_free(v->lyrics_at);
    v->lyrics_at = NULL;
    if (so_set(&v->lyrics_at, SO_STR(""))) so_read(j, (so_field[]){ { SO_STR("Media"), SO_INTO, 0, into_medium } }, 1, &v->lyrics_at, ROOM(v));
}
static void on_words_known(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)rest; (void)a;
    char *key = v->lyrics_at;
    v->lyrics_at = NULL;
    so_line none = { 0 };
    if (problem != SOTTO_OK || !key || !*key) give_lyrics(op, problem == SOTTO_OK ? SOTTO_NOT_FOUND : problem, SO_STR(""));
    else if (ask(&v->ops, v->login.address, "GET", key, &none, &(so_op){ .owner = v, .arg = op->arg, .end = on_words })) op->arg = NULL;
    else give_lyrics(op, SOTTO_NO_MEMORY, SO_STR(""));
    so_free(key);
}
static bool lyrics(so_server *v, const char *track, void *lyrics_ask) {
    so_line l = { 0 };
    so_line_url(&l, rating_key(track));
    return ask(&v->ops, v->login.address, "GET", "/library/metadata/", &l,
        &(so_op){ .owner = v, .arg = lyrics_ask, .names = "Metadata\0", .row = on_track_of_words, .end = on_words_known });
}

// The answer may be empty or not JSON. But an HTML page without the header that Plex puts into all its answers comes
// from something else, such as the login page of a hotel.
static i32 answered(const so_answer *a) {
    bool page = a->size && strstr(so_header(a->headers, "Content-Type"), "html") && !*so_header(a->headers, "X-Plex-Protocol");
    return a->problem == SOTTO_OK && page ? SOTTO_SERVER : a->problem;
}
static void on_sent(so_op *op, i32 problem, so_json *rest, const so_answer *a) { (void)problem; (void)rest; so_sent(op->owner, answered(a), SO_STR("")); }

static bool like(so_server *v, const so_todo *t) {
    so_line l = { 0 };
    so_line_url(&l, rating_key(t->key));
    so_line_add(&l, t->on ? "&rating=10" : "&rating=-1");
    return ask(&v->ops, v->login.address, "PUT", "/:/rate?identifier=" LIBRARY "&key=", &l, &(so_op){ .owner = v, .end = on_sent });
}
static bool played(so_server *v, const so_todo *t) {
    so_line l = { 0 };
    so_line_url(&l, rating_key(t->key));
    return ask(&v->ops, v->login.address, "PUT", "/:/scrobble?identifier=" LIBRARY "&key=", &l, &(so_op){ .owner = v, .end = on_sent, .once = true });
}

static void on_read(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)a;
    if (problem == SOTTO_OK && !container(rest, NULL, NULL)) problem = SOTTO_SERVER;
    v->now_tracks = op->keys;
    op->keys = (so_keys){ 0 };
    if (problem == SOTTO_OK && v->now_entries.count != v->now_tracks.count) problem = SOTTO_NO_MEMORY;
    so_playlist_got(v, problem);
}
static bool playlist_read(so_server *v, const char *key) {
    return entries(&v->ops, &v->login, key, &(so_op){ .owner = v, .names = "Metadata\0", .row = on_entry, .end = on_read });
}

static void take_out(so_keys *k, u32 i) { memmove(k->at + i, k->at + i + 1, (size_t)(k->count - i - 1) * sizeof *k->at); k->count--; }

static void put_in(so_keys *k, u32 i, const char *key) { // there is room, as one was removed just before
    memmove(k->at + i + 1, k->at + i, (size_t)(k->count - i) * sizeof *k->at);
    k->at[i] = key;
    k->count++;
}

// Adds the address of some tracks on this server, encoded so that it can be part of another address.
static void add_tracks(so_server *v, so_line *l, const so_keys *tracks, u32 from, u32 count) {
    so_line_add(l, "uri=server%3A%2F%2F");
    so_line_url(l, so_str_of(v->login.server));
    so_line_add(l, "%2F" LIBRARY "%2Flibrary%2Fmetadata%2F");
    for (u32 i = 0; i < count; i++) { if (i) so_line_add(l, "%2C"); so_line_url(l, rating_key(tracks->at[from + i])); }
}

// A playlist can only be changed in steps. v->now_tracks is what the server has, and each step brings it closer to
// v->merged.
#define AT_ONCE 100
static bool next_step(so_server *v);
static void on_step(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)rest;
    problem = answered(a);
    for (u32 i = 0; problem == SOTTO_OK && i < op->count; i++) { // these were added
        so_str key = so_str_of(v->merged.at[op->from + i]);
        if (!so_keys_add(&v->now_tracks, key) || !so_keys_add(&v->now_entries, SO_STR(""))) problem = SOTTO_NO_MEMORY;
    }
    if (problem != SOTTO_OK) so_sent(v, problem, SO_STR(""));
    else if (!next_step(v)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}
// Reads the playlist again, as the ids of the new entries are needed.
static void on_put_in(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)problem; (void)rest;
    so_keys_free(&v->now_tracks);
    so_keys_free(&v->now_entries);
    if (answered(a) != SOTTO_OK) so_sent(v, answered(a), SO_STR(""));
    else if (!playlist_read(v, v->todo->key)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}
static void on_taken_out(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)problem; (void)rest;
    // Not found: the entry is gone already. The answer to this request was lost, and it was sent once more. The other
    // steps still follow.
    if (answered(a) != SOTTO_OK && a->problem != SOTTO_NOT_FOUND) so_sent(v, answered(a), SO_STR(""));
    else if (!next_step(v)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}
static bool next_step(so_server *v) {
    so_todo *t = v->todo;
    so_keys *now_there = &v->now_tracks, *wanted = &v->merged;
    const char *base = v->login.address;
    so_op how = { .owner = v, .end = on_step };
    so_line l = { 0 };
    u32 i = 0;
    while (t->has_tracks && i < now_there->count && i < wanted->count && !strcmp(now_there->at[i], wanted->at[i])) i++;
    so_line_url(&l, so_str_of(t->key));
    if (!t->has_tracks || (i == now_there->count && i == wanted->count)) {
        if (!t->title) { so_free(so_line_take(&l)); so_sent(v, SOTTO_OK, SO_STR("")); return true; }
        so_line_add(&l, "?title=");
        so_line_url(&l, so_str_of(t->title));
        how.end = on_sent;
        return ask(&v->ops, base, "PUT", "/playlists/", &l, &how);
    }
    so_line_add(&l, "/items");
    if (i == now_there->count) { // the rest is new
        how.from = i;
        how.count = SO_MIN(wanted->count - i, AT_ONCE);
        how.once = true;
        so_line_add(&l, "?");
        add_tracks(v, &l, wanted, i, how.count);
        return ask(&v->ops, base, "PUT", "/playlists/", &l, &how);
    }
    u32 from = i + 1, here = 0, later = 0;
    while (i < wanted->count && from < now_there->count && strcmp(now_there->at[from], wanted->at[i])) from++;
    for (u32 k = i; k < now_there->count; k++) here += !strcmp(now_there->at[k], now_there->at[i]);
    for (u32 k = i; k < wanted->count; k++) later += !strcmp(wanted->at[k], now_there->at[i]);
    bool known = *now_there->at[i] && *v->now_entries.at[SO_MIN(from, now_there->count - 1)] && *v->now_entries.at[i];
    // Some tracks are missing. They are added at the end first, and then moved to their places.
    if (v->steps && known && here <= later && from >= now_there->count && !v->put_in) {
        so_keys missing = { 0 };
        bool good = so_keys_missing(wanted, now_there, &missing), few = missing.count && missing.count <= v->steps;
        if (good && few) {
            how.once = v->put_in = true;
            how.end = on_put_in;
            so_line_add(&l, "?");
            add_tracks(v, &l, &missing, 0, missing.count);
        }
        so_keys_free(&missing);
        if (!good) { so_free(so_line_take(&l)); return false; }
        if (few) return ask(&v->ops, base, "PUT", "/playlists/", &l, &how);
    }
    if (!v->steps || !known || (here <= later && from >= now_there->count)) { // the two are too different: empty the playlist and fill it again
        so_playlist_emptied(v);
        now_there->count = v->now_entries.count = 0;
        return ask(&v->ops, base, "DELETE", "/playlists/", &l, &how);
    }
    v->steps--;
    so_line_add(&l, "/");
    if (here > later) { // the server has one too many
        so_line_url(&l, so_str_of(v->now_entries.at[i]));
        take_out(now_there, i);
        take_out(&v->now_entries, i);
        how.end = on_taken_out;
        return ask(&v->ops, base, "DELETE", "/playlists/", &l, &how);
    }
    // Entries are moved, never removed and added again, so that no track is lost if the connection breaks. Usually the
    // wanted entry stands further down and moves up. If it is the next one, the entry at i moves down instead, to its
    // place behind the one that comes before it in the wanted list.
    u32 to = i;
    if (from == i + 1) {
        u32 place = i + 1;
        while (strcmp(wanted->at[place], now_there->at[i])) place++; // it is in the wanted list, but not at i
        for (to = i + 1; to + 1 < now_there->count && strcmp(now_there->at[to], wanted->at[place - 1]);) to++;
        from = i;
    }
    const char *key = now_there->at[from], *entry = v->now_entries.at[from], *after = to > from ? v->now_entries.at[to] : i ? v->now_entries.at[i - 1] : "";
    so_line_url(&l, so_str_of(entry));
    so_line_add(&l, "/move");
    if (*after) { so_line_add(&l, "?after="); so_line_url(&l, so_str_of(after)); }
    take_out(now_there, from);
    take_out(&v->now_entries, from);
    put_in(now_there, to, key);
    put_in(&v->now_entries, to, entry);
    return ask(&v->ops, base, "PUT", "/playlists/", &l, &how);
}

static void on_made(so_op *op, so_str array, so_json *j) { // the playlist exists now, with its first tracks
    so_server *v = op->owner;
    so_item i = read_item(j, ROOM(v), false);
    (void)array;
    if (i.t.key.size) so_keys_add(&op->keys, i.t.key);
}
static void on_created(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)rest;
    if (a->problem || !op->keys.count) so_sent(v, a->problem ? problem : SOTTO_SERVER, SO_STR(""));
    else if (op->count == v->todo->tracks.count) so_sent(v, SOTTO_OK, so_str_of(op->keys.at[0]));
    else so_playlist_begun(v, so_str_of(op->keys.at[0])); // the other tracks are added as in any playlist
}
static bool playlist_write(so_server *v, const char *key, const char *title, const so_keys *tracks, const so_keys *was) {
    (void)was;
    v->steps = 30;
    if (key) return next_step(v);
    u32 count = SO_MIN(tracks->count, AT_ONCE);
    so_line l = { 0 };
    so_line_url(&l, so_str_of(title));
    if (count) { so_line_add(&l, "&"); add_tracks(v, &l, tracks, 0, count); }
    return ask(&v->ops, v->login.address, "POST", "/playlists?type=audio&smart=0&title=", &l,
        &(so_op){ .owner = v, .count = count, .names = "Metadata\0", .row = on_made, .end = on_created, .once = true });
}
static bool playlist_gone(so_server *v, const char *key) {
    so_line l = { 0 };
    so_line_url(&l, so_str_of(key));
    return ask(&v->ops, v->login.address, "DELETE", "/playlists/", &l, &(so_op){ .owner = v, .end = on_sent });
}

// ---- Addresses: the token goes in the headers ----
static char *track_url(so_server *v, const char *track, u32 kbps) {
    so_line l = { 0 };
    const char *part = strchr(track, '/'), *dot = strrchr(track, '.');
    if (!part) return NULL;
    so_line_add(&l, v->login.address);
    if (!kbps) {
        so_line_add(&l, "/library/parts/");
        so_line_url(&l, (so_str){ part + 1, (u32)strcspn(part + 1, ".") });
        so_line_add(&l, "/0/file");
        so_line_url(&l, so_str_of(dot && dot > part ? dot : ""));
    } else {
        so_line_add(&l, "/music/:/transcode/universal/start.mp3?protocol=http&directPlay=0&directStream=1&mediaIndex=0&partIndex=0&musicBitrate=");
        so_line_int(&l, kbps);
        so_line_add(&l, "&path=%2Flibrary%2Fmetadata%2F");
        so_line_url(&l, rating_key(track));
        so_line_add(&l, "&transcodeSessionId=sotto-");
        so_line_url(&l, so_str_of(v->login.device_id));
        so_line_add(&l, "-");
        so_line_url(&l, rating_key(track));
        so_line_add(&l, "&X-Plex-Client-Profile-Extra=add-transcode-target%28type%3DmusicProfile"
            "%26context%3Dstreaming%26protocol%3Dhttp%26container%3Dmp3%26audioCodec%3Dmp3%29");
    }
    return so_line_take(&l);
}
static char *cover_url(so_server *v, const char *cover, u32 side) {
    so_line l = { 0 };
    if (*cover != '/') return NULL;
    so_line_add(&l, v->login.address);
    if (!side) so_line_add(&l, cover);
    else {
        so_line_add(&l, "/photo/:/transcode?minSize=1&quality=90&format=jpg&width=");
        so_line_int(&l, side);
        so_line_add(&l, "&height=");
        so_line_int(&l, side);
        so_line_add(&l, "&url=");
        so_line_url(&l, so_str_of(cover));
    }
    return so_line_take(&l);
}

const so_protocol so_plex = {
    .open = open,
    .check = check,
    .lists = lists,
    .page = page,
    .track_url = track_url,
    .cover_url = cover_url,
    .lyrics = lyrics,
    .like = like,
    .played = played,
    .playlist_read = playlist_read,
    .playlist_write = playlist_write,
    .playlist_gone = playlist_gone,
};

// ---- Sign-in: with a code that the user enters at plex.tv, then with the list of servers of that account ----
static void sign_in_ask(so_sign_in *g, const char *base, const char *path, const char *more, const so_op *how, const char *method) {
    so_line l = { 0 };
    so_line_add(&l, more);
    if (!ask(&g->ops, base, method, path, &l, how)) so_sign_in_end(g, SOTTO_NO_MEMORY);
}

static void on_library(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK && !container(rest, NULL, NULL)) problem = SOTTO_SERVER;
    so_sign_in_end(op->owner, problem);
}
// One of the addresses answers. The others are kept, for when the device is in another network, except those where
// another server answered.
static void found(so_sign_in *g) {
    so_line l = { 0 };
    for (u32 i = 0; i < g->places; i++) {
        if (!strcmp(g->place[i].address, g->login.address) || (g->place[i].problem == SOTTO_SERVER && !g->place[i].good)) continue;
        if (l.size) so_line_add(&l, " ");
        so_line_add(&l, g->place[i].address);
    }
    char *others = so_line_take(&l);
    if (!others) { so_sign_in_end(g, SOTTO_NO_MEMORY); return; }
    so_free(g->login.others);
    g->login.others = others;
    so_forget_text(g->login.token);
    g->login.token = g->link; // the token of the server, which may only be sent now that the server has identified itself
    g->link = NULL;
    make_headers(&g->login, g->headers);
    sign_in_ask(g, g->login.address, "/library/sections/all", "", &(so_op){ .owner = g, .end = on_library }, "GET");
}
typedef struct identity { const char *wanted; bool same; } identity;
static void inside_identity(void *to, so_str key, so_json *j) {
    char text[256];
    identity *i = to;
    if (so_str_same(key, SO_STR("machineIdentifier"))) i->same = so_str_same(so_json_string(j, text, sizeof text), so_str_of(i->wanted)); else so_json_skip(j);
}
static bool is_server(so_sign_in *g, so_json *j, const so_answer *a) {
    identity i = { g->login.server, false };
    (void)a;
    return container(j, inside_identity, &i) && i.same;
}

static bool is_one_of(so_str list, so_str word) { // "server,player"
    for (u32 from = 0, i = 0; i <= list.size; i++) if (i == list.size || list.at[i] == ',') {
        if (so_str_same((so_str){ list.at + from, i - from }, word)) return true;
        from = i + 1;
    }
    return false;
}
static void keep_place(void *to, so_json *j, so_room *room) { (void)room; *(so_json *)to = *j; so_json_skip(j); }
// [{"provides": "server", "accessToken": "", "connections": [{"uri": "", "local": true, "relay": false}]}]
static void on_servers(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    typedef struct server { so_str name, id, provides, token; i32 owned; so_json connections; } server;
    typedef struct connection { so_str uri; i32 local, relay; } connection;
    static const so_field fields[] = { { SO_STR("name"), SO_TEXT, offsetof(server, name), NULL },
        { SO_STR("clientIdentifier"), SO_TEXT, offsetof(server, id), NULL }, { SO_STR("provides"), SO_TEXT, offsetof(server, provides), NULL },
        { SO_STR("accessToken"), SO_TEXT, offsetof(server, token), NULL }, { SO_STR("owned"), SO_YES, offsetof(server, owned), NULL },
            { SO_STR("connections"), SO_INTO, offsetof(server, connections), keep_place } };
    static const so_field of_connection[] = { { SO_STR("uri"), SO_TEXT, offsetof(connection, uri), NULL },
        { SO_STR("local"), SO_YES, offsetof(connection, local), NULL }, { SO_STR("relay"), SO_YES, offsetof(connection, relay), NULL } };
    so_sign_in *g = op->owner;
    char text[4096], more[2048];
    server best = { 0 };
    (void)a;
    if (problem == SOTTO_OK && so_json_array(j)) while (so_json_item(j)) { // a server of the user goes before servers of friends
        server s = { 0 };
        so_json look = *j;
        so_read(j, fields, SO_LEN(fields), &s, &(so_room){ text, sizeof text });
        if (!is_one_of(s.provides, SO_STR("server")) || !s.token.size || !s.connections.at || (best.id.size && (best.owned || !s.owned))) continue;
        best.id = SO_STR("");
        so_read(&look, fields, SO_LEN(fields), &s, &(so_room){ text, sizeof text });
        if (!so_set(&g->login.name, s.name) || !so_set(&g->login.server, s.id) || !so_set(&g->link, s.token)) { problem = SOTTO_NO_MEMORY; break; }
        best = s;
        best.id = so_str_of(g->login.server);
    }
    if (problem == SOTTO_OK && !best.id.size) problem = SOTTO_NOT_FOUND;
    for (i32 round = 0; problem == SOTTO_OK && round < 3; round++) { // local addresses, then remote ones, then relays of plex.tv
        so_json c = best.connections;
        if (so_json_array(&c)) while (so_json_item(&c)) {
            connection e = { 0 };
            so_read(&c, of_connection, SO_LEN(of_connection), &e, &(so_room){ more, sizeof more });
            if ((e.relay ? 2 : e.local ? 0 : 1) != round || g->places == SO_LEN(g->place) || e.uri.size < 9 || memcmp(e.uri.at, "https://", 8)) continue;
            if (so_set(&g->place[g->places].address, e.uri)) g->places++;
        }
    }
    if (problem == SOTTO_OK && !g->places) problem = SOTTO_NO_CONNECTION;
    so_line l = { 0 }; // user_id becomes "SERVER/ACCOUNT", as an account can use several servers
    so_line_add(&l, g->login.server);
    so_line_add(&l, "/");
    so_line_add(&l, g->login.user_id);
    char *both = so_line_take(&l);
    if (problem == SOTTO_OK && !both) problem = SOTTO_NO_MEMORY;
    if (problem != SOTTO_OK) { so_free(both); so_sign_in_end(g, problem); return; }
    so_free(g->login.user_id);
    g->login.user_id = both;
    so_set(&g->login.token, SO_STR("")); // the token of the account is for plex.tv only
    make_headers(&g->login, g->headers);
    so_sign_in_look(g);
}

static void on_account(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    typedef struct account { so_str id, name; } account;
    static const so_field fields[] = { { SO_STR("uuid"), SO_TEXT, offsetof(account, id), NULL },
        { SO_STR("username"), SO_TEXT, offsetof(account, name), NULL } };
    so_sign_in *g = op->owner;
    char text[1024];
    account who = { 0 };
    (void)a;
    if (problem == SOTTO_OK) so_read(j, fields, SO_LEN(fields), &who, &(so_room){ text, sizeof text });
    if (problem == SOTTO_OK && !who.id.size) problem = SOTTO_SERVER;
    if (problem == SOTTO_OK && (!so_set(&g->login.user_id, who.id) || !so_set(&g->login.user, who.name))) problem = SOTTO_NO_MEMORY;
    if (problem != SOTTO_OK) { so_sign_in_end(g, problem); return; }
    sign_in_ask(g, PLEX_TV, "/resources?includeHttps=1&includeRelay=1&includeIPv6=1", "", &(so_op){ .owner = g, .end = on_servers }, "GET");
}

static void look_for_code(void *user);
static void on_code(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    typedef struct code { so_str id, code, token; } code;
    static const so_field fields[] = { { SO_STR("id"), SO_TEXT, offsetof(code, id), NULL }, { SO_STR("code"), SO_TEXT, offsetof(code, code), NULL },
        { SO_STR("authToken"), SO_TEXT, offsetof(code, token), NULL } };
    so_sign_in *g = op->owner;
    char text[1024], link[128];
    code c = { 0 };
    if (problem == SOTTO_OK) so_read(j, fields, SO_LEN(fields), &c, &(so_room){ text, sizeof text });
    bool first = !g->secret;
    if (first && problem == SOTTO_OK && (!c.id.size || !c.code.size || c.code.size > 32)) problem = SOTTO_SERVER;
    if (first && problem == SOTTO_OK && !so_set(&g->secret, c.id)) problem = SOTTO_NO_MEMORY;
    if (problem == SOTTO_NOT_FOUND || so_now() > g->until) problem = SOTTO_SIGN_IN; // the code has expired
    if (problem != SOTTO_OK && (first || problem != SOTTO_NO_CONNECTION)) { so_sign_in_end(g, problem); return; }
    (void)a;
    if (c.token.size) {
        if (!so_set(&g->login.token, c.token)) { so_sign_in_end(g, SOTTO_NO_MEMORY); return; }
        make_headers(&g->login, g->headers);
        sign_in_ask(g, PLEX_TV, "/user", "", &(so_op){ .owner = g, .end = on_account }, "GET");
        return;
    }
    so_sign_in_wait(g, 2000, look_for_code);
    char typed[33];
    snprintf(typed, sizeof typed, "%.*s", (int)c.code.size, c.code.size ? c.code.at : "");
    snprintf(link, sizeof link, "https://plex.tv/link/?pin=%s", typed);
    if (first && g->code) g->code(g->user_data, typed, link);
}
static void look_for_code(void *user) { so_sign_in *g = user; sign_in_ask(g, PLEX_TV, "/pins/", g->secret, &(so_op){ .owner = g, .end = on_code }, "GET"); }

void so_plex_start(so_sign_in *g) {
    g->probe = "/identity";
    g->is_server = is_server;
    g->found = found;
    g->until = so_now() + 890000; // a code lives for 15 minutes
    make_headers(&g->login, g->headers);
    sign_in_ask(g, PLEX_TV, "/pins", "", &(so_op){ .owner = g, .end = on_code, .once = true }, "POST");
}
