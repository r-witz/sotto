// A music player for the terminal. It uses only sotto.h, so it is also the example to read before writing a front end.
//
// usage: sotto-cli [--data FOLDER] [--silent] [COMMAND ...]
//
// With a COMMAND it runs that one and ends. Without, it reads commands from standard input, one per line; "help" lists them. The program sleeps until
// a line is typed or the library has an event.
#include "../include/sotto.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if defined(_WIN32)
#include <conio.h>
#include <windows.h>
#else
#include <poll.h>
#endif

static sotto *s;
static uint32_t last_change;       // what "undo" takes back
static sotto_id shown[2000];       // the last list, so that "play 3" means its third row
static uint8_t shown_kind[2000];
static uint32_t shown_count;
static int quit;

// wait_for sleeps until the library calls wake, or for at most ms milliseconds (-1: no limit). With keys set, typed input ends the wait too, and the
// result is then 1.
#if defined(_WIN32)
static HANDLE woken, typed;        // a thread reads the input, because consoles and pipes cannot be waited for in the same way
static void wake(void *user) { (void)user; SetEvent(woken); }
static char typed_text[4000];
static int typed_size;
static HANDLE typed_used;
static int taken;
static DWORD WINAPI listen_to_keys(void *none) {
    do { typed_size = read(0, typed_text, sizeof typed_text); SetEvent(typed); WaitForSingleObject(typed_used, INFINITE); } while (typed_size > 0);
    (void)none;
    return 0;
}
static int wait_ready(void) {
    return (woken = CreateEventA(NULL, 0, 0, NULL)) && (typed = CreateEventA(NULL, 0, 0, NULL)) && (typed_used = CreateEventA(NULL, 0, 0, NULL));
}
static int wait_for(int ms, int keys) {
    static HANDLE listener;
    if (taken) { taken = 0; SetEvent(typed_used); } // the thread reads on only now, because getpass may have read a password in between
    if (keys && !listener) listener = CreateThread(NULL, 0, listen_to_keys, NULL, 0, NULL);
    return WaitForMultipleObjects(keys ? 2 : 1, (HANDLE[]){ woken, typed }, 0, ms < 0 ? INFINITE : (DWORD)ms) == WAIT_OBJECT_0 + 1;
}
static int read_keys(char *to, size_t room) { // only after wait_for returned 1
    int n = typed_size < (int)room ? typed_size : (int)room;
    if (n > 0) memcpy(to, typed_text, (size_t)n);
    taken = 1;
    return n;
}
static char *getpass(const char *ask) {
    static char text[200];
    size_t n = 0;
    fputs(ask, stdout);
    fflush(stdout);
    for (int c; (c = _getch()) != '\r' && c != '\n' && c != EOF;) if (n < sizeof text - 1) text[n++] = (char)c;
    text[n] = 0;
    puts("");
    return text;
}
#else
static int woken[2];               // wake writes, main reads
static void wake(void *user) { (void)user; if (write(woken[1], "", 1) < 0) {} }
static int wait_ready(void) { return !pipe(woken) && !fcntl(woken[0], F_SETFL, O_NONBLOCK) && !fcntl(woken[1], F_SETFL, O_NONBLOCK); }
static int wait_for(int ms, int keys) {
    struct pollfd f[2] = { { woken[0], POLLIN, 0 }, { 0, POLLIN, 0 } };
    char some[64];
    if (poll(f, keys ? 2 : 1, ms) < 0 && errno != EINTR) return 1;
    while (read(woken[0], some, sizeof some) > 0) {}
    return f[1].revents != 0;
}
static int read_keys(char *to, size_t room) { return (int)read(0, to, room); }
#endif

