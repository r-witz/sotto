// The functions of sotto.h that ask for or change something. Each one takes the lock, calls a module and sends events
// for what has changed. At the end are the callbacks of the player.
#include "sotto_in.h"
#include "color.h"
#include "search.h"
#include <stdio.h>

SOTTO_API double sotto_now(void) { return so_now(); }

SOTTO_API const char *sotto_problem_text(int32_t problem) {
    static const char *const text[] = { "all is well", "a wrong argument", "out of memory", "the disk is full", "not found", "access denied",
        "damaged, or not a format we know", "no connection", "the server does not accept the sign-in", "the server gave a wrong answer",
        "no output for the sound", "the data folder is in use", "not supported", "the certificate of the server is not trusted" };
    _Static_assert(SO_LEN(text) == 1 - SOTTO_NOT_TRUSTED, "every problem has a text");
    return problem <= 0 && -(i64)problem < (i64)SO_LEN(text) ? text[-problem] : "an unknown problem";
}
SOTTO_API const char *sotto_codec_name(uint32_t codec) {
    static const char *const name[] = { "", "PCM", "FLAC", "ALAC", "WavPack", "APE", "DSD", "MP3", "AAC", "Vorbis", "Opus", "WMA", "" };
    return codec < SO_LEN(name) ? name[codec] : "";
}
SOTTO_API uint32_t sotto_highlight(const char *text, const char *query, uint32_t *pairs, uint32_t most) {
    u32 count = 0;
    // The answer does not matter: a word that is missing here was found elsewhere, in the artist say.
    if (pairs) so_text_match(so_str_of(text), so_str_of(query), pairs, most, &count);
    return SO_MIN(count, most);
}

// Each of these is one block of memory.
SOTTO_API void sotto_free_list(sotto_list *list) { so_free(list); }
SOTTO_API void sotto_free_results(sotto_results *results) { so_free(results); }
SOTTO_API void sotto_free_queue(sotto_queue *queue) { so_free(queue); }

// ---- The source ----
SOTTO_API void sotto_get_source(sotto *s, sotto_source *out) {
    so_enter(s);
    const so_place *p = s->place;
    const so_login *g = &p->login;
    bool server = p->type > SOTTO_SOURCE_LOCAL;
    // The login is freed when the user signs in again, but the text given out must stay.
    const char *address = g->address ? so_pool_intern(s->pool, so_str_of(g->address)) : NULL;
    *out = (sotto_source){ .type = p->type, .name = so_shown(s, g->name), .address = address ? address : "", .user = so_shown(s, g->user),
        .can_download = server, .can_choose_quality = server, .saves_albums = 0, .connected = p->connected };
    so_leave(s);
}
SOTTO_API int32_t sotto_get_known(sotto *s, uint32_t type, sotto_source *out) {
    *out = (sotto_source){ .type = type, .name = "", .address = "", .user = "" };
    if (!so_service_of(type)) return type <= SOTTO_SOURCE_LOCAL;
    so_enter(s);
    bool known = so_known(s, type, out);
    if (known && s->place->type == type) out->connected = s->place->connected;
    so_leave(s);
    return known;
}
static void cancel_sign_in(sotto *s) { // with the lock
    s->sign_in_start = false;
    s->sign_in_stop = true;
    s->sign_in_state.running = 0;
    s->sign_in_state.code = s->sign_in_state.link = "";
    so_poke(s, DO_SIGN_IN);
}
static i32 use(sotto *s, u32 type) {
    so_enter(s);
    bool known = so_place_known(s, type);
    if (known && s->sign_in_state.running) cancel_sign_in(s); // it would change the source again after the user has chosen one
    if (known) s->chosen = type;
    if (known && s->want_type != type) { s->want_type = type; s->want_switch = true; so_poke(s, DO_SWITCH); }
    so_leave(s);
    return known ? SOTTO_OK : SOTTO_SIGN_IN;
}
SOTTO_API int32_t sotto_use_files(sotto *s) { return use(s, SOTTO_SOURCE_LOCAL); }
SOTTO_API int32_t sotto_use_server(sotto *s, uint32_t type) { return so_service_of(type) ? use(s, type) : SOTTO_BAD_ARGUMENT; }

