// A place is one source with its library and its server: opening, leaving and closing it, and what a server reports
// about its library. What is sent to the server is in sotto_server.c. Everything runs on the core thread unless noted.
#include "sotto_in.h"
#include <stdio.h>
#include <stdlib.h>

// ---- What a server reports ----
static void library_changed(void *user, so_change_type type, u32 kind, sotto_id id);
static void server_begin(void *user, bool whole) {
    so_place *p = place_of(user);
    so_begin_import(p, whole); // from here on the import sees what the user changes
    so_enter(p->home);
    if (p->import && p->server && so_server_online(p->server)) so_import_by_key(p->import);
    so_leave(p->home);
    so_send_changes(p->home, p); // and the sync knows what they changed a moment ago; otherwise it would undo that
}
static void server_album(void *user, so_str key, i32 liked, i64 added) {
    so_place *p = place_of(user);
    so_enter(p->home);
    if (p->import) so_import_album(p->import, key, liked, added);
    so_leave(p->home);
}
static void server_playlist(void *user, so_str key, so_str title, const so_str *tracks, u32 count, bool can_edit) {
    so_place *p = place_of(user);
    so_enter(p->home);
    if (p->import) so_import_playlist(p->import, key, title, tracks, count, can_edit);
    so_leave(p->home);
}
static void server_likes(void *user, u32 kind, const so_str *keys, u32 count) {
    so_place *p = place_of(user);
    so_enter(p->home);
    if (p->import) so_import_likes(p->import, kind, keys, count);
    so_leave(p->home);
}
static void server_playlists(void *user, const so_str *keys, u32 count) {
    so_place *p = place_of(user);
    so_enter(p->home);
    if (p->import) so_import_playlists(p->import, keys, count);
    so_leave(p->home);
}
static void server_progress(void *user, u32 done, u32 total) {
    so_place *p = place_of(user);
    so_enter(p->home);
    if (p == p->home->place) { p->home->scan_state.done = done; p->home->scan_state.total = total; so_tell_progress(p->home, false); }
    so_leave(p->home);
}
// One lost request means little on a phone. So the server counts as gone when it was silent for five seconds, or when a
// sync has given up. Then syncs look for it, less and less often: they also try its other addresses.
static void connected(so_place *p, bool on) { // without the lock
    sotto *s = p->home;
    so_enter(s);
    bool was = p->connected;
    p->connected = on;
    if (on) { p->lost_at = 0; p->lost = 0; p->answered_at = so_now(); }
    if (was != on && p == s->place) so_emit(s, SOTTO_EVENT_SCAN, SOTTO_NOTHING, 0, 0);
    so_leave(s);
    if (was != on && p->streams) so_streams_connected(p->streams, on);
}
void so_heard_of(void *user, bool answered, double silent) {
    so_place *p = place_of(user);
    sotto *s = p->home;
    double now = so_now();
    so_enter(s);
    if (!answered && !p->lost_at) p->lost_at = SO_MAX(now - silent, p->answered_at);
    bool on = answered || (p->connected && now - p->lost_at < 5000);
    // The first loss, or it is back: a sync finds another address, or sends what has waited.
    if (p == s->place && !s->scan_state.running && !s->scan_wanted && (answered ? !p->connected : !s->rescan_at)) { s->rescan_at = now; so_poke(s, DO_LOOK); }
    so_leave(s);
    if (answered || !on) connected(p, on);
}
static void server_end(void *user, i32 problem) {
    so_place *p = place_of(user);
    // SO_SYNC_AGAIN: all went well, but nothing may be removed, and the mark stays as it was, so that the next sync
    // reads everything again.
    bool told = p->import != NULL; // likes and playlists reach the library only at the end of the import
    bool on = problem != SOTTO_NO_CONNECTION && problem != SOTTO_NOT_TRUSTED;
    connected(p, on); // before the event at the end of the import
    so_enter(p->home);
    if (!on && p == p->home->place) p->home->rescan_at = so_now() + SO_MIN(5000u << SO_MIN(p->lost++, 6u), 300000u);
    so_leave(p->home);
    bool whole = so_end_import(p, problem == SO_SYNC_AGAIN ? SOTTO_OK : problem, !problem);
    so_enter(p->home);
    if (told && p == p->home->place)
        for (u32 i = 0; i < 3; i++) so_emit(p->home, (u32[]){ SOTTO_EVENT_LIKES, SOTTO_EVENT_PLAYLISTS, SOTTO_EVENT_HOME }[i], SOTTO_NOTHING, 0, 0);
    if (whole) so_library_set_note(p->library, "mark", so_server_mark(p->server));
    // Something did not get into the library: the next sync asks for it again.
    else if (!problem) so_server_known(p->server, so_library_note(p->library, "mark"));
    so_leave(p->home);
}
static u32 id_in(so_str name) { // "+17" is playlist 17, which has no key at the server yet
    u32 id = 0;
    for (u32 i = 1; i < name.size && name.at[i] >= '0' && name.at[i] <= '9' && id < 400000000; i++) id = id * 10 + (u32)(name.at[i] - '0');
    return id;
}
static char *server_who(void *user, const char *name) {
    so_place *p = place_of(user);
    sotto_playlist list;
    char *out = NULL;
    u32 id = id_in(so_str_of(name));
    so_enter(p->home);
    bool here = id && so_library_playlists(p->library, &id, 1, &list) == 1;
    const char *key = here ? so_library_key(p->library, SOTTO_PLAYLIST, id) : "";
    if (here && !*key) key = name;
    if (!here && id && so_library_playlist_over(p->library, id)) key = "-";
    if ((out = so_alloc(strlen(key) + 1, 1))) strcpy(out, key);
    so_leave(p->home);
    return out;
}
static void server_made(void *user, so_str name, so_str key) {
    so_place *p = place_of(user);
    u32 id = id_in(name);
    so_enter(p->home);
    if (id) so_library_playlist_key(p->library, id, key);
    so_save_soon(p->home);
    so_leave(p->home);
}
static void server_anew(void *user, so_str key) {
    so_place *p = place_of(user);
    so_enter(p->home);
    u32 id = so_library_playlist_of(p->library, key);
    so_library_playlist_key(p->library, id, SO_STR("")); // at once: a sync that ends now would remove the playlist if it still had its key
    if (id) library_changed(p, SO_CHANGE_PLAYLIST_NEW, SOTTO_PLAYLIST, id);
    so_leave(p->home);
}
static bool server_knows(void *user, so_str track) {
    so_place *p = place_of(user);
    so_enter(p->home);
    bool yes = so_library_knows_track(p->library, track);
    so_leave(p->home);
    return yes;
}
static void server_changed(void *user) {
    so_place *p = place_of(user);
    so_enter(p->home);
    p->unsaved = true;
    so_poke(p->home, DO_WAITING);
    so_leave(p->home);
}
static void server_save(void *user) {
    so_place *p = place_of(user);
    sotto *s = p->home;
    so_save_waiting(s, p);
    so_lock(&s->writing);
    so_enter(s);
    so_library_group(p->library); // the library of this place: it may not be the one in use, and at the start none is
    so_store_group(s->store);
    so_leave(s);
    so_library_write(p->library, true);
    so_store_write(s->store, true); // with the settings of the account that it belongs to
    so_unlock(&s->writing);
}
static void library_changed(void *user, so_change_type type, u32 kind, sotto_id id) { // with the lock
    so_place *p = place_of(user);
    if (!so_reserve(&p->changes, &p->change_room, (u64)p->change_count + 1)) { so_tell(p->home, SOTTO_NO_MEMORY); return; }
    p->changes[p->change_count++] = (so_changed){ type, kind, id, so_library_key(p->library, kind, id) };
    p->untold = true;
    so_poke(p->home, DO_CHANGES);
}
static void keep_untold(void *user) { // with the lock, before a group of the journal is closed
    so_place *p = place_of(user);
    if (!p->untold) return;
    so_line l = { 0 };
    for (u32 i = 0, n = p->told_count + p->change_count; i < n; i++) {
        const so_changed *c = i < p->told_count ? &p->told[i] : &p->changes[i - p->told_count];
        so_line_add(&l, i ? ",[" : "[[");
        so_line_int(&l, c->type); so_line_add(&l, ",");
        so_line_int(&l, c->kind); so_line_add(&l, ",");
        so_line_int(&l, c->id); so_line_add(&l, ",");
        so_line_json(&l, so_str_of(c->key));
        so_line_add(&l, i + 1 < n ? "]" : "]]");
    }
    bool any = p->told_count + p->change_count;
    char *text = any ? so_line_take(&l) : NULL;
    if (text || !any) so_library_set_note(p->library, "untold", any ? text : "");
    p->untold = any && !text;
    so_free(text);
}
static void read_untold(so_place *p) { // with the lock
    so_str text = so_str_of(so_library_note(p->library, "untold"));
    if (!text.size) return;
    so_json j = so_json_open(text.at, text.size);
    char *room = so_resize(NULL, (size_t)text.size + 1, 1);
    if (!p->untold_keys) p->untold_keys = so_pool_new();
    if (room && p->untold_keys && so_json_array(&j)) while (so_json_item(&j)) {
        so_changed c = { 0 };
        if (so_json_array(&j)) for (u32 i = 0; so_json_item(&j); i++) {
            if (i == 0) c.type = (so_change_type)so_json_int(&j);
            else if (i == 1) c.kind = (u32)so_json_int(&j);
            else if (i == 2) c.id = (sotto_id)so_json_int(&j);
            else if (i == 3) c.key = so_pool_add(p->untold_keys, so_json_string(&j, room, text.size));
            else so_json_skip(&j);
        }
        bool same = c.key && !strcmp(c.key, so_library_key(p->library, c.kind, c.id)); // false when an older state of the library is in use
        if (!same && c.type == SO_CHANGE_PLAYLIST_GONE) c.id = 0; // only its key is known
        else if (!same) continue;
        if (c.type > SO_CHANGE_PLAYED || !so_reserve(&p->changes, &p->change_room, (u64)p->change_count + 1)) continue;
        p->changes[p->change_count++] = c;
    }
    so_free(room);
    p->untold = true;
    if (p->change_count) so_poke(p->home, DO_CHANGES);
}

