// Simulates an app that reloads only what the events name, and checks that it never shows anything outdated. Also
// covers bad days for a listener: a server that is away, a full disk, files and covers that were replaced or cut short.
// usage: test_seen [SEED]    env STEPS=n: the number of random steps in views()
#include "../src/sotto_in.h"
#include "told.h"
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/resource.h>
#include <utime.h>

static double skip; // moves all clocks forward
static double each; // moves them by this much at each reading
double __real_so_now(void);
double __wrap_so_now(void) { skip += each; return __real_so_now() + skip; }
i64 __real_so_date(void);
static i64 wrong; // an error in the date only
i64 __wrap_so_date(void) { return __real_so_date() + (i64)(skip / 1000) + wrong; }
static u32 seed = 1;
static u32 dice(u32 n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
static bool turn(void) { // returns true when nothing happened
    bool busy = queued;
    answer_all();
    i32 wait = sotto_pump(s, 0);
    busy |= f.woken || queued;
    front_read(&f);
    return !busy && wait;
}
static void go(void) { for (u32 still = 0, i = 0; still < 12 && i < 20000; i++) { still = turn() ? still + 1 : 0; so_test_skip += still > 5 ? 20000 : 5; } }
static void pass(double seconds) {
    for (double t = 0; t < seconds; t += 5) {
        for (u32 i = 0; i < 6; i++) {
            answer_all();
            sotto_pump(s, 5);
            front_read(&f);
        }
        skip += 5000;
    }
}
static void fresh(u32 type) {
    stop();
    sim_begin(type);
    delete_tree(base);
    folder_make(base);
    start("app");
    sign_in();
}

// ---- Views ----
enum { HOME, LISTS, HEARTS, MUSIC, QUEUE, PLAYER, VIEWS };
static const char *const names[] = { "home", "playlists", "hearts", "music", "queue", "player" };
typedef struct views { u64 of[VIEWS]; } views;
static u64 hash_of(u64 h, const char *form, ...) {
    char text[600];
    va_list v;
    va_start(v, form);
    int n = vsnprintf(text, sizeof text, form, v);
    va_end(v);
    return so_hash(text, SO_MIN((size_t)n, sizeof text - 1), h);
}
static u64 rows_of(u64 h, sotto_list *l) {
    for (u32 i = 0; l && i < l->count; i++) {
        u8 kind = (u8)(l->kinds ? l->kinds[i] : l->kind);
        sotto_row r = { 0 };
        sotto_get_rows(s, &kind, &l->ids[i], 1, &r);
        h = hash_of(h, "%u:%u %s/%s %u|", kind, l->ids[i], r.title ? r.title : "", r.subtitle ? r.subtitle : "", r.count);
    }
    sotto_free_list(l);
    return h;
}
static u64 ids_of(u64 h, u32 kind, u32 in, sotto_id of) {
    sotto_list *l = sotto_get_list(s, kind, in, of, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    if (l) h = so_hash(l->ids, l->count * sizeof *l->ids, h + l->count);
    sotto_free_list(l);
    return h;
}
static views look(void) {
    views v = { 0 };
    for (u32 i = 0; i < SOTTO_HOME_SECTIONS; i++) v.of[HOME] = rows_of(v.of[HOME] + i, sotto_home(s, i, 12));
    v.of[HOME] = rows_of(rows_of(v.of[HOME], sotto_pins(s)), sotto_recent(s, 12));
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_playlist p = { 0 };
        sotto_get_playlists(s, &l->ids[i], 1, &p);
        v.of[LISTS] = ids_of(hash_of(v.of[LISTS], "%u %s %u %llu", p.id, p.title, p.tracks, (unsigned long long)p.length), SOTTO_TRACK, SOTTO_PLAYLIST, p.id);
    }
    sotto_free_list(l);
    l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_track t = { 0 };
        sotto_get_tracks(s, &l->ids[i], 1, &t);
        v.of[HEARTS] = hash_of(v.of[HEARTS], "%d", t.liked);
        v.of[MUSIC] = hash_of(v.of[MUSIC], "%u %s %u", t.id, t.title, t.album);
    }
    sotto_free_list(l);
    l = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_album a = { 0 };
        sotto_get_albums(s, &l->ids[i], 1, &a);
        v.of[HEARTS] = hash_of(v.of[HEARTS], "%d", a.liked);
    }
    sotto_free_list(l);
    sotto_queue *q = sotto_get_queue(s);
    if (q) v.of[QUEUE] = so_hash(q->entries, q->count * sizeof *q->entries, so_hash(q->tracks, q->count * sizeof *q->tracks, q->count ? q->current + 1 : 0));
    sotto_free_queue(q);
    sotto_player p;
    sotto_get_player(s, &p);
    v.of[PLAYER] = hash_of(0, "%d %u %u %u %d %d %d %u %u", p.playing, p.track, p.entry, p.repeat, p.shuffle, p.can_next, p.can_previous, p.from_kind, p.from);
    return v;
}
static views before;
static void told(const char *what) { // checks that an event named every view that changed
    go();
    views now = look();
    const u32 *c = f.count;
    bool all = c[SOTTO_EVENT_LIBRARY], said[VIEWS] = { all || c[SOTTO_EVENT_HOME], all || c[SOTTO_EVENT_PLAYLISTS], all || c[SOTTO_EVENT_LIKES], all,
        c[SOTTO_EVENT_QUEUE] || c[SOTTO_EVENT_TRACK], c[SOTTO_EVENT_PLAYER] || c[SOTTO_EVENT_TRACK] };
    for (u32 i = 0; i < VIEWS; i++) CHECK(now.of[i] == before.of[i] || said[i], "%s: %s changed, and no event said so", what, names[i]);
    before = now;
    memset(f.count, 0, sizeof f.count);
}
static void views_here(u32 steps) {
    static const char *const what[] = { "heart", "add to a playlist", "take out of a playlist", "move in a playlist", "rename a playlist", "new playlist",
        "delete a playlist", "pin", "move a pin", "play", "play tracks", "next", "previous", "undo", "take out of the queue", "move in the queue",
        "clear the queue", "play next", "play last", "shuffle", "repeat", "heart of an album", "go in the queue", "add to the liked", "take out of the liked" };
    static const u32 kinds[] = { SOTTO_TRACK, SOTTO_ALBUM, SOTTO_ARTIST, SOTTO_PLAYLIST };
    u32 undo[16] = { 0 }, undos = 0;
    go();
    before = look();
    memset(f.count, 0, sizeof f.count);
    for (u32 n = 0; n < steps; n++) {
        u32 op = dice(SO_LEN(what)), kind = kinds[dice(4)], change = 0;
        sotto_id t = tracks[dice(SIM_TRACKS)], album = 1 + dice(8), p = SOTTO_LIKED + 1 + dice(9),
                 id = kind == SOTTO_TRACK ? t
            : kind == SOTTO_PLAYLIST      ? p
                                          : 1 + dice(8);
        char name[20];
        snprintf(name, sizeof name, "L%u", dice(100));
        sotto_queue *q = sotto_get_queue(s);
        u32 e = q && q->count ? q->entries[dice(q->count)] : 0, other = q && q->count ? q->entries[dice(q->count)] : 0;
        sotto_free_queue(q);
        switch (op) {
        case 0: change = sotto_like(s, SOTTO_TRACK, t, (i32)dice(2)); break;
        case 1: change = sotto_playlist_add(s, p, kind, id); break;
        case 2: change = sotto_playlist_remove(s, p, dice(4), 1 + dice(3)); break;
        case 3: change = sotto_playlist_move(s, p, dice(5), dice(5)); break;
        case 4: change = sotto_rename_playlist(s, p, name); break;
        case 5: if (!dice(3)) sotto_new_playlist(s, name); break;
        case 6: if (!dice(4)) change = sotto_delete_playlist(s, p); break;
        case 7: change = sotto_pin(s, kind, id, (i32)dice(3)); break;
        case 8: change = sotto_move_pin(s, dice(6), dice(6)); break;
        case 9: sotto_play(s, kind, id, dice(5), (i32)dice(2)); break;
        case 10: sotto_play_tracks(s, tracks + dice(20), 5, dice(5), (i32)dice(2), SOTTO_NOTHING, 0); break;
        case 11: sotto_next(s); break;
        case 12: sotto_previous(s); break;
        case 13: if (undos) sotto_undo(s, undo[(undos - 1 - dice(SO_MIN(undos, 8))) % 16]); break;
        case 14: change = sotto_queue_remove(s, e); break;
        case 15: change = sotto_queue_move(s, e, dice(4) ? other : 0); break;
        case 16: change = sotto_queue_clear(s); break;
        case 17: change = sotto_play_next(s, kind, id); break;
        case 18: change = sotto_play_last(s, kind, id); break;
        case 19: sotto_set_shuffle(s, (i32)dice(2)); break;
        case 20: sotto_set_repeat(s, dice(3)); break;
        case 21: change = sotto_like(s, SOTTO_ALBUM, album, (i32)dice(2)); break;
        case 22: sotto_queue_go(s, e); break;
        case 23: change = sotto_playlist_add(s, SOTTO_LIKED, kind, id); break;
        case 24: change = sotto_playlist_remove(s, SOTTO_LIKED, dice(4), 1 + dice(3)); break;
        }
        if (change) undo[undos++ % 16] = change;
        told(what[op]);
    }
}
#define THERE(what) (sim.library++, sotto_scan(s, 0), told(what))
static void views_there(void) { // changes made on another device
    sotto_play(s, SOTTO_PLAYLIST, list("One"), 0, 0);
    sotto_pin(s, SOTTO_PLAYLIST, list("Two"), 1);
    told("play and pin");
    list_add(there("One"), 50);
    list_changed(there("One"));
    THERE("a track added there");
    sim_list *n = list_new("Three");
    n->fresh = false;
    list_add(n, 7);
    list_changed(n);
    THERE("a new playlist there");
    sim.liked[5] = !sim.liked[5];
    THERE("a heart there");
    sim.liked[5] = !sim.liked[5];
    THERE("and back");
    sim_list *two = there("Two");
    snprintf(two->title, sizeof two->title, "Zwei");
    list_changed(two);
    THERE("a pinned playlist renamed there");
    CHECK(list("Zwei"));
    list_free(there("Zwei"));
    THERE("and deleted there");
    CHECK(!list("Zwei"));
}