static const char *folder_at(sotto *s, u32 index, u32 *count) { // also counts the folders up to it; index UINT32_MAX counts them all
    const char *found = NULL;
    *count = 0;
    for (const so_setting *t = s->settings; t && !found; t = t->next) if (t->key[0] == 'f' && (*count)++ == index) found = t->key + 1;
    return found;
}
SOTTO_API uint32_t sotto_folder_count(sotto *s) {
    u32 count;
    so_enter(s);
    folder_at(s, UINT32_MAX, &count);
    so_leave(s);
    return count;
}
SOTTO_API const char *sotto_folder(sotto *s, uint32_t index) {
    u32 count;
    so_enter(s);
    const char *folder = folder_at(s, index, &count);
    so_leave(s);
    return folder ? folder : "";
}
static char *without_slash(const sotto *s, const char *path) { // also makes the path absolute, as the next start may be in another folder
    char *p = !path || !*path ? NULL : s->files == &so_system_files ? so_file_absolute(path) : so_join(path, NULL);
    for (size_t n = p ? strlen(p) : 0; n > 1 && p[n - 1] == '/'; n--) p[n - 1] = 0;
    return p;
}
// Remembers that a scan is due, also after a restart, until one has ended well.
static void want_scan(sotto *s) { if (!so_get_setting(s, 's', "scan", NULL)) so_set_setting(s, 's', "scan", "1", 1); }
static void scan_again(sotto *s, bool stop) { // with the lock
    if (stop && s->scan) so_flag(&s->scan_stopped, true);
    s->scan_wanted = true;
    so_poke(s, DO_SCAN);
}
SOTTO_API int32_t sotto_add_folder(sotto *s, const char *path) {
    char *p = without_slash(s, path);
    if (!p) return path && *path ? SOTTO_NO_MEMORY : SOTTO_BAD_ARGUMENT;
    so_enter(s);
    bool there = so_get_setting(s, 'f', p, NULL) != NULL, ok = there || so_set_setting(s, 'f', p, "0", 1);
    if (ok && !there) {
        so_set_setting(s, 'x', p, NULL, 0);
        want_scan(s);
        scan_again(s, true);
    }
    so_leave(s);
    so_free(p);
    return ok ? SOTTO_OK : SOTTO_NO_MEMORY;
}
SOTTO_API int32_t sotto_remove_folder(sotto *s, const char *path) {
    char *p = without_slash(s, path);
    if (!p) return path && *path ? SOTTO_NO_MEMORY : SOTTO_BAD_ARGUMENT;
    so_enter(s);
    bool found = so_get_setting(s, 'f', p, NULL) != NULL;
    // The next scan that ends well removes the tracks of an 'x'.
    bool ok = found && so_set_setting(s, 'x', p, "", 0) && so_set_setting(s, 'f', p, NULL, 0);
    if (ok) {
        want_scan(s);
        scan_again(s, true);
    }
    so_leave(s);
    so_free(p);
    return ok ? SOTTO_OK : found ? SOTTO_NO_MEMORY : SOTTO_NOT_FOUND;
}
SOTTO_API int32_t sotto_scan(sotto *s, int32_t thorough) {
    so_enter(s);
    bool none = s->place->type == SOTTO_SOURCE_NONE;
    s->scan_thorough |= thorough != 0;
    if (thorough && s->place->type == SOTTO_SOURCE_LOCAL) so_set_setting(s, 's', "scan", "2", 1); // as in want_scan; "2": a thorough one
    // A quick scan starts after the one that runs, which does not return to folders it has seen.
    if (!none) scan_again(s, thorough != 0);
    so_leave(s);
    return none ? SOTTO_NOT_FOUND : SOTTO_OK;
}
SOTTO_API void sotto_get_scan(sotto *s, sotto_scan_state *out) {
    so_enter(s);
    *out = s->scan_state;
    if (s->scan && s->scan_place == s->place) so_scan_counts(s->scan, &out->done, &out->total, &out->unreadable);
    if (s->place->import) out->added = s->scan_before.added + so_import_added(s->place->import);
    out->running |= s->scan_wanted; // a scan that was asked for counts as running, or the end of the last one could be taken for its end
    so_leave(s);
}

SOTTO_API int32_t sotto_sign_in(sotto *s, uint32_t type, const char *address, const char *user, const char *password) {
    const so_service *v = so_service_of(type);
    if (!v || (v->port && (!address || !*address))) return SOTTO_BAD_ARGUMENT;
    char *a = so_join(address ? address : "", NULL), *u = so_join(user ? user : "", NULL), *w = so_join(password ? password : "", NULL);
    bool ok = a && u && w;
    if (ok) {
        so_enter(s);
        char *old[] = { s->sign_in_wanted.address, s->sign_in_wanted.user, s->sign_in_wanted.password };
        s->sign_in_wanted.type = type;
        s->sign_in_wanted.address = a;
        s->sign_in_wanted.user = u;
        s->sign_in_wanted.password = w;
        s->sign_in_start = true;
        s->sign_in_state = (sotto_sign_in_state){ type, 1, SOTTO_OK, "", "" };
        so_poke(s, DO_SIGN_IN);
        so_leave(s);
        a = old[0];
        u = old[1];
        w = old[2];
    }
    so_free(a);
    so_free(u);
    so_forget_text(w);
    return ok ? SOTTO_OK : SOTTO_NO_MEMORY;
}
SOTTO_API void sotto_cancel_sign_in(sotto *s) { so_enter(s); cancel_sign_in(s); so_leave(s); }
SOTTO_API void sotto_get_sign_in(sotto *s, sotto_sign_in_state *out) {
    so_enter(s);
    *out = s->sign_in_state;
    so_leave(s);
}
SOTTO_API void sotto_sign_out(sotto *s, uint32_t type) {
    if (!so_service_of(type)) return;
    so_enter(s);
    s->sign_out |= 1u << type;
    so_poke(s, DO_SIGN_OUT);
    so_leave(s);
}