static bool start_server(sotto *s, so_place *p) {
    so_server_env env = { .user = p,
        .begin = server_begin,
        .tracks = so_put_tracks,
        .album = server_album,
        .playlist = server_playlist,
        .progress = server_progress,
        .end = server_end,
        .likes = server_likes,
        .playlists = server_playlists,
        .made = server_made,
        .who = server_who,
        .anew = server_anew,
        .knows = server_knows,
        .changed = server_changed,
        .save = server_save };
    if (!so_need_net(s) || !(p->server = so_server_new(s->net, &p->login, &env))) return false;
    so_line copy = { 0 };
    so_enter(s);
    so_server_known(p->server, p->rebuilt ? NULL : so_library_note(p->library, "mark"));
    u32 size = 0;
    // An older state of the library is in use, or none: take the second copy.
    const char *second = so_library_lost(p->library) ? so_get_setting(s, 'w', p->folder, &size) : NULL;
    if (second) so_line_str(&copy, (so_str){ second, size }); else so_line_add(&copy, so_library_note(p->library, "waiting"));
    so_leave(s);
    i32 r = copy.bad ? SOTTO_NO_MEMORY : copy.size ? so_server_resume(p->server, copy.at, copy.size) : SOTTO_OK;
    so_enter(s);
    so_tell(s, r);
    so_leave(s);
    so_free(copy.at);
    p->connected = true;
    return true;
}
static void break_sync(so_place *p) { // what the sync brought stays, and nothing is removed
    if (p->server) so_server_cancel(p->server);
    so_enter(p->home);
    if (p->import) so_import_end(p->import, false, NULL);
    p->import = NULL;
    so_tell_covers(p);
    so_leave(p->home);
}