// ---- Showing ----
static const char *time_of(double ms) {
    static char t[4][24];
    static int i;
    long sec = (long)(ms / 1000);
    i = (i + 1) & 3;
    if (sec >= 3600) snprintf(t[i], sizeof t[i], "%ld:%02ld:%02ld", sec / 3600, sec / 60 % 60, sec % 60);
    else snprintf(t[i], sizeof t[i], "%ld:%02ld", sec / 60, sec % 60);
    return t[i];
}
static const char *format_of(const sotto_format *f) {
    static char t[80];
    int n = snprintf(t, sizeof t, "%s", sotto_codec_name(f->codec));
    if (f->bits && f->rate) snprintf(t + n, sizeof t - (size_t)n, " %u/%g", f->bits, f->rate / 1000.0);
    else if (f->kbps) snprintf(t + n, sizeof t - (size_t)n, " %u kbps", f->kbps);
    return t;
}
static void show_row(uint32_t kind, sotto_id id) {
    if (shown_count < 2000) { shown[shown_count] = id; shown_kind[shown_count++] = (uint8_t)kind; }
    printf("%4u  ", shown_count);
    if (kind == SOTTO_TRACK) {
        sotto_track t;
        if (sotto_get_tracks(s, &id, 1, &t))
            printf("%s%s - %s  (%s) %s %s%s\n", t.liked ? "* " : "", t.title, t.artist_name, t.album_title, time_of(t.length), format_of(&t.format),
                t.gone ? "  [its file is gone]" : "");
    } else if (kind == SOTTO_ALBUM) {
        sotto_album a;
        if (sotto_get_albums(s, &id, 1, &a))
            printf("%s%s - %s  %u, %u tracks, %s %s\n", a.liked ? "* " : "", a.title, a.artist_name, a.year, a.tracks, time_of((double)a.length),
                format_of(&a.format));
    } else if (kind == SOTTO_ARTIST) {
        sotto_artist a;
        if (sotto_get_artists(s, &id, 1, &a)) printf("%s  %u albums, %u tracks%s%s\n", a.name, a.albums, a.tracks, *a.genres ? ", " : "", a.genres);
    } else if (kind == SOTTO_PLAYLIST) {
        sotto_playlist p;
        if (sotto_get_playlists(s, &id, 1, &p)) printf("%s  %u tracks, %s\n", *p.title ? p.title : "Liked tracks", p.tracks, time_of((double)p.length));
    } else {
        sotto_tile t;
        if (sotto_get_tiles(s, kind, &id, 1, &t)) printf("%s  %u albums\n", *t.name ? t.name : "Before 1970", t.albums);
    }
}
static void show_rows(const char *title, const sotto_list *l) { // the numbers continue from the previous list
    if (l && l->count && *title) printf("%s\n", title);
    for (uint32_t i = 0; l && i < l->count; i++) show_row(l->kinds ? l->kinds[i] : l->kind, l->ids[i]);
}
// Shows a list of mixed kinds with sotto_get_rows, which fetches all rows in one call.
static void show_tiles(const char *title, sotto_list *l) {
    static sotto_row rows[64];
    uint8_t kinds[64];
    uint32_t n = l ? l->count : 0;
    if (n > 64) n = 64;
    for (uint32_t i = 0; i < n; i++) kinds[i] = l->kinds ? l->kinds[i] : (uint8_t)l->kind;
    if (n) { printf("%s\n", title); sotto_get_rows(s, kinds, l->ids, n, rows); }
    for (uint32_t i = 0; i < n && shown_count < 2000; i++) {
        const sotto_row *r = &rows[i];
        shown[shown_count] = r->id;
        shown_kind[shown_count++] = (uint8_t)r->kind;
        printf("%4u  %s%s%s", shown_count,
            *r->title                       ? r->title
                : r->kind == SOTTO_PLAYLIST ? "Liked tracks"
                                            : "Before 1970",
            *r->subtitle ? " - " : "", r->subtitle);
        if (r->count) printf(", %u %s", r->count, r->kind == SOTTO_ALBUM || r->kind == SOTTO_PLAYLIST ? "tracks" : "albums");
        printf("\n");
    }
    sotto_free_list(l);
}
static void show(const char *title, sotto_list *l) { show_rows(title, l); sotto_free_list(l); }