// Without the lock, as a host may answer from inside its http function. Atomic, as an unexpected answer may come while
// the net is being made.
static so_net *net_of(sotto *s) { return __atomic_load_n(&s->net, __ATOMIC_ACQUIRE); }
SOTTO_API void sotto_http_head(sotto *s, uint64_t id, int32_t status, const char *const *headers) {
    so_net *n = net_of(s);
    if (n) so_net_head(n, id, status, headers);
}
SOTTO_API void sotto_http_body(sotto *s, uint64_t id, const void *bytes, size_t size) { so_net *n = net_of(s); if (n) so_net_body(n, id, bytes, size); }
SOTTO_API void sotto_http_done(sotto *s, uint64_t id, int32_t problem) { so_net *n = net_of(s); if (n) so_net_done(n, id, problem); }

// ---- Lists and rows ----
#define ASK(type, call) so_enter(s); type result = call; so_leave(s); return result
#define SLICE 4096u // of a long list, so that others get the lock in between
// What was just opened or came in with a scan can only be found once it is in the search index. This adds to the index
// in slices, so that others get the lock in between, for at most about 10 ms. The core thread adds the rest, and then
// an event says that more may be found.
static void index_first(sotto *s) {
    double end = so_now() + 10;
    bool more = true;
    while (more && so_now() < end) { so_enter(s); more = so_library_work(s->place->library); so_leave(s); }
    if (!more) return;
    so_enter(s);
    so_library_answer_early(s->place->library);
    so_poke(s, DO_INDEX | DO_SCAN);
    so_leave(s);
}
// The library has only a part of what such a server has. These ask for the rest, and SOTTO_EVENT_LIBRARY tells when it is
// here. With the lock.
static bool is_online(const so_place *p) { return p->server && so_server_online(p->server); }
static void find_more(sotto *s, const char *text) {
    char *copy = is_online(s->place) ? so_join(text, NULL) : NULL;
    if (!copy) return;
    so_free(s->place->find);
    s->place->find = copy;
    so_poke(s, DO_FIND);
}
static void look_closer(sotto *s, u32 kind, sotto_id id) {
    so_place *p = s->place;
    if ((kind != SOTTO_ALBUM && kind != SOTTO_ARTIST) || !is_online(p) || !so_reserve(&p->looks, &p->look_room, (u64)p->look_count + 1)) return;
    const char *key = so_pool_intern(s->pool, so_str_of(so_library_key(p->library, kind, id)));
    if (!key || !*key) return;
    p->looks[p->look_count].kind = kind;
    p->looks[p->look_count++].key = key;
    so_poke(s, DO_FIND);
}
SOTTO_API sotto_list *sotto_get_list(sotto *s, uint32_t what, uint32_t of, sotto_id id, uint32_t sort, uint32_t filter, const char *find) {
    if (find && *find) index_first(s);
    so_enter(s);
    sotto_list *list = so_library_list(s->place->library, what, of, id, sort, filter, find ? find : "");
    look_closer(s, of, id);
    so_leave(s);
    return list;
}
SOTTO_API sotto_list *sotto_most_played(sotto *s, sotto_id artist, uint32_t limit) {
    ASK(sotto_list *, so_library_most_played(s->place->library, artist, limit));
}
SOTTO_API sotto_list *sotto_similar(sotto *s, uint32_t kind, sotto_id id, uint32_t limit) {
    ASK(sotto_list *, so_library_similar(s->place->library, kind, id, limit));
}
SOTTO_API uint64_t sotto_length_of(sotto *s, const sotto_id *tracks, uint32_t count) {
    u64 all = 0;
    for (u32 at = 0; at < count; at += SO_MIN(count - at, SLICE)) {
        so_enter(s);
        all += so_library_length_of(s->place->library, tracks + at, SO_MIN(count - at, SLICE));
        so_leave(s);
    }
    return all;
}
SOTTO_API uint32_t sotto_get_marks(sotto *s, uint32_t kind, const sotto_id *ids, uint32_t count, uint32_t sort, sotto_mark *out, uint32_t most) {
    u32 found = 0;
    for (u32 at = 0; at < count; at += SO_MIN(count - at, SLICE)) {
        so_enter(s);
        found = so_library_marks(s->place->library, kind, ids, at, at + SO_MIN(count - at, SLICE), sort, out, found, most);
        so_leave(s);
    }
    return found;
}
SOTTO_API uint32_t sotto_get_tracks(sotto *s, const sotto_id *ids, uint32_t count, sotto_track *out) {
    ASK(u32, so_library_tracks(s->place->library, ids, count, out));
}
SOTTO_API uint32_t sotto_get_albums(sotto *s, const sotto_id *ids, uint32_t count, sotto_album *out) {
    ASK(u32, so_library_albums(s->place->library, ids, count, out));
}
SOTTO_API uint32_t sotto_get_artists(sotto *s, const sotto_id *ids, uint32_t count, sotto_artist *out) {
    ASK(u32, so_library_artists(s->place->library, ids, count, out));
}
SOTTO_API uint32_t sotto_get_playlists(sotto *s, const sotto_id *ids, uint32_t count, sotto_playlist *out) {
    ASK(u32, so_library_playlists(s->place->library, ids, count, out));
}
SOTTO_API uint32_t sotto_get_tiles(sotto *s, uint32_t kind, const sotto_id *ids, uint32_t count, sotto_tile *out) {
    ASK(u32, so_library_tiles(s->place->library, kind, ids, count, out));
}
static bool get_row(so_library *l, u32 kind, sotto_id id, sotto_row *out) {
    sotto_track t;
    sotto_album a;
    sotto_artist r;
    sotto_playlist p;
    sotto_tile e;
    i64 played = so_library_last_from(l, kind, id);
    *out = (sotto_row){ .title = "", .subtitle = "" };
    switch (kind) {
    case SOTTO_TRACK: if (so_library_tracks(l, &id, 1, &t)) *out = (sotto_row){ kind, id, t.cover, 0, 0, t.title, t.artist_name, played }; break;
    case SOTTO_ALBUM: if (so_library_albums(l, &id, 1, &a)) *out = (sotto_row){ kind, id, a.cover, a.tracks, a.several_artists, a.title, a.artist_name, played }; break;
    case SOTTO_ARTIST: if (so_library_artists(l, &id, 1, &r)) *out = (sotto_row){ kind, id, r.cover, r.albums, 0, r.name, "", played }; break;
    case SOTTO_PLAYLIST: if (so_library_playlists(l, &id, 1, &p)) *out = (sotto_row){ kind, id, p.covers ? p.cover[0] : 0, p.tracks, 0, p.title, "", played }; break;
    case SOTTO_GENRE: case SOTTO_DECADE: if (so_library_tiles(l, kind, &id, 1, &e)) *out = (sotto_row){ kind, id, e.cover, e.albums, 0, e.name, "", played }; break;
    default: break;
    }
    return out->kind;
}
SOTTO_API uint32_t sotto_get_rows(sotto *s, const uint8_t *kinds, const sotto_id *ids, uint32_t count, sotto_row *out) {
    u32 found = 0;
    so_enter(s);
    for (u32 i = 0; i < count; i++) found += get_row(s->place->library, kinds[i], ids[i], &out[i]);
    so_leave(s);
    return found;
}
SOTTO_API const char *sotto_track_path(sotto *s, sotto_id track) {
    ASK(const char *, s->place->type == SOTTO_SOURCE_LOCAL ? so_library_key(s->place->library, SOTTO_TRACK, track) : "");
}
SOTTO_API sotto_results *sotto_search(sotto *s, const char *text, uint32_t limit) {
    index_first(s);
    so_enter(s);
    so_place *p = so_hold(s); // the texts belong to its library
    sotto_results *r = so_library_search(p->library, text ? text : "", limit ? limit : 50);
    find_more(s, text ? text : "");
    so_leave(s);
    r = so_library_found_lines(r);
    so_drop(p);
    return r;
}
SOTTO_API sotto_list *sotto_recent_searches(sotto *s) { ASK(sotto_list *, so_library_recent_searches(s->place->library)); }
SOTTO_API sotto_list *sotto_pins(sotto *s) { ASK(sotto_list *, so_library_pins(s->place->library)); }
SOTTO_API sotto_list *sotto_recent(sotto *s, uint32_t limit) { ASK(sotto_list *, so_library_recent(s->place->library, limit)); }
SOTTO_API sotto_list *sotto_home(sotto *s, uint32_t section, uint32_t limit) {
    sotto_track t = { 0 };
    so_enter(s);
    if (s->heard) so_library_tracks(s->place->library, &s->heard, 1, &t);
    sotto_list *list = so_library_home(s->place->library, section, limit, t.album);
    so_leave(s);
    return list;
}
SOTTO_API void sotto_get_home_order(sotto *s, uint8_t section[4], uint8_t shown[4]) {
    so_enter(s);
    so_library_home_order(s->place->library, section, shown);
    so_leave(s);
}

