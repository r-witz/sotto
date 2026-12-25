// The Jellyfin protocol, for version 10.9 and later; developed against 12.4. Changing the tracks of a playlist needs
// 10.10.
#include "server_own.h"
#include <stdio.h>

// ---- Requests ----
static bool make_headers(const so_login *g, const char **headers, char **held) {
    so_line l = { 0 };
    const char *const part[][2] = { { "MediaBrowser Client=\"", SO_CLIENT }, { "\", Version=\"", SO_CLIENT_VERSION }, { "\", Device=\"", g->device },
        { "\", DeviceId=\"", g->device_id }, { "\", Token=\"", g->token } };
    for (u32 i = 0; i < SO_LEN(part) - !*g->token; i++) { so_line_add(&l, part[i][0]); so_line_url(&l, so_str_of(part[i][1])); }
    so_line_add(&l, "\"");
    char *text = so_line_take(&l);
    if (!text) return false;
    so_forget_text(*held);
    *held = text;
    headers[0] = "Authorization";
    headers[1] = text;
    headers[2] = NULL;
    return true;
}
static bool open(so_server *v) { return make_headers(&v->login, v->headers, v->held); }

// The path comes in three parts, as most have an id in the middle. more: "" or "?a=b". body: JSON or NULL; it is freed.
static bool ask(so_ops *all, const so_login *g, const so_op *how, const char *method, const char *path, const char *id, const char *more, char *body) {
    so_line l = { 0 };
    so_line_add(&l, g->address);
    so_line_add(&l, path);
    so_line_url(&l, so_str_of(id));
    so_line_add(&l, more);
    return so_op_go(all, how, method, so_line_take(&l), body, body ? "application/json" : NULL);
}

static bool items_in(so_server *v, so_ops *all, const char *type, const char *more, const so_op *how) {
    so_line l = { 0 };
    so_line_add(&l, "&Recursive=true&IncludeItemTypes=");
    so_line_add(&l, type);
    so_line_add(&l, more);
    char *rest = so_line_take(&l);
    bool good = rest && ask(all, &v->login, how, "GET", "/Items?userId=", v->login.user_id, rest, NULL);
    so_free(rest);
    return good;
}
static bool items(so_server *v, const char *type, const char *more, const so_op *how) { return items_in(v, &v->sync_ops, type, more, how); }

// ---- Entries ----
#define ROOM(v) (&(so_room){ (v)->room, sizeof (v)->room })
#define ITEM(name, how, field) { SO_STR(name), how, offsetof(so_item, field), NULL }
static void into_names(void *to, so_json *j, so_room *room) { *(so_str *)to = so_read_names(j, room, SO_STR("Name")); }
static void into_first(void *to, so_json *j, so_room *room) { *(so_str *)to = so_first_of(so_read_names(j, room, SO_STR("Name"))); }
static void into_first_id(void *to, so_json *j, so_room *room) { *(so_str *)to = so_first_of(so_read_names(j, room, SO_STR("Id"))); }
static void into_image(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = { { SO_STR("Primary"), SO_TEXT, 0, NULL } };
    so_read(j, fields, 1, to, room);
}
static void into_user(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = { ITEM("IsFavorite", SO_YES, t.liked), ITEM("PlayCount", SO_INT, t.plays),
        ITEM("LastPlayedDate", SO_DATE, t.last_played) };
    so_read(j, fields, SO_LEN(fields), to, room);
}
static void into_ids(void *to, so_json *j, so_room *room) {
    static const so_field fields[] = { ITEM("MusicBrainzRecording", SO_TEXT, t.mb_track), ITEM("MusicBrainzAlbum", SO_TEXT, t.mb_album),
        ITEM("MusicBrainzAlbumArtist", SO_TEXT, t.mb_album_artist) };
    so_read(j, fields, SO_LEN(fields), to, room);
}
static void into_streams(void *to, so_json *j, so_room *room) {
    typedef struct sound { so_str type, codec; u32 rate, bits, channels, bps; } sound;
    static const so_field fields[] = {
        { SO_STR("Type"), SO_TEXT, offsetof(sound, type), NULL }, { SO_STR("Codec"), SO_TEXT, offsetof(sound, codec), NULL },
        { SO_STR("SampleRate"), SO_INT, offsetof(sound, rate), NULL }, { SO_STR("BitDepth"), SO_INT, offsetof(sound, bits), NULL },
        { SO_STR("Channels"), SO_INT, offsetof(sound, channels), NULL }, { SO_STR("BitRate"), SO_INT, offsetof(sound, bps), NULL },
    };
    sotto_format *f = &((so_item *)to)->t.format;
    if (so_json_array(j)) while (so_json_item(j)) {
        sound s = { 0 };
        so_read(j, fields, SO_LEN(fields), &s, room);
        if (!so_str_same(s.type, SO_STR("Audio")) || f->codec) continue;
        *f = (sotto_format){ .rate = s.rate, .bits = s.bits, .channels = s.channels, .kbps = s.bps / 1000 };
        so_codec(f, s.codec);
        if (f->codec == SOTTO_CODEC_DSD && f->bits == 8 && f->rate < 1 << 28) { f->rate *= 8; f->bits = 1; } // Jellyfin counts DSD in bytes
    }
}