static void full_disk_is_told(void) { // even if the list of remembered problems is already full
    sotto_event e;
    front_read(&f);
    so_enter(s);
    for (u32 i = 1; i <= 100; i++) so_emit(s, SOTTO_EVENT_PROBLEM, SOTTO_TRACK, i, SOTTO_NOT_FOUND);
    so_emit(s, SOTTO_EVENT_PROBLEM, SOTTO_NOTHING, 0, SOTTO_NO_SPACE);
    so_leave(s);
    u32 space = 0;
    f.woken = false;
    while (sotto_next_event(s, &e)) space += e.type == SOTTO_EVENT_PROBLEM && e.problem == SOTTO_NO_SPACE;
    CHECK(space == 1, "%u", space);
}

// An app that reads on a thread of its own as soon as it is woken. What it shows after a sync must be up to date.
static _Atomic bool woke, over;
static _Atomic i32 heart, length;
static sotto_id heart_of, length_of;
static void wakes(void *user) { (void)user; f.woken = true; woke = true; }
static void *reads(void *user) {
    (void)user;
    while (!over) {
        if (!woke) continue;
        woke = false;
        bool hearts = false, lists = false;
        for (sotto_event e; sotto_next_event(s, &e);) {
            hearts |= e.type == SOTTO_EVENT_LIKES || e.type == SOTTO_EVENT_LIBRARY;
            lists |= e.type == SOTTO_EVENT_PLAYLISTS || e.type == SOTTO_EVENT_LIBRARY;
        }
        sotto_track t = { 0 };
        sotto_playlist p = { 0 };
        if (hearts) { sotto_get_tracks(s, &heart_of, 1, &t); heart = t.liked; }
        if (lists) { sotto_get_playlists(s, &length_of, 1, &p); length = (i32)p.tracks; }
    }
    return NULL;
}
static void at_once(void) {
    heart_of = tracks[5];
    length_of = list("One");
    stop();
    char path[400];
    snprintf(path, sizeof path, "%s/app", base);
    sotto_host host = { .user = &f, .wake = wakes, .http = app_http, .http_cancel = app_cancel };
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = path, .host = &host, .silent = 1, .manual = 1 };
    CHECK(!sotto_open(&c, &s));
    f.s = s;
    sotto_track t = { 0 };
    sotto_playlist p = { 0 };
    sotto_get_tracks(s, &heart_of, 1, &t);
    sotto_get_playlists(s, &length_of, 1, &p);
    heart = t.liked;
    length = (i32)p.tracks;
    over = false;
    pthread_t thread;
    CHECK(!pthread_create(&thread, NULL, reads, NULL));
    u32 old = 0;
    for (u32 i = 0; i < 40; i++) {
        sim.liked[5] = !sim.liked[5];
        list_add(there("One"), 30 + i % 20);
        list_changed(there("One"));
        sim.library++;
        sotto_scan(s, 0);
        for (u32 still = 0; still < 12;) {
            bool busy = queued;
            answer_all();
            i32 wait = sotto_pump(s, 1);
            still = busy || queued || !wait ? 0 : still + 1;
            so_test_skip += still > 5 ? 20000 : 5;
        }
        sotto_get_tracks(s, &heart_of, 1, &t);
        sotto_get_playlists(s, &length_of, 1, &p);
        CHECK(t.liked == sim.liked[5] && p.tracks == there("One")->count);
        for (u32 k = 0; k < 2000 && (heart != t.liked || length != (i32)p.tracks); k++) usleep(100);
        old += heart != t.liked || length != (i32)p.tracks;
        heart = t.liked;
        length = (i32)p.tracks;
    }
    CHECK(!old, "after %u of 40 syncs the app went on showing the old heart or playlist", old);
    over = true;
    pthread_join(thread, NULL);
}

