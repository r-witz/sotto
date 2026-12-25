// The Subsonic protocol 1.16.1 with the additions of OpenSubsonic. Developed against Navidrome 0.66.
// The token of the login is "tTOKEN:SALT" or "kKEY". TOKEN is the md5 of password and salt, as the password itself is
// not kept. KEY is an API key.
#include "server_own.h"

#define CALL "&v=1.16.1&c=" SO_CLIENT "&f=json"

static void add_auth(so_line *l, const so_login *g) {
    const char *salt = strchr(g->token, ':');
    if (*g->token == 'k') { so_line_add(l, "apiKey="); so_line_url(l, so_str_of(g->token + 1)); }
    else {
        so_line_add(l, "u="); so_line_url(l, so_str_of(g->user));
        so_line_add(l, "&t="); so_line_url(l, (so_str){ g->token + 1, salt ? (u32)(salt - g->token - 1) : 0 });
        so_line_add(l, "&s="); so_line_url(l, so_str_of(salt ? salt + 1 : ""));
    }
    so_line_add(l, CALL);
}

static char *address(const so_login *g, const char *call) {
    so_line l = { 0 };
    so_line_add(&l, g->address);
    so_line_add(&l, "/rest/");
    so_line_add(&l, call);
    so_line_add(&l, ".view");
    return so_line_take(&l);
}

// Makes a call with its parameters in a form, so that the token does not appear in addresses. Takes over the text in
// more.
static bool call(so_ops *all, const so_login *g, const char *name, so_line *more, const so_op *how) {
    so_line l = { 0 };
    add_auth(&l, g);
    char *rest = so_line_take(more);
    so_line_add(&l, rest);
    bool good = rest;
    so_free(rest);
    char *body = so_line_take(&l);
    if (!body || !good) { so_forget_text(body); return false; }
    return so_op_go(all, how, "POST", address(g, name), body, "application/x-www-form-urlencoded");
}

static void add_text(so_line *l, const char *name, const char *value) {
    so_line_add(l, "&");
    so_line_add(l, name);
    so_line_add(l, "=");
    so_line_url(l, so_str_of(value));
}
static void add_number(so_line *l, const char *name, i64 value) { so_line_add(l, "&"); so_line_add(l, name); so_line_add(l, "="); so_line_int(l, value); }

// Opens the envelope around every answer and calls inside for each name in it. Returns the problem that the answer
// reports.
static i32 envelope(so_json *j, void (*inside)(void *to, so_str key, so_json *j), void *to) {
    so_str key, status = SO_STR("");
    char room[16];
    i64 code = 0;
    bool found = false;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (!so_str_same(key, SO_STR("subsonic-response"))) { so_json_skip(j); continue; }
        found = true;
        if (so_json_object(j)) while (so_json_key(j, &key)) {
            if (so_str_same(key, SO_STR("status"))) status = so_json_string(j, room, sizeof room);
            else if (so_str_same(key, SO_STR("error"))) {
                if (so_json_object(j)) while (so_json_key(j, &key)) { if (so_str_same(key, SO_STR("code"))) code = so_json_int(j); else so_json_skip(j); }
            }
            else if (inside) inside(to, key, j);
            else so_json_skip(j);
        }
    }
    if (found && so_str_same(status, SO_STR("ok"))) return SOTTO_OK;
    switch (found ? code : 0) {
    case 40: case 44: return SOTTO_SIGN_IN;
    case 41: case 42: case 43: return SOTTO_NOT_SUPPORTED; // the server does not support this way of signing in
    case 50: return SOTTO_NOT_ALLOWED;
    case 70: return SOTTO_NOT_FOUND;
    default: return SOTTO_SERVER;
    }
}