static so_str cover_key(so_room *room, so_str id, so_str tag) { // the tag changes with the picture
    if (!id.size || !tag.size || room->left < (size_t)id.size + tag.size + 1) return SO_STR("");
    char *at = room->at;
    memcpy(at, id.at, id.size);
    at[id.size] = '_';
    memcpy(at + id.size + 1, tag.at, tag.size);
    room->at += id.size + 1 + tag.size;
    room->left -= id.size + 1 + tag.size;
    return (so_str){ at, id.size + 1 + tag.size };
}

static so_item read_item(so_json *j, so_room *room) {
    static const so_field fields[] = {
        ITEM("Id", SO_TEXT, t.key), ITEM("Name", SO_TEXT, t.title), ITEM("DateCreated", SO_DATE, t.added), ITEM("ProductionYear", SO_INT, t.year),
        ITEM("RunTimeTicks", SO_TICKS, t.length_ms), ITEM("IndexNumber", SO_INT, t.number), ITEM("ParentIndexNumber", SO_INT, t.disc),
        ITEM("Album", SO_TEXT, t.album), ITEM("AlbumId", SO_TEXT, t.album_key), ITEM("AlbumArtist", SO_TEXT, t.album_artist),
        ITEM("AlbumPrimaryImageTag", SO_TEXT, image), ITEM("NormalizationGain", SO_FLOAT, t.track_gain), ITEM("HasLyrics", SO_YES, fixed),
        ITEM("Etag", SO_TEXT, changed), ITEM("ChildCount", SO_INT, count), ITEM("Type", SO_TEXT, entry), ITEM("CanDelete", SO_YES, mine),
        ITEM("SortName", SO_TEXT, t.sort_album), { SO_STR("Genres"), SO_INTO, offsetof(so_item, t.genre), into_names },
        { SO_STR("Artists"), SO_INTO, offsetof(so_item, t.artists), into_names },
        { SO_STR("ArtistItems"), SO_INTO, offsetof(so_item, t.artist_key), into_first_id },
        { SO_STR("Studios"), SO_INTO, offsetof(so_item, t.label), into_first }, { SO_STR("ImageTags"), SO_INTO, offsetof(so_item, part), into_image },
        { SO_STR("UserData"), SO_INTO, 0, into_user }, { SO_STR("ProviderIds"), SO_INTO, 0, into_ids }, { SO_STR("MediaStreams"), SO_INTO, 0, into_streams },
    };
    so_item i = so_item_new();
    so_read(j, fields, SO_LEN(fields), &i, room);
    i.t.cover = i.image.size ? cover_key(room, i.t.album_key, i.image) : cover_key(room, i.t.key, i.part);
    return i;
}