// Likes, playlists and plays are only in the newest file of the store. They are saved in a second file beside it,
// called "mine", in case that one is damaged.
static char *mine_of(const so_place *p) {
    char *folder = so_join(p->home->data_folder, p->folder), *path = folder ? so_join(folder, "mine") : NULL;
    so_free(folder);
    return path;
}
void so_save_mine(so_place *p) {
    sotto *s = p->home;
    u8 *bytes = NULL;
    size_t size = 0;
    so_enter(s);
    u64 now = so_library_mine_changes(p->library);
    so_library_save *w = now != p->copied ? so_library_mine_begin(p->library) : NULL;
    so_leave(s);
    if (!w) return;
    i32 r = so_library_mine_write(w, &bytes, &size);
    char *path = r ? NULL : mine_of(p);
    bool written = path && !so_file_save(path, bytes, size);
    so_enter(s);
    so_library_mine_end(p->library, w, written);
    so_leave(s);
    if (written) p->copied = now; // otherwise the next save writes it
    p->copied_at = so_now();
    so_free(path);
    so_free(bytes);
}
static i32 read_mine(const so_place *p, so_library *l) {
    u8 *bytes = NULL;
    size_t size = 0;
    char *path = mine_of(p);
    i32 r = path ? so_file_load(path, SO_STORE_MOST_RECORD, &bytes, &size) : SOTTO_NO_MEMORY;
    if (!r) r = so_library_mine_restore(l, bytes, size);
    so_free(path);
    so_free(bytes);
    return r;
}