// ---- Entries ----
static void into_genres(void *to, so_json *j, so_room *room) { ((so_item *)to)->t.genre = so_read_names(j, room, SO_STR("name")); }
static void into_artists(void *to, so_json *j, so_room *room) { ((so_item *)to)->t.artists = so_read_names(j, room, SO_STR("name")); }
static void into_labels(void *to, so_json *j, so_room *room) { ((so_item *)to)->t.label = so_first_of(so_read_names(j, room, SO_STR("name"))); }
static void into_gain(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = {
        { SO_STR("trackGain"), SO_FLOAT, offsetof(so_track_in, track_gain), NULL }, { SO_STR("trackPeak"), SO_FLOAT, offsetof(so_track_in, track_peak), NULL },
        { SO_STR("albumGain"), SO_FLOAT, offsetof(so_track_in, album_gain), NULL }, { SO_STR("albumPeak"), SO_FLOAT, offsetof(so_track_in, album_peak), NULL },
    };
    so_read(j, fields, SO_LEN(fields), &((so_item *)to)->t, room);
}

#define T(name, how, field) { SO_STR(name), how, offsetof(so_item, field), NULL }
static so_item read_song(so_json *j, so_room *room) {
    typedef struct song { so_item i; so_str suffix, type; } song;
    static const so_field fields[] = {
        T("id", SO_TEXT, t.key), T("title", SO_TEXT, t.title), T("album", SO_TEXT, t.album), T("albumId", SO_TEXT, t.album_key), T("artist", SO_TEXT, t.artist),
        T("artistId", SO_TEXT, t.artist_key), T("displayAlbumArtist", SO_TEXT, t.album_artist), T("track", SO_INT, t.number), T("discNumber", SO_INT, t.disc),
        T("year", SO_INT, t.year), T("duration", SO_SECONDS, t.length_ms), T("bitRate", SO_INT, t.format.kbps), T("samplingRate", SO_INT, t.format.rate),
        T("bitDepth", SO_INT, t.format.bits), T("channelCount", SO_INT, t.format.channels), T("size", SO_LONG, t.size), T("created", SO_DATE, t.added),
        T("starred", SO_THERE, t.liked), T("playCount", SO_INT, t.plays), T("played", SO_DATE, t.last_played), T("coverArt", SO_TEXT, t.cover),
        T("sortName", SO_TEXT, t.sort_title), T("musicBrainzId", SO_TEXT, t.mb_track),
        { SO_STR("genres"), SO_INTO, 0, into_genres }, { SO_STR("artists"), SO_INTO, 0, into_artists }, { SO_STR("replayGain"), SO_INTO, 0, into_gain },
        { SO_STR("suffix"), SO_TEXT, offsetof(song, suffix), NULL }, { SO_STR("contentType"), SO_TEXT, offsetof(song, type), NULL },
    };
    song s = { .i = so_item_new() };
    s.i.t.liked = s.i.t.plays = 0; // the server leaves them out when they are 0
    so_read(j, fields, SO_LEN(fields), &s, room);
    so_codec(&s.i.t.format, so_str_same(s.type, SO_STR("audio/ogg; codecs=opus")) ? SO_STR("opus") : s.suffix);
    s.i.t.lyrics_elsewhere = true; // the server does not say whether there are lyrics: we ask when they are wanted
    return s.i;
}

static so_item read_album(so_json *j, so_room *room) {
    static const so_field fields[] = {
        T("id", SO_TEXT, t.key), T("coverArt", SO_TEXT, t.cover), T("created", SO_DATE, t.added), T("starred", SO_THERE, t.liked),
        T("sortName", SO_TEXT, t.sort_album), T("musicBrainzId", SO_TEXT, t.mb_album), T("isCompilation", SO_YES, fixed),
        { SO_STR("genres"), SO_INTO, 0, into_genres }, { SO_STR("recordLabels"), SO_INTO, 0, into_labels },
    };
    so_item i = so_item_new();
    i.t.liked = 0;
    so_read(j, fields, SO_LEN(fields), &i, room);
    i.t.compilation = i.fixed;
    return i;
}
#define ROOM(v) (&(so_room){ (v)->room, sizeof (v)->room })

// ---- Sync ----
static void on_album(so_op *op, so_str array, so_json *j) {
    so_item i = read_album(j, ROOM((so_server *)op->owner));
    (void)array;
    so_sync_album(op->owner, &i);
}
static void on_song(so_op *op, so_str array, so_json *j) { so_item i = read_song(j, ROOM((so_server *)op->owner)); (void)array; so_sync_track(op, &i); }