// ---- Sync ----
static void on_track(so_op *op, so_str array, so_json *j) {
    so_room *room = ROOM((so_server *)op->owner);
    so_item i = read_item(j, room);
    (void)array;
    i.t.lyrics_elsewhere = i.fixed;
    i.t.sort_album = SO_STR("");
    char *at = room->at; // joins the artists as "A, B"
    for (u32 k = 0; k < i.t.artists.size && room->left > 2; k++) {
        bool cut = i.t.artists.at[k] == '\x1f';
        if (cut) { *room->at++ = ','; room->left--; }
        *room->at++ = cut ? ' ' : i.t.artists.at[k];
        room->left--;
    }
    i.t.artist = (so_str){ at, (u32)(room->at - at) };
    so_sync_track(op, &i);
}
static void on_album(so_op *op, so_str array, so_json *j) { so_item i = read_item(j, ROOM((so_server *)op->owner)); (void)array; so_sync_album(op->owner, &i); }
static void on_liked(so_op *op, so_str array, so_json *j) {
    so_server *v = op->owner;
    so_item i = read_item(j, ROOM(v));
    (void)array;
    if (i.t.key.size) so_keys_add(&v->sync.liked[so_str_same(i.entry, SO_STR("MusicAlbum"))], i.t.key);
}
static void on_list(so_op *op, so_str array, so_json *j) {
    so_item i = read_item(j, ROOM((so_server *)op->owner));
    (void)array;
    i.fixed = !i.mine;
    so_sync_playlist(op, &i);
}

// Every list has "Items" and "TotalRecordCount". Returns the total, or UINT32_MAX when this is not a list.
static u32 total_of(so_json *j) {
    so_str key;
    u32 total = UINT32_MAX;
    bool list = false;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("TotalRecordCount"))) { i64 n = so_json_int(j); total = (u32)SO_MIN(SO_MAX(n, 0), SO_MOST_ROWS); }
        else { list |= so_str_same(key, SO_STR("Items")); so_json_skip(j); }
    }
    return list ? total : UINT32_MAX;
}
static void on_page(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    u32 total = problem == SOTTO_OK ? total_of(rest) : 0;
    if (total == UINT32_MAX) { problem = SOTTO_SERVER; total = 0; }
    so_sync_ended(op, problem, total);
}