// Ends a change: sends the event, plans a save, gives the lock back and returns the number for sotto_undo.
static u32 changed(sotto *s, u32 inner, u32 event, u32 kind, sotto_id id) {
    u32 number = so_undo_number(s, UNDO_LIBRARY, inner, 0, 0);
    if (number) { so_emit(s, event, kind, id, 0); so_changed_something(s); }
    so_leave(s);
    return number;
}
SOTTO_API uint32_t sotto_like(sotto *s, uint32_t kind, sotto_id id, int32_t liked) {
    so_enter(s);
    u32 n = so_library_like(s->place->library, kind, id, liked != 0);
    if (n && kind == SOTTO_TRACK) so_emit(s, SOTTO_EVENT_PLAYLISTS, SOTTO_PLAYLIST, SOTTO_LIKED, 0);
    return changed(s, n, SOTTO_EVENT_LIKES, kind, id);
}
SOTTO_API sotto_id sotto_new_playlist(sotto *s, const char *title) {
    so_enter(s);
    // Without a source there is nowhere to keep a playlist. That is also so between sotto_use_files and
    // SOTTO_EVENT_SOURCE.
    sotto_id id = s->place->type ? so_library_new_playlist(s->place->library, title ? title : "") : 0;
    if (id) { so_emit(s, SOTTO_EVENT_PLAYLISTS, SOTTO_NOTHING, 0, 0); so_changed_something(s); }
    so_leave(s);
    return id;
}
SOTTO_API uint32_t sotto_rename_playlist(sotto *s, sotto_id playlist, const char *title) {
    so_enter(s);
    return changed(s, so_library_rename_playlist(s->place->library, playlist, title ? title : ""), SOTTO_EVENT_PLAYLISTS, SOTTO_PLAYLIST, playlist);
}
SOTTO_API uint32_t sotto_delete_playlist(sotto *s, sotto_id playlist) {
    so_enter(s);
    u32 n = so_library_delete_playlist(s->place->library, playlist);
    if (n) so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0); // it may have been pinned
    return changed(s, n, SOTTO_EVENT_PLAYLISTS, SOTTO_NOTHING, 0);
}
SOTTO_API uint32_t sotto_playlist_add(sotto *s, sotto_id playlist, uint32_t kind, sotto_id id) {
    so_enter(s);
    u32 n = so_library_playlist_add(s->place->library, playlist, kind, id);
    if (n && playlist == SOTTO_LIKED) so_emit(s, SOTTO_EVENT_LIKES, SOTTO_NOTHING, 0, 0);
    return changed(s, n, SOTTO_EVENT_PLAYLISTS, SOTTO_PLAYLIST, playlist);
}
SOTTO_API uint32_t sotto_playlist_remove(sotto *s, sotto_id playlist, uint32_t index, uint32_t count) {
    so_enter(s);
    u32 n = so_library_playlist_remove(s->place->library, playlist, index, count);
    if (n && playlist == SOTTO_LIKED) so_emit(s, SOTTO_EVENT_LIKES, SOTTO_NOTHING, 0, 0);
    return changed(s, n, SOTTO_EVENT_PLAYLISTS, SOTTO_PLAYLIST, playlist);
}
SOTTO_API uint32_t sotto_playlist_move(sotto *s, sotto_id playlist, uint32_t from, uint32_t to) {
    so_enter(s);
    return changed(s, so_library_playlist_move(s->place->library, playlist, from, to), SOTTO_EVENT_PLAYLISTS, SOTTO_PLAYLIST, playlist);
}
SOTTO_API uint32_t sotto_pin(sotto *s, uint32_t kind, sotto_id id, int32_t pinned) {
    so_enter(s);
    return changed(s, so_library_pin(s->place->library, kind, id, pinned != 0), SOTTO_EVENT_HOME, SOTTO_NOTHING, 0);
}
SOTTO_API uint32_t sotto_move_pin(sotto *s, uint32_t from, uint32_t to) {
    so_enter(s);
    return changed(s, so_library_move_pin(s->place->library, from, to), SOTTO_EVENT_HOME, SOTTO_NOTHING, 0);
}
SOTTO_API uint32_t sotto_forget_search(sotto *s, uint32_t kind, sotto_id id) {
    so_enter(s);
    return changed(s, so_library_forget_search(s->place->library, kind, id), SOTTO_EVENT_HOME, SOTTO_NOTHING, 0);
}
SOTTO_API void sotto_remember_search(sotto *s, uint32_t kind, sotto_id id) {
    so_enter(s);
    so_library_remember_search(s->place->library, kind, id);
    so_changed_something(s);
    so_leave(s);
}
SOTTO_API void sotto_set_home_order(sotto *s, const uint8_t section[4], const uint8_t shown[4]) {
    so_enter(s);
    so_library_set_home_order(s->place->library, section, shown);
    so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0);
    so_changed_something(s);
    so_leave(s);
}

