// Playlists and likes that change on both sides: in the app, and on the server by another device. The app is killed at
// any moment, and the server refuses requests halfway. In the end every change from either side must be there exactly
// once.
// test_both STORY runs only the stories with this in their name. SEEDS=n: the number of random runs.
#include "told.h"
#include <stdarg.h>

static bool busy, busy_once, video; // busy: the next new playlist gets the answer 503; video: a playlist of Jellyfin contains a music video too
static u32 with_video, without_video;
static void look(const sotto_request *r, const char *path, sim_reply *out, so_line *l) {
    bool makes = strcmp(r->method, "GET") && (strstr(r->url, "createPlaylist") || !strcmp(path, "/Playlists") || strstr(path, "/playlists?") == path);
    if (busy && makes) { busy = false; busy_once = true; out->status = 503; l->size = 0; so_line_add(l, "busy"); }
    if (!video || sim.type != SOTTO_SOURCE_JELLYFIN || strstr(path, "/Playlists/") != path) return;
    if (!strcmp(r->method, "POST") && r->body_size)
        *(so_str_of((const char *)r->body).size && strstr((const char *)r->body, "\"video1\"") ? &with_video : &without_video) += 1;
    char *at = !strcmp(r->method, "GET") && l->size ? strstr(l->at, "\"Items\":[") : NULL;
    if (!at) return;
    so_line m = { 0 };
    u32 size = (u32)(at + 9 - l->at);
    so_line_str(&m, (so_str){ l->at, size });
    so_line_add(&m, "{\"Id\":\"video1\",\"PlaylistItemId\":\"v1\",\"Type\":\"MusicVideo\",\"Name\":\"Film\"}");
    if (l->at[size] != ']') so_line_add(&m, ",");
    so_line_str(&m, (so_str){ l->at + size, l->size - size });
    so_free(l->at);
    *l = m;
}

static const char *kind(void) { return (const char *[]){ "", "", "Subsonic", "Jellyfin", "Plex" }[sim.type]; }
static void begin(u32 type) { // "One" with 1 to 6 and "Two" with 10 20 30, on both sides
    sim_begin(type);
    for (u32 i = 0; i < 2; i++) {
        sim_list *p = list_new(i ? "Two" : "One");
        p->fresh = false;
        for (u32 k = 0; k < (i ? 3 : 6); k++) list_add(p, i ? 10 + k * 10 : 1 + k);
    }
    delete_tree(base);
    folder_make(base);
    gone_host = NULL;
    busy = busy_once = video = false;
    lose_at = with_video = without_video = 0;
    told_look = look;
    start("app");
    sign_in();
}
static void sync_(i32 whole) { sotto_scan(s, whole); settle(); }
static void add_there(const char *title, u32 t) { sim_list *p = there(title); CHECK(p); if (p) { list_add(p, t); list_changed(p); } }
static bool ends(const char *story, const char *wanted) { // compares both sides after some syncs
    sim.away = false;
    settle();
    sync_(0); sync_(1); sync_(0);
    static view a, b;
    a = of_app();
    b = of_server();
    bool good = !strcmp(a.text, wanted) && !strcmp(b.text, wanted);
    CHECK(good, "%s, %s:\n    wanted      %s\n    the app     %s\n    the server  %s", story, kind(), wanted, a.text, b.text);
    return good;
}