static void show_player(void) {
    sotto_player p;
    sotto_track t;
    sotto_get_player(s, &p);
    if (!p.track || !sotto_get_tracks(s, &p.track, 1, &t)) {
        printf("Nothing is playing. Volume %d%s\n", (int)(p.volume * 100 + 0.5f), p.muted ? ", muted" : "");
        return;
    }
    double at = p.position + (p.playing && !p.waiting ? sotto_now() - p.at : 0);
    printf("%s %s - %s  %s / %s  volume %d%s%s%s\n",
        p.waiting       ? "..."
            : p.playing ? ">"
                        : "||",
        t.title, t.artist_name, time_of(at < p.length ? at : p.length), time_of(p.length), (int)(p.volume * 100 + 0.5f), p.muted ? " (muted)" : "",
        p.shuffle ? "  shuffle" : "",
        p.repeat == SOTTO_REPEAT_ALL       ? "  repeat"
            : p.repeat == SOTTO_REPEAT_ONE ? "  repeat one"
                                           : "");
}
static void show_path(void) {
    static const char *const steps[] = { "the file has lost something", "the server sent a smaller copy", "volume", "same volume", "equaliser", "crossfade",
        "other rate", "channels mixed", "fewer bits", "the mixer of the system", "damaged", "an output that cannot be checked", "DSD as it is, packed as DoP",
        "made from DSD", "the output did not take it as DoP" };
    sotto_path p;
    sotto_get_path(s, &p);
    if (!p.file.codec) { printf("Nothing is playing\n"); return; }
    printf("%s", format_of(&p.file));
    for (uint32_t i = 0; i < sizeof steps / sizeof *steps; i++) if (p.steps >> i & 1) printf(" -> %s", steps[i]);
    printf(" -> %u Hz, %u bits, %u channels%s\n", p.rate, p.bits, p.channels, p.exact ? ", exact" : "");
}
static void show_queue(void) {
    sotto_queue *q = sotto_get_queue(s);
    for (uint32_t i = 0; q && i < q->count; i++) {
        sotto_track t;
        if (sotto_get_tracks(s, &q->tracks[i], 1, &t)) printf("%s e%u  %s - %s\n", i == q->current ? ">" : " ", q->entries[i], t.title, t.artist_name);
    }
    if (!q || !q->count) printf("The queue is empty\n");
    sotto_free_queue(q);
}
static void show_outputs(void) {
    for (uint32_t i = 0; i < sotto_output_count(s); i++) {
        sotto_output o;
        if (!sotto_get_output(s, i, &o))
            printf("%s %-24s %s%s%s\n", o.in_use ? ">" : " ", *o.id ? o.id : "(system)", o.name, o.present ? "" : "  [not there]",
                o.can_direct ? "  can take the samples as they are" : "");
    }
}
static void show_sources(void) {
    static const char *const type[] = { "none", "files", "Navidrome", "Jellyfin", "Plex", "hifi-api" };
    sotto_source o;
    sotto_scan_state c;
    sotto_get_source(s, &o);
    sotto_get_scan(s, &c);
    printf("Source: %s %s %s%s\n", type[o.type], o.name, o.address, o.type > SOTTO_SOURCE_LOCAL && !o.connected ? "  [no connection]" : "");
    for (uint32_t i = 0; o.type == SOTTO_SOURCE_LOCAL && i < sotto_folder_count(s); i++) printf("  %s\n", sotto_folder(s, i));
    for (uint32_t t = SOTTO_SOURCE_NAVIDROME; t <= SOTTO_SOURCE_HIFI; t++)
        if (t != o.type && sotto_get_known(s, t, &o)) printf("Signed in to %s as %s at %s\n", type[t], o.user, o.address);
    printf("%s: %u of %u, %u added, %u changed, %u removed, %u unreadable%s%s\n", c.running ? "Reading" : "Last read", c.done, c.total, c.added, c.changed,
        c.removed, c.unreadable, c.problem ? ". Problem: " : "", c.problem ? sotto_problem_text(c.problem) : "");
}
static void show_home(void) {
    static const char *const title[] = { "Recently added", "Your playlists", "Not played yet", "Not played in a while" };
    uint8_t order[4], on[4];
    sotto_list *pins = sotto_pins(s);
    uint32_t pinned = pins ? pins->count : 0;
    show_tiles("Pinned", pins);
    sotto_list *recent = sotto_recent(s, 6);
    if (!pinned && recent && !recent->count) { // nothing was played yet: show what there is instead
        show_tiles("Albums", sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, ""));
        show_tiles("Artists", sotto_home(s, SOTTO_HOME_ARTISTS, 6));
    }
    show_tiles("Recent", recent);
    sotto_get_home_order(s, order, on);
    for (int i = 0; i < 4; i++) if (on[i]) show_tiles(title[order[i]], sotto_home(s, order[i], 7));
}
static void show_search(const char *text) {
    sotto_results *r = sotto_search(s, text, 8);
    if (!r) return;
    if (r->best_kind) { printf("Best\n"); show_row(r->best_kind, r->best); } // with all details; for a tile, sotto_get_rows is enough
    show_rows("Tracks", &r->tracks);
    show_rows("Albums", &r->albums);
    show_rows("Artists", &r->artists);
    show_rows("Playlists", &r->playlists);
    show_rows("In the lyrics", &r->lyrics);
    for (uint32_t i = 0; i < r->lyrics.count; i++) printf("%6s  %s\n", r->times[i] == UINT32_MAX ? "" : time_of(r->times[i]), r->texts[i]);
    if (!shown_count) printf("Nothing found\n");
    sotto_free_results(r);
}
static void show_lyrics(void) {
    sotto_player p;
    sotto_lyrics w;
    sotto_get_player(s, &p);
    int32_t r = sotto_get_lyrics(s, p.track, &w);
    if (r != 1) printf("%s\n", r ? "No lyrics" : "They are being fetched: ask again");
    for (uint32_t i = 0; r == 1 && i < w.count; i++) if (w.timed) printf("%6s  %s\n", time_of(w.times[i]), w.lines[i]); else printf("%s\n", w.lines[i]);
}
static void show_look(sotto_id cover) {
    static sotto_look l;
    int32_t r = sotto_get_look(s, cover, 0, &l);
    if (r == SOTTO_READY) printf("fill #%06x, line #%06x, text #%06x, on fill #%06x, opacity %.2f\n", l.fill, l.line, l.text, l.on_fill, (double)l.opacity);
    else printf("%s\n", r ? sotto_problem_text(r) : "It is being made: ask again");
}

