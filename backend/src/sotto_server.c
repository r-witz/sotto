// The source in use: changes that go to its server, pictures, lyrics, and its files, played and downloaded. The
// requests themselves are made in server*.c, and stream.c loads the files. On the core thread, without the lock, unless
// noted.
#include "sotto_in.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// ---- Servers ----
static void net_wake(void *user) { sotto *s = user; so_enter(s); so_poke(s, DO_LOOK); so_leave(s); }
bool so_need_net(sotto *s) {
    if (s->net) return true;
    sotto_host host = s->host;
#if defined(SO_CURL)
    if (!host.http && (s->curl = so_curl_new())) so_curl_host(s->curl, &host);
#endif
    so_net *net = host.http ? so_net_new(&host, net_wake, s) : NULL;
#if defined(SO_CURL)
    if (s->curl && net) so_curl_answers(s->curl, net);
#endif
    so_enter(s);
    __atomic_store_n(&s->net, net, __ATOMIC_RELEASE); // read without the lock by net_of in sotto_calls.c
    so_leave(s);
    return net != NULL;
}

void so_send_changes(sotto *s, so_place *p) {
    so_enter(s);
    p->telling++;
    so_leave(s);
    for (;;) {
        so_enter(s);
        so_changed *all = p->changes;
        u32 count = p->change_count;
        if (count && so_reserve(&p->told, &p->told_room, (u64)p->told_count + count)) {
            memcpy(p->told + p->told_count, all, count * sizeof *all);
            p->told_count += count;
        }
        p->changes = NULL;
        p->change_count = p->change_room = 0;
        if (!count) p->telling--;
        so_leave(s);
        if (!count) { so_free(all); return; }
        for (u32 i = 0; i < count; i++) {
            const so_changed *c = &all[i];
            bool repeated = false; // a later change says the same, or more
            for (u32 j = i + 1; j < count && !repeated; j++)
                repeated = c->type == all[j].type && c->id == all[j].id && c->kind == all[j].kind && c->type != SO_CHANGE_PLAYED;
            // Deleted and restored before the server heard of either: nothing was deleted.
            for (u32 j = i + 1; j < count && !repeated && c->type == SO_CHANGE_PLAYLIST_GONE; j++)
                repeated = all[j].type == SO_CHANGE_PLAYLIST_NEW && all[j].id == c->id;
            if (repeated) continue;
            if (c->type == SO_CHANGE_PLAYED) { so_server_played(p->server, c->key, so_date()); continue; }
            if (c->type == SO_CHANGE_LIKE) {
                sotto_track t = { 0 };
                sotto_album a = { 0 };
                so_enter(s);
                if (c->kind == SOTTO_TRACK) so_library_tracks(p->library, &c->id, 1, &t); else so_library_albums(p->library, &c->id, 1, &a);
                so_leave(s);
                if (t.id || a.id) so_server_like(p->server, c->kind, c->key, t.liked || a.liked);
                continue;
            }
            // The deletion was undone. If the server was already asked to delete the playlist, it becomes a new one
            // there; otherwise it is still the same one.
            bool kept = false;
            for (u32 j = 0; j < i && !kept; j++) kept = c->type == SO_CHANGE_PLAYLIST_NEW && all[j].type == SO_CHANGE_PLAYLIST_GONE && all[j].id == c->id;
            kept = kept || (c->type == SO_CHANGE_PLAYLIST_NEW && c->key && *c->key && so_server_playlist_back(p->server, c->key));
            char own[16];
            snprintf(own, sizeof own, "+%u", c->id);
            so_enter(s);
            sotto_playlist list = { 0 };
            so_library_playlists(p->library, &c->id, 1, &list);
            if (list.id && c->type == SO_CHANGE_PLAYLIST_NEW && !kept) so_library_playlist_key(p->library, c->id, SO_STR(""));
            const char *now = so_library_key(p->library, SOTTO_PLAYLIST, c->id), *key = *now ? now : !list.id && c->key && *c->key ? c->key : own;
            if (c->type == SO_CHANGE_PLAYLIST_GONE && c->key && *c->key) key = c->key;
            bool whole = key == own; // it is new at the server, so everything is sent: after damage, earlier changes to it may be lost
            sotto_list *tracks = c->type == SO_CHANGE_PLAYLIST_TITLE && !whole ? NULL :
                so_library_list(p->library, SOTTO_TRACK, SOTTO_PLAYLIST, c->id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
            const char **keys = tracks ? so_alloc(tracks->count, sizeof *keys) : NULL;
            for (u32 j = 0; keys && j < tracks->count; j++) keys[j] = so_library_key(p->library, SOTTO_TRACK, tracks->ids[j]);
            so_leave(s);
            if (c->type == SO_CHANGE_PLAYLIST_GONE || !list.id) so_server_playlist_gone(p->server, key);
            else if (keys || (c->type == SO_CHANGE_PLAYLIST_TITLE && !whole))
                so_server_playlist(
                    p->server, key, c->type == SO_CHANGE_PLAYLIST_TRACKS && !whole ? NULL : list.title, keys, tracks ? tracks->count : 0, NULL, NULL);
            so_free(keys);
            sotto_free_list(tracks);
        }
        so_free(all);
    }
}

// The problem of an answer that should be a picture. What is kept as a picture must be one, or the cover is never asked
// for again.
static i32 cover_problem(const so_answer *a) {
    if (a->problem == SOTTO_NOT_FOUND && !so_from_server(a)) return SOTTO_SERVER;
    const char *b = a->body;
    bool text = a->size && ((*b >= ' ' && *b < 127) || *b == '\n' || *b == '\r' || *b == '\t') &&
        !(a->size >= 4 && (!memcmp(b, "GIF8", 4) || !memcmp(b, "RIFF", 4) || !memcmp(b, "BM", 2)));
    if (a->problem || (a->size && !text)) return a->problem;
    // A refusal in JSON, or some other page, such as the login page of a hotel.
    return a->size && *(const char *)a->body == '{' ? so_told_in(a->body, a->size) : SOTTO_SERVER;
}
static void fetched(void *user, const so_answer *a) {
    so_fetch *f = user;
    for (so_fetch **p = &f->home->fetching; *p; p = &(*p)->next) if (*p == f) { *p = f->next; break; }
    so_pictures_give(f->home->pictures, f->key, f->side, cover_problem(a), a->body, a->size);
    so_free(f->from);
    so_free(f);
}
static void answered(void *user, const so_answer *a) {
    const so_fetch *f = user;
    so_place *p = f->home->place;
    bool good = !cover_problem(a), lost = (a->problem == SOTTO_NO_CONNECTION && a->status != 429) || a->problem == SOTTO_NOT_TRUSTED;
    if (f->source == p->seed && (good || lost)) so_heard_of(p, good, 0);
    fetched(user, a);
}
static void fetch_pictures(sotto *s, so_place *p) {
    so_enter(s);
    so_fetch *all = s->fetches;
    s->fetches = NULL;
    so_leave(s);
    for (so_fetch *f; (f = all);) {
        all = f->next;
        char *url = p->server && f->source == p->seed ? so_server_cover_url(p->server, f->from, f->side) : NULL;
        f->next = s->fetching; // only this thread uses the list
        s->fetching = f;
        if (!url || !so_net_get(s->net, url, so_server_cover_headers(p->server), answered, f)) fetched(f, &(so_answer){ .problem = SOTTO_NO_CONNECTION });
        so_forget_text(url); // the address may contain a token
    }
}

static void find_online(so_place *p) { // what the app searched for or opened
    for (;;) {
        u32 kind = 0;
        const char *key = NULL;
        so_enter(p->home);
        char *text = p->find;
        p->find = NULL;
        if (p->look_count) { kind = p->looks[--p->look_count].kind; key = p->looks[p->look_count].key; }
        so_leave(p->home);
        if (text) so_server_find(p->server, text);
        if (key) so_server_look(p->server, kind, key);
        so_free(text);
        if (!text && !key) return;
    }
}

static void got_lyrics(void *user, i32 problem, so_str text) {
    so_words *w = user; // the block belongs to the place, which stops its server before it is freed
    so_place *p = w->place;
    sotto *s = p->home;
    so_enter(s);
    if (!problem && !text.size) problem = SOTTO_NOT_FOUND;
    if (!problem) problem = so_lyrics_parse(text, &w->text);
    if (!problem) so_library_set_lyrics(p->library, w->track, text);
    w->state = problem ? problem : 1;
    w->at = so_now();
    if (p == s->place) so_emit(s, SOTTO_EVENT_LYRICS, SOTTO_TRACK, w->track, 0);
    so_leave(s);
}
static void fetch_lyrics(sotto *s, so_place *p) {
    for (;;) {
        so_words *w = NULL;
        const char *key = NULL;
        so_enter(s);
        for (u32 i = p->word_count; i-- && !w;) if (!p->words[i]->state && !p->words[i]->at) w = p->words[i];
        if (w) { w->at = 1; key = so_library_key(p->library, SOTTO_TRACK, w->track); } // asked for
        so_leave(s);
        if (!w) return;
        if (p->server) so_server_lyrics(p->server, key, got_lyrics, w); else got_lyrics(w, SOTTO_NOT_FOUND, SO_STR(""));
    }
}

// The setting of a download that is not finished: "k17 navidrome-0123...", the track and the folder of the account.
static void keep_name(char out[80], sotto_id track, const char *folder) { snprintf(out, 80, "%u %s", track, folder); }
static char *track_url(void *user) { const so_wanted *w = user; return so_server_track_url(w->place->server, w->key, w->kbps); }

static u64 name_of(const so_place *p, const char *key, u32 kbps) { return so_hash(key, strlen(key), p->seed + kbps); }
// Returns the block for a track in one quality. It is always the same block, as streams keep a pointer to it. With the
// lock.
static so_wanted *want(so_place *p, sotto_id track, u32 kbps) {
    const char *key = so_library_key(p->library, SOTTO_TRACK, track);
    if (!key || !*key) return NULL;
    u64 name = name_of(p, key, kbps);
    so_wanted *w = (so_wanted *)so_table_at(&p->wanted_by_name, name);
    if (w || !(w = so_alloc(1, sizeof *w))) return w;
    // The block may outlive the library, which can be opened again.
    if (!(key = so_pool_intern(p->home->pool, so_str_of(key)))) { so_free(w); return NULL; }
    sotto_track t = { 0 };
    so_library_tracks(p->library, &track, 1, &t);
    // An estimate that leaves out the cover inside the file, which is good enough.
    *w = (so_wanted){ { NULL, name }, p->wanted, p, key, kbps, track, (u64)t.format.kbps * t.length / 8, false, 0 };
    if (!so_table_add(&p->wanted_by_name, &w->link)) { so_free(w); return NULL; }
    return p->wanted = w;
}
static so_stream_from from_of(so_wanted *w) { return (so_stream_from){ w->link.hash, track_url, so_server_headers(w->place->server), w, w->size, so_server_online(w->place->server) }; }

void so_stream_changed(void *user, u64 name) { // from any thread
    so_place *p = place_of(user);
    sotto *s = p->home;
    so_stream_state state;
    so_stream_get(p->streams, name, &state);
    so_enter(s);
    const so_wanted *w = (so_wanted *)so_table_at(&p->wanted_by_name, name);
    if (state.problem == SOTTO_NO_SPACE) so_make_room(s);
    if (w && w->keep) {
        double now = so_now();
        bool over = state.kept || (!state.running && state.problem);
        if (state.kept) {
            char id[80];
            keep_name(id, w->track, p->folder);
            so_library_set_here(p->library, w->track, true);
            so_set_setting(s, 'k', id, NULL, 0);
            so_changed_something(s);
        }
        if (over || now - s->keep_told_at > 250) { s->keep_told_at = now; so_emit(s, SOTTO_EVENT_DOWNLOADS, SOTTO_TRACK, w->track, 0); }
    }
    so_leave(s);
}

static void keep_it(so_place *p, const so_stream_from *from) {
    char path[4];
    so_stream_keep(p->streams, from);
    if (so_stream_kept(p->streams, from->name, path, 0)) so_stream_changed(p, from->name); // the file is here already, and nobody else will report it
}
// The files of removed downloads stay until the removal can no longer be undone, so that undoing needs no connection. A
// setting names each of them, with the track, in case the app is killed before.
double so_removal_lasts = 600000;
static void removed_name(char out[80], u64 name, const char *folder) { snprintf(out, 80, "%016llx %s", (unsigned long long)name, folder); }
static void set_removed(so_wanted *w, u32 removal) { // with the lock
    char name[80], track[12];
    if (w->removal == removal) return;
    w->removal = removal;
    removed_name(name, w->link.hash, w->place->folder);
    so_set_setting(w->place->home, 'd', name, removal ? track : NULL, removal ? (u32)snprintf(track, sizeof track, "%u", w->track) : 0);
}
void so_delete_removed(so_place *p, bool all) {
    sotto *s = p->home;
    if (!p->streams) return;
    so_enter(s);
    so_wanted *w = p->wanted;
    so_leave(s);
    for (; w; w = w->next) {
        so_lock(&s->order); // nobody may want this file back while it is deleted
        so_enter(s);
        bool gone = w->removal != 0;
        for (u32 i = 0; i < SO_UNDO && !all; i++) gone &= !(s->undo[i].number && s->undo[i].what == UNDO_DOWNLOAD && s->undo[i].inner == w->removal);
        so_leave(s);
        if (gone) {
            so_stream_drop(p->streams, w->link.hash);
            so_enter(s);
            set_removed(w, 0);
            so_leave(s);
        }
        so_unlock(&s->order);
    }
}
static void delete_old_removed(sotto *s, so_place *p) { // what was removed before the last start
    u64 *names = NULL;
    u32 count = 0, room = 0;
    so_lock(&s->order); // as above
    so_enter(s);
    for (so_setting *t = s->settings, *next; t; t = next) {
        next = t->next;
        if (!so_setting_is_of(t, 'd', p->folder) || t->size >= 12 || !so_reserve(&names, &room, (u64)count + 1)) continue;
        char track[12] = "";
        memcpy(track, t->value, t->size);
        sotto_track of;
        sotto_id id = (sotto_id)strtoul(track, NULL, 10);
        u64 name = strtoull(t->key + 1, NULL, 16);
        const so_wanted *w = (so_wanted *)so_table_at(&p->wanted_by_name, name);
        if (w && w->removal) continue; // this can still be undone
        // It is here again if the app was killed right after the user wanted it back.
        if (!so_library_tracks(p->library, &id, 1, &of) || !of.here || name_of(p, so_library_key(p->library, SOTTO_TRACK, id), 0) != name) names[count++] = name;
        so_set_setting(s, 'd', t->key + 1, NULL, 0);
    }
    so_leave(s);
    for (u32 i = 0; i < count; i++) so_stream_drop(p->streams, names[i]);
    so_unlock(&s->order);
    so_free(names);
}
static void take_back(so_wanted *w) { // with the lock
    char name[80];
    set_removed(w, 0);
    keep_name(name, w->track, w->place->folder);
    w->keep = true;
    so_set_setting(w->place->home, 'k', name, "", 0); // the download goes on after a restart
}
bool so_keep_again(sotto *s, u32 removal, u32 kind, sotto_id id) { // holding `order`
    bool any = false;
    so_enter(s);
    so_place *p = so_hold(s);
    so_wanted *w = p->wanted;
    so_leave(s);
    for (; w; w = w->next) {
        so_enter(s);
        bool mine = w->removal == removal;
        if (mine) take_back(w);
        so_leave(s);
        if (!mine) continue;
        so_stream_from from = from_of(w);
        keep_it(p, &from);
        any = true;
    }
    if (any) { so_enter(s); so_emit(s, SOTTO_EVENT_DOWNLOADS, kind, id, 0); so_leave(s); }
    so_drop(p);
    return any;
}
u32 so_keep(sotto *s, u32 kind, sotto_id id, bool keep) { // holding `order`. Returns the number of the removal, or 0
    u32 changed = 0;
    so_enter(s);
    u32 removal = keep ? 0 : ++s->removals ? s->removals : ++s->removals;
    so_place *p = so_hold(s);
    sotto_list *tracks = p->streams ? so_tracks_of(p->library, kind, id) : NULL;
    so_leave(s);
    for (u32 i = 0; tracks && i < tracks->count; i++) {
        sotto_track t;
        char name[80];
        keep_name(name, tracks->ids[i], p->folder);
        so_enter(s);
        so_wanted *w = so_library_tracks(p->library, &tracks->ids[i], 1, &t)
            && (keep ? !t.here : t.here || so_get_setting(s, 'k', name, NULL)) ? want(p, t.id, 0) : NULL;
        bool stays = false;
        if (w && keep) take_back(w);
        else if (w) {
            stays = t.here && !s->commits_failed; // the user may be making room on a full disk
            w->keep = false;
            so_set_setting(s, 'k', name, NULL, 0);
            set_removed(w, removal);
            so_library_set_here(p->library, t.id, false);
        }
        changed += w != NULL;
        so_leave(s);
        if (!w || stays) continue;
        so_stream_from from = from_of(w);
        if (!keep) so_stream_drop(p->streams, w->link.hash); else keep_it(p, &from);
    }
    sotto_free_list(tracks);
    if (changed) {
        so_enter(s);
        so_emit(s, SOTTO_EVENT_DOWNLOADS, kind, id, 0);
        if (!keep && s->commits_failed) { s->commit_at = so_now() + 300; so_poke(s, DO_LOOK); } // the disk may have room now, so save again soon
        so_leave(s);
    }
    so_drop(p);
    return changed ? removal : 0;
}
void so_keep_state(sotto *s, u32 kind, sotto_id id, sotto_download_state *out) {
    so_enter(s);
    so_place *p = so_hold(s);
    bool all = kind == SOTTO_EVERYTHING;
    sotto_list *tracks = p->streams && !all ? so_tracks_of(p->library, kind, id) : NULL;
    so_leave(s);
    // SOTTO_EVERYTHING stands for all downloads that run now, any other kind for all of its tracks.
    const so_wanted *next = NULL; // safe without the lock: new blocks go in front, and none is freed
    for (u32 i = 0; p->streams && (all || (tracks && i < tracks->count)); i++) {
        sotto_track t = { 0 };
        so_enter(s);
        const so_wanted *w = NULL;
        if (all) {
            for (w = i ? next : p->wanted; w && !w->keep; w = w->next) {}
            if (w) { so_library_tracks(p->library, &w->track, 1, &t); next = w->next; }
        } else so_library_tracks(p->library, &tracks->ids[i], 1, &t);
        u64 name = w ? w->link.hash : t.id ? name_of(p, so_library_key(p->library, SOTTO_TRACK, t.id), 0) : 0;
        if (!w) w = (so_wanted *)so_table_at(&p->wanted_by_name, name);
        bool keep = w && w->keep, over = all && !w;
        so_leave(s);
        if (over) break;
        if (!name || (all && t.here)) continue;
        // Only the files of running downloads are looked at. The others count with their estimated size, so that the
        // progress goes from nothing to everything.
        so_stream_state state = { 0 };
        if (keep && !t.here) so_stream_get(p->streams, name, &state);
        if (!state.size) state.size = (u64)t.length * t.format.kbps / 8;
        out->tracks++;
        out->done += t.here;
        out->bytes += state.size;
        out->bytes_done += t.here ? state.size : SO_MIN(state.done, state.size);
        out->running |= keep && !t.here && !state.problem;
        if (state.problem && keep) out->problem = state.problem == SOTTO_NOT_FOUND && p->away ? p->away : state.problem;
    }
    sotto_free_list(tracks);
    so_enter(s);
    out->waiting = out->running && s->metered;
    so_leave(s);
    so_drop(p);
}
// The server has another file for this track. The old one is removed here, in every quality that may have been played,
// and a download is made again.
void so_replaced(sotto *s, so_place *p, sotto_id id) {
    so_enter(s);
    sotto_track t;
    bool here = so_library_tracks(p->library, &id, 1, &t) && t.here;
    so_wanted *w = here ? want(p, id, 0) : NULL;
    if (w) {
        char keep[80];
        keep_name(keep, id, p->folder);
        w->keep = true;
        so_set_setting(s, 'k', keep, "", 0);
        so_library_set_here(p->library, id, false);
        so_changed_something(s);
    }
    u32 rates[] = { 0, s->sound.quality, s->sound.quality_mobile };
    u64 names[SO_LEN(rates)];
    for (u32 i = 0; i < SO_LEN(rates); i++) names[i] = name_of(p, so_library_key(p->library, SOTTO_TRACK, id), rates[i]);
    so_leave(s);
    if (!here || w) so_stream_stale(p->streams, names[0]);
    for (u32 i = 1; i < SO_LEN(rates); i++) if (rates[i]) so_stream_stale(p->streams, names[i]);
    if (w) { so_stream_from from = from_of(w); keep_it(p, &from); }
}
static void go_on_keeping(sotto *s, so_place *p) { // goes on with downloads that were not finished when the app was closed
    if (!p->streams) return;
    delete_old_removed(s, p);
    sotto_id *ids = NULL;
    u32 count = 0, room = 0;
    so_enter(s);
    for (const so_setting *t = s->settings; t; t = t->next)
        if (so_setting_is_of(t, 'k', p->folder) && so_reserve(&ids, &room, (u64)count + 1)) ids[count++] = (sotto_id)strtoul(t->key + 1, NULL, 10);
    so_leave(s);
    for (u32 i = 0; i < count; i++) {
        char id[80];
        keep_name(id, ids[i], p->folder);
        so_enter(s);
        so_wanted *w = so_get_setting(s, 'k', id, NULL) ? want(p, ids[i], 0) : NULL; // unless it was cancelled meanwhile
        if (w) w->keep = true;
        so_leave(s);
        if (w) { so_stream_from from = from_of(w); keep_it(p, &from); }
    }
    so_free(ids);
}

// Checks the files of the downloads, for a few ms in each turn. One may be missing without the library knowing it: the
// app was killed before that was saved, or somebody deleted the file.
static void look_at_files(sotto *s, so_place *p, bool begin) {
    so_enter(s);
    if (begin) {
        sotto_free_list(p->here);
        p->here = p->streams && !p->away ? so_library_list(p->library, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_HERE, "") : NULL;
        p->looked = 0;
    }
    for (double end = so_now() + 4; p->here && p->looked < p->here->count && so_now() < end; p->looked++) {
        sotto_id track = p->here->ids[p->looked];
        const char *key = so_library_key(p->library, SOTTO_TRACK, track);
        if (!key) continue;
        u64 name = name_of(p, key, 0);
        so_leave(s);
        bool gone = so_stream_look(p->streams, name) == SOTTO_NOT_FOUND;
        so_enter(s);
        if (!gone) continue;
        so_library_set_here(p->library, track, false);
        so_emit(s, SOTTO_EVENT_DOWNLOADS, SOTTO_TRACK, track, 0);
        so_save_soon(s);
    }
    if (p->here && p->looked < p->here->count) so_poke(s, DO_FILES);
    else { sotto_free_list(p->here); p->here = NULL; }
    so_leave(s);
}

// After a damaged library was filled again: finds out which files are here, goes on with unfinished downloads and
// cleans up the queue.
void so_know_again(sotto *s, so_place *p) {
    so_enter(s);
    sotto_list *all = p->streams ? so_library_list(p->library, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "") : NULL;
    so_leave(s);
    for (u32 i = 0; all && i < all->count; i++) {
        char path[4];
        so_enter(s);
        const char *key = so_library_key(p->library, SOTTO_TRACK, all->ids[i]);
        u64 name = name_of(p, key, 0);
        so_leave(s);
        if (!so_stream_kept(p->streams, name, path, 0)) continue;
        so_enter(s);
        so_library_set_here(p->library, all->ids[i], true);
        so_leave(s);
    }
    sotto_free_list(all);
    go_on_keeping(s, p);
    if (p == s->place) so_forget_lost(s); // only this thread changes s->place
}

typedef struct so_io { sotto *home; void *file; so_place *place; ae_io inner; const volatile bool *stop; } so_io;
static int64_t io_read(void *user, uint64_t offset, void *buffer, size_t size) {
    so_io *io = user;
    if (io->inner.read) return io->inner.read(io->inner.user, offset, buffer, size);
    if (io->stop && so_flagged(io->stop)) return -1;
    return io->home->files->read(io->home->host.user, io->file, offset, buffer, size);
}
static void io_interrupt(void *user, int on) { so_io *io = user; if (io->inner.interrupt) io->inner.interrupt(io->inner.user, on); }
static void io_close(void *user) {
    so_io *io = user;
    if (io->inner.close) io->inner.close(io->inner.user);
    if (io->file) io->home->files->close(io->home->host.user, io->file);
    so_drop(io->place);
    so_free(io);
}
static i32 problem_of(ae_result r) {
    switch (r) {
    case AE_OK: return SOTTO_OK;
    case AE_ERR_MEMORY: return SOTTO_NO_MEMORY;
    case AE_ERR_IO: return SOTTO_NOT_FOUND;
    case AE_ERR_UNSUPPORTED: case AE_ERR_LIMIT: return SOTTO_NOT_SUPPORTED;
    default: return SOTTO_BAD_FILE;
    }
}
// Opens any file of the host or the system, through sotto_files. stop may be NULL; when it becomes true, reading fails.
i32 so_open_local(sotto *s, const char *path, const volatile bool *stop, ae_source **out) {
    so_io *io = so_alloc(1, sizeof *io);
    u64 size = 0;
    if (!io) return SOTTO_NO_MEMORY;
    errno = 0;
    *io = (so_io){ .home = s, .stop = stop, .file = s->files->open(s->host.user, path, &size) };
    if (!io->file) { // EAGAIN: a web page may still be reading a folder that it remembers
        bool later = s->manual && errno == EAGAIN;
        so_free(io);
        return later ? SO_OPEN_NOT_YET : SOTTO_NOT_FOUND;
    }
    return problem_of(ae_source_open_io(&(ae_io){ io, io_read, size, io_close, NULL }, out));
}

// The tags of some files only allow a guess at the length. The engine knows it once it has opened or read the file.
void so_correct_length(so_place *p, sotto_id track, u32 told, const ae_source *source) {
    ae_info i;
    ae_source_info(source, &i);
    if (!i.frames_exact || !i.rate || i.frames > (u64)i.rate * 4000000) return;
    u32 ms = (u32)(i.frames * 1000 / i.rate);
    if (ms <= told + 500 && told <= ms + 500) return; // too small a difference to notice
    so_enter(p->home);
    so_library_set_length(p->library, track, ms);
    so_changed_something(p->home);
    so_emit(p->home, SOTTO_EVENT_LIBRARY, SOTTO_NOTHING, 0, 0);
    so_leave(p->home);
}

// On a thread of the player, which holds a reference to the place.
i32 so_place_sound(so_place *p, sotto_id track, const volatile bool *stop, so_sound_in *out) {
    sotto *s = p->home;
    sotto_track t;
    so_enter(s);
    bool found = so_library_tracks(p->library, &track, 1, &t);
    const char *key = found ? so_library_key(p->library, SOTTO_TRACK, track) : "";
    so_gain g = so_library_gain(p->library, track);
    u32 kbps = s->metered ? s->sound.quality_mobile : s->sound.quality;
    if (kbps && t.format.kbps && t.format.kbps <= kbps) kbps = 0; // the file itself is small enough
    so_wanted *whole = p->streams && found ? want(p, track, 0) : NULL, *w = p->streams && found && kbps ? want(p, track, kbps) : whole;
    so_leave(s);
    if (!found) return SOTTO_NOT_FOUND;
    *out = (so_sound_in){ .gain_track = g.track_gain, .gain_album = g.album_gain, .peak_track = g.track_peak, .peak_album = g.album_peak, .format = t.format };
    if (p->type == SOTTO_SOURCE_LOCAL) {
        i32 problem = so_open_local(s, key, NULL, &out->source);
        if (!problem) so_correct_length(p, track, t.length, out->source);
        return problem;
    }
    if (!w || !whole) return SOTTO_NO_MEMORY;
    char *path = so_alloc(4096, 1);
    i32 r = path && so_stream_kept(p->streams, whole->link.hash, path, 4096) ? problem_of(ae_source_open_path(path, &out->source)) : SOTTO_NOT_FOUND;
    so_free(path);
    if (!r) return r;
    so_io *io = so_alloc(1, sizeof *io);
    if (!io) return SOTTO_NO_MEMORY;
    so_stream_from from = from_of(w);
    if ((r = so_stream_io(p->streams, &from, stop, &io->inner))) { so_free(io); return r; }
    io->home = s;
    so_enter(s);
    p->refs++; // as long as the player reads from the file
    io->place = p;
    so_leave(s);
    out->converted = kbps != 0;
    out->remote = true;
    r = problem_of(ae_source_open_io(&(ae_io){ io, io_read, io->inner.size, io_close, io_interrupt }, &out->source));
    if (!r) so_stream_opened(&io->inner); // after a failure io is closed already
    return r == SOTTO_NOT_FOUND ? SOTTO_NO_CONNECTION : r; // the file is there, as its beginning came, but reading failed
}

static void prefetch(sotto *s, so_place *p) { // loads the next track while the radio is awake
    sotto_queue *q = p->streams ? so_player_queue(s->player) : NULL;
    if (q && q->current < q->count && q->current + 1 < q->count) {
        so_enter(s);
        sotto_track t;
        u32 kbps = s->metered ? s->sound.quality_mobile : s->sound.quality;
        so_wanted *w = so_library_tracks(p->library, &q->tracks[q->current + 1], 1, &t) && !t.here
            ? want(p, t.id, t.format.kbps && t.format.kbps <= kbps ? 0 : kbps) : NULL;
        so_leave(s);
        if (w) { so_stream_from from = from_of(w); so_stream_prefetch(p->streams, &from); }
    }
    sotto_free_queue(q);
}

void so_server_turn(sotto *s, u32 todo) {
    so_enter(s);
    bool out = s->sign_out != 0;
    so_leave(s);
    if (out) so_sign_out_turn(s, false);
    if (todo & DO_SIGN_IN) so_sign_in_turn(s);
    if (!(todo & (DO_SWITCH | DO_FILES | DO_CHANGES | DO_FETCH | DO_WAITING | DO_LYRICS | DO_PREFETCH | DO_DELETE | DO_FIND))) return;
    so_enter(s);
    so_place *p = so_hold(s);
    so_leave(s);
    if (p->server && todo & (DO_CHANGES | DO_SWITCH)) so_send_changes(s, p);
    if (todo & (DO_FETCH | DO_SWITCH)) fetch_pictures(s, p);
    if (todo & (DO_LYRICS | DO_SWITCH)) fetch_lyrics(s, p);
    if (p->server && todo & (DO_FIND | DO_SWITCH)) find_online(p);
    if (todo & DO_PREFETCH) prefetch(s, p);
    if (todo & DO_DELETE) so_delete_removed(p, false);
    if (todo & (DO_FILES | DO_SWITCH)) look_at_files(s, p, todo & DO_SWITCH);
    if (todo & DO_SWITCH) go_on_keeping(s, p);
    // In this turn, so that a save that is due now writes the change together with what the server has not been told of
    // it.
    if (p->server) so_save_waiting(s, p);
    so_drop(p);
}