// ---- Stories ----
// the connection breaks after the app has read the list and before it writes it; another device changes the list; the
// connection returns
static void read_then_changed(void) {
    CHECK(sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[33]));
    for (u32 i = 0; i < 10 && !queued; i++) sotto_pump(s, 0);
    sim.away = true;
    for (u32 i = 0; i < 6; i++) { answer_all(); sotto_pump(s, 0); }
    add_there("One", 77);
    so_test_skip += 500;
    ends("read, then changed over there", "liked; played; \"One\" 1 2 3 4 5 6 33 77; \"Two\" 10 20 30");
}
static void undone_after_a_sync(void) { // the change of the other device stays; if the list no longer matches, the undo fails and says so
    for (u32 wait = 0; wait < 2; wait++) { // wait: the server learns of the change before the other device makes its own
        const char *title = wait ? "Two" : "One", *out = wait ? "\"Two\" 10 30 41" : "\"One\" 1 3 4 5 6 40",
                   *in = wait ? "\"Two\" 10 20 30 41" : "\"One\" 1 2 3 4 5 6 40";
        u32 n = sotto_playlist_remove(s, list(title), 1, 1);
        CHECK(n);
        if (wait) settle();
        add_there(title, 40 + wait);
        sync_(0);
        i32 r = sotto_undo(s, n);
        CHECK(!r || r == SOTTO_NOT_FOUND, "%d", r);
        settle(); sync_(0); sync_(1);
        static view a, b;
        a = of_app();
        b = of_server();
        CHECK(strstr(a.text, r ? out : in) && !strcmp(a.text, b.text), "%s, %s: undo says %d, the app %s, the server %s", title, kind(), r, a.text, b.text);
    }
}
static void deleted_there(void) { // while this app is offline and adds to the list
    sim.away = true;
    for (u32 i = 0; i < 3; i++) CHECK(sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[40 + i]));
    settle();
    list_free(there("One"));
    ends("deleted over there", "liked; played; \"One\" 1 2 3 4 5 6 40 41 42; \"Two\" 10 20 30");
}
static void too_busy(void) { // the server answers 503 but may have made the list all the same: there must not be two
    busy = true;
    CHECK(sotto_playlist_add(s, sotto_new_playlist(s, "New"), SOTTO_TRACK, tracks[60]));
    settle();
    CHECK(busy_once);
    ends("a new list and 503", "liked; played; \"New\" 60; \"One\" 1 2 3 4 5 6; \"Two\" 10 20 30");
}
static void new_and_filled_there(void) { // the server made the list, the answer is lost, and another device adds a track to it
    CHECK(sotto_playlist_add(s, sotto_new_playlist(s, "New"), SOTTO_TRACK, tracks[60]));
    for (u32 i = 0; i < 40 && !there("New"); i++) { lose_at = 1; sotto_pump(s, 0); if (!there("New")) { lose_at = 0; sim.away = false; answer_all(); } }
    CHECK(there("New"), "it was not made");
    lose_at = 0;
    add_there("New", 61);
    ends("a new list, filled over there", "liked; played; \"New\" 60 61; \"One\" 1 2 3 4 5 6; \"Two\" 10 20 30");
}
static void taken_back_at_once(void) { // the list must be the same one as before, not a new one with its name
    u32 id = there("One")->id;
    CHECK(!sotto_undo(s, sotto_delete_playlist(s, list("One"))));
    ends("deleted and taken back", "liked; played; \"One\" 1 2 3 4 5 6; \"Two\" 10 20 30");
    CHECK(there("One") && there("One")->id == id);
}
static void a_film_in_it(void) { // the app does not know films, and must not remove one from a playlist
    if (sim.type != SOTTO_SOURCE_JELLYFIN) return;
    video = true;
    list_changed(there("One"));
    sync_(0);
    CHECK(sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[33]));
    settle();
    CHECK(with_video && !without_video, "written %u times with it, %u without", with_video, without_video);
}
// Changes that wait for one server are not sent to another. Jellyfin and Plex have an identity: whatever the address,
// it is the same server.
static void two_servers(void) {
    if (sim.type != SOTTO_SOURCE_NAVIDROME) return;
    gone_host = "sim.invalid";
    CHECK(sotto_like(s, SOTTO_TRACK, tracks[50], 1) && sotto_delete_playlist(s, list("Two")));
    CHECK(sotto_playlist_add(s, sotto_new_playlist(s, "New"), SOTTO_TRACK, tracks[60]));
    settle();
    CHECK(!sotto_sign_in(s, sim.type, "http://other.invalid", "admin", "secret-pw"));
    settle();
    sync_(0);
    static view v;
    v = of_server();
    CHECK(!strcmp(v.text, "liked; played; \"One\" 1 2 3 4 5 6; \"Two\" 10 20 30"), "the other server was told: %s", v.text);
    gone_host = NULL;
    CHECK(!sotto_sign_in(s, sim.type, "http://sim.invalid", "admin", "secret-pw"));
    settle();
    ends("another server in between", "liked 50; played; \"New\" 60; \"One\" 1 2 3 4 5 6");
}

