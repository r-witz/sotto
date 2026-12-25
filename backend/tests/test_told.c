// Makes every change that a server should be told about, through sotto.h, against the simulated servers of
// server_sim.h: with a connection, without one, with the app closed in between, and just before another source is
// chosen. In the end the app must show what it showed after the change, the server must hold the same, and so must an
// app that signs in for the first time.
// test_told ROW: only the rows with this in their name. SHOW=1 prints each. KIND and WAY select one kind of server and
// one way.
#include "told.h"

// ---- The rows ----
static u32 like(void) { return sotto_like(s, SOTTO_TRACK, tracks[50], 1); }
static u32 unlike(void) { return sotto_like(s, SOTTO_TRACK, tracks[7], 0); }
static u32 like_and_back(void) { like(); return sotto_like(s, SOTTO_TRACK, tracks[50], 0); }
static u32 like_many(void) { u32 n = 0; for (u32 i = 0; i < 40; i++) n = sotto_like(s, SOTTO_TRACK, tracks[100 + i], 1); return n; }
static u32 new_list(void) { return sotto_new_playlist(s, "New"); }
static u32 new_and_add(void) {
    sotto_id p = sotto_new_playlist(s, "New");
    for (u32 i = 0; i < 3; i++) sotto_playlist_add(s, p, SOTTO_TRACK, tracks[60 + i * 7]);
    return p;
}
static u32 add_later(void) { return sotto_playlist_add(s, list("New"), SOTTO_TRACK, tracks[99]); }
static u32 new_and_rename(void) { return sotto_rename_playlist(s, new_and_add(), "Newer"); }
static u32 new_and_delete(void) { return sotto_delete_playlist(s, new_and_add()); }
static u32 rename_it(void) { return sotto_rename_playlist(s, list("One"), "Other \xc3\xa4 & \"1\""); }
static u32 delete_it(void) { return sotto_delete_playlist(s, list("One")); }
static u32 delete_and_new(void) { delete_it(); return sotto_playlist_add(s, sotto_new_playlist(s, "One"), SOTTO_TRACK, tracks[9]); }
static u32 add_track(void) { return sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[33]); }
static u32 add_album(void) { sotto_track t; return sotto_get_tracks(s, &tracks[205], 1, &t) ? sotto_playlist_add(s, list("One"), SOTTO_ALBUM, t.album) : 0; }
static u32 take_out(void) { return sotto_playlist_remove(s, list("One"), 1, 2); }
static u32 take_out_all(void) { return sotto_playlist_remove(s, list("Two"), 0, 3); }
static u32 move_it(void) { return sotto_playlist_move(s, list("One"), 0, 4); }
static u32 all_of_it(void) { add_track(); take_out(); move_it(); return rename_it(); }
static u32 play_it(void) { // played to its end, which needs no connection any more
    CHECK(!sotto_play_tracks(s, &tracks[3], 1, 0, 0, SOTTO_NOTHING, 0));
    bool away = sim.away;
    sim.away = false;
    sotto_track t = { 0 };
    double end = so_now() + 8000;
    while (t.plays == 0 && so_now() < end) {
        answer_all();
        sotto_pump(s, 5);
        front_read(&f);
        sotto_player p;
        sotto_get_player(s, &p);
        if (p.position > 50) sim.away = away;
        sotto_get_tracks(s, &tracks[3], 1, &t);
        usleep(1000);
    }
    CHECK(t.plays == 1, "%u plays", t.plays);
    return 1;
}
enum { STAYS, AT_ONCE, LATER, SAME }; // whether and when the change is undone; SAME: nothing is different afterwards
static const struct row { const char *name; u32 (*before)(void), (*change)(void); u32 back;
} rows[] = { { "like", NULL, like, STAYS }, { "like, back", NULL, like, AT_ONCE }, { "like, back later", like, NULL, LATER }, { "unlike", NULL, unlike, STAYS },
    { "unlike, back", NULL, unlike, AT_ONCE }, { "unlike, back later", unlike, NULL, LATER }, { "like and unlike", NULL, like_and_back, SAME },
    { "like 40", NULL, like_many, STAYS }, { "new playlist", NULL, new_list, STAYS }, { "new playlist, tracks", NULL, new_and_add, STAYS },
    { "new playlist, tracks later", new_list, add_later, STAYS }, { "new playlist, name", NULL, new_and_rename, STAYS },
    { "new playlist, deleted", NULL, new_and_delete, SAME }, { "rename", NULL, rename_it, STAYS }, { "rename, back", NULL, rename_it, AT_ONCE },
    { "rename, back later", rename_it, NULL, LATER }, { "delete", NULL, delete_it, STAYS }, { "delete, back", NULL, delete_it, AT_ONCE },
    { "delete, back later", delete_it, NULL, LATER }, { "delete, new with this name", NULL, delete_and_new, STAYS }, { "add", NULL, add_track, STAYS },
    { "add, back", NULL, add_track, AT_ONCE }, { "add, back later", add_track, NULL, LATER }, { "add an album", NULL, add_album, STAYS },
    { "add an album, back later", add_album, NULL, LATER }, { "remove", NULL, take_out, STAYS }, { "remove, back", NULL, take_out, AT_ONCE },
    { "remove, back later", take_out, NULL, LATER }, { "remove all", NULL, take_out_all, STAYS }, { "remove all, back later", take_out_all, NULL, LATER },
    { "move", NULL, move_it, STAYS }, { "move, back", NULL, move_it, AT_ONCE }, { "move, back later", move_it, NULL, LATER },
    { "four things", NULL, all_of_it, STAYS }, { "played", NULL, play_it, STAYS } };