SOTTO_API uint32_t sotto_download(sotto *s, uint32_t kind, sotto_id id, int32_t keep) {
    so_lock(&s->order);
    u32 removal = so_keep(s, kind, id, keep != 0);
    so_enter(s);
    u32 number = so_undo_number(s, UNDO_DOWNLOAD, removal, kind, id);
    so_leave(s);
    so_unlock(&s->order);
    return number;
}
SOTTO_API void sotto_get_download(sotto *s, uint32_t kind, sotto_id id, sotto_download_state *out) {
    *out = (sotto_download_state){ 0 };
    so_keep_state(s, kind, id, out);
}

// ---- The player ----
sotto_list *so_tracks_of(so_library *l, u32 kind, sotto_id id) {
    if (kind != SOTTO_TRACK) return so_library_list(l, SOTTO_TRACK, kind, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    sotto_track t;
    sotto_list *one = so_alloc(1, sizeof *one + sizeof(sotto_id));
    if (one && so_library_tracks(l, &id, 1, &t)) { memcpy(one + 1, &id, sizeof id); one->count = 1; }
    if (one) { one->kind = SOTTO_TRACK; one->ids = (sotto_id *)(one + 1); }
    return one;
}
static void ask_server(sotto *s) { // the user wants to play, so a server that did not answer just now is asked once more
    so_enter(s);
    so_place *p = so_hold(s);
    so_leave(s);
    if (p->streams) so_streams_ask(p->streams);
    so_drop(p);
}
static i32 play(sotto *s, const sotto_id *tracks, u32 count, u32 start, bool shuffle, u32 from, sotto_id from_id) { // holding `order`
    if (!count) return SOTTO_NOT_FOUND;
    if (start >= count) start = shuffle ? SOTTO_ANY : 0;
    if (from == SOTTO_ALBUM || from == SOTTO_ARTIST || from == SOTTO_PLAYLIST) {
        so_enter(s);
        so_library_played_from(s->place->library, from, from_id, so_date());
        so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0);
        so_changed_something(s);
        so_leave(s);
    }
    ask_server(s);
    return so_player_play(s->player, tracks, count, start, shuffle, from, from_id) ? SOTTO_OK : SOTTO_NO_MEMORY;
}
SOTTO_API int32_t sotto_play(sotto *s, uint32_t kind, sotto_id id, uint32_t start, int32_t shuffle) {
    so_lock(&s->order);
    so_enter(s);
    sotto_list *t = so_tracks_of(s->place->library, kind, id);
    so_leave(s);
    i32 r = t ? play(s, t->ids, t->count, start, shuffle != 0, kind == SOTTO_TRACK ? SOTTO_NOTHING : kind, kind == SOTTO_TRACK ? 0 : id) : SOTTO_NO_MEMORY;
    so_unlock(&s->order);
    sotto_free_list(t);
    return r;
}
SOTTO_API int32_t sotto_play_tracks(sotto *s, const sotto_id *tracks, uint32_t count, uint32_t start, int32_t shuffle, uint32_t from, sotto_id from_id) {
    sotto_id *known = so_alloc(count, sizeof *known);
    if (!known) return count ? SOTTO_NO_MEMORY : SOTTO_NOT_FOUND;
    so_lock(&s->order);
    so_enter(s);
    u32 n = 0, first = start == SOTTO_ANY ? SOTTO_ANY : 0;
    for (u32 i = 0; i < count; i++) { // the page of the app may be older than the library: tracks that are gone are left out
        sotto_track t;
        if (i == start) first = n;
        if (so_library_tracks(s->place->library, &tracks[i], 1, &t)) known[n++] = tracks[i];
    }
    so_leave(s);
    i32 r = play(s, known, n, first, shuffle != 0, from, from_id);
    so_unlock(&s->order);
    so_free(known);
    return r;
}
static u32 undo_player(sotto *s, u32 inner) { so_enter(s); u32 n = so_undo_number(s, UNDO_PLAYER, inner, 0, 0); so_leave(s); return n; }
static u32 enqueue(sotto *s, u32 kind, sotto_id id, bool next) {
    so_lock(&s->order);
    so_enter(s);
    sotto_list *t = so_tracks_of(s->place->library, kind, id);
    so_leave(s);
    u32 n = t && t->count ? undo_player(s, so_player_add(s->player, t->ids, t->count, next)) : 0;
    so_unlock(&s->order);
    sotto_free_list(t);
    return n;
}
SOTTO_API uint32_t sotto_play_next(sotto *s, uint32_t kind, sotto_id id) { return enqueue(s, kind, id, true); }
SOTTO_API uint32_t sotto_play_last(sotto *s, uint32_t kind, sotto_id id) { return enqueue(s, kind, id, false); }
SOTTO_API uint32_t sotto_queue_remove(sotto *s, uint32_t entry) { return undo_player(s, so_player_remove(s->player, entry)); }
SOTTO_API uint32_t sotto_queue_move(sotto *s, uint32_t entry, uint32_t before) { return undo_player(s, so_player_move(s->player, entry, before)); }
SOTTO_API uint32_t sotto_queue_clear(sotto *s) { return undo_player(s, so_player_clear(s->player)); }
SOTTO_API void sotto_queue_go(sotto *s, uint32_t entry) { ask_server(s); so_player_go(s->player, entry); }
SOTTO_API sotto_queue *sotto_get_queue(sotto *s) { return so_player_queue(s->player); }
SOTTO_API void sotto_set_playing(sotto *s, int32_t playing) { if (playing) ask_server(s); so_player_set_playing(s->player, playing != 0); }
SOTTO_API void sotto_next(sotto *s) { so_player_next(s->player); }
SOTTO_API void sotto_previous(sotto *s) { so_player_previous(s->player); }
SOTTO_API void sotto_seek(sotto *s, uint32_t position) { so_player_seek(s->player, position); }
SOTTO_API void sotto_set_repeat(sotto *s, uint32_t repeat) { so_player_set_repeat(s->player, repeat); }
SOTTO_API void sotto_set_shuffle(sotto *s, int32_t shuffle) { so_player_set_shuffle(s->player, shuffle != 0); }
SOTTO_API void sotto_get_player(sotto *s, sotto_player *out) { so_player_get(s->player, out); }