static void write_date(char out[48], i64 t) { // 2026-12-24T08:47:09Z
    // Counts days from 1 March of the year 0, so that the leap day comes last.
    i64 z = t / 86400 + 719468, s = t % 86400, era = z / 146097, d = z - era * 146097, y = (d - d / 1460 + d / 36524 - d / 146096) / 365;
    i64 of_year = d - (365 * y + y / 4 - y / 100), m = (5 * of_year + 2) / 153;
    snprintf(out, 48, "%04d-%02d-%02dT%02d:%02d:%02dZ", (int)(y + era * 400 + (m >= 10)), (int)(m < 10 ? m + 3 : m - 9), (int)(of_year - (153 * m + 2) / 5 + 1),
        (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
}
// Sets the text that identifies the state of the library: "2026-12-24T08:47:09Z|300", the time of the server and the
// number of tracks. It stays the same as long as nothing was saved on the server since that time.
static void set_library(so_server *v, const char *date, u32 total) { // "Thu, 24 Dec 2026 08:47:09 GMT"
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char name[4] = "?", text[64];
    if (strlen(date) == 29) memcpy(name, date + 8, 3);
    const char *month = strstr(months, name);
    if (month) snprintf(text, 48, "%.4s-%02d-%.2sT%.8sZ", date + 12, (int)(month - months) / 3 + 1, date + 5, date + 17);
    // A browser hides this header. Then our own clock is used, an hour back, as it may be ahead of the server.
    else write_date(text, so_date() - 3600);
    snprintf(text + strlen(text), 16, "|%u", total);
    so_sync_library(v, so_str_of(text), total);
}
static void on_changed(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    u32 changed = problem == SOTTO_OK ? total_of(rest) : UINT32_MAX;
    if (problem == SOTTO_OK && changed == UINT32_MAX) problem = SOTTO_SERVER;
    if (changed) set_library(op->owner, so_header(a->headers, "Date"), op->count);
    else so_sync_library(op->owner, so_str_of(so_sync_known(op->owner)), op->count);
    so_sync_ended(op, problem, 0);
}
static void on_total(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    const char *known = so_sync_known(v), *count = strchr(known, '|');
    u32 total = problem == SOTTO_OK ? total_of(rest) : UINT32_MAX;
    if (problem == SOTTO_OK && total == UINT32_MAX) problem = SOTTO_SERVER;
    char text[16], more[80];
    snprintf(text, sizeof text, "%u", total);
    if (problem != SOTTO_OK || !count || strcmp(count + 1, text) || count - known != 20) {
        set_library(v, so_header(a->headers, "Date"), total);
        so_sync_ended(op, problem, 0);
        return;
    }
    snprintf(more, sizeof more, "&Limit=0&minDateLastSaved=%.20s", known);
    if (!items(v, "Audio", more, &(so_op){ .owner = v, .count = total, .end = on_changed })) so_sync_ended(op, SOTTO_NO_MEMORY, 0);
}

static bool lists(so_server *v, so_ops *all) {
    return items_in(v, all, "Playlist", "&mediaTypes=Audio&Fields=Etag,ChildCount,CanDelete&EnableImages=false",
        &(so_op){ .owner = v, .names = "Items\0", .row = on_list, .end = on_page });
}
static bool check(so_server *v) {
    v->sync.open = 3;
    return items(v, "Audio", "&Limit=0", &(so_op){ .owner = v, .end = on_total }) &&
        items(v, "Audio,MusicAlbum", "&isFavorite=true&EnableImages=false&EnableTotalRecordCount=false",
            &(so_op){ .owner = v, .names = "Items\0", .row = on_liked, .end = on_page }) &&
        lists(v, &v->sync_ops);
}

static void on_entry(so_op *op, so_str array, so_json *j) {
    so_item i = read_item(j, ROOM((so_server *)op->owner));
    (void)array;
    // Videos too: the library does not know them, but they must not be lost when the playlist is written.
    if (i.t.key.size) so_keys_add(&op->keys, i.t.key);
}
static void on_playlist(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    (void)a;
    if (problem == SOTTO_OK && total_of(rest) == UINT32_MAX) problem = SOTTO_SERVER;
    if (problem == SOTTO_OK) so_sync_entries(op->owner, op->from, &op->keys);
    so_sync_ended(op, problem, 0);
}
static bool entries(so_server *v, so_ops *all, const char *key, const so_op *how) {
    so_line l = { 0 };
    so_line_add(&l, "/Items?EnableImages=false&EnableUserData=false&userId=");
    so_line_url(&l, so_str_of(v->login.user_id));
    char *more = so_line_take(&l);
    bool good = more && ask(all, &v->login, how, "GET", "/Playlists/", key, more, NULL);
    so_free(more);
    return good;
}

static bool page(so_server *v, so_step step, u32 from, u32 count) {
    so_op how = { .owner = v, .step = step, .from = from, .count = count, .names = "Items\0", .end = on_page };
    if (step == SO_STEP_PLAYLISTS) { how.row = on_entry; how.end = on_playlist; return entries(v, &v->sync_ops, v->sync.playlists.at[from].key, &how); }
    bool albums = step == SO_STEP_ALBUMS;
    so_line l = { 0 };
    so_line_add(&l, albums ? "&SortBy=SortName&Fields=Genres,DateCreated,ProviderIds,SortName,Studios" :
        "&SortBy=Album,ParentIndexNumber,IndexNumber,SortName&Fields=Genres,DateCreated,ProviderIds,MediaStreams");
    so_line_add(&l, "&EnableImageTypes=Primary&ImageTypeLimit=1&StartIndex=");
    so_line_int(&l, from);
    so_line_add(&l, "&Limit=");
    so_line_int(&l, count);
    how.row = albums ? on_album : on_track;
    char *more = so_line_take(&l);
    bool good = more && items(v, albums ? "MusicAlbum" : "Audio", more, &how);
    so_free(more);
    return good;
}

// ---- Lyrics ----
static void on_lyrics(so_op *op, i32 problem, so_json *j, const so_answer *a) { // {"Lyrics": [{"Text": "", "Start": ticks}]}
    so_server *v = op->owner;
    so_line l = { 0 };
    so_str key;
    (void)a;
    if (problem == SOTTO_OK && so_json_object(j)) while (so_json_key(j, &key)) {
        if (!so_str_same(key, SO_STR("Lyrics")) || !so_json_array(j)) { so_json_skip(j); continue; }
        while (so_json_item(j)) {
            i64 start = -1;
            so_str text = SO_STR("");
            if (so_json_object(j)) while (so_json_key(j, &key)) {
                if (so_str_same(key, SO_STR("Text"))) text = so_json_string(j, v->room, sizeof v->room);
                else if (so_str_same(key, SO_STR("Start")) && so_json_peek(j) == SO_JSON_NUMBER) { start = so_json_int(j) / 10000; start = SO_MAX(start, 0); }
                else so_json_skip(j);
            }
            so_lrc_line(&l, start, text);
        }
    }
    void *ask_of = op->arg;
    op->arg = NULL;
    u32 size = l.size;
    char *text = so_line_take(&l);
    so_lyrics_got(ask_of, problem, (so_str){ text ? text : "", text ? size : 0 });
    so_free(text);
}
static bool lyrics(so_server *v, const char *track, void *lyrics_ask) {
    return ask(&v->ops, &v->login, &(so_op){ .owner = v, .arg = lyrics_ask, .end = on_lyrics }, "GET", "/Audio/", track, "/Lyrics", NULL);
}

// Jellyfin answers 204 when there is nothing to send. An empty answer with 200 comes from a proxy that does not know
// where to pass the request.
static i32 answered(i32 problem, const so_answer *a) { return problem == SOTTO_OK && a->status == 200 && !a->size ? SOTTO_SERVER : problem; }
static void on_sent(so_op *op, i32 problem, so_json *rest, const so_answer *a) { (void)rest; so_sent(op->owner, answered(problem, a), SO_STR("")); }

static bool like(so_server *v, const so_todo *t) {
    return ask(&v->ops, &v->login, &(so_op){ .owner = v, .end = on_sent }, t->on ? "POST" : "DELETE", "/UserFavoriteItems/", t->key, "", NULL);
}

static bool tell_play(so_server *v, void (*end)(so_op *op, i32 problem, so_json *rest, const so_answer *a), const char *path, const char *track,
    const char *more) {
    so_line l = { 0 };
    so_line_add(&l, "{\"ItemId\":");
    so_line_json(&l, so_str_of(track));
    so_line_add(&l, more);
    char *body = so_line_take(&l);
    return body && ask(&v->ops, &v->login, &(so_op){ .owner = v, .end = end, .once = true }, "POST", path, "", "", body);
}
static void on_play_told(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)rest;
    problem = answered(problem, a);
    if (problem != SOTTO_OK || !tell_play(v, on_sent, "/Sessions/Playing/Stopped", v->todo->key, ",\"PositionTicks\":36000000000}"))
        so_sent(v, problem ? problem : SOTTO_NO_MEMORY, SO_STR(""));
}
// Jellyfin counts a play when it begins, even if the track is skipped after a second. So nothing is reported at the
// beginning, and a complete play is reported as one that begins and ends at this moment. This also reaches
// its plugins (Last.fm, ListenBrainz). A play that is older than half an hour is only recorded with its date.
static bool played(so_server *v, const so_todo *t) {
    char more[64] = "?datePlayed=";
    if (so_date() - t->when < 1800) return tell_play(v, on_play_told, "/Sessions/Playing", t->key, ",\"PlayMethod\":\"DirectPlay\"}");
    write_date(more + strlen(more), t->when);
    return ask(&v->ops, &v->login, &(so_op){ .owner = v, .end = on_sent, .once = true }, "POST", "/UserPlayedItems/", t->key, more, NULL);
}

static void on_read(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)a;
    if (problem == SOTTO_OK && total_of(rest) == UINT32_MAX) problem = SOTTO_SERVER;
    v->now_tracks = op->keys;
    op->keys = (so_keys){ 0 };
    so_playlist_got(v, problem);
}
static bool playlist_read(so_server *v, const char *key) {
    return entries(v, &v->ops, key, &(so_op){ .owner = v, .names = "Items\0", .row = on_entry, .end = on_read });
}

