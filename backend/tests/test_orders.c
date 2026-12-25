// Rare interleavings of two threads. Each is forced here by a host that makes the core thread wait while the app calls.
#include "app.h"
#include "../src/files.h"
#include "../src/sotto_in.h"

static struct { so_mutex lock; so_cond more; u32 at, asked; bool in_secret, held, go; } gate; // at: the request that is held, counted from 1; 0: none
static void hold(void) { // on the core thread
    so_lock(&gate.lock);
    gate.held = true;
    so_cond_all(&gate.more);
    while (!gate.go) so_cond_wait(&gate.more, &gate.lock, -1);
    so_unlock(&gate.lock);
}
static void gate_http(void *user, const sotto_request *r) {
    fake_http(user, r);
    so_lock(&gate.lock);
    bool here = ++gate.asked == gate.at;
    so_unlock(&gate.lock);
    if (here) hold();
}
static void gate_secret(void *user, const char *key, const char *value) { fake_keep_secret(user, key, value); if (gate.in_secret && value) hold(); }
static void with_gate(sotto_host *h, sotto_config *c) { (void)c; h->http = gate_http; h->secret_set = gate_secret; }
static bool wait_held(double ms) {
    so_lock(&gate.lock);
    for (double end = so_now() + ms; !gate.held && so_now() < end;) so_cond_wait(&gate.more, &gate.lock, 20);
    bool held = gate.held;
    so_unlock(&gate.lock);
    return held;
}
static void let_go(void) { so_lock(&gate.lock); gate.go = true; so_cond_all(&gate.more); so_unlock(&gate.lock); }
static bool signing_in(sotto *s) { sotto_sign_in_state g; sotto_get_sign_in(s, &g); return g.running; }
static bool answered(fake *k) { so_lock(&k->lock); bool all = !k->count; so_unlock(&k->lock); return all; }

// The user cancels a sign-in, and chooses local files or signs in as somebody else, when the answer has already
// arrived. The last action of the user counts.
// at: the request whose answer arrives at that moment; 0: while the token is being saved. Returns false when there are
// fewer requests.
static bool taken_back(u32 at_request, bool again) {
    front f;
    fake k;
    char data[40];
    snprintf(data, sizeof data, "back %u %d", at_request, again);
    front_init(&f);
    fake_start(&k, &f, true);
    gate.at = at_request; gate.in_secret = !at_request; gate.asked = 0; gate.held = gate.go = false;
    sotto *s = open_with(&f, at(data), false, with_gate);
    use_files(&f);
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far", "one", "password"));
    bool held = wait_held(3000) && signing_in(s);
    if (held) {
        for (u32 i = 0; i < 400 && !answered(&k); i++) usleep(5000);
        usleep(20000); // the last of its calls returns
        u32 told = f.count[SOTTO_EVENT_SIGN_IN];
        if (again) CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far", "two", "password"));
        else CHECK(!sotto_use_files(s));
        let_go();
        sotto_source o = { 0 };
        if (again) {
            WAIT(&f, 10000, (sotto_get_source(s, &o), o.type == SOTTO_SOURCE_NAVIDROME && !strcmp(o.user, "two") && !signing_in(s)));
            // not the end of the first sign-in
            if (at_request) CHECK(f.count[SOTTO_EVENT_SIGN_IN] == told + 1, "%u ends of a sign-in", f.count[SOTTO_EVENT_SIGN_IN] - told);
        } else {
            usleep(150000);
            front_read(&f);
            sotto_get_source(s, &o);
            CHECK(o.type == SOTTO_SOURCE_LOCAL && !signing_in(s), "source %u after request %u", o.type, at_request);
            CHECK(!at_request || !sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &o), "signed in all the same");
        }
    }
    let_go();
    fake_stop(&k, true);
    sotto_close(s);
    fake_free(&k);
    return held;
}
static void back(void) {
    u32 n = 1;
    so_mutex_init(&gate.lock);
    so_cond_init(&gate.more);
    while (n < 20 && taken_back(n, false)) n++;
    CHECK(n > 2, "%u requests", n - 1);
    for (u32 i = 1; i < n; i++) taken_back(i, true);
    CHECK(taken_back(0, false));
    CHECK(taken_back(0, true));
}