// Makes the folders for the files of a server: "heard" in the cache, "files" for downloads. With a full disk they may
// be missing; the place opens all the same. files and keep get the paths. false: no memory.
static bool place_folders(so_place *p, char **files, char **keep) {
    sotto *s = p->home;
    char *folder = so_join(s->data_folder, p->folder), *cache = so_join(s->cache_folder, p->folder);
    *files = cache ? so_join(cache, "heard") : NULL;
    *keep = folder ? so_join(folder, "files") : NULL;
    bool ok = *files && *keep;
    if (ok) {
        so_folder_make(*files);
        p->away = so_folder_make(*keep);
        so_folder_mark(folder);
        so_folder_mark(cache);
    }
    so_free(folder);
    so_free(cache);
    return ok;
}
void so_place_room(so_place *p) {
    char *files, *keep;
    if (!p->streams) return;
    place_folders(p, &files, &keep);
    so_free(files);
    so_free(keep);
    so_streams_retry(p->streams);
}

static i32 open_library(so_place *p, const char *folder, so_library **out) {
    sotto *s = p->home;
    so_library *l;
    so_store_report report;
    i32 r = so_library_open(folder, false, &l, &report);
    if (r) return r;
    bool server = p->type > SOTTO_SOURCE_LOCAL;
    i32 second = read_mine(p, l);
    // The second file is read every time: when the newest file of the store is gone, the one before it opens as if
    // nothing were missing.
    bool lost = so_library_lost(l), mine = !second;
    so_enter(s);
    const char *had = so_get_setting(s, 'h', p->folder, NULL); // "2": the music is coming back, and no scan has ended well since
    // There was music, but the file is gone or nothing in it could be read.
    bool gone = had && !so_has_tracks(l), folders = server;
    for (const so_setting *t = s->settings; t; t = t->next) { folders |= t->key[0] == 'f'; gone &= server || t->key[0] != 'x'; }
    gone &= folders; // not when the only folder was removed just before the last exit
    // The library lacks what the second file has, so nothing may be saved over it.
    if (second == SOTTO_NO_MEMORY && (lost || gone)) so_library_break(l);
    // If the second file is damaged or missing and nothing is lost here, it is written again soon, not only after the
    // next change.
    p->copied = !mine && !lost && !gone ? UINT64_MAX : 0;
    p->rebuilt = gone || so_library_rebuilt(l) || (had && *had == '2');
    if (p->rebuilt && had && *had != '2') so_set_setting(s, 'h', p->folder, "2", 1);
    if (!mine && (lost || gone) && (gone || report.records_lost || report.sections_lost || report.snapshot_lost)) so_tell(s, SOTTO_BAD_FILE);
    so_leave(s);
    *out = l;
    return SOTTO_OK;
}
i32 so_place_open(sotto *s, u32 type, so_place **out) {
    so_place *p = so_alloc(1, sizeof *p);
    char *text = NULL, *folder = NULL, *files = NULL, *keep = NULL, name[48];
    i32 r = SOTTO_NO_MEMORY;
    if (!p) return r;
    p->home = s;
    p->type = type;
    bool server = type > SOTTO_SOURCE_LOCAL;
    if (server) {
        if (!(text = so_account_secret(s, type)) || so_login_read(text, &p->login) || p->login.type != type) { r = SOTTO_SIGN_IN; goto failed; }
        p->seed = so_account_seed(&p->login);
        so_account_name(name, &p->login);
    } else snprintf(name, sizeof name, "%s", type == SOTTO_SOURCE_LOCAL ? "local" : "none");
    // A place that was left a moment ago may still be there. Its folder and its strings are in use, so it is taken
    // back.
    if (s->core_runs || s->manual) {
        so_enter(s);
        so_place *there = s->place && !strcmp(s->place->folder, name) ? s->place : s->old;
        while (there && strcmp(there->folder, name)) there = there->next;
        if (there) there->refs++; // keeps it from being closed
        so_leave(s);
        if (there) {
            if (server) { // it gets the new token. The server object stays: streams point into it, and what plays goes on
                break_sync(there);
                r = so_server_login(there->server, &p->login); // the account is the same, as it is part of the folder name
                so_enter(s);
                so_login old = there->login; // sotto_get_source reads it with the lock
                if (!r) { there->login = p->login; p->login = old; }
                so_leave(s);
                if (!r) { so_streams_retry(there->streams); so_pictures_again(s->pictures); } // these waited for the new token
            }
            so_enter(s);
            if (server && there == s->place) { s->scan_wanted = true; so_poke(s, DO_SCAN); }
            there->forget = false;
            so_leave(s);
            so_drop(there);
            if (!r || !server) { *out = there; r = SOTTO_OK; }
            goto failed;
        }
    }
    if (!(p->folder = so_join(name, NULL)) || !(folder = so_join(s->data_folder, name))) goto failed;
    if ((r = open_library(p, folder, &p->library))) goto failed;
    if (server) {
        r = SOTTO_NO_MEMORY;
        if (!start_server(s, p) || !place_folders(p, &files, &keep)) goto failed;
        if ((r = so_streams_open(s->net, files, keep, s->cache_bytes - s->cache_bytes / 4, s->manual, &p->streams))) goto failed;
        so_library_on_change(p->library, library_changed, keep_untold, p);
        so_enter(s);
        read_untold(p);
        so_leave(s);
        so_streams_on_change(p->streams, so_stream_changed, p);
        so_streams_on_answer(p->streams, so_heard_of, p);
    }
    r = SOTTO_OK;
    *out = p;
    p = NULL;
failed:
    so_forget_text(text);
    so_free(folder);
    so_free(files);
    so_free(keep);
    if (p) so_place_close(p);
    return r;
}