// ---- Bad days ----
static flac big, picture;
static u32 streams, covers;
static bool replaced;
static enum { GOOD, TEXT, THIRD } cover;
static void bytes(so_line *l, const flac *what, size_t size) { l->size = 0; so_line_str(l, (so_str){ (const char *)what->at, (u32)size }); }
static void bad_day(const sotto_request *r, const char *path, sim_reply *out, so_line *l) {
    (void)r;
    if (strstr(path, "/rest/stream")) { streams++; bytes(l, &big, big.size); if (replaced) so_line_add(l, "NEW FILE"); }
    if (strstr(path, "getCoverArt")) {
        covers++;
        bytes(l, &picture, cover == THIRD ? picture.size / 3 : cover ? 0 : picture.size);
        if (cover == TEXT) so_line_add(l, "upstream is starting, please wait");
        out->type = cover == TEXT ? "text/plain" : "image/png";
    }
    if (l->size) l->at[l->size] = 0;
    if (!replaced || !l->size || !out->type || !strstr(out->type, "json")) return;
    for (char *at = l->at; (at = strstr(at, "\"bitRate\":900")); at++) at[10] = '3';
}
static sotto_download_state download(u32 n) { sotto_download_state d; sotto_get_download(s, SOTTO_TRACK, tracks[n], &d); return d; }
static void bad_days(void) {
    flac_make(&big, (const char *const[]){ "TITLE=x", NULL }, NULL, 0, 30);
    while (big.size < 3000000) { static const char zeros[100000]; flac_put(&big, zeros, sizeof zeros); }
    png_make(&picture, 300, 0x804020);
    told_look = bad_day;
    // The server is away during a download, and the download resumes by itself when it is back.
    fresh(SOTTO_SOURCE_NAVIDROME);
    sim.away = true;
    sotto_download(s, SOTTO_TRACK, tracks[3], 1);
    pass(600);
    CHECK(!download(3).done && download(3).problem == SOTTO_NO_CONNECTION, "%d", download(3).problem);
    sim.away = false;
    pass(3600);
    CHECK(download(3).done == 1 && !download(3).problem, "after the server was away: %d", download(3).problem);
    // The disk is full.
    struct rlimit was, few;
    getrlimit(RLIMIT_FSIZE, &was);
    few = was;
    few.rlim_cur = 1000000;
    setrlimit(RLIMIT_FSIZE, &few);
    sotto_download(s, SOTTO_TRACK, tracks[4], 1);
    pass(120);
    CHECK(!download(4).done && download(4).problem == SOTTO_NO_SPACE, "%d", download(4).problem);
    setrlimit(RLIMIT_FSIZE, &was);
    pass(7200);
    CHECK(download(4).done == 1, "after the disk was full: %d", download(4).problem);
    // The cache folder is deleted, as the system may do.
    char command[900];
    snprintf(command, sizeof command, "rm -rf '%s'/app/*/cache '%s'/app/cache", base, base);
    CHECK(!system(command));
    sotto_download(s, SOTTO_TRACK, tracks[6], 1);
    pass(120);
    CHECK(download(6).done == 1, "%d", download(6).problem);
    // Files are replaced on the server: one that was downloaded, and one that was only played.
    sotto_play_tracks(s, &tracks[9], 1, 0, 0, SOTTO_NOTHING, 0);
    pass(120);
    streams = 0;
    replaced = true;
    sim.library++;
    sotto_scan(s, 0);
    pass(600);
    CHECK(download(3).done == 1 && download(4).done == 1 && download(6).done == 1 && streams >= 3, "%u", streams);
    snprintf(
        command, sizeof command, "test \"$(find '%s/app' -path '*files/*' -type f -size +1000k -exec tail -c 8 {} \\;)\" = 'NEW FILENEW FILENEW FILE'", base);
    CHECK(!system(command), "a download is still the old file");
    streams = 0;
    sotto_play_tracks(s, &tracks[9], 1, 0, 0, SOTTO_NOTHING, 0);
    pass(60);
    CHECK(streams, "the old file was played");
    replaced = false;
    // A damaged cover is sent once: a line of text, or a third of the picture.
    for (cover = TEXT; cover <= THIRD; cover++) {
        fresh(SOTTO_SOURCE_NAVIDROME);
        sotto_track t = { 0 };
        sotto_picture p;
        sotto_get_tracks(s, &tracks[3], 1, &t);
        for (u32 i = 0; i < 5; i++) { sotto_get_cover(s, t.cover, 200, &p); sotto_free_picture(&p); turn(); }
        i32 is = 0;
        for (u32 i = 0; i < 200 && !is; i++) { answer_all(); sotto_pump(s, 5); is = sotto_get_cover(s, t.cover, 200, &p); sotto_free_picture(&p); }
        CHECK(is == (cover == TEXT ? SOTTO_SERVER : 1), "%d", is);
        u32 kind = cover, asked = covers;
        cover = GOOD;
        if (kind == THIRD) { stop(); start("app"); }
        for (u32 i = 0; i < 20; i++) { pass(10); is = sotto_get_cover(s, t.cover, 200, &p); sotto_free_picture(&p); }
        CHECK(is == 1 && covers > asked, "a cover that came wrong once stays so: %d, asked %u", is, covers - asked);
        cover = kind;
    }
    cover = GOOD;
    told_look = NULL;
    free(big.at);
    free(picture.at);
}