// LOST, LOST_2, LOST_3: the server carried out the first, second or third request, but the app was closed before the
// answer arrived. The app cannot know this and sends the request again, so a new playlist or a play may be there twice.
// This is a known limit; nothing else may differ.
// EARLY: the app was started a moment ago, and has not contacted the server yet. RESTED: the app was put in the
// background (sotto_rest) and then killed. SAVED: the app was killed right after the change was saved. SYNC_SWITCHED:
// another source is chosen during a sync.
enum { CONNECTED, AWAY, AWAY_CLOSED, CLOSED, SWITCHED, AWAY_SWITCHED, SYNC_SWITCHED, EARLY, RESTED, SAVED, LOST, LOST_2, LOST_3, WAYS };
static const char *const ways[] = { "connected", "away", "away and closed", "closed at once", "source changed at once", "away, source changed",
    "source changed in a sync", "just opened", "background, killed", "saved, killed", "first answer lost", "second answer lost", "third answer lost" };
static u32 twice;

static bool one(u32 type, u32 way, const struct row *w) {
    sim_begin(type);
    for (u32 i = 0; i < 2; i++) {
        sim_list *p = list_new(i ? "Two" : "One");
        p->fresh = false;
        for (u32 k = 0; k < (i ? 3 : 6); k++) list_add(p, i ? 10 + k * 10 : 1 + k);
    }
    sim.liked[7] = sim.liked[8] = true;
    delete_tree(base);
    folder_make(base);
    start("app");
    sign_in();
    static view first, wanted, shown, held, again;
    first = of_app();
    u32 change = w->before ? w->before() : 0;
    if (w->before) { CHECK(change); settle(); if (w->back != LATER) first = of_app(); }
    sim.away = way == AWAY || way == AWAY_CLOSED || way == AWAY_SWITCHED || way == RESTED || way == SAVED;
    if (way == EARLY) { stop(); start("app"); }
    // By now the hearts were read once, and are requested a second time.
    if (way == SYNC_SWITCHED) { sotto_scan(s, 1); for (u32 i = 0; i < 5; i++) { sotto_pump(s, 0); answer_all(); } }
    if (w->change) { change = w->change(); CHECK(change, "nothing was changed"); }
    if (w->back == AT_ONCE || w->back == LATER) CHECK(!sotto_undo(s, change));
    wanted = of_app();
    bool good = (strcmp(first.text, wanted.text) != 0) == (w->back == STAYS);
    if (way == SWITCHED || way == AWAY_SWITCHED || way == SYNC_SWITCHED) {
        CHECK(!sotto_use_files(s));
        settle();
        sotto_source o;
        CHECK((sotto_get_source(s, &o), o.type == SOTTO_SOURCE_LOCAL) && !sotto_use_server(s, type));
    } else if (way == RESTED || way == SAVED) {
        char copy[700];
        if (way == RESTED) sotto_rest(s);
        else { usleep(310000); sotto_pump(s, 0); } // saving is due after 300 ms, in the same turn in which the server would be told
        snprintf(copy, sizeof copy, "cp -r '%s/app' '%s/killed'", base, base); // the state on the disk now
        CHECK(!system(copy));
        stop();
        start("killed");
    } else if (way != CONNECTED && way != AWAY && way != EARLY) {
        for (u32 i = LOST; i <= way; i++) { if (i > LOST) answer_all(); for (u32 k = 0; k < 5; k++) sotto_pump(s, 20); }
        stop();
        start("app");
    }
    settle();
    sim.away = false;
    sotto_scan(s, 0);
    settle();
    sotto_scan(s, 1);
    settle();
    shown = of_app();
    held = of_server();
    stop();
    start("another"); // an app that signs in for the first time
    sign_in();
    again = of_app();
    stop();
    // A play is sent only when it counts.
    bool lost = way >= LOST || (w->change == play_it && (way == CLOSED || way == SWITCHED || way == SYNC_SWITCHED || way == RESTED || way == SAVED)),
         same = !strcmp(shown.text, wanted.text);
    good = good && !strcmp(held.text, shown.text) && !strcmp(again.text, shown.text) && (same || (lost && !strcmp(shown.once, wanted.once)));
    twice += good && !same;
    CHECK(good, "%s, %s, %s", (const char *[]){ "", "", "Subsonic", "Jellyfin", "Plex" }[type], ways[way], w->name);
    if (!good || getenv("SHOW")) fprintf(stderr, "    before      %s\n    changed     %s\n    shown       %s\n    the server  %s\n    another app %s\n",
        first.text, wanted.text, shown.text, held.text, again.text);
    return good;
}