// ---- Killed at any moment ----
// What the app shows after its restart counts. If it shows the change, the server must have it in the end. If the app
// was killed before the change was saved, both sides are as before or as changed. Nothing may be there twice.
static u32 k_like(void) { return sotto_like(s, SOTTO_TRACK, tracks[50], 1); }
static u32 k_delete(void) { return sotto_delete_playlist(s, list("One")); }
static u32 k_new(void) { return sotto_playlist_add(s, sotto_new_playlist(s, "New"), SOTTO_TRACK, tracks[60]); }
static u32 k_new_empty(void) { return sotto_new_playlist(s, "New"); }
static u32 k_new_and_gone(void) {
    sotto_id p = sotto_new_playlist(s, "New");
    sotto_playlist_add(s, p, SOTTO_TRACK, tracks[60]);
    return sotto_delete_playlist(s, p);
}
static u32 k_rename(void) { return sotto_rename_playlist(s, list("One"), "Uno"); }
static u32 k_out(void) { return sotto_playlist_remove(s, list("One"), 1, 2); }
static u32 k_back(void) { u32 n = sotto_delete_playlist(s, list("One")); return n && !sotto_undo(s, n); }
static const struct {
    const char *name;
    u32 (*change)(void);
} changes[] = { { "like", k_like }, { "delete", k_delete }, { "new list", k_new }, { "new empty list", k_new_empty }, { "new list deleted", k_new_and_gone },
    { "rename", k_rename }, { "tracks out", k_out }, { "delete and undo", k_back } };
static void killed(u32 type) {
    u32 early = 0, late = 0;
    for (u32 c = 0; c < SO_LEN(changes); c++) for (u32 away = 0; away < 2; away++) for (u32 at = 0; at < 14; at++) {
        static view before, wanted, back, a, b;
        char command[800];
        begin(type);
        sotto_rest(s);
        before = of_app();
        sim.away = away;
        CHECK(changes[c].change());
        wanted = of_app();
        for (u32 i = 0; i < at; i++) { if (i % 2) answer_all(); sotto_pump(s, 0); so_test_skip += 60; }
        snprintf(command, sizeof command, "cp -r '%s/app' '%s/killed'", base, base);
        CHECK(!system(command));
        sim.away = true; // nothing that the app sends while it closes may arrive
        stop();
        start("killed");
        back = of_app();
        sim.away = false;
        settle();
        sync_(0); sync_(0);
        a = of_app();
        b = of_server();
        stop();
        bool is = !strcmp(back.text, wanted.text), right = !strcmp(a.text, wanted.text) || (!is && !strcmp(a.text, before.text));
        // Plex removes tracks one by one. Without a saved change, some may be removed and some not, but both sides must
        // still agree.
        if (!right && type == SOTTO_SOURCE_PLEX && changes[c].change == k_out && !is) right = strstr(a.text, "\"One\" 1 3 4 5 6;") != NULL;
        *(is ? &late : &early) += 1;
        CHECK(right && !strcmp(a.text, b.text),
            "%s, killed at %u, %s, %s:\n    before      %s\n    wanted      %s\n    after it    %s\n    the app     %s\n    the server  %s", changes[c].name,
            at, away ? "away" : "connected", kind(), before.text, wanted.text, back.text, a.text, b.text);
    }
    printf("killed, kind %u: %u times before it was saved, %u times after\n", type, early, late);
}