static void on_written(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    so_server *v = op->owner;
    so_str key, made = SO_STR("");
    (void)a;
    if (problem == SOTTO_OK && so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("Id"))) made = so_json_string(j, v->room, sizeof v->room);
        else so_json_skip(j);
    }
    so_sent(v, problem == SOTTO_OK && !made.size ? SOTTO_SERVER : problem, made);
}
static bool send_list(so_server *v, const char *key, const char *title, const so_keys *tracks, const so_op *how) {
    so_line l = { 0 };
    so_line_add(&l, "{");
    if (title) { so_line_add(&l, "\"Name\":"); so_line_json(&l, so_str_of(title)); }
    if (tracks) {
        so_line_add(&l, title ? ",\"Ids\":[" : "\"Ids\":[");
        for (u32 i = 0; i < tracks->count; i++) { if (i) so_line_add(&l, ","); so_line_json(&l, so_str_of(tracks->at[i])); }
        so_line_add(&l, "]");
    }
    if (!key) { so_line_add(&l, ",\"MediaType\":\"Audio\",\"UserId\":"); so_line_json(&l, so_str_of(v->login.user_id)); }
    so_line_add(&l, "}");
    char *body = so_line_take(&l);
    return body && ask(&v->ops, &v->login, how, "POST", key ? "/Playlists/" : "/Playlists", key ? key : "", "", body);
}