// ---- Plays ----
static void hear(u32 seconds) { for (u32 i = 0; i < seconds * 10; i++) { skip += 100; sotto_pump(s, 0); front_read(&f); } }
static u32 plays(sotto_id id) { sotto_track t = { 0 }; sotto_get_tracks(s, &id, 1, &t); return t.plays; }
// a track is heard long enough to count, the app is closed, and then something else is opened
static void counted(u32 length_s, u32 heard_s, bool other_source) {
    fresh(SOTTO_SOURCE_NAVIDROME);
    char folder[400];
    snprintf(folder, sizeof folder, "%s/music", base);
    album_make(folder, 1, 5, length_s, 0);
    CHECK(!sotto_use_files(s));
    settle();
    CHECK(!sotto_add_folder(s, folder));
    settle();
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    CHECK(l && l->count == 5);
    if (!l || l->count != 5) { sotto_free_list(l); return; }
    sotto_id id = l->ids[2], first = l->ids[0];
    sotto_play_tracks(s, l->ids, l->count, 2, 0, SOTTO_NOTHING, 0);
    sotto_free_list(l);
    hear(heard_s);
    CHECK(!plays(id));
    if (other_source) CHECK(!sotto_use_server(s, SOTTO_SOURCE_NAVIDROME));
    stop();
    start("app");
    if (other_source) {
        settle();
        for (u32 i = 0; i < SIM_TRACKS; i++) CHECK(!sim.plays[i], "a play of a file was told to the server as one of track %u", i);
        CHECK(!sotto_use_files(s));
    } else sotto_play_tracks(s, &first, 1, 0, 0, SOTTO_NOTHING, 0);
    settle();
    CHECK(plays(id) == 1, "%u s of %u: %u plays", heard_s, length_s, plays(id));
}