static void inside_scan(void *to, so_str key, so_json *j) {
    so_server *v = to;
    if (!so_str_same(key, SO_STR("scanStatus"))) { so_json_skip(j); return; }
    typedef struct scan { so_str last; u32 count, folders; i32 scanning; } scan;
    static const so_field fields[] = { { SO_STR("lastScan"), SO_TEXT, offsetof(scan, last), NULL }, { SO_STR("count"), SO_INT, offsetof(scan, count), NULL },
        { SO_STR("folderCount"), SO_INT, offsetof(scan, folders), NULL }, { SO_STR("scanning"), SO_YES, offsetof(scan, scanning), NULL } };
    scan s = { 0 };
    so_read(j, fields, SO_LEN(fields), &s, ROOM(v));
    so_line l = { 0 };
    so_line_str(&l, s.last);
    so_line_add(&l, s.scanning ? "+" : "|"); // during a scan the numbers count up from 0
    so_line_int(&l, s.count);
    so_line_add(&l, "|");
    so_line_int(&l, s.folders);
    v->sync.scanning = s.scanning;
    if (!l.bad) so_sync_library(v, (so_str){ l.at, l.size }, s.scanning ? 0 : s.count);
    so_free(so_line_take(&l));
}
static void on_scan(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK) problem = envelope(rest, inside_scan, op->owner);
    so_sync_ended(op, problem, 0);
}

static void on_starred(so_op *op, so_str array, so_json *j) {
    so_server *v = op->owner;
    so_item i = read_album(j, ROOM(v)); // only the id is used
    so_keys_add(&v->sync.liked[so_str_same(array, SO_STR("album"))], i.t.key);
}
static void on_list(so_op *op, so_str array, so_json *j) {
    static const so_field fields[] = { T("id", SO_TEXT, t.key), T("name", SO_TEXT, t.title), T("changed", SO_TEXT, changed), T("songCount", SO_INT, count),
        T("readonly", SO_YES, fixed) };
    so_item i = so_item_new();
    (void)array;
    so_read(j, fields, SO_LEN(fields), &i, ROOM((so_server *)op->owner));
    so_sync_playlist(op, &i);
}
static void on_page(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK) problem = envelope(rest, NULL, NULL);
    so_sync_ended(op, problem, 0);
}

static bool lists(so_server *v, so_ops *all) {
    so_line none = { 0 };
    return call(all, &v->login, "getPlaylists", &none, &(so_op){ .owner = v, .names = "playlist\0", .row = on_list, .end = on_page });
}
static bool check(so_server *v) {
    so_line none = { 0 };
    v->sync.open = 3;
    return call(&v->sync_ops, &v->login, "getScanStatus", &none, &(so_op){ .owner = v, .end = on_scan }) &&
        lists(v, &v->sync_ops) &&
        call(&v->sync_ops, &v->login, "getStarred2", &none, &(so_op){ .owner = v, .names = "song\0album\0", .row = on_starred, .end = on_page });
}

static void on_entry(so_op *op, so_str array, so_json *j) {
    so_item i = read_song(j, ROOM((so_server *)op->owner));
    (void)array;
    if (i.t.key.size) so_keys_add(&op->keys, i.t.key);
}
static void on_playlist(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK) problem = envelope(rest, NULL, NULL);
    if (problem == SOTTO_OK) so_sync_entries(op->owner, op->from, &op->keys);
    so_sync_ended(op, problem, 0);
}