// Jellyfin 12.4 can lose a change of a playlist that comes soon after another one, as it saves an older state in the
// background. So we check a moment later whether the change is still there, and send it again if not. A new title is
// sent twice without checking.
static void look_again(void *user);
static void on_changed_list(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)rest;
    problem = answered(problem, a);
    if (problem != SOTTO_OK || v->steps == 0) so_sent(v, problem, SO_STR(""));
    else if (!(v->later = so_net_later(v->net, 1500, look_again, v))) so_sent(v, SOTTO_OK, SO_STR(""));
}
static bool change_list(so_server *v) {
    const so_todo *t = v->todo;
    v->steps--;
    return send_list(v, t->key, t->title, t->has_tracks ? &v->merged : NULL, &(so_op){ .owner = v, .end = on_changed_list, .fresh = true });
}
static void on_looked(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_server *v = op->owner;
    (void)rest; (void)a;
    // Tracks that are neither in the old list nor in ours: somebody else has changed the playlist just now.
    so_keys added = { 0 }, foreign = { 0 };
    if (problem == SOTTO_OK && (!so_keys_missing(&op->keys, &v->merged, &added) || !so_keys_missing(&added, &v->now_tracks, &foreign)))
        problem = SOTTO_NO_MEMORY;
    bool by_others = foreign.count;
    so_keys_free(&added);
    so_keys_free(&foreign);
    if (problem == SOTTO_OK && by_others) {
        so_keys_free(&v->now_tracks);
        v->now_tracks = op->keys;
        op->keys = (so_keys){ 0 };
        so_playlist_got(v, SOTTO_OK);
        return;
    }
    if (problem != SOTTO_OK || (so_keys_same(&op->keys, &v->merged) && !(v->todo->title && v->steps == 3))) so_sent(v, problem, SO_STR(""));
    else if (!change_list(v)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}
static void look_again(void *user) {
    so_server *v = user;
    v->later = 0;
    if (!v->todo->has_tracks) { if (!change_list(v)) so_sent(v, SOTTO_NO_MEMORY, SO_STR("")); return; }
    if (!entries(v, &v->ops, v->todo->key, &(so_op){ .owner = v, .names = "Items\0", .row = on_entry, .end = on_looked }))
        so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}
static bool playlist_write(so_server *v, const char *key, const char *title, const so_keys *tracks, const so_keys *was) {
    (void)was;
    if (!key) return send_list(v, NULL, title, tracks, &(so_op){ .owner = v, .end = on_written, .once = true });
    v->steps = v->todo->has_tracks ? 4 : 2;
    if (tracks) so_keys_once(&v->merged); // Jellyfin keeps a track only once in a playlist, except in a newly created one
    return change_list(v);
}
static bool playlist_gone(so_server *v, const char *key) {
    return ask(&v->ops, &v->login, &(so_op){ .owner = v, .end = on_sent }, "DELETE", "/Items/", key, "", NULL);
}

// ---- Addresses: the token goes in the headers ----
static char *track_url(so_server *v, const char *track, u32 kbps) {
    so_line l = { 0 };
    so_line_add(&l, v->login.address);
    so_line_add(&l, "/Audio/");
    so_line_url(&l, so_str_of(track));
    if (!kbps) so_line_add(&l, "/stream?static=true");
    else { // a file that is small enough comes unchanged
        so_line_add(&l, "/universal?container=mp3,flac,ogg,opus,m4a&transcodingContainer=ogg&transcodingProtocol=http&audioCodec=opus&maxStreamingBitrate=");
        so_line_int(&l, (i64)kbps * 1000);
        so_line_add(&l, "&userId=");
        so_line_url(&l, so_str_of(v->login.user_id));
        so_line_add(&l, "&deviceId=");
        so_line_url(&l, so_str_of(v->login.device_id));
    }
    return so_line_take(&l);
}
static char *cover_url(so_server *v, const char *cover, u32 side) {
    const char *tag = strchr(cover, '_');
    so_line l = { 0 };
    so_line_add(&l, v->login.address);
    so_line_add(&l, "/Items/");
    so_line_url(&l, tag ? (so_str){ cover, (u32)(tag - cover) } : so_str_of(cover));
    so_line_add(&l, "/Images/Primary?quality=90&tag=");
    so_line_url(&l, so_str_of(tag ? tag + 1 : ""));
    if (side) { so_line_add(&l, "&fillWidth="); so_line_int(&l, side); so_line_add(&l, "&fillHeight="); so_line_int(&l, side); }
    return so_line_take(&l);
}

const so_protocol so_jellyfin = {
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

// ---- Sign-in: with a password, or with a code that is typed into a device that is signed in (Quick Connect) ----
static void on_signed_in(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    so_sign_in *g = op->owner;
    so_str key;
    char text[1024];
    (void)a;
    if (problem == SOTTO_OK && so_json_object(j)) while (so_json_key(j, &key)) {
        bool good = true;
        if (so_str_same(key, SO_STR("AccessToken"))) good = so_set(&g->login.token, so_json_string(j, text, sizeof text));
        else if (so_str_same(key, SO_STR("ServerId"))) good = so_set(&g->login.server, so_json_string(j, text, sizeof text));
        else if (so_str_same(key, SO_STR("User")) && so_json_object(j)) while (so_json_key(j, &key)) {
            if (so_str_same(key, SO_STR("Id"))) good = so_set(&g->login.user_id, so_json_string(j, text, sizeof text)) && good;
            else if (so_str_same(key, SO_STR("Name"))) good = so_set(&g->login.user, so_json_string(j, text, sizeof text)) && good;
            else so_json_skip(j);
        }
        else so_json_skip(j);
        if (!good) problem = SOTTO_NO_MEMORY;
    }
    if (problem == SOTTO_OK && (!*g->login.token || !*g->login.user_id)) problem = SOTTO_SERVER;
    so_sign_in_end(g, problem);
}

static void look_for_code(void *user);
static void on_code_state(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    so_sign_in *g = op->owner;
    so_str key;
    bool yes = false;
    (void)a;
    if (problem == SOTTO_OK && so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("Authenticated"))) yes = so_json_bool(j);
        else so_json_skip(j);
    }
    if (yes) {
        so_line l = { 0 };
        so_line_add(&l, "{\"Secret\":");
        so_line_json(&l, so_str_of(g->secret));
        so_line_add(&l, "}");
        char *body = so_line_take(&l);
        if (!body || !ask(&g->ops, &g->login, &(so_op){ .owner = g, .end = on_signed_in }, "POST", "/Users/AuthenticateWithQuickConnect", "", "",
            body)) so_sign_in_end(g, SOTTO_NO_MEMORY);
    }
    else if ((problem != SOTTO_OK && problem != SOTTO_NO_CONNECTION) || so_now() > g->until) // not found: the code has expired
        so_sign_in_end(g, problem == SOTTO_OK || problem == SOTTO_NOT_FOUND ? SOTTO_SIGN_IN : problem);
    else so_sign_in_wait(g, 2000, look_for_code);
}
static void look_for_code(void *user) {
    so_sign_in *g = user;
    if (!ask(&g->ops, &g->login, &(so_op){ .owner = g, .end = on_code_state }, "GET", "/QuickConnect/Connect?secret=", g->secret, "", NULL))
        so_sign_in_end(g, SOTTO_NO_MEMORY);
}
static void on_code(so_op *op, i32 problem, so_json *j, const so_answer *a) {
    so_sign_in *g = op->owner;
    so_str key;
    char text[1024], code[32] = "";
    (void)a;
    if (problem == SOTTO_OK && so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("Secret"))) { if (!so_set(&g->secret, so_json_string(j, text, sizeof text))) problem = SOTTO_NO_MEMORY; }
        else if (so_str_same(key, SO_STR("Code"))) { so_str c = so_json_string(j, text, sizeof text); snprintf(code, sizeof code, "%.*s", (int)c.size, c.at); }
        else so_json_skip(j);
    }
    if (problem == SOTTO_SIGN_IN) problem = SOTTO_NOT_SUPPORTED; // Quick Connect is switched off on the server
    if (problem == SOTTO_OK && (!g->secret || !*g->secret || !*code)) problem = SOTTO_SERVER;
    if (problem != SOTTO_OK) { so_sign_in_end(g, problem); return; }
    g->until = so_now() + 600000;
    so_sign_in_wait(g, 2000, look_for_code);
    if (g->code) g->code(g->user_data, code, g->login.address);
}