// The first scan of a disk is cut short because the app closes. At the next start the disk is not plugged in, and an
// empty folder is in its place.
static void unplugged(void) {
    enum { ALBUMS = 200 };
    front f;
    sotto_track t;
    front_init(&f);
    for (u32 a = 0; a < ALBUMS; a++) album_make(at("disk"), a, 5, 1, 0);
    sotto *s = open_with(&f, at("cut short"), false, NULL);
    use_files(&f);
    CHECK(!sotto_add_folder(s, at("disk")));
    for (u32 i = 0; i < 20000 && !count_of(s, SOTTO_TRACK); i++) usleep(200);
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_id liked = l->count ? l->ids[0] : 0;
    sotto_free_list(l);
    CHECK(liked && sotto_like(s, SOTTO_TRACK, liked, 1));
    bool cut = scanning(s);
    sotto_close(s);
    CHECK(cut, "the scan was too fast");
    CHECK(!rename(at("disk"), at("disk away")) && !mkdir(at("disk"), 0700));
    s = open_with(&f, at("cut short"), false, NULL);
    u32 before = count_of(s, SOTTO_TRACK);
    CHECK(before);
    usleep(300000);
    WAIT(&f, 10000, !scanning(s));
    CHECK(count_of(s, SOTTO_TRACK) == before, "%u of %u tracks", count_of(s, SOTTO_TRACK), before);
    CHECK(sotto_get_tracks(s, &liked, 1, &t) && t.liked);
    CHECK(!rmdir(at("disk")) && !rename(at("disk away"), at("disk")));
    CHECK(!sotto_scan(s, 0));
    WAIT(&f, 60000, count_of(s, SOTTO_TRACK) == ALBUMS * 5 && !scanning(s));
    CHECK(sotto_get_tracks(s, &liked, 1, &t) && t.liked);
    sotto_close(s);
}

// While the token of the first sign-in is being saved, the user signs in as somebody else. The second sign-in runs, and
// the app is told so. Otherwise nobody could cancel it.
static void second_running(void) {
    front f; fake k;
    front_init(&f);
    fake_start(&k, &f, true);
    gate.at = 0; gate.in_secret = true; gate.asked = 0; gate.held = gate.go = false;
    sotto *s = open_with(&f, at("second"), false, with_gate);
    use_files(&f);
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far", "one", "password"));
    CHECK(wait_held(3000));
    so_lock(&k.lock); k.slow = 100000; so_unlock(&k.lock); // the second sign-in gets no answer for now
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far", "two", "password"));
    CHECK(signing_in(s), "not even at first");
    let_go();
    usleep(300000);
    CHECK(signing_in(s), "the second one runs, and the app is told that nothing does");
    fake_stop(&k, true);
    sotto_close(s);
    fake_free(&k);
}

// The user likes a track when the server's list of liked tracks has arrived but was not read yet. The sync must not
// remove the heart, and the server must be told.
// at: the request of the sync at which this happens. Returns false when there are fewer requests.
static bool liked_while_read(sotto *s, front *f, fake *k, const sotto_id *ids, u32 at_request, bool want) {
    u32 which = at_request % FAR_TRACKS;
    sotto_track t = { 0 };
    so_lock(&gate.lock); gate.at = at_request; gate.in_secret = false; gate.asked = 0; gate.held = gate.go = false; so_unlock(&gate.lock);
    CHECK(!sotto_scan(s, 1));
    bool held = wait_held(500);
    if (held) {
        for (u32 i = 0; i < 400 && !answered(k); i++) usleep(5000);
        usleep(20000);
        CHECK(sotto_like(s, SOTTO_TRACK, ids[which], want), "%u was %d already", which, want);
    }
    let_go();
    WAIT(f, 10000, !scanning(s));
    if (held) {
        usleep(100000); // until the like is sent
        so_lock(&k->lock); bool there = k->liked[which]; so_unlock(&k->lock);
        CHECK(sotto_get_tracks(s, &ids[which], 1, &t) && !!t.liked == want && there == want, "request %u, liked %d: here %d, at the server %d", at_request,
            want, !!t.liked, there);
    }
    return held;
}
static void while_read(void) {
    front f; fake k;
    sotto_id ids[FAR_TRACKS] = { 0 };
    sotto_track t;
    front_init(&f);
    fake_start(&k, &f, true);
    gate.at = 0; gate.in_secret = false;
    sotto *s = open_with(&f, at("while read"), false, with_gate);
    sign_in_far(&f);
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    CHECK(l->count == FAR_TRACKS);
    for (u32 i = 0; i < l->count; i++) if (sotto_get_tracks(s, &l->ids[i], 1, &t)) ids[(u32)atoi(t.title + 4) % FAR_TRACKS] = t.id;
    sotto_free_list(l);
    for (u32 i = 0; i < FAR_TRACKS; i++) if (sotto_get_tracks(s, &ids[i], 1, &t) && t.liked) sotto_like(s, SOTTO_TRACK, ids[i], 0);
    usleep(300000);
    u32 n = 1;
    while (n < FAR_TRACKS && liked_while_read(s, &f, &k, ids, n, true)) n++;
    CHECK(n > 3, "%u requests", n - 1);
    for (u32 i = 1; i < n; i++) liked_while_read(s, &f, &k, ids, i, false);
    fake_stop(&k, true);
    sotto_close(s);
    fake_free(&k);
}