// The connection breaks twice, each time after the server carried out a request and before the answer: once with the
// first change of a playlist, and once with the second. In the end the list must be as the user left it, in the app and
// on the server.
static u32 two_off(void) { add_track(); return sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[34]); }
static u32 two_out(void) { return sotto_playlist_remove(s, list("One"), 6, 2); }
static u32 one_out(void) { return sotto_playlist_remove(s, list("One"), 1, 1); }
static u32 one_again(void) { return sotto_playlist_add(s, list("One"), SOTTO_TRACK, tracks[2]); }
// A new playlist is deleted, and the deletion is undone, before the server has confirmed that it was created. Then a
// track is added. All of it must stay.
static void back_before_it_was_made(u32 type) {
    static view wanted, shown, held;
    // late: the track is added after the answer has arrived. The list is deleted and restored one to four times.
    for (u32 way = 0; way < 8; way++) {
        u32 late = way % 2;
        sim_begin(type);
        delete_tree(base);
        folder_make(base);
        start("app");
        sign_in();
        sotto_id p = sotto_new_playlist(s, "New");
        CHECK(sotto_playlist_add(s, p, SOTTO_TRACK, tracks[60]));
        for (u32 i = 0; i < 5 && !queued; i++) sotto_pump(s, 0);
        CHECK(queued, "it was not sent");
        for (u32 i = 0; i <= way / 2; i++) { CHECK(!sotto_undo(s, sotto_delete_playlist(s, p))); sotto_pump(s, 0); }
        if (late) { answer_all(); sotto_pump(s, 0); }
        CHECK(sotto_playlist_add(s, p, SOTTO_TRACK, tracks[70]));
        wanted = of_app();
        settle();
        for (u32 k = 0; k < 2; k++) { sotto_scan(s, k); settle(); }
        shown = of_app();
        held = of_server();
        stop();
        CHECK(!strcmp(shown.text, wanted.text) && !strcmp(held.text, wanted.text), "%s, back before it was made, %u: wanted %s, shown %s, the server %s",
            (const char *[]){ "", "", "Subsonic", "Jellyfin", "Plex" }[type], way, wanted.text, shown.text, held.text);
    }
}
// The answer to a change of a playlist has arrived. At the same moment a track is removed and a sync begins: the track
// must stay removed.
static void changed_as_a_sync_begins(u32 type) {
    static view wanted, shown, held;
    sim_begin(type);
    delete_tree(base);
    folder_make(base);
    start("app");
    sign_in();
    CHECK(sotto_like(s, SOTTO_TRACK, tracks[50], 1)); // sent first; meanwhile the new list and its tracks become a single change
    sotto_id p = sotto_new_playlist(s, "New");
    CHECK(sotto_playlist_add(s, p, SOTTO_TRACK, tracks[60]) && sotto_playlist_add(s, p, SOTTO_TRACK, tracks[70]));
    for (u32 i = 0; i < 5 && !queued; i++) sotto_pump(s, 0);
    CHECK(queued, "it was not sent");
    while (queued) { answer_all(); sotto_pump(s, 0); } // the last answer was read, but this has not been saved yet
    CHECK(sotto_playlist_remove(s, p, 0, 1));
    sotto_scan(s, 0);
    wanted = of_app();
    settle();
    for (u32 k = 0; k < 2; k++) { sotto_scan(s, k); settle(); }
    shown = of_app();
    held = of_server();
    stop();
    CHECK(!strcmp(shown.text, wanted.text) && !strcmp(held.text, wanted.text), "%s, changed as a sync begins: wanted %s, shown %s, the server %s",
        (const char *[]){ "", "", "Subsonic", "Jellyfin", "Plex" }[type], wanted.text, shown.text, held.text);
}
static u32 lost_twice(u32 type) {
    static const struct { const char *name; u32 (*first)(void), (*second)(void); } stories[] = {
        { "two in, two out", two_off, two_out }, { "one out, and in again", one_out, one_again }, { "two in, another out", two_off, one_out } };
    u32 bad = 0;
    for (u32 i = 0; i < SO_LEN(stories); i++) for (u32 round = 0; round < 72; round++) {
        static view wanted, shown, held;
        u32 at = round % 36;
        bool restart = round >= 36;
        sim_begin(type);
        sim_list *p = list_new("One");
        p->fresh = false;
        for (u32 k = 0; k < 6; k++) list_add(p, 1 + k);
        delete_tree(base);
        folder_make(base);
        start("app");
        sign_in();
        for (u32 k = 0; k < 2; k++) {
            sim.away = false;
            lose_at = 1 + (k ? at / 6 : at % 6);
            CHECK(k ? stories[i].second() : stories[i].first());
            for (u32 n = 0; n < 12; n++) { sotto_pump(s, 0); answer_all(); }
        }
        wanted = of_app();
        lose_at = 0;
        sim.away = false;
        if (restart) { stop(); start("app"); }
        settle();
        for (u32 k = 0; k < 2; k++) { sotto_scan(s, k); settle(); }
        shown = of_app();
        held = of_server();
        stop();
        bool good = !strcmp(shown.text, wanted.text) && !strcmp(held.text, wanted.text);
        bad += !good;
        CHECK(good, "%s, lost twice, %s, %u and %u%s: wanted %s, shown %s, the server %s", (const char *[]){ "", "", "Subsonic", "Jellyfin", "Plex" }[type],
            stories[i].name, 1 + at % 6, 1 + at / 6, restart ? ", restarted" : "", wanted.text, shown.text, held.text);
    }
    return bad;
}