// When memory runs out in the middle of a change, the library takes no more changes. What is on the disk is whole, so
// the library is opened again and replaces the old one, whose texts the app may still show. The music plays on. If
// there is no memory for that either, it is tried again later.
#ifdef SO_TEST
#define MEND_EVERY 50.0 // ms
#else
#define MEND_EVERY 60000.0
#endif
// Only one old library at a time, as memory is short.
bool so_mend_waits(const sotto *s) { return so_library_broken(s->place->library) && !s->scan && !s->place->import && !s->dead; }
void so_mend_turn(sotto *s) {
    so_enter(s);
    double now = so_now();
    bool due = so_mend_waits(s) && now >= s->mend_at;
    if (due) s->mend_at = now + SO_MAX(MEND_EVERY, s->mend_wait);
    so_leave(s);
    if (!due) return;
    so_place *p = s->place; // only this thread changes s->place
    so_library *l = NULL;
    so_dead *dead = so_alloc(1, sizeof *dead);
    char *folder = dead ? so_join(s->data_folder, p->folder) : NULL;
    so_measure_end(s); // it holds ids of the old library
    if (p->server) so_send_changes(s, p); // their names are in the old one
    so_lock(&s->writing);
    if (folder) {
        so_enter(s);
        so_library_group(p->library);
        so_leave(s);
        so_library_write(p->library, true); // its result does not matter: so_library_leave checks that everything is on the disk
        if (so_library_leave(p->library) && open_library(p, folder, &l)) l = NULL;
        if (l && so_library_broken(l)) { so_library_close(l); l = NULL; }
    }
    so_enter(s);
    if (l) {
        *dead = (so_dead){ .next = s->dead, .library = p->library };
        so_library_on_change(p->library, NULL, NULL, NULL); // it is closed later, when the place may be gone
        s->dead = dead;
        p->library = l;
        if (p->server) {
            so_library_on_change(l, library_changed, keep_untold, p);
            p->unsaved = p->untold = true;
            p->told_count = 0; /* their names are in the old one */
        }
        for (u32 i = 0; i < SO_UNDO; i++) if (s->undo[i].what == UNDO_LIBRARY) s->undo[i].number = 0;
        s->scan_wanted = true; // for what did not get in
        // The app has to load everything again each time, so this happens less and less often until a scan ends well.
        s->mend_wait = SO_MIN(SO_MAX(s->mend_wait * 2, MEND_EVERY), 3600000.0);
        so_emit(s, SOTTO_EVENT_SOURCE, SOTTO_NOTHING, 0, 0);
        so_poke(s, DO_SCAN | DO_INDEX | DO_WAITING);
    }
    if (s->measure) so_poke(s, DO_MEASURE);
    so_leave(s);
    so_unlock(&s->writing);
    if (!l) so_free(dead);
    else if (!p->rebuilt) so_forget_lost(s);
    so_free(folder);
}