// A folder is added just as a thorough scan ends. The scan then counts as stopped, and nothing that it did not reach
// may be treated as deleted.
static struct { so_mutex lock; so_cond more; bool on, held, go; } door;
static sotto_files slow_files;
static i32 door_list(void *user, const char *folder, sotto_file_add found, void *to) {
    so_lock(&door.lock);
    if (door.on) {
        door.held = true;
        so_cond_all(&door.more);
        while (!door.go) so_cond_wait(&door.more, &door.lock, -1);
    }
    so_unlock(&door.lock);
    return so_system_files.list(user, folder, found, to);
}
static void with_door(sotto_host *h, sotto_config *c) { (void)c; slow_files = so_system_files; slow_files.list = door_list; h->files = &slow_files; }
static void meanwhile(void) {
    front f;
    front_init(&f);
    so_mutex_init(&door.lock);
    so_cond_init(&door.more);
    for (u32 a = 0; a < 8; a++) album_make(at("one"), a, 5, 1, 0);
    album_make(at("two"), 20, 5, 1, 0);
    sotto *s = open_with(&f, at("meanwhile"), false, with_door);
    use_files(&f);
    CHECK(!sotto_add_folder(s, at("one")));
    WAIT(&f, 20000, count_of(s, SOTTO_TRACK) == 40 && !scanning(s));
    for (u32 round = 0; round < 4; round++) {
        so_lock(&door.lock); door.on = true; door.held = door.go = false; so_unlock(&door.lock);
        CHECK(!sotto_scan(s, 1));
        so_lock(&door.lock);
        for (double end = so_now() + 5000; !door.held && so_now() < end;) so_cond_wait(&door.more, &door.lock, 20);
        bool held = door.held;
        so_unlock(&door.lock);
        CHECK(held);
        // The core thread waits to save something, so it does not see at once that the scan was stopped, and the scan
        // runs to its end.
        so_lock(&s->writing);
        CHECK(sotto_new_playlist(s, "Something to save"));
        usleep(450000);
        CHECK(!(round & 1 ? sotto_remove_folder(s, at("two")) : sotto_add_folder(s, at("two"))));
        so_lock(&door.lock); door.on = false; door.go = true; so_cond_all(&door.more); so_unlock(&door.lock);
        usleep(200000);
        so_unlock(&s->writing);
        u32 least = UINT32_MAX;
        for (double end = so_now() + 10000; so_now() < end;) {
            u32 n = count_of(s, SOTTO_TRACK);
            least = SO_MIN(least, n);
            front_read(&f);
            if (!scanning(s) && n == (round & 1 ? 40u : 45u)) break;
            usleep(500);
        }
        CHECK(least >= 40, "round %u: only %u tracks for a while", round, least);
        CHECK(count_of(s, SOTTO_TRACK) == (round & 1 ? 40u : 45u), "round %u: %u tracks", round, count_of(s, SOTTO_TRACK));
    }
    sotto_close(s);
}