SOTTO_API uint32_t sotto_output_count(sotto *s) { return so_player_output_count(s->player); }
SOTTO_API int32_t sotto_get_output(sotto *s, uint32_t index, sotto_output *out) { return so_player_output(s->player, index, out); }
SOTTO_API int32_t sotto_use_output(sotto *s, const char *id) { return so_player_use_output(s->player, id ? id : ""); }
SOTTO_API void sotto_set_volume(sotto *s, float volume) { so_player_set_volume(s->player, volume); }
SOTTO_API void sotto_set_muted(sotto *s, int32_t muted) { so_player_set_muted(s->player, muted != 0); }
SOTTO_API void sotto_get_equaliser(sotto *s, float db[SOTTO_EQ_BANDS]) { so_player_equaliser(s->player, db); }
SOTTO_API void sotto_set_equaliser(sotto *s, const float db[SOTTO_EQ_BANDS]) { so_player_set_equaliser(s->player, db); }
SOTTO_API int32_t sotto_set_dsd(sotto *s, const char *output, uint32_t how) { return so_player_set_dsd(s->player, output ? output : "", how); }
SOTTO_API uint32_t sotto_get_dsd(sotto *s, const char *output) { return so_player_dsd(s->player, output ? output : ""); }
SOTTO_API void sotto_get_path(sotto *s, sotto_path *out) { so_player_path(s->player, out); }
SOTTO_API void sotto_get_sound(sotto *s, sotto_sound *out) { so_enter(s); *out = s->sound; so_leave(s); }
SOTTO_API void sotto_set_sound(sotto *s, const sotto_sound *sound) {
    char text[64];
    sotto_sound v = *sound;
    v.same_volume = v.same_volume != 0;
    v.direct = v.direct != 0;
    v.crossfade = SO_MIN(v.crossfade, 12000u);
    int n = snprintf(text, sizeof text, "%d %u %u %u %d", v.same_volume, v.crossfade, v.quality, v.quality_mobile, v.direct);
    so_lock(&s->order); // with two calls at once, the settings that are saved are the ones in use
    so_enter(s);
    s->sound = v;
    so_set_setting(s, 's', "sound", text, (u32)n);
    if (!v.same_volume) so_measure_stop(s);
    so_poke(s, DO_MEASURE);
    so_leave(s);
    so_player_set_sound(s->player, &v);
    so_unlock(&s->order);
}
SOTTO_API void sotto_set_metered(sotto *s, int32_t metered) {
    so_enter(s);
    if (s->metered != (metered != 0)) so_emit(s, SOTTO_EVENT_DOWNLOADS, SOTTO_EVERYTHING, 0, 0);
    s->metered = metered != 0;
    so_place *p = so_hold(s);
    so_leave(s);
    so_settle_metered(s, p);
    so_drop(p);
}
SOTTO_API void sotto_measure(sotto *s, int32_t allowed) {
    so_enter(s);
    s->measure = allowed != 0;
    if (!allowed) so_measure_stop(s);
    so_poke(s, DO_MEASURE);
    so_leave(s);
}