// Plex: a long list changes so much that it is emptied and filled again, and the app is killed in between.
static void killed_while_empty(void) {
    sim_begin(SOTTO_SOURCE_PLEX);
    sim_list *p = list_new("One");
    p->fresh = false;
    for (u32 k = 0; k < 80; k++) list_add(p, 1 + k);
    delete_tree(base);
    folder_make(base);
    start("app");
    sign_in();
    kill_when_empty = true;
    for (u32 i = 0; i < 40; i++) CHECK(sotto_playlist_move(s, list("One"), 0, 79));
    static view wanted, shown, held;
    wanted = of_app();
    for (u32 i = 0; i < 2000 && kill_when_empty; i++) { answer_all(); sotto_pump(s, 20); }
    CHECK(!kill_when_empty && !sim.lists[0].count, "it was not emptied");
    kill_when_empty = false;
    stop();
    start("killed");
    settle();
    shown = of_app();
    held = of_server();
    CHECK(!strcmp(shown.text, wanted.text) && !strcmp(held.text, wanted.text), "\n    wanted      %s\n    shown       %s\n    the server  %s", wanted.text,
        shown.text, held.text);
    stop();
}

int main(int argc, char **argv) {
    const char *only = argc > 1 ? argv[1] : "", *kind = getenv("KIND"), *how = getenv("WAY");
    snprintf(base, sizeof base, "%s/x", work_make("sotto_test_told"));
    flac_make(&music, (const char *[]){ "TITLE=x", NULL }, NULL, 0, 1);
    u32 done = 0, good = 0;
    for (u32 type = SOTTO_SOURCE_NAVIDROME; type <= SOTTO_SOURCE_PLEX; type++) if (!kind || (u32)atoi(kind) == type)
        for (u32 way = 0; way < WAYS; way++) if (!how || (u32)atoi(how) == way)
            // after a restart nothing can be undone
            for (u32 i = 0; i < SO_LEN(rows); i++) if (strstr(rows[i].name, only) && !(way == EARLY && rows[i].back == LATER)
                && !(way == SAVED && rows[i].back != STAYS)) { // these wait
                done++; good += one(type, way, &rows[i]); }
    if (!*only && (!how || (u32)atoi(how) == WAYS))
        for (u32 type = SOTTO_SOURCE_NAVIDROME; type <= SOTTO_SOURCE_PLEX; type++)
            if (!kind || (u32)atoi(kind) == type) {
                back_before_it_was_made(type);
                changed_as_a_sync_begins(type);
                printf("lost twice, kind %u: %u of 216 bad\n", type, lost_twice(type));
            }
    if (!*only && !how && (!kind || atoi(kind) == SOTTO_SOURCE_PLEX)) killed_while_empty();
    printf("told: %u of %u rows, %u of them with something twice after a lost answer\n", good, done, twice);
    return test_end("told");
}