// ---- Both sides, at random ----
// Every track is added at most once and removed at most once, by either side, so the expected result is known.
static u64 seed;
static u32 any(u32 n) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (u32)(seed >> 33) % n; }
static char told[8000];
static void say_(const char *form, ...) { size_t n = strlen(told); va_list v; va_start(v, form); vsnprintf(told + n, sizeof told - n, form, v); va_end(v); }
static bool between(void) { for (u32 i = 0; i < 3; i++) sotto_pump(s, 0); return !queued; } // false while a list was read and not yet written
static bool both(u32 type, u32 n, bool lossy, bool restarts) {
    static bool in[SIM_TRACKS], used[SIM_TRACKS], is[SIM_TRACKS];
    seed = n * 7919ull + type;
    *told = 0;
    begin(type);
    memset(in, 0, sizeof in);
    memset(used, 0, sizeof used);
    memset(is, 0, sizeof is);
    for (u32 i = 1; i <= 6; i++) in[i] = used[i] = true;
    for (u32 i = 0, steps = 6 + any(14); i < steps; i++) {
        u32 what = any(12), t = 40 + any(250);
        sim_list *p = there("One");
        if (what < 2 && !used[t]) { if (sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[t])) { in[t] = used[t] = true; say_(" +%u", t); } }
        else if (what < 4) {
            sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, list("One"), SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
            if (l && l->count > 1) {
                u32 k = any(l->count), g = number_in(l->ids[k]);
                if (g < SIM_TRACKS && in[g] && sotto_playlist_remove(s, list("One"), k, 1)) { in[g] = false; say_(" -%u", g); }
            }
            sotto_free_list(l);
        }
        else if (what < 6 && !used[t] && between()) { list_add(p, t); list_changed(p); in[t] = used[t] = true; say_(" there+%u", t);
        } else if (what == 6 && between() && p->count > 1) {
            u32 k = any(p->count), g = p->at[k].track;
            if (in[g]) {
                list_out(p, k);
                list_changed(p);
                in[g] = false;
                say_(" there-%u", g);
            }
        } else if (what == 7) {
            sim.away = !sim.away;
            say_(" away%d", sim.away);
        } else if (what == 8) {
            settle();
            say_(" settle");
        } else if (what == 9) {
            sotto_scan(s, any(4) == 0);
            say_(" scan");
            if (type == SOTTO_SOURCE_JELLYFIN || any(2)) settle();
        } else if (what == 10 && lossy) {
            lose_at = 1 + any(5);
            say_(" lose%u", lose_at);
        } else if (what == 11 && restarts) {
            stop();
            start("app");
            say_(" restart");
        }
        // Jellyfin takes only whole lists: a change by another device in the second between reading and writing can be
        // lost
        if (type == SOTTO_SOURCE_JELLYFIN) settle();
        else if (any(2)) for (u32 k = any(4); k--;) { answer_all(); sotto_pump(s, 0); }
    }
    lose_at = 0;
    sim.away = false;
    settle();
    sync_(0); sync_(1); sync_(0);
    sim_list *p = there("One");
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, list("One"), SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    bool good = p && l && l->count == p->count;
    for (u32 k = 0; good && k < p->count; k++) { good = !is[p->at[k].track] && number_in(l->ids[k]) == p->at[k].track; is[p->at[k].track] = true; }
    good = good && !memcmp(is, in, sizeof is);
    sotto_free_list(l);
    if (!good) {
        say_("\n    wanted     ");
        for (u32 t = 0; t < SIM_TRACKS; t++) if (in[t]) say_(" %u", t);
        say_("\n    the server ");
        for (u32 k = 0; p && k < p->count; k++) say_(" %u", p->at[k].track);
    }
    CHECK(good, "both sides, %s, number %u:%s", kind(), n, told);
    stop();
    return good;
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        void (*run)(void);
    } stories[] = { { "read", read_then_changed }, { "undone", undone_after_a_sync }, { "deleted", deleted_there }, { "busy", too_busy },
        { "filled", new_and_filled_there }, { "back", taken_back_at_once }, { "film", a_film_in_it }, { "servers", two_servers } };
    const char *only = argc > 1 ? argv[1] : "", *many = getenv("SEEDS");
    snprintf(base, sizeof base, "%s/x", work_make("sotto_test_both"));
    flac_make(&music, (const char *[]){ "TITLE=x", NULL }, NULL, 0, 1);
    for (u32 type = SOTTO_SOURCE_NAVIDROME; type <= SOTTO_SOURCE_PLEX; type++) {
        for (u32 i = 0; i < SO_LEN(stories); i++) if (strstr(stories[i].name, only)) { begin(type); stories[i].run(); stop(); }
        if (strstr("killed", only)) killed(type);
        for (u32 way = 0, bad = 0; way < 3 && strstr("both", only); way++) {
            for (u32 n = 1, to = many ? (u32)atoi(many) : 40; n <= to; n++) bad += !both(type, n, way == 1, way == 2);
            if (way == 2) printf("both sides, kind %u: %u bad\n", type, bad);
        }
    }
    return test_end("both");
}