// ---- Doing ----
// Turns a word into a thing to play or change: "3" is the third row of the last list, "all" is everything, "liked" the playlist of liked tracks.
static int thing(const char *word, uint32_t *kind, sotto_id *id) {
    long n = strtol(word, NULL, 10);
    if (!strcmp(word, "all")) { *kind = SOTTO_EVERYTHING; *id = 0; return 1; }
    if (!strcmp(word, "liked")) { *kind = SOTTO_PLAYLIST; *id = SOTTO_LIKED; return 1; }
    if (n < 1 || n > (long)shown_count) { printf("Give the number of a row of the last list, all or liked\n"); return 0; }
    *kind = shown_kind[n - 1];
    *id = shown[n - 1];
    return 1;
}
static void told(int32_t problem) { if (problem) printf("%s\n", sotto_problem_text(problem)); }
static void changed(uint32_t change) { if (change) { last_change = change; printf("Done. \"undo\" takes it back\n"); } else printf("Nothing was changed\n"); }
static void open_page(uint32_t kind, sotto_id id) {
    if (kind == SOTTO_TRACK) { printf("%s\n", sotto_track_path(s, id)); return; }
    if (kind == SOTTO_ARTIST) {
        show("Most played", sotto_most_played(s, id, 5));
        show("Albums", sotto_get_list(s, SOTTO_ALBUM, kind, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, ""));
        show("Similar", sotto_similar(s, kind, id, 5));
        return;
    }
    if (kind == SOTTO_GENRE || kind == SOTTO_DECADE) {
        show("Albums", sotto_get_list(s, SOTTO_ALBUM, kind, id, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, ""));
        return;
    }
    show("Tracks", sotto_get_list(s, SOTTO_TRACK, kind, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, ""));
    if (kind == SOTTO_ALBUM) show("Similar", sotto_similar(s, kind, id, 5));
}

static const char help[] =
    "Look    home  albums [WORDS]  artists [WORDS]  playlists  genres  decades  search WORDS  searches  open N\n"
    "Play    play N|all|liked  shuffle N|all|liked  next  prev  pause  seek SECONDS  now  repeat off|all|one  mix on|off  path  lyrics  look N\n"
    "Queue   queue  after N (play next)  last N (add to queue)  go ENTRY  drop ENTRY  clear\n"
    "Change  like N  unlike N  pin N  unpin N  new TITLE  add N PLAYLIST  rename N TITLE  delete N  undo\n"
    "Sound   volume 0-100  mute  outputs  output ID  eq DB x10  same on|off  crossfade SECONDS  quality KBPS  direct on|off  dsd on|off\n"
    "Music   source  files  folder PATH  remove PATH  scan  server navidrome|jellyfin|plex|hifi ADDRESS USER (the password or key is asked for)  use TYPE  out TYPE\n"
    "        download N  delete-download N  downloads  measure on|off\n"
    "        wait (until all is read)  sleep SECONDS  quit\n";