// Fills ask for a cover and holds its place, or returns NULL if there is no such cover. The texts in ask stay valid
// until so_drop.
static so_place *ask_of(sotto *s, sotto_id cover, so_picture_ask *ask) {
    so_cover_from from;
    so_enter(s);
    so_place *p = s->place;
    bool found = cover && so_library_cover(p->library, cover, &from);
    if (found) { *ask = (so_picture_ask){ from.stamp ^ p->seed, cover, from.key, from.inside, p->type > SOTTO_SOURCE_LOCAL, p->seed }; so_hold(s); }
    so_leave(s);
    return found ? p : NULL;
}
SOTTO_API int32_t sotto_get_cover(sotto *s, sotto_id cover, uint32_t side, sotto_picture *out) {
    so_picture_ask ask;
    so_place *p = ask_of(s, cover, &ask);
    if (!p) { *out = (sotto_picture){ 0 }; return SOTTO_NOT_FOUND; }
    i32 r = so_pictures_cover(s->pictures, &ask, side, out);
    so_drop(p);
    return r;
}
SOTTO_API int32_t sotto_get_look(sotto *s, sotto_id cover, int32_t light, sotto_look *out) {
    so_picture_ask ask;
    if (!cover) return so_pictures_look(s->pictures, NULL, light != 0, out);
    so_place *p = ask_of(s, cover, &ask);
    i32 r = p ? so_pictures_look(s->pictures, &ask, light != 0, out) : SOTTO_NOT_FOUND;
    so_drop(p);
    return r;
}
SOTTO_API int32_t sotto_cover_file(sotto *s, sotto_id cover, uint32_t side, const char **out) {
    so_picture_ask ask;
    char path[4096];
    *out = NULL;
    so_place *p = ask_of(s, cover, &ask);
    i32 r = p ? so_pictures_file(s->pictures, &ask, side, path, sizeof path) : SOTTO_NOT_FOUND;
    so_drop(p);
    if (r != SOTTO_READY) return r;
    so_enter(s);
    *out = so_pool_intern(s->pool, so_str_of(path));
    so_leave(s);
    return *out ? SOTTO_READY : SOTTO_NO_MEMORY;
}

