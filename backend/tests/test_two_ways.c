// Random changes in the app must reach the server, and changes on the server must reach the app: likes, playlists and
// plays, compared row by row.
// Environment: SEED, ROUNDS, TYPE (2 Navidrome, 3 Jellyfin, 4 Plex), SHOW=1 prints each change.
#include "app_server.h"
static u64 dice;
static u32 roll(u32 n) { dice = dice * 6364136223846793005ull + 1442695040888963407ull; return n ? (u32)(dice >> 33) % n : 0; }
static bool shown;
static so_line told; // the changes of this round
#define DID(...)                                                                                                                                               \
    do {                                                                                                                                                       \
        char t_[300];                                                                                                                                          \
        snprintf(t_, sizeof t_, __VA_ARGS__);                                                                                                                  \
        so_line_add(&told, "    ");                                                                                                                            \
        so_line_add(&told, t_);                                                                                                                                \
        so_line_add(&told, "\n");                                                                                                                              \
        if (shown) say("    %s", t_);                                                                                                                          \
    } while (0)

// ---- A library as text, one line per row, in the same form for the app and the server ----
typedef struct shot { bool liked[SIM_TRACKS], album[SIM_ALBUMS]; u32 plays[SIM_TRACKS], tracks; char *list[SIM_LISTS]; u32 lists; } shot;
static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void shot_free(shot *x) { for (u32 i = 0; i < x->lists; i++) so_free(x->list[i]); *x = (shot){ 0 }; }
static u32 number_in(const char *title) { while (*title && (*title < '0' || *title > '9')) title++; return (u32)atoi(title); }
static void add_number(so_line *t, u32 n) { // Jellyfin does not keep a track twice in a list: the first one counts
    char x[16];
    snprintf(x, sizeof x, " %u", n);
    size_t size = strlen(x);
    for (u32 i = 0; sim.type == SOTTO_SOURCE_JELLYFIN && i + size <= t->size; i++)
        if (!memcmp(t->at + i, x, size) && (i + size == t->size || t->at[i + size] == ' ')) return;
    so_line_add(t, x);
}
static u32 track_number(sotto *s, sotto_id id) { sotto_track t; return sotto_get_tracks(s, &id, 1, &t) ? number_in(t.title) : NONE; }
static shot shot_app(sotto *s, sotto_id *track, sotto_id *album) { // also fills in all ids, by their numbers on the server
    shot x = { 0 };
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; i < l->count; i++) {
        sotto_track t; sotto_album a;
        sotto_get_tracks(s, &l->ids[i], 1, &t);
        u32 n = number_in(t.title);
        if (n >= SIM_TRACKS) continue;
        x.tracks++;
        x.liked[n] = t.liked;
        x.plays[n] = t.plays;
        if (track) { track[n] = t.id; album[n / SIM_IN_ALBUM] = t.album; }
        if (n % SIM_IN_ALBUM == 0 && sotto_get_albums(s, &t.album, 1, &a)) x.album[n / SIM_IN_ALBUM] = a.liked;
    }
    sotto_free_list(l);
    l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; i < l->count; i++) {
        sotto_playlist p;
        if (!sotto_get_playlists(s, &l->ids[i], 1, &p) || !*p.title) continue; // the list of liked tracks
        so_line t = { 0 };
        so_line_add(&t, p.title); so_line_add(&t, ":");
        sotto_list *in = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, l->ids[i], SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
        for (u32 k = 0; k < in->count; k++) add_number(&t, track_number(s, in->ids[k]));
        sotto_free_list(in);
        x.list[x.lists++] = so_line_take(&t);
    }
    sotto_free_list(l);
    qsort(x.list, x.lists, sizeof *x.list, by_text);
    return x;
}
static shot shot_server(void) {
    shot x = { .tracks = SIM_TRACKS };
    for (u32 i = 0; i < SIM_TRACKS; i++) { x.liked[i] = sim.liked[i]; x.plays[i] = (u32)sim.plays[i]; }
    memcpy(x.album, sim.album_liked, sizeof x.album);
    for (u32 i = 0; i < SIM_LISTS; i++) if (sim.lists[i].id) {
        so_line t = { 0 };
        so_line_add(&t, sim.lists[i].title); so_line_add(&t, ":");
        for (u32 k = 0; k < sim.lists[i].count; k++) add_number(&t, sim.lists[i].at[k].track);
        x.list[x.lists++] = so_line_take(&t);
    }
    qsort(x.list, x.lists, sizeof *x.list, by_text);
    return x;
}
static bool hush;
static u32 differ(const shot *is, const shot *should, const char *where, bool albums) { // returns the number of differences
    u32 n = 0;
    char t[400];
    #define ROW(...) do { snprintf(t, sizeof t, __VA_ARGS__); if (n++ < 6 && !hush) say("  %s: %s", where, t); } while (0)
    if (is->tracks != should->tracks) ROW("%u tracks, not %u", is->tracks, should->tracks);
    for (u32 i = 0; i < SIM_TRACKS; i++) {
        if (is->liked[i] != should->liked[i]) ROW("track %u is %sliked", i, is->liked[i] ? "" : "not ");
        if (is->plays[i] != should->plays[i]) ROW("track %u: %u plays, not %u", i, is->plays[i], should->plays[i]);
        if (albums && i < SIM_ALBUMS && is->album[i] != should->album[i]) ROW("album %u is %sliked", i, is->album[i] ? "" : "not ");
    }
    for (u32 a = 0, b = 0; a < is->lists || b < should->lists;) {
        int c = a == is->lists ? 1 : b == should->lists ? -1 : strcmp(is->list[a], should->list[b]);
        if (c < 0) ROW("list too many: %.150s", is->list[a]);
        if (c > 0) ROW("list missing:  %.150s", should->list[b]);
        a += c <= 0; b += c >= 0;
    }
    return n;
}