static bool break_it(sotto *s) { // as if memory ran out in the middle of a change; returns false if the library was already broken
    so_enter(s);
    bool was = so_library_broken(s->place->library);
    so_library_break(s->place->library);
    so_leave(s);
    return !was;
}
// Memory runs out in the middle of a scan. The library then accepts no more changes and is reopened by itself. Until
// the app has read this event, everything it was given stays readable. Nothing the user made is lost, the music plays
// on, and likes work again.
static void no_memory(void) {
    char data[40];
    u32 again = 0;
    for (u32 a = 0; a < 3; a++) album_make(at("first"), a, 4, 1, 0);
    for (u32 a = 10; a < 40; a++) album_make(at("more"), a, 5, 1, 0);
    for (u32 n = 1; n < 400; n += 1 + n / 2) {
        front f;
        front_init(&f);
        snprintf(data, sizeof data, "memory %u", n);
        sotto *s = open_with(&f, at(data), true, NULL);
#define UNTIL(ms, so)                                                                                                                                          \
    do {                                                                                                                                                       \
        double end_ = so_now() + (ms);                                                                                                                         \
        while (!(so) && so_now() < end_) {                                                                                                                     \
            if (sotto_pump(s, 4)) usleep(500);                                                                                                                 \
            front_read(&f);                                                                                                                                    \
        }                                                                                                                                                      \
        CHECK(so, "memory %u", n);                                                                                                                             \
    } while (0)
        CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("first")));
        UNTIL(10000, count_of(s, SOTTO_TRACK) == 12 && !scanning(s));
        sotto_id one = first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0), list = sotto_new_playlist(s, "Mine");
        CHECK(sotto_like(s, SOTTO_TRACK, one, 1) && sotto_playlist_add(s, list, SOTTO_TRACK, one));
        CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0));
        sotto_set_repeat(s, SOTTO_REPEAT_ALL);
        for (u32 i = 0; i < 5; i++) { sotto_pump(s, 4); front_read(&f); }
        sotto_track old = { 0 }, t = { 0 };
        CHECK(sotto_get_tracks(s, &one, 1, &old) == 1);
        char title[100];
        snprintf(title, sizeof title, "%s", old.title);
        CHECK(!sotto_add_folder(s, at("more")));
        for (u32 i = 0; i < n && (!i || scanning(s)); i++) sotto_pump(s, 1);
        break_it(s);
        CHECK(!sotto_like(s, SOTTO_TRACK, one, 0));
        so_fail_alloc(n * 7 % 90); // the first attempt to reopen it may fail too
        sotto_event e;
        bool opened = false;
        double busy = so_now();
        // like an app that has not read its events for a while: its texts stay valid
        for (double end = busy + 20000; so_now() < end && so_now() - busy < 120;) {
            i32 wait = sotto_pump(s, 4);
            sotto_player now;
            sotto_get_player(s, &now);
            EXPECT(now.track, "the music stopped");
            EXPECT(!strcmp(old.title, title));
            if (scanning(s)) busy = so_now();
            if (wait) usleep(500);
        }
        so_fail_alloc(0);
        while (sotto_next_event(s, &e)) opened |= e.type == SOTTO_EVENT_SOURCE;
        CHECK(opened, "memory %u: not opened again", n);
        again += opened;
        so_lock(&f.lock); f.woken = false; so_unlock(&f.lock); // the app has read all events
        CHECK(!sotto_scan(s, 0)); // a file for which there was no memory is added by the next scan
        UNTIL(20000, count_of(s, SOTTO_TRACK) == 162 && !scanning(s));
        CHECK(sotto_get_tracks(s, &one, 1, &t) == 1 && t.liked && !strcmp(t.title, title), "memory %u: the heart is gone", n);
        sotto_playlist p = { 0 };
        CHECK(sotto_get_playlists(s, &list, 1, &p) == 1 && p.tracks == 1, "memory %u: the playlist is gone", n);
        sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
        sotto_id last = l->ids[l->count - 1];
        sotto_free_list(l);
        CHECK(sotto_like(s, SOTTO_TRACK, last, 1) && sotto_get_tracks(s, &last, 1, &t) == 1 && t.liked, "memory %u: a heart does nothing", n);
        sotto_close(s);
        front_init(&f);
        s = open_with(&f, at(data), true, NULL);
        CHECK(count_of(s, SOTTO_TRACK) == 162 && sotto_get_tracks(s, &last, 1, &t) == 1 && t.liked && sotto_get_tracks(s, &one, 1, &t) == 1 && t.liked,
            "memory %u: not on the disk", n);
        sotto_close(s);
        delete_tree(at(data));
    }
    say("the library was opened again %u times", again);
}