// ---- Folders ----
static const char *in(const char *name) {
    static char paths[2][600];
    static u32 i;
    i ^= 1;
    snprintf(paths[i], sizeof *paths, "%s/%s", base, name);
    return paths[i];
}
static void file(const char *name, const char *title, i64 modified) { // titles of the same length make files of the same size
    static flac x;
    char tag[100];
    snprintf(tag, sizeof tag, "TITLE=%s", title);
    flac_make(&x, (const char *const[]){ tag, "ARTIST=A", "ALBUM=B", NULL }, NULL, 0, 1);
    FILE *to = fopen(in(name), "wb");
    CHECK(to && fwrite(x.at, 1, x.size, to) == x.size && !fclose(to));
    struct utimbuf t = { (time_t)modified, (time_t)modified };
    CHECK(!utime(in(name), &t));
}
static bool have(const char *title) {
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    bool found = false;
    for (u32 i = 0; l && i < l->count; i++) { sotto_track t = { 0 }; sotto_get_tracks(s, &l->ids[i], 1, &t); found |= !t.gone && !strcmp(t.title, title); }
    sotto_free_list(l);
    return found;
}
static void folders(void) {
    i64 old = so_date() - 100000;
    fresh(SOTTO_SOURCE_NAVIDROME);
    folder_make(in("usb/Rock"));
    folder_make(in("usb/Pop"));
    folder_make(in("other"));
    file("usb/Rock/1.flac", "Rock", old);
    file("usb/Pop/2.flac", "Folk", old);
    CHECK(!sotto_use_files(s));
    settle();
    CHECK(!sotto_add_folder(s, in("usb")) && !sotto_add_folder(s, in("usb/Rock")));
    settle();
    CHECK(have("Rock") && have("Folk"));
    // A disk is away, and a folder on it is removed from the list. The disk itself is still in the list, so its music
    // stays.
    CHECK(!rename(in("usb"), in("away")));
    sotto_scan(s, 0);
    settle();
    CHECK(!sotto_remove_folder(s, in("usb/Rock")));
    settle();
    CHECK(have("Rock") && have("Folk"), "music on a disk that is away was taken out");
    CHECK(!rename(in("away"), in("usb")));
    sotto_scan(s, 0);
    settle();
    CHECK(have("Rock") && have("Folk"));
    // A new title, with the same size and date as before. Only a thorough scan finds it, even when something interrupts
    // the scan or the app is closed.
    for (u32 way = 0; way < 3; way++) {
        static const char *const titles[] = { "Soul", "Funk", "Jazz" };
        file("usb/Pop/2.flac", titles[way], old);
        CHECK(!sotto_scan(s, 0));
        settle();
        CHECK(!have(titles[way]));
        CHECK(!sotto_scan(s, 1));
        if (way == 1) CHECK(!sotto_add_folder(s, in("other")));
        if (way == 2) { stop(); start("app"); }
        settle();
        CHECK(have(titles[way]), "way %u: the thorough scan was forgotten", way);
    }
    // Files that were still being copied when they were read, also from a computer whose clock is ahead. They are read
    // again by themselves, even when the app was closed meanwhile.
    for (u32 way = 0; way < 2; way++) for (u32 ahead = 0; ahead <= 60; ahead += 60) {
        static const char *const half[] = { "half a", "half b", "half c", "half d" }, *const whole[] = { "full a", "full b", "full c", "full d" };
        u32 n = way * 2 + (ahead > 0);
        char name[40];
        snprintf(name, sizeof name, "usb/new %u.flac", n);
        i64 date = so_date() + ahead;
        file(name, half[n], date);
        sotto_scan(s, 0);
        for (u32 i = 0; i < 400 && !have(half[n]); i++) { sotto_pump(s, 5); front_read(&f); }
        CHECK(have(half[n]));
        if (way) stop();
        file(name, whole[n], date);
        if (way) start("app");
        pass(120);
        CHECK(have(whole[n]), "way %u, %u s ahead: a file that was read half copied stays so", way, ahead);
    }
}