static bool page(so_server *v, so_step step, u32 from, u32 count) {
    so_line q = { 0 };
    so_op how = { .owner = v, .step = step, .from = from, .count = count, .end = on_page };
    if (step == SO_STEP_ALBUMS) {
        add_text(&q, "type", "alphabeticalByName"); add_number(&q, "size", count); add_number(&q, "offset", from);
        how.names = "album\0"; how.row = on_album;
        return call(&v->sync_ops, &v->login, "getAlbumList2", &q, &how);
    }
    how.names = "song\0"; how.row = on_song;
    if (step == SO_STEP_ONE_BY_ONE) { add_text(&q, "id", v->sync.albums[from].key); return call(&v->sync_ops, &v->login, "getAlbum", &q, &how); }
    if (step == SO_STEP_TRACKS) {
        add_text(&q, "query", ""); add_number(&q, "artistCount", 0); add_number(&q, "albumCount", 0); add_number(&q, "songCount", count);
            add_number(&q, "songOffset", from);
        return call(&v->sync_ops, &v->login, "search3", &q, &how);
    }
    add_text(&q, "id", v->sync.playlists.at[from].key);
    how.names = "entry\0"; how.row = on_entry; how.end = on_playlist;
    return call(&v->sync_ops, &v->login, "getPlaylist", &q, &how);
}

// ---- Lyrics ----
typedef struct words { so_server *v; so_line best; bool best_timed; } words;
static void one_lyrics(words *w, so_json *j) {
    so_str key, kind = SO_STR("");
    so_line l = { 0 };
    bool timed = false;
    i64 offset = 0;
    char room[32];
    so_json look = *j; // the offset may come after the lines
    if (so_json_object(&look)) while (so_json_key(&look, &key)) {
        if (so_str_same(key, SO_STR("offset"))) offset = so_json_int(&look); else so_json_skip(&look);
    }
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("kind"))) kind = so_json_string(j, room, sizeof room);
        else if (so_str_same(key, SO_STR("line")) && so_json_array(j)) while (so_json_item(j)) {
            i64 start = -1;
            so_str text = SO_STR("");
            if (so_json_object(j)) while (so_json_key(j, &key)) {
                if (so_str_same(key, SO_STR("start"))) { start = so_json_int(j) - offset; start = SO_MAX(start, 0); timed = true; }
                else if (so_str_same(key, SO_STR("value"))) text = so_json_string(j, w->v->room, sizeof w->v->room);
                else so_json_skip(j);
            }
            so_lrc_line(&l, start, text);
        } else so_json_skip(j);
    }
    bool wanted = (!kind.size || so_str_same(kind, SO_STR("main"))) && l.size && (!w->best.size || (timed && !w->best_timed));
    so_line *lose = wanted ? &w->best : &l;
    so_free(so_line_take(lose));
    if (wanted) { w->best = l; w->best_timed = timed; }
}
static void inside_lyrics(void *to, so_str key, so_json *j) {
    if (!so_str_same(key, SO_STR("lyricsList"))) { so_json_skip(j); return; }
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("structuredLyrics")) && so_json_array(j)) while (so_json_item(j)) one_lyrics(to, j);
        else so_json_skip(j);
    }
}
static void on_lyrics(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    words w = { .v = op->owner };
    if (problem == SOTTO_OK) problem = envelope(rest, inside_lyrics, &w);
    void *ask = op->arg;
    op->arg = NULL;
    u32 size = w.best.size;
    char *text = so_line_take(&w.best);
    so_lyrics_got(ask, problem, (so_str){ text ? text : "", text ? size : 0 });
    so_free(text);
}
static bool lyrics(so_server *v, const char *track, void *ask) {
    so_line q = { 0 };
    add_text(&q, "id", track);
    return call(&v->ops, &v->login, "getLyricsBySongId", &q, &(so_op){ .owner = v, .arg = ask, .end = on_lyrics });
}

// ---- What is sent ----
static void on_sent(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK) problem = envelope(rest, NULL, NULL);
    so_sent(op->owner, problem, SO_STR(""));
}