// The same with a server, whose tracks arrive in a sync. The next sync must ask for what was not added, although
// nothing is new on the server. What is being played and downloaded was requested with names of the library that no
// longer exists.
static void no_memory_far(void) {
    char data[40];
    u32 again = 0;
    for (u32 n = 1; n < 120; n += 1 + n / 2) for (u32 later = 0; later < 2; later++) { // later: not in the first sync, but in a thorough one
        front f; fake k;
        front_init(&f);
        fake_start(&k, &f, false);
        snprintf(data, sizeof data, "far %u %u", n, later);
        sotto *s = open_with(&f, at(data), true, NULL);
        bool opened = false;
#define TURN() do { i32 w_ = sotto_pump(s, 4); double n_ = fake_step(&k); if (w_ && n_) usleep(300); } while (0)
#define UNTIL_FAR(ms, so)                                                                                                                                      \
    do {                                                                                                                                                       \
        double end_ = so_now() + (ms);                                                                                                                         \
        while (!(so) && so_now() < end_) {                                                                                                                     \
        TURN();                                                                                                                                                \
        front_read(&f);                                                                                                                                        \
        }                                                                                                                                                      \
        CHECK(so, "far %u %u", n, later);                                                                                                                      \
    } while (0)
        CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "password"));
        UNTIL_FAR(10000, source_of(s) == SOTTO_SOURCE_NAVIDROME);
        sotto_id one = 0;
        if (later) {
            UNTIL_FAR(10000, count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
            one = first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0);
            CHECK(sotto_like(s, SOTTO_TRACK, one, 1));
            CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0));
            sotto_download(s, SOTTO_TRACK, one, 1);
            for (u32 i = 0; i < 40; i++) { TURN(); front_read(&f); }
            CHECK(!sotto_scan(s, 1));
        }
        bool begun = !later && n % 2; // in the middle of the first sync, which then runs to its end
        if (begun) for (double end = so_now() + 5000; !s->place->import && so_now() < end;) TURN();
        else for (u32 i = 0; i < n && (i < 3 || scanning(s)); i++) TURN();
        break_it(s);
        so_fail_alloc(begun ? 0 : n * 7 % 90);
        for (double busy = so_now(), end = busy + 10000; so_now() < end && so_now() - busy < 120;) { if (scanning(s)) busy = so_now(); TURN(); }
        so_fail_alloc(0);
        sotto_event e;
        while (sotto_next_event(s, &e)) opened |= e.type == SOTTO_EVENT_SOURCE;
        CHECK(opened, "far %u %u: not opened again", n, later);
        so_lock(&f.lock); f.woken = false; so_unlock(&f.lock);
        again += opened;
        for (u32 i = 0; i < 20; i++) { TURN(); front_read(&f); }
        CHECK(!sotto_scan(s, 0));
        UNTIL_FAR(10000, count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
        if (later) {
            sotto_track t = { 0 };
            CHECK(sotto_get_tracks(s, &one, 1, &t) == 1 && t.liked, "far %u: the heart is gone", n);
            CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0)); // the same names again
            sotto_download(s, SOTTO_TRACK, one, 0);
            sotto_download(s, SOTTO_TRACK, one, 1);
            for (u32 i = 0; i < 40; i++) { TURN(); front_read(&f); }
        }
        one = first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0);
        sotto_track t = { 0 };
        CHECK(sotto_get_tracks(s, &one, 1, &t) == 1 && sotto_like(s, SOTTO_TRACK, one, !t.liked), "far %u %u: a heart does nothing", n, later);
        u32 at_server = strlen(t.title) > 4 ? (u32)atoi(t.title + 4) % FAR_TRACKS : 0;
        UNTIL_FAR(5000, k.liked[at_server] == !t.liked);
        fake_stop(&k, false);
        sotto_close(s);
        fake_free(&k);
        delete_tree(at(data));
    }
    say("the library of the server was opened again %u times", again);
}

static const part all[] = { { "back", back }, { "second", second_running }, { "while read", while_read }, { "unplugged", unplugged },
    { "meanwhile", meanwhile }, { "memory", no_memory }, { "far", no_memory_far } };
int main(int argc, char **argv) { return run_parts("test_orders", all, SO_LEN(all), argc, argv); }