// Music was added while the clock of the computer was years ahead. It must not stay the newest for years: the first
// scan with the right time replaces its date.
static i64 added(const char *title, u32 *place) { // the date of an album; place: its position in "Added"
    sotto_list *l = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, "");
    i64 when = -1;
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_album a = { 0 };
        sotto_get_albums(s, &l->ids[i], 1, &a);
        if (!strcmp(a.title, title)) {
            when = a.added;
            *place = i;
        }
    }
    sotto_free_list(l);
    return when;
}
static void album_file(const char *name, const char *album, const char *title, i64 modified) {
    flac x = { 0 };
    char tag[2][100];
    snprintf(tag[0], sizeof tag[0], "TITLE=%s", title);
    snprintf(tag[1], sizeof tag[1], "ALBUM=%s", album);
    flac_make(&x, (const char *const[]){ tag[0], "ARTIST=A", tag[1], NULL }, NULL, 0, 1);
    char folder[100];
    snprintf(folder, sizeof folder, "%.*s", (int)(strrchr(name, '/') - name), name);
    folder_make(in(folder));
    FILE *to = fopen(in(name), "wb");
    CHECK(to && fwrite(x.at, 1, x.size, to) == x.size && !fclose(to));
    struct utimbuf t = { (time_t)modified, (time_t)modified };
    CHECK(!utime(in(name), &t));
    free(x.at);
}
static void clock_was_ahead(void) {
    const i64 year = 31556952, old = so_date() - 100000;
    u32 place = 9;
    fresh(SOTTO_SOURCE_NAVIDROME);
    album_file("music/One/1.flac", "One", "First", old);
    CHECK(!sotto_use_files(s));
    settle();
    CHECK(!sotto_add_folder(s, in("music")));
    settle();
    CHECK(added("One", &place) == old && !place);
    wrong = 3 * year;
    album_file("music/Two/1.flac", "Two", "Second", old);
    CHECK(!sotto_scan(s, 0));
    settle();
    CHECK(added("Two", &place) > so_date() - 1000 && !place);
    // The clock is wrong again, now years behind: a correct date stays.
    wrong = -10 * year;
    CHECK(!sotto_scan(s, 0));
    settle();
    CHECK(added("Two", &place) > so_date() + 12 * year && added("One", &place) == old);
    wrong = 0;
    CHECK(!sotto_scan(s, 0));
    settle();
    i64 when = added("Two", &place);
    CHECK(when <= so_date() && when > so_date() - 1000 && !place && added("One", &place) == old && place == 1, "years ahead: %lld",
        (long long)(when - so_date()));
    pass(100);
    album_file("music/Three/1.flac", "Three", "Third", old);
    for (u32 round = 0; round < 3; round++) { // the date stays, and what is added now is newer
        if (round == 1) { stop(); start("app"); }
        CHECK(!sotto_scan(s, 0));
        settle();
        CHECK(added("Two", &place) == when && place == 1 && added("Three", &place) > when && !place, "round %u", round);
        sotto_scan_state c;
        sotto_get_scan(s, &c);
        CHECK(!c.changed, "round %u: %u read again", round, c.changed);
    }
}