static void read_events(void) {
    sotto_event e;
    while (sotto_next_event(s, &e)) {
        if (e.type == SOTTO_EVENT_TRACK && e.id) show_player();
        else if (e.type == SOTTO_EVENT_SOURCE) { shown_count = 0; last_change = 0; show_sources(); }
        else if (e.type == SOTTO_EVENT_PROBLEM) printf("Problem: %s\n", sotto_problem_text(e.problem));
        else if (e.type == SOTTO_EVENT_SIGN_IN) {
            sotto_sign_in_state g;
            sotto_get_sign_in(s, &g);
            if (g.problem) printf("Not signed in: %s\n", sotto_problem_text(g.problem));
            else if (*g.code) printf("Type %s at %s\n", g.code, g.link);
        }
    }
    fflush(stdout);
}
// Handles events for ms milliseconds, or only until the scan has ended.
static void live(double ms, int until_read) {
    double end = sotto_now() + ms;
    for (sotto_scan_state c;;) {
        read_events();
        sotto_get_scan(s, &c);
        double left = end - sotto_now();
        if (left <= 0 || (until_read && !c.running)) return;
        wait_for((int)left + 1, 0);
    }
}

static int on(const char *word) { return !strcmp(word, "on"); }
static uint32_t server_of(const char *word) {
    return !strcmp(word, "navidrome") ? SOTTO_SOURCE_NAVIDROME
        : !strcmp(word, "jellyfin")   ? SOTTO_SOURCE_JELLYFIN
        : !strcmp(word, "plex")       ? SOTTO_SOURCE_PLEX
        : !strcmp(word, "hifi")       ? SOTTO_SOURCE_HIFI
                                      : 0;
}
static void run(char *line) {
    char *a = line + strspn(line, " \t");
    a[strcspn(a, "\r\n")] = 0;
    char *b = a + strcspn(a, " ");
    if (*b) *b++ = 0;
    uint32_t kind = 0, first = shown_count;
    sotto_id id = 0;
    sotto_player p;
    sotto_sound d;
#define IS(word) !strcmp(a, word)
#define LIST(...) do { shown_count = 0; __VA_ARGS__; if (!shown_count) printf("Nothing here\n"); } while (0)
#define ON_THING(...) do { if (thing(b, &kind, &id)) { __VA_ARGS__; } } while (0)
    if (!*a || *a == '#') return;
    if (IS("help")) printf("%s", help);
    else if (IS("quit")) quit = 1;
    else if (IS("home")) LIST(show_home());
    else if (IS("albums")) LIST(show("", sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, b)));
    else if (IS("artists")) LIST(show("", sotto_get_list(s, SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, b)));
    else if (IS("playlists")) LIST(show("", sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "")));
    else if (IS("genres")) LIST(show("", sotto_get_list(s, SOTTO_GENRE, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "")));
    else if (IS("decades")) LIST(show("", sotto_get_list(s, SOTTO_DECADE, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "")));
    else if (IS("search")) { shown_count = 0; show_search(b); }
    else if (IS("searches")) LIST(show_tiles("Recent searches", sotto_recent_searches(s)));
    else if (IS("open")) ON_THING(if (kind != SOTTO_TRACK) shown_count = 0; sotto_remember_search(s, kind, id); open_page(kind, id));
    else if (IS("play") && !*b) { sotto_set_playing(s, 1); show_player(); }
    else if (IS("play") || IS("shuffle")) ON_THING(told(sotto_play(s, kind, id, IS("shuffle") ? SOTTO_ANY : 0, IS("shuffle"))));
    else if (IS("pause")) { sotto_get_player(s, &p); sotto_set_playing(s, !p.playing); show_player(); }
    else if (IS("next")) sotto_next(s);
    else if (IS("prev")) sotto_previous(s);
    else if (IS("seek")) { double ms = atof(b) * 1000; sotto_seek(s, ms > 0 ? ms < 4e9 ? (uint32_t)ms : UINT32_MAX : 0); }
    else if (IS("now")) show_player();
    else if (IS("repeat")) sotto_set_repeat(s, !strcmp(b, "all") ? SOTTO_REPEAT_ALL : !strcmp(b, "one") ? SOTTO_REPEAT_ONE : SOTTO_REPEAT_OFF);
    else if (IS("mix")) sotto_set_shuffle(s, on(b));
    else if (IS("path")) show_path();
    else if (IS("lyrics")) show_lyrics();
    else if (IS("look")) {
        sotto_track t = { 0 };
        sotto_album l = { 0 };
        ON_THING(if (kind == SOTTO_TRACK) sotto_get_tracks(s, &id, 1, &t); else if (kind == SOTTO_ALBUM) sotto_get_albums(s, &id, 1, &l);
            show_look(kind == SOTTO_TRACK ? t.cover : l.cover));
    }
    else if (IS("queue")) show_queue();
    else if (IS("after")) ON_THING(changed(sotto_play_next(s, kind, id)));
    else if (IS("last")) ON_THING(changed(sotto_play_last(s, kind, id)));
    else if (IS("go")) sotto_queue_go(s, (uint32_t)atoi(b + (*b == 'e')));
    else if (IS("drop")) changed(sotto_queue_remove(s, (uint32_t)atoi(b + (*b == 'e'))));
    else if (IS("clear")) changed(sotto_queue_clear(s));
    else if (IS("like") || IS("unlike")) ON_THING(changed(sotto_like(s, kind, id, IS("like"))));
    else if (IS("pin") || IS("unpin")) ON_THING(changed(sotto_pin(s, kind, id, IS("pin"))));
    else if (IS("new")) { if (sotto_new_playlist(s, b)) printf("Made: see playlists\n"); }
    else if (IS("add") || IS("rename")) {
        char *c = b + strcspn(b, " ");
        if (*c) *c++ = 0;
        uint32_t to_kind = 0;
        sotto_id to = 0;
        if (!thing(b, &kind, &id)) {}
        else if (IS("rename")) changed(kind == SOTTO_PLAYLIST ? sotto_rename_playlist(s, id, c) : 0);
        else { // the playlist goes by its name, because the numbers belong to the list the track is in
            sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
            for (uint32_t i = 0; l && i < l->count; i++) {
                sotto_playlist q;
                if (sotto_get_playlists(s, &l->ids[i], 1, &q) && !strcmp(q.title, c)) {
                    to = q.id;
                    to_kind = SOTTO_PLAYLIST;
                }
            }
            sotto_free_list(l);
            if (to_kind) changed(sotto_playlist_add(s, to, kind, id)); else printf("There is no playlist \"%s\"\n", c);
        }
    }
    else if (IS("delete")) ON_THING(changed(kind == SOTTO_PLAYLIST ? sotto_delete_playlist(s, id) : 0));
    else if (IS("undo")) { if (last_change) told(sotto_undo(s, last_change)); else printf("Nothing to take back\n"); last_change = 0; }
    else if (IS("volume")) sotto_set_volume(s, (float)atof(b) / 100);
    else if (IS("mute")) { sotto_get_player(s, &p); sotto_set_muted(s, !p.muted); }
    else if (IS("outputs")) show_outputs();
    else if (IS("output")) told(sotto_use_output(s, b));
    else if (IS("eq")) {
        float db[SOTTO_EQ_BANDS] = { 0 };
        for (int i = 0; i < SOTTO_EQ_BANDS && *b; i++) { char *end; db[i] = strtof(b, &end); if (end == b) break; b = end; }
        sotto_set_equaliser(s, db);
    }
    else if (IS("same") || IS("crossfade") || IS("quality") || IS("direct")) {
        sotto_get_sound(s, &d);
        if (IS("same")) d.same_volume = on(b);
        else if (IS("direct")) d.direct = on(b);
        else if (IS("quality")) d.quality = (uint32_t)atoi(b);
        else d.crossfade = (uint32_t)(atof(b) * 1000);
        sotto_set_sound(s, &d);
    }
    else if (IS("dsd")) { // only for a converter that understands DoP: others play quiet noise. DoP also needs "direct"
        int32_t r = sotto_set_dsd(s, "", on(b) ? SOTTO_DSD_DOP : SOTTO_DSD_CONVERT);
        if (!r && on(b)) { sotto_get_sound(s, &d); d.direct = 1; sotto_set_sound(s, &d); }
        told(r);
    }
    else if (IS("source")) show_sources();
    else if (IS("files")) told(sotto_use_files(s));
    else if (IS("folder")) {
        sotto_source o;
        sotto_get_source(s, &o);
        if (o.type != SOTTO_SOURCE_LOCAL) told(sotto_use_files(s));
        told(sotto_add_folder(s, b));
    } else if (IS("remove")) told(sotto_remove_folder(s, b));
    else if (IS("scan")) told(sotto_scan(s, 0));
    else if (IS("server")) {
        char type[20] = "", address[500] = "", user[200] = "";
        sscanf(b, "%19s %499s %199s", type, address, user);
        const char *password = *user || server_of(type) == SOTTO_SOURCE_HIFI ? getpass("Password: ") : "";
        told(server_of(type) ? sotto_sign_in(s, server_of(type), address, user, password ? password : "") : SOTTO_BAD_ARGUMENT);
    }
    else if (IS("use")) told(sotto_use_server(s, server_of(b)));
    else if (IS("out")) sotto_sign_out(s, server_of(b));
    else if (IS("download") || IS("delete-download")) ON_THING(changed(sotto_download(s, kind, id, IS("download"))));
    else if (IS("downloads")) {
        sotto_download_state w;
        sotto_get_download(s, SOTTO_EVERYTHING, 0, &w);
        printf("%u tracks, %.1f of %.1f MB%s%s\n", w.tracks, (double)w.bytes_done / 1e6, (double)w.bytes / 1e6, w.problem ? ": " : "",
            w.problem ? sotto_problem_text(w.problem) : "");
    } else if (IS("measure")) sotto_measure(s, on(b));
    else if (IS("wait")) live(3600e3, 1);
    else if (IS("sleep")) live(atof(b) * 1000, 0);
    else { printf("\"%s\"? Try help\n", a); shown_count = first; }
    fflush(stdout);
}