static void found(so_sign_in *g) {
    so_line l = { 0 };
    bool good;
    if (!*g->user) good = ask(&g->ops, &g->login, &(so_op){ .owner = g, .end = on_code }, "POST", "/QuickConnect/Initiate", "", "", NULL);
    else {
        so_line_add(&l, "{\"Username\":");
        so_line_json(&l, so_str_of(g->user));
        so_line_add(&l, ",\"Pw\":");
        so_line_json(&l, so_str_of(g->password));
        so_line_add(&l, "}");
        char *body = so_line_take(&l);
        good = body && ask(&g->ops, &g->login, &(so_op){ .owner = g, .end = on_signed_in }, "POST", "/Users/AuthenticateByName", "", "", body);
    }
    so_sign_in_wipe(g);
    if (!good) so_sign_in_end(g, SOTTO_NO_MEMORY);
}
static bool is_server(so_sign_in *g, so_json *j, const so_answer *a) {
    so_str key;
    char text[256];
    bool yes = false;
    (void)a;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        if (so_str_same(key, SO_STR("ProductName"))) yes = so_str_same(so_json_string(j, text, sizeof text), SO_STR("Jellyfin Server"));
        else if (so_str_same(key, SO_STR("ServerName"))) so_set(&g->login.name, so_json_string(j, text, sizeof text));
        else so_json_skip(j);
    }
    return yes;
}
void so_jellyfin_start(so_sign_in *g) {
    g->probe = "/System/Info/Public";
    g->is_server = is_server;
    g->found = found;
    if (!make_headers(&g->login, g->headers, g->held)) so_sign_in_end(g, SOTTO_NO_MEMORY); else so_sign_in_look(g);
}