// ---- Changes ----
static flac music; // real music, because the simulated servers send none
static void real_music(sim_reply *r) {
    if (r->problem || r->size < 4 || memcmp(r->body, "fLaC", 4)) return;
    so_free(r->body);
    r->body = so_resize(NULL, music.size, 1);
    memcpy(r->body, music.at, music.size);
    r->size = (u32)music.size;
}
static u32 plays_of(sotto *s, sotto_id id) { sotto_track t; return sotto_get_tracks(s, &id, 1, &t) ? t.plays : 0; }
static u32 heard;
static void listen(front *f, sotto_id id, u32 n) { // plays one track until it counts as played
    u32 before = plays_of(f->s, id);
    double end = so_now() + 5000; // the player has a clock of its own
    sotto_play_tracks(f->s, &id, 1, 0, 0, SOTTO_EVERYTHING, 0);
    while (plays_of(f->s, id) == before && so_now() < end) { turn(f, 1); usleep(2000); }
    CHECK(plays_of(f->s, id) == before + 1, "track %u was played, and has %u plays, before it %u", n, plays_of(f->s, id), before);
    sotto_set_playing(f->s, 0);
    heard += plays_of(f->s, id) != before;
    DID("app: track %u heard: %u plays, were %u", n, plays_of(f->s, id), before);
}
static sotto_id track_id[SIM_TRACKS], album_id[SIM_ALBUMS];
static u32 undo[64], undos, names;
static void can_undo(u32 n) { if (n) undo[undos++ % SO_LEN(undo)] = n; }
static sotto_id some_list(sotto *s, u32 *tracks, char title[200]) { // a list that can be changed; 0: none
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_id found = 0;
    for (u32 i = roll(l->count), k = 0; k < l->count && !found; k++) {
        sotto_playlist p;
        if (sotto_get_playlists(s, &l->ids[(i + k) % l->count], 1, &p) && *p.title && p.can_edit) {
            found = p.id;
            *tracks = p.tracks;
            snprintf(title, 200, "%s", p.title);
        }
    }
    sotto_free_list(l);
    return found;
}
static bool in_list(sotto *s, sotto_id list, sotto_id track) {
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, list, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    bool there = false;
    for (u32 i = 0; i < l->count; i++) there |= l->ids[i] == track;
    sotto_free_list(l);
    return there;
}
static void change_app(sotto *s, bool albums) {
    char name[200];
    u32 tracks = 0, what = roll(11), n = roll(SIM_TRACKS), a = roll(SIM_ALBUMS);
    sotto_id list = what > 2 && what < 9 ? some_list(s, &tracks, name) : 0;
    if (what == 0) { i32 on = roll(3) > 0; can_undo(sotto_like(s, SOTTO_TRACK, track_id[n], on)); DID("app: track %u liked %d", n, on); }
    else if (what == 1 && albums) { i32 on = roll(3) > 0; can_undo(sotto_like(s, SOTTO_ALBUM, album_id[a], on)); DID("app: album %u liked %d", a, on); }
    else if (what == 2 || (what < 9 && !list)) {
        snprintf(name, sizeof name, "List %u", ++names);
        list = sotto_new_playlist(s, name);
        CHECK(list);
        DID("app: new '%s'", name);
        if (roll(4)) { can_undo(sotto_playlist_add(s, list, SOTTO_ALBUM, album_id[a])); DID("app: '%s' gets album %u", name, a); }
    } else if (what == 3) {
        DID("app: '%s' becomes 'List %u'", name, names + 1);
        snprintf(name, sizeof name, "List %u", ++names);
        can_undo(sotto_rename_playlist(s, list, name));
    } else if (what == 4) {
        can_undo(sotto_delete_playlist(s, list));
        DID("app: '%s' deleted", name);
    } else if (what < 7) {
        if (!in_list(s, list, track_id[n])) {
            can_undo(sotto_playlist_add(s, list, SOTTO_TRACK, track_id[n]));
            DID("app: '%s' gets %u", name, n);
        }
    } else if (what == 7 && tracks) {
        u32 at_ = roll(tracks), m = 1 + roll(SO_MIN(3u, tracks - at_));
        can_undo(sotto_playlist_remove(s, list, at_, m));
        DID("app: '%s' loses %u at %u", name, m, at_);
    } else if (what == 8 && tracks > 1) {
        u32 from = roll(tracks), to = roll(tracks);
        can_undo(sotto_playlist_move(s, list, from, to));
        DID("app: '%s' moves %u to %u", name, from, to);
    } else if (what > 8 && undos) {
        u32 k = roll(SO_MIN(undos, 4u)) + 1;
        i32 r = sotto_undo(s, undo[(undos - k) % SO_LEN(undo)]);
        DID("app: undo of the last but %u: %d", k - 1, r);
    }
}
static void change_server(bool albums) {
    u32 what = roll(9), n = roll(SIM_TRACKS), a = roll(SIM_ALBUMS), k = roll(SIM_LISTS);
    sim_list *p = NULL;
    for (u32 i = 0; i < SIM_LISTS && !p; i++) if (sim.lists[(i + k) % SIM_LISTS].id) p = &sim.lists[(i + k) % SIM_LISTS];
    if (what == 0) { sim.liked[n] = roll(3) > 0; DID("server: track %u liked %d", n, sim.liked[n]); }
    else if (what == 1 && albums) { sim.album_liked[a] = roll(3) > 0; DID("server: album %u liked %d", a, sim.album_liked[a]); }
    else if (what == 2) { sim.plays[n]++; DID("server: track %u played", n);
    } else if (what == 3 || !p) {
        char name[40];
        snprintf(name, sizeof name, "List %u", ++names);
        if ((p = list_new(name)))
            for (u32 i = 0; i < 10; i++) list_add(p, a * 10 + i);
        DID("server: new '%s' with album %u", name, a);
    } else {
        if (what == 4) { DID("server: '%s' becomes 'List %u'", p->title, names + 1); snprintf(p->title, sizeof p->title, "List %u", ++names); }
        if (what == 5) { DID("server: '%s' deleted", p->title); list_free(p); return; }
        if (what == 6) { for (u32 i = 0; i < p->count; i++) if (p->at[i].track == n) return; list_add(p, n); DID("server: '%s' gets %u", p->title, n); }
        if (what == 7 && p->count) { u32 i = roll(p->count); DID("server: '%s' loses the one at %u", p->title, i); list_out(p, i); }
        if (what == 8 && p->count > 1) {
            __typeof__(*p->at) t = p->at[0];
            memmove(p->at, p->at + 1, (p->count - 1) * sizeof t);
            p->at[p->count - 1] = t;
            DID("server: '%s' turns", p->title);
        }
        list_changed(p);
    }
}