static bool like(so_server *v, const so_todo *t) {
    so_line q = { 0 };
    u32 n = 0;
    for (const so_todo *o = t; o && n < v->most && o->what == SO_DO_LIKE && o->on == t->on; o = o->next, n++)
        add_text(&q, o->kind == SOTTO_ALBUM ? "albumId" : o->kind == SOTTO_ARTIST ? "artistId" : "id", o->key);
    v->batch = n;
    return call(&v->ops, &v->login, t->on ? "star" : "unstar", &q, &(so_op){ .owner = v, .end = on_sent });
}
static bool played(so_server *v, const so_todo *t) {
    so_line q = { 0 };
    u32 n = 0;
    for (const so_todo *o = t; o && n < v->most && o->what == SO_DO_PLAYED; o = o->next, n++) {
        add_text(&q, "id", o->key);
        add_number(&q, "time", o->when * 1000);
    }
    add_text(&q, "submission", "true");
    v->batch = n;
    return call(&v->ops, &v->login, "scrobble", &q, &(so_op){ .owner = v, .end = on_sent, .once = true });
}

static void on_read(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    so_server *v = op->owner;
    if (problem == SOTTO_OK) problem = envelope(rest, NULL, NULL);
    v->now_tracks = op->keys;
    op->keys = (so_keys){ 0 };
    so_playlist_got(v, problem);
}
static bool playlist_read(so_server *v, const char *key) {
    so_line q = { 0 };
    add_text(&q, "id", key);
    return call(&v->ops, &v->login, "getPlaylist", &q, &(so_op){ .owner = v, .names = "entry\0", .row = on_entry, .end = on_read });
}