int main(int argc, char **argv) {
    char data[4096], line[8192];
    int silent = 0, i = 1;
#if defined(_WIN32)
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    snprintf(data, sizeof data, "%s\\sotto-cli", getenv("LOCALAPPDATA") ? getenv("LOCALAPPDATA") : ".");
#else
    snprintf(data, sizeof data, "%s/.local/share/sotto-cli", getenv("HOME") ? getenv("HOME") : ".");
#endif
    for (; i < argc && !strncmp(argv[i], "--", 2); i++) {
        if (!strcmp(argv[i], "--silent")) silent = 1;
        else if (!strcmp(argv[i], "--data") && i + 1 < argc) snprintf(data, sizeof data, "%s", argv[++i]);
        else { fprintf(stderr, "sotto-cli [--data FOLDER] [--silent] [COMMAND ...]\n%s", help); return 2; }
    }
    if (!wait_ready()) { fprintf(stderr, "no memory\n"); return 1; }
    sotto_host host = { .wake = wake };
    int32_t r = sotto_open(
        &(sotto_config){ .layout = SOTTO_LAYOUT, .data_folder = data, .device_name = "sotto-cli", .host = &host, .silent = silent }, &s);
    if (r) { fprintf(stderr, "%s: %s\n", data, sotto_problem_text(r)); return 1; }
    if (i < argc) { // join the arguments to one command
        *line = 0;
        for (; i < argc; i++) { size_t n = strlen(line); snprintf(line + n, sizeof line - n, "%s%s", n ? " " : "", argv[i]); }
        run(line);
        live(0, 0);
    } else {
        size_t have = 0;
        int more = 1;
        while (!quit && more) {
            read_events();
            if (!wait_for(-1, 1)) continue;
            int n = read_keys(line + have, sizeof line - 1 - have);
            more = n > 0;
            if (more) have += (size_t)n; else if (have) line[have++] = '\n'; // the last line of a file may lack its newline
            line[have] = 0;
            for (char *end; !quit && (end = strchr(line, '\n'));) {
                char one[sizeof line];
                size_t size = (size_t)(end + 1 - line);
                memcpy(one, line, size);
                one[size] = 0;
                memmove(line, end + 1, have + 1 - size);
                have -= size;
                run(one);
            }
            if (have == sizeof line - 1) have = 0; // a line this long is no command: drop it
        }
    }
    sotto_close(s);
    return 0;
}