// ---- Rounds ----
static void settle(front *f, u32 times) {
    sim.away = false; sim.refuse = 0;
    for (u32 i = 0; i < times; i++) { turn(f, 40); so_test_skip += 3600 * 1000; sotto_scan(f->s, 1); until_scanned(f); }
    turn(f, 40);
}
static u32 seed_ = 1, rounds_ = 40;
static void both(u32 type) {
    static const char *const who[] = { "app", "server", "both" }, *const when[] = { "online", "away", "refused", "closed at once", "closed while away" };
    dice = seed_ * 1000003ull + type;
    names = undos = 0;
    front f;
    front_init(&f);
    sim_begin(type);
    for (u32 i = 0; i < 6; i++) change_server(false);
    so_free(so_line_take(&told));
    sim.hold = true;
    sim.twist = real_music;
    if (!music.at) flac_make(&music, (const char *[]){ "TITLE=x", NULL }, NULL, 0, 1);
    char data[40];
    snprintf(data, sizeof data, "both%u", type);
    sotto *s = home = open_with(&f, at(data), true, far_host);
    sign_in_sim(&f);
    settle(&f, 1);
    sotto_source o;
    sotto_get_source(s, &o);
    bool albums = o.saves_albums;
    CHECK(o.type == type);
    u32 bad = 0, late = 0;
    for (u32 r = 0; r < rounds_ && bad < 4; r++) {
        u32 side = roll(5) / 2, how = roll(5), many = 1 + roll(6);
        undos = 0; // changes from before the last sync could be undone too, but the server may have changed the list since
        shot x = shot_app(s, track_id, album_id);
        shot_free(&x);
        if (shown) say("  round %u: %s, %s", r, who[side], when[how]);
        for (u32 i = 0; i < SIM_LISTS; i++) sim.lists[i].fresh = false; // Jellyfin loses a change only when it follows the previous one quickly
        sim.away = how == 1 || how == 4;
        sim.refuse = how == 2 ? 503 : 0;
        for (u32 i = 0; i < many; i++) {
            if (side != 1) { if (how % 3 == 0 && !roll(12)) { u32 n = roll(SIM_TRACKS / 3) * 3; listen(&f, track_id[n], n); } else change_app(s, albums); }
            if (side != 0) change_server(albums);
            if (how < 3 && roll(2)) turn(&f, 1 + roll(30));
        }
        shot want = side == 1 ? shot_server() : shot_app(s, NULL, NULL);
        if (how > 2) {
            // DROP: the server carried out the requests, but the answers are lost, so a new list or a play can be there
            // twice.
            if (getenv("DROP")) { for (; sim.held; sim.held--) so_free(sim.waiting[sim.held - 1].body); }
            // sotto_close ignores answers that have just arrived, so deliver them first.
            else do { while (sim.held) sim_give(0); front_read(&f); sotto_pump(s, 5); } while (sim.held);
            sotto_close(s);
            s = home = open_with(&f, at(data), true, far_host);
            turn(&f, roll(60));
        }
        settle(&f, side == 2 ? 3 : 2);
        shot here, there;
        u32 wrong = 1;
        for (u32 more = 0; more < 2 && wrong; more++) { // changes that wait behind something slow get more time, and are counted
            if (more) { hush = false; late++; shot_free(&here); shot_free(&there); settle(&f, 4); }
            hush = !more;
            here = shot_app(s, NULL, NULL); there = shot_server();
            wrong = side == 2 ? differ(&here, &there, "app, against the server", albums)
                              : differ(&here, &want, "app", albums) + differ(&there, &want, "server", albums);
        }
        hush = false;
        char *did = so_line_take(&told);
        CHECK(!wrong, "TYPE=%u SEED=%u round %u: changed by %s, %s:\n%s", type, seed_, r, who[side], when[how], did ? did : "");
        so_free(did);
        bad += wrong > 0;
        shot_free(&want); shot_free(&here); shot_free(&there);
    }
    say("  %u rounds, %u needed more than two syncs, %u tracks heard", rounds_, late, heard);
    sotto_close(s);
    home = NULL;
    sim_end();
}
static void run(u32 type) {
    const char *only = getenv("TYPE");
    shown = getenv("SHOW");
    if (getenv("SEED")) seed_ = (u32)atoi(getenv("SEED"));
    if (getenv("ROUNDS")) rounds_ = (u32)atoi(getenv("ROUNDS"));
    if (!only || (u32)atoi(only) == type) both(type);
}
static void navidrome(void) { run(SOTTO_SOURCE_NAVIDROME); }
static void jellyfin(void) { run(SOTTO_SOURCE_JELLYFIN); }
static void plex(void) { run(SOTTO_SOURCE_PLEX); }
int main(int argc, char **argv) {
    static const part all[] = { { "navidrome", navidrome }, { "jellyfin", jellyfin }, { "plex", plex } };
    return run_parts("two ways", all, SO_LEN(all), argc, argv);
}