static void on_ignored(so_op *op, so_str array, so_json *j) { (void)op; (void)array; (void)j; }
static void inside_made(void *to, so_str key, so_json *j) {
    static const so_field fields[] = { T("id", SO_TEXT, t.key) };
    if (so_str_same(key, SO_STR("playlist"))) so_read(j, fields, 1, to, &(so_room){ 0 });
    else so_json_skip(j);
}
static bool set_title(so_server *v, const char *key, const char *title) {
    so_line q = { 0 };
    add_text(&q, "playlistId", key);
    add_text(&q, "name", title);
    return call(&v->ops, &v->login, "updatePlaylist", &q, &(so_op){ .owner = v, .end = on_sent });
}
static void on_written(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    so_server *v = op->owner;
    so_item i = so_item_new();
    if (problem == SOTTO_OK) problem = envelope(rest, inside_made, &i);
    const so_todo *t = v->todo;
    bool made = *t->key == '+';
    if (made && problem == SOTTO_OK && !i.t.key.size) problem = SOTTO_SERVER;
    if (problem != SOTTO_OK || made || !t->title) so_sent(v, problem, made ? i.t.key : SO_STR(""));
    else if (!set_title(v, t->key, t->title)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}
static bool playlist_write(so_server *v, const char *key, const char *title, const so_keys *tracks, const so_keys *was) {
    if (key && !tracks) return set_title(v, key, title);
    so_line q = { 0 };
    if (key && !tracks->count) { // createPlaylist without tracks changes nothing
        add_text(&q, "playlistId", key);
        if (title) add_text(&q, "name", title);
        for (u32 i = 0; i < was->count; i++) add_number(&q, "songIndexToRemove", i);
        return call(&v->ops, &v->login, "updatePlaylist", &q, &(so_op){ .owner = v, .end = on_sent, .fresh = true });
    }
    if (key) add_text(&q, "playlistId", key); else add_text(&q, "name", title);
    for (u32 i = 0; i < tracks->count; i++) add_text(&q, "songId", tracks->at[i]);
    return call(
        &v->ops, &v->login, "createPlaylist", &q, &(so_op){ .owner = v, .names = "entry\0", .row = on_ignored, .end = on_written, .once = !key, .fresh = key });
}
static bool playlist_gone(so_server *v, const char *key) {
    so_line q = { 0 };
    add_text(&q, "id", key);
    return call(&v->ops, &v->login, "deletePlaylist", &q, &(so_op){ .owner = v, .end = on_sent });
}

// ---- Addresses ----
static char *with_auth(so_server *v, const char *call_name, so_line *more) {
    so_line l = { 0 };
    so_line_add(&l, v->login.address);
    so_line_add(&l, "/rest/");
    so_line_add(&l, call_name);
    so_line_add(&l, ".view?");
    add_auth(&l, &v->login);
    char *rest = so_line_take(more), *url;
    so_line_add(&l, rest);
    url = so_line_take(&l);
    if (!rest) { so_forget_text(url); url = NULL; }
    so_free(rest);
    return url;
}
static char *track_url(so_server *v, const char *track, u32 kbps) {
    so_line q = { 0 };
    add_text(&q, "id", track);
    if (kbps) add_number(&q, "maxBitRate", kbps); else add_text(&q, "format", "raw");
    return with_auth(v, "stream", &q);
}
static char *cover_url(so_server *v, const char *cover, u32 side) {
    so_line q = { 0 };
    add_text(&q, "id", cover);
    if (side) add_number(&q, "size", side);
    return with_auth(v, "getCoverArt", &q);
}
static bool open(so_server *v) { v->headers[0] = NULL; return true; }

const so_protocol so_subsonic = {
    .open = open,
    .check = check,
    .lists = lists,
    .by_album = true,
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

// ---- Sign-in ----
typedef struct who { so_sign_in *g; so_str user, type; } who;
static void inside_who(void *to, so_str key, so_json *j) {
    who *w = to;
    if (so_str_same(key, SO_STR("type"))) w->type = so_json_string(j, NULL, 0);
    else if (so_str_same(key, SO_STR("tokenInfo")) && so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("username"))) w->user = so_json_string(j, NULL, 0);
        else so_json_skip(j);
    }
    else so_json_skip(j);
}
static void on_signed_in(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    so_sign_in *g = op->owner;
    who w = { g, SO_STR(""), SO_STR("") };
    if (problem == SOTTO_OK) problem = envelope(rest, inside_who, &w);
    if (problem == SOTTO_OK && (!so_set(&g->login.name, w.type) || (w.user.size && !so_set(&g->login.user, w.user)))) problem = SOTTO_NO_MEMORY;
    // "navidrome" becomes "Navidrome".
    if (problem == SOTTO_OK && *g->login.name >= 'a' && *g->login.name <= 'z') *g->login.name = (char)(*g->login.name - 32);
    so_sign_in_end(g, problem);
}
static void found(so_sign_in *g) {
    so_line l = { 0 }, none = { 0 };
    bool key = !*g->user;
    if (key) { so_line_add(&l, "k"); so_line_add(&l, g->password); }
    else {
        u8 chance[12];
        char salt[25], hex[33];
        so_random(chance, sizeof chance);
        for (u32 i = 0; i < 24; i++) salt[i] = "0123456789abcdef"[chance[i / 2] >> (i & 1) * 4 & 15];
        salt[24] = 0;
        so_line text = { 0 };
        so_line_add(&text, g->password);
        so_line_add(&text, salt);
        if (!text.bad) so_md5(text.at, text.size, hex);
        bool good = !text.bad;
        so_forget(text.at, text.size);
        if (!good) { so_sign_in_end(g, SOTTO_NO_MEMORY); return; }
        so_line_add(&l, "t"); so_line_add(&l, hex); so_line_add(&l, ":"); so_line_add(&l, salt);
    }
    so_sign_in_wipe(g);
    char *token = so_line_take(&l);
    so_forget_text(g->login.token);
    g->login.token = token;
    if (!token || !so_set(&g->login.user, so_str_of(g->user)) ||
        !call(&g->ops, &g->login, key ? "tokenInfo" : "ping", &none, &(so_op){ .owner = g, .end = on_signed_in })) so_sign_in_end(g, SOTTO_NO_MEMORY);
}
static bool is_server(so_sign_in *g, so_json *j, const so_answer *a) {
    so_str key;
    bool yes = false;
    (void)g; (void)a;
    if (so_json_object(j)) while (so_json_key(j, &key)) { yes |= so_str_same(key, SO_STR("subsonic-response")); so_json_skip(j); }
    return yes;
}
void so_subsonic_start(so_sign_in *g) {
    // This call needs no sign-in. A server that does not know it answers with an error in the same envelope.
    g->probe = "/rest/getOpenSubsonicExtensions.view?v=1.16.1&c=" SO_CLIENT "&f=json";
    g->is_server = is_server;
    g->found = found;
    so_sign_in_look(g);
}