SOTTO_API int32_t sotto_get_lyrics(sotto *s, sotto_id track, sotto_lyrics *out) {
    i32 r = SOTTO_NOT_FOUND;
    bool elsewhere = false;
    *out = (sotto_lyrics){ 0 };
    so_enter(s);
    so_place *p = s->place;
    so_words *w = NULL;
    for (u32 i = p->word_count; i-- && !w;) if (p->words[i]->track == track) w = p->words[i];
    // After a failure, try once more after 10 seconds.
    if (w && w->state < 0 && w->state != SOTTO_NOT_FOUND && so_now() - w->at > 10000) { w->state = 0; w->at = 0; so_poke(s, DO_LYRICS); }
    const char *text = w ? NULL : so_library_lyrics(p->library, track, &elsewhere);
    if (!w && (text || elsewhere)) {
        r = SOTTO_NO_MEMORY;
        if (so_reserve(&p->words, &p->word_room, (u64)p->word_count + 1) && (w = so_alloc(1, sizeof *w))) {
            *w = (so_words){ .place = p, .track = track, .state = 0 };
            p->words[p->word_count++] = w;
            if (text && *text) w->state = so_lyrics_parse(so_str_of(text), &w->text) ? SOTTO_BAD_FILE : 1; else so_poke(s, DO_LYRICS);
        }
    }
    if (w) r = w->state;
    if (r == 1) *out = (sotto_lyrics){ w->text.count, w->text.timed, w->text.times, w->text.lines };
    so_leave(s);
    return r;
}

// ---- Callbacks of the player: on its threads, no lock held ----
static i32 player_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out) {
    sotto *s = user;
    so_enter(s);
    so_place *p = so_hold(s);
    so_leave(s);
    i32 r = so_place_sound(p, track, stop, out);
    so_drop(p);
    return r;
}
static sotto_track track_of(sotto *s, sotto_id track) {
    sotto_track t = { 0 };
    so_enter(s);
    so_library_tracks(s->place->library, &track, 1, &t);
    so_leave(s);
    return t;
}
static u32 player_length(void *user, sotto_id track) { return track_of(user, track).length; }
static sotto_id player_album(void *user, sotto_id track) { return track_of(user, track).album; }
static void player_groups(void *user, const u32 *tracks, u32 count, u32 *artists, u32 *albums) {
    sotto *s = user;
    for (u32 i = 0; i < count; i += 1024) { // in slices, so that others get the lock in between
        so_enter(s);
        so_library_groups(s->place->library, tracks + i, SO_MIN(count - i, 1024u), artists + i, albums + i);
        so_leave(s);
    }
}
static void player_event(void *user, u32 type, sotto_id id, i32 problem) {
    sotto *s = user;
    so_enter(s);
    if (type == SOTTO_EVENT_TRACK) {
        s->heard = id;
        so_poke(s, DO_PREFETCH);
        so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0); // the home page leaves out what is playing
    }
    so_emit(s, type, id ? SOTTO_TRACK : SOTTO_NOTHING, id, problem);
    so_leave(s);
}
static void player_played(void *user, sotto_id track, u32 heard_ms, u32 from_kind, sotto_id from) {
    sotto *s = user;
    (void)heard_ms; (void)from_kind; (void)from;
    so_enter(s);
    so_library_played(s->place->library, track, so_date(), true);
    so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0);
    so_save_soon(s);
    so_leave(s);
}
static void player_save(void *user) { sotto *s = user; so_enter(s); so_poke(s, DO_SAVE_PLAYER); so_leave(s); }

const so_player_env so_env_for_player = { .open = player_open,
    .length = player_length,
    .album = player_album,
    .event = player_event,
    .played = player_played,
    .save = player_save,
    .groups = player_groups };