bool so_setting_is_of(const so_setting *t, char group, const char *folder) { // the name of the folder comes after the first space of the key
    const char *space = t->key[0] == group && folder ? strchr(t->key, ' ') : NULL;
    return t->key[0] == group && (!folder || (space && !strcmp(space + 1, folder)));
}
void so_forget_settings(sotto *s, char group, const char *folder) { // with the lock. folder NULL: the whole group
    for (so_setting *t = s->settings, *next; t; t = next) {
        next = t->next;
        if (so_setting_is_of(t, group, folder)) so_set_setting(s, group, t->key + 1, NULL, 0);
    }
}

void so_save_waiting(sotto *s, so_place *p) { // saves what the server has not been told yet, if that has changed
    u8 *bytes = NULL;
    size_t size = 0;
    so_enter(s);
    u32 told = p->telling ? 0 : p->told_count; // so_server_waiting covers all of these now
    bool unsaved = p->unsaved || told;
    p->unsaved = false;
    so_leave(s);
    if (!unsaved) return;
    bool ok = !so_server_waiting(p->server, &bytes, &size) && size < UINT32_MAX;
    // The mark covers what was sent from here, so the next sync does not take it for a change made elsewhere.
    const char *mark = so_server_mark(p->server), *text = size > 2 ? (const char *)bytes : "";
    so_enter(s);
    // This goes into the library and not into the settings: whenever the app is killed, a change and the note that the
    // server has not heard of it are saved together.
    if (mark) so_library_set_note(p->library, "mark", mark);
    if (ok) so_library_set_note(p->library, "waiting", text);
    if (ok) so_set_setting(s, 'w', p->folder, bytes, (u32)size); // a second copy, in case the library is damaged
    p->waits = !ok || *text;
    if (!ok || strcmp(so_library_note(p->library, "waiting"), text)) p->unsaved = true; // the next call tries again
    else if (told) {
        p->told_count -= told;
        memmove(p->told, p->told + told, p->told_count * sizeof *p->told);
        p->untold = true;
    }
    so_leave(s);
    so_free(bytes);
}
// Changes made a moment ago are not sent any more, but kept for the next time. A sync that still ran would not know of
// them and would undo them, so it is stopped.
void so_place_leave(so_place *p) {
    if (p->server) so_server_quiet(p->server);
    if (p->server && !p->forget && p->change_count) so_send_changes(p->home, p);
    if (p->server && !p->forget) so_save_waiting(p->home, p);
    break_sync(p);
}
void so_place_close(so_place *p) {
    sotto *s = p->home;
    if (!p->forget) so_delete_removed(p, true);
    if (p->streams) so_streams_close(p->streams); // before the server, as streams point into it
    so_place_leave(p);
    so_server_free(p->server);
    if (p->library && !p->forget) so_save_mine(p);
    if (p->library) so_library_close(p->library);
    if (p->forget && p->folder) so_account_delete(s, p->folder, true);
    for (u32 i = 0; i < p->word_count; i++) { so_free(p->words[i]->text.lines); so_free(p->words[i]); }
    for (so_wanted *w; (w = p->wanted);) { p->wanted = w->next; so_free(w); }
    so_table_free(&p->wanted_by_name);
    so_free(p->words);
    sotto_free_list(p->here);
    so_free(p->changes);
    so_free(p->told);
    so_pool_free(p->untold_keys);
    so_free(p->find);
    so_free(p->looks);
    so_login_free(&p->login);
    so_free(p->folder);
    so_free(p);
}