// The first search after the start waits only a moment, not for the whole index. An event says when there may be more
// results.
static void early_search(void) {
    for (u32 early = 0; early < 2; early++) {
        go();
        stop();
        start("app");
        memset(f.count, 0, sizeof f.count);
        each = early ? 20 : 0;
        sotto_free_results(sotto_search(s, "x", 10));
        each = 0;
        go();
        CHECK(!f.count[SOTTO_EVENT_LIBRARY] == !early, "early %u: told %u times", early, f.count[SOTTO_EVENT_LIBRARY]);
        sotto_results *r = sotto_search(s, "track", 10);
        CHECK(r && r->tracks.count == 10, "%u", r ? r->tracks.count : 0);
        sotto_free_results(r);
    }
}
int main(int argc, char **argv) {
    signal(SIGXFSZ, SIG_IGN);
    if (argc > 1) seed = (u32)atoi(argv[1]) * 2 + 1;
    u32 steps = getenv("STEPS") ? (u32)atoi(getenv("STEPS")) : 400;
    snprintf(base, sizeof base, "%s/x", work_make("seen"));
    flac_make(&music, (const char *const[]){ "TITLE=x", NULL }, NULL, 0, 60);
    for (u32 type = SOTTO_SOURCE_NAVIDROME; type <= SOTTO_SOURCE_PLEX; type++) {
        fresh(type);
        for (u32 i = 0; i < 2; i++) { sim_list *p = list_new(i ? "Two" : "One"); p->fresh = false; for (u32 k = 0; k < 6; k++) list_add(p, 1 + k); }
        sim.library++;
        sotto_scan(s, 0);
        go();
        before = look();
        memset(f.count, 0, sizeof f.count);
        views_there();
        sotto_list *own = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, ""),
                   *added = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, "");
        CHECK(own && added && own->count == added->count && own->count > 2 && !memcmp(own->ids, added->ids, own->count * sizeof *own->ids),
            "playlists: the newest first");
        sotto_free_list(own);
        sotto_free_list(added);
        early_search();
        full_disk_is_told();
        at_once();
        stop();
        start("app");
        views_here(steps);
    }
    bad_days();
    folders();
    clock_was_ahead();
    counted(200, 151, false);
    counted(600, 281, true);
    stop();
    delete_tree(base);
    return test_end("seen");
}
