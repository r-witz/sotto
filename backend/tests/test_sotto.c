// Tests the whole library through sotto.h only, as an app uses it: files, playing on a silent output, pictures,
// restarts, many threads, and thousands of openings.
// usage: test_sotto [PART [COUNT]]
#include <stdarg.h>
#include "world.h"
#include "../src/files.h"
#include "fake_server.h"
#include <dirent.h>
#include <signal.h>
#include <sys/resource.h>

static char base[500];
static const char *at(const char *name) {
    static _Thread_local char p[4][700];
    static _Thread_local int i;
    i = (i + 1) & 3;
    snprintf(p[i], sizeof p[i], "%s/%s", base, name);
    return p[i];
}

static u64 picture_memory; // for the next open_it
static sotto *open_it(front *f, const char *data, const sotto_files *files, bool manual) {
    sotto_host host = { .user = f, .wake = front_wake, .files = files };
    if (f->fake) { host.http = fake_http; host.http_cancel = fake_cancel; host.secret_get = fake_secret; host.secret_set = fake_keep_secret; }
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = data, .host = &host, .silent = 1, .manual = manual, .picture_memory = picture_memory };
    sotto *s = NULL;
    f->woken = false; // discard what the previous one still had to say
    i32 r = sotto_open(&c, &s);
    CHECK(!r && s, "%s", sotto_problem_text(r));
    if (!s) exit(1);
    f->s = s;
    if (f->fake) fake_opened(f->fake, s);
    return s;
}
static void use_files(front *f) {
    sotto_source src;
    CHECK(!sotto_use_files(f->s));
    WAIT(f, 5000, (sotto_get_source(f->s, &src), src.type == SOTTO_SOURCE_LOCAL));
}
static u32 near(u32 a, u32 b) {
    u32 d = 0;
    for (int i = 0; i < 24; i += 8) {
        int x = (int)(a >> i & 255) - (int)(b >> i & 255);
        d = SO_MAX(d, (u32)abs(x));
    }
    return d;
}
static u32 rgb(const u8 *p) { return (u32)p[0] << 16 | p[1] << 8 | p[2]; }

static void daily_use(void) {
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("data"), NULL, false);
    sotto *second = NULL;
    CHECK(sotto_open(&(sotto_config){ .layout = SOTTO_LAYOUT, .data_folder = at("data") }, &second) == SOTTO_IN_USE && !second);
    CHECK(sotto_open(&(sotto_config){ .layout = SOTTO_LAYOUT + 1, .data_folder = at("other") }, &second) == SOTTO_BAD_ARGUMENT && !second);
    use_files(&f);
    char here[4096]; // a path as it was typed, because the next start may be in another folder
    CHECK(getcwd(here, sizeof here) && !chdir(base) && !sotto_add_folder(s, "music") && !chdir(here) && !strcmp(sotto_folder(s, 0), at("music")), "%s",
        sotto_folder(s, 0));
    CHECK(!sotto_add_folder(s, at("music/")) && sotto_folder_count(s) == 1 && !strcmp(sotto_folder(s, 0), at("music")) && !*sotto_folder(s, 1));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 60 && !scanning(s));
    sotto_scan_state scan;
    sotto_get_scan(s, &scan);
    CHECK(scan.added == 60 && scan.total == 60 && scan.done == 60 && !scan.problem && !scan.unreadable, "%u %u %u", scan.added, scan.total, scan.done);
    CHECK(count_of(s, SOTTO_ALBUM) == 12 && count_of(s, SOTTO_ARTIST) == 4);

    // An album page.
    sotto_results *found = sotto_search(s, "album 7", 10);
    CHECK(found && found->albums.count && found->best_kind == SOTTO_ALBUM);
    sotto_id album = found && found->albums.count ? found->albums.ids[0] : 0;
    sotto_free_results(found);
    sotto_album row;
    CHECK(sotto_get_albums(s, &album, 1, &row) == 1 && !strcmp(row.title, "Album 7") && !strcmp(row.artist_name, "Artist 2") && row.tracks == 5 && row.cover &&
            row.year == 1967,
        "%s %s", row.title, row.artist_name);
    sotto_list *tracks = sotto_get_list(s, SOTTO_TRACK, SOTTO_ALBUM, album, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    sotto_track t[5];
    CHECK(tracks->count == 5 && sotto_get_tracks(s, tracks->ids, 5, t) == 5 && !strcmp(t[2].title, "Song 3 of 7") && t[2].number == 3 && t[2].album == album &&
            t[2].here && t[2].length / 1000 == 180,
        "%u", t[2].length);
    CHECK(sotto_length_of(s, tracks->ids, 5) == row.length && sotto_length_of(s, (sotto_id[]){ t[1].id, 99999, 0, t[1].id }, 4) == 2 * t[1].length &&
        !sotto_length_of(s, NULL, 0));
    CHECK(!strcmp(sotto_track_path(s, t[0].id), at("music/Artist 2/Album 7/01 - Song 1.flac")), "%s", sotto_track_path(s, t[0].id));

    // Covers beside the files and inside them, a look, a file, and a cover that does not exist.
    sotto_picture p;
    sotto_look look;
    WAIT(&f, 5000, sotto_get_cover(s, row.cover, 100, &p) == 1);
    CHECK(p.width == 100 && p.height == 100 && near(rgb(p.rgba + 100 * 50 * 4), colour_of(7)) <= 4, "%06x %06x", rgb(p.rgba), colour_of(7));
    sotto_free_picture(&p);
    WAIT(&f, 5000, sotto_get_look(s, row.cover, 0, &look) == 1);
    CHECK(look.opacity > 0 && sotto_get_look(s, 0, 1, &look) == 1 && look.fill == 0x0a0a0c);
    const char *path = NULL;
    WAIT(&f, 5000, sotto_cover_file(s, row.cover, 300, &path) == SOTTO_READY);
    CHECK(path && !access(path, R_OK));
    CHECK(sotto_get_cover(s, 12345678, 100, &p) == SOTTO_NOT_FOUND && !p.held);
    sotto_list *albums = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; i < albums->count; i++) {
        sotto_album a;
        sotto_get_albums(s, &albums->ids[i], 1, &a);
        WAIT(&f, 5000, sotto_get_cover(s, a.cover, 64, &p) == 1);
        CHECK(near(rgb(p.rgba), colour_of((u32)atoi(a.title + 6))) <= 4, "%s: %06x %06x", a.title, rgb(p.rgba), colour_of((u32)atoi(a.title + 6)));
        sotto_free_picture(&p);
    }
    sotto_free_list(albums);

    sotto_lyrics words;
    CHECK(sotto_get_lyrics(s, t[0].id, &words) == 1 && words.count == 2 && words.timed && words.times[1] == 3500 && !strcmp(words.lines[1], "second words") &&
        sotto_get_lyrics(s, t[1].id, &words) == SOTTO_NOT_FOUND);

    // Playing, with simulated time. The next track follows, and the play is counted.
    sotto_player now;
    CHECK(!sotto_play(s, SOTTO_ALBUM, album, 1, 0));
    WAIT(&f, 5000, (sotto_get_player(s, &now), now.track == t[1].id && now.playing && !now.waiting));
    CHECK(now.from_kind == SOTTO_ALBUM && now.from == album && now.length / 1000 == 180 && now.can_next);
    sotto_seek(s, 179000);
    WAIT(&f, 8000, (sotto_get_player(s, &now), now.track == t[2].id));
    sotto_list *recent = sotto_recent(s, 10);
    CHECK(recent && recent->count == 1 && recent->ids[0] == album && recent->kind == SOTTO_MIXED && recent->kinds[0] == SOTTO_ALBUM);
    sotto_free_list(recent);
    u32 n = sotto_play_next(s, SOTTO_TRACK, t[0].id), like = sotto_like(s, SOTTO_TRACK, t[4].id, 1);
    sotto_queue *q = sotto_get_queue(s);
    CHECK(n && like > n && q->count == 6 && q->tracks[q->current + 1] == t[0].id);
    sotto_free_queue(q);
    CHECK(!sotto_undo(s, n) && sotto_undo(s, n) == SOTTO_NOT_FOUND);
    q = sotto_get_queue(s);
    CHECK(q->count == 5);
    sotto_free_queue(q);
    sotto_get_tracks(s, &t[4].id, 1, &t[4]);
    CHECK(t[4].liked && !sotto_undo(s, like) && sotto_get_tracks(s, &t[4].id, 1, &t[4]) && !t[4].liked);
    CHECK(sotto_like(s, SOTTO_TRACK, t[4].id, 1) == like + 1);
    sotto_set_playing(s, 0);
    sotto_set_volume(s, 0.25f);
    sotto_seek(s, 60000);
    WAIT(&f, 5000, (sotto_get_player(s, &now), !now.playing && now.position > 59000));

    // A playlist, a pin, a note. After a restart all of it is there again, and the player is paused.
    sotto_id mine = sotto_new_playlist(s, "Mine");
    CHECK(mine && sotto_playlist_add(s, mine, SOTTO_ALBUM, album) && sotto_pin(s, SOTTO_PLAYLIST, mine, 1));
    // Rows of all kinds in one call, and one that does not exist. Also the output in use.
    sotto_list *genres = sotto_get_list(s, SOTTO_GENRE, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    const u8 kinds[] = { SOTTO_TRACK, SOTTO_ALBUM, SOTTO_ALBUM, SOTTO_ARTIST, SOTTO_PLAYLIST, SOTTO_PLAYLIST, SOTTO_GENRE, SOTTO_DECADE, SOTTO_MIXED };
    const sotto_id ids[] = { t[2].id, album, 99999, row.artist, mine, SOTTO_LIKED, genres->ids[0], 1, 1 }; // decade 1: before 1970
    sotto_row rows[9];
    CHECK(sotto_get_rows(s, kinds, ids, 9, rows) == 7);
    CHECK(rows[0].kind == SOTTO_TRACK && rows[0].id == t[2].id && rows[0].cover == row.cover && !rows[0].count && !strcmp(rows[0].title, "Song 3 of 7") &&
        !strcmp(rows[0].subtitle, "Artist 2"));
    CHECK(rows[1].id == album && rows[1].count == 5 && !strcmp(rows[1].title, "Album 7") && !strcmp(rows[1].subtitle, "Artist 2"));
    CHECK(rows[1].played <= so_date() && rows[1].played > so_date() - 60 && !rows[0].played && !rows[3].played && !rows[4].played);
    CHECK(rows[2].kind == SOTTO_NOTHING && !rows[2].id && !*rows[2].title && !*rows[2].subtitle && rows[8].kind == SOTTO_NOTHING);
    CHECK(rows[3].count == 3 && !strcmp(rows[3].title, "Artist 2") && !*rows[3].subtitle && rows[4].count == 5 && rows[4].cover == row.cover &&
        !strcmp(rows[4].title, "Mine"));
    CHECK(rows[5].id == SOTTO_LIKED && rows[5].count == 1 && !*rows[5].title && rows[6].count == 3 && *rows[6].title && rows[7].count && !*rows[7].title,
        "%u %u %s", rows[6].count, rows[7].count, rows[7].title);
    sotto_free_list(genres);
    u32 marks[8];
    CHECK(sotto_highlight("Yesterday", "beatles yest", marks, 4) == 1 && marks[0] == 0 && marks[1] == 4 && !sotto_highlight("Yesterday", "xq", marks, 4) &&
        !sotto_highlight("Yesterday", "yest", NULL, 0));
    sotto_output output;
    CHECK(!sotto_get_output(s, SOTTO_ANY, &output) && output.in_use);
    sotto_path steps;
    sotto_get_path(s, &steps);
    CHECK(steps.file.codec && !steps.exact == (steps.steps != 0), "exact %d, steps %x", steps.exact, steps.steps);
    sotto_set_note(s, "theme", "dark");
    const char *note = sotto_get_note(s, "theme");
    sotto_set_note(s, "theme", "light");
    CHECK(!strcmp(note, "dark") && !strcmp(sotto_get_note(s, "theme"), "light") && !*sotto_get_note(s, "other"));
    sotto_sound sound;
    sotto_get_sound(s, &sound);
    sound.crossfade = 3000;
    sotto_set_sound(s, &sound);
    sotto_free_list(tracks);
    sotto_close(s);

    s = open_it(&f, at("data"), NULL, false);
    CHECK(count_of(s, SOTTO_TRACK) == 60 && sotto_folder_count(s) == 1);
    sotto_get_player(s, &now);
    CHECK(now.track == t[2].id && !now.playing && now.position > 59000 && now.position < 61000 && now.volume > 0.24f && now.volume < 0.26f, "%u, not %u; %f %f",
        now.track, t[2].id, now.position, now.volume);
    CHECK(!strcmp(sotto_get_note(s, "theme"), "light") && (sotto_get_sound(s, &sound), sound.crossfade == 3000));
    sotto_playlist list;
    CHECK(sotto_get_playlists(s, &mine, 1, &list) == 1 && !strcmp(list.title, "Mine") && list.tracks == 5 && sotto_get_tracks(s, &t[4].id, 1, &t[4]) &&
        t[4].liked);
    CHECK(sotto_get_tracks(s, &t[1].id, 1, &t[1]) && !t[1].plays, "it was heard for a moment only");
    sotto_set_playing(s, 1);
    WAIT(&f, 5000, (sotto_get_player(s, &now), now.playing && !now.waiting));
    sotto_set_playing(s, 0);

    // Files are added, changed and deleted. What is liked or in a playlist stays, and is marked as missing. Then a
    // folder is removed.
    album_make(at("music"), 20, 3, 10, 0);
    char command[1500];
    snprintf(command, sizeof command, "mv '%s' '%s'; rm -r '%s'", at("music/Artist 0/Album 1"), at("music/Moved"), at("music/Artist 2/Album 7"));
    sotto_id moved = first_of(s, SOTTO_TRACK, SOTTO_ALBUM, (found = sotto_search(s, "album 1", 5), found->albums.count ? found->albums.ids[0] : 0));
    sotto_free_results(found);
    CHECK(!system(command) && !sotto_scan(s, 0));
    WAIT(&f, 10000, (sotto_get_scan(s, &scan), !scan.running && scan.added == 3));
    CHECK(scan.removed == 5 && !scan.problem && count_of(s, SOTTO_TRACK) == 58, "%u tracks, %u added, %u changed, %u removed, problem %d",
        count_of(s, SOTTO_TRACK), scan.added, scan.changed, scan.removed, scan.problem);
    CHECK(strstr(sotto_track_path(s, moved), "/Moved/"), "a moved file keeps its number: %s", sotto_track_path(s, moved));
    CHECK(sotto_get_tracks(s, &t[4].id, 1, &t[4]) == 1 && t[4].gone && t[4].liked);
    folder_make(at("empty"));
    CHECK(!sotto_add_folder(s, at("empty")) && !sotto_remove_folder(s, at("music")) && sotto_remove_folder(s, at("music")) == SOTTO_NOT_FOUND);
    WAIT(&f, 10000, !scanning(s) && count_of(s, SOTTO_ALBUM) == 0);
    CHECK(!sotto_add_folder(s, at("music")));
    WAIT(&f, 10000, !scanning(s) && count_of(s, SOTTO_ALBUM) == 12);
    CHECK(sotto_get_playlists(s, &mine, 1, &list) == 1 && list.tracks == 5);
    CHECK(f.count[SOTTO_EVENT_PROBLEM] == 0, "%s", sotto_problem_text(f.last[SOTTO_EVENT_PROBLEM].problem));
    sotto_rest(s);
    sotto_close(s);
}

// With nothing to do, no thread of the library may wake up.
static u64 switches(void) {
    u64 sum = 0;
    DIR *d = opendir("/proc/self/task");
    for (struct dirent *e; (e = readdir(d));) {
        char path[300], line[200];
        snprintf(path, sizeof path, "/proc/self/task/%s/status", e->d_name);
        FILE *f = e->d_name[0] != '.' && atoi(e->d_name) != getpid() ? fopen(path, "r") : NULL;
        while (f && fgets(line, sizeof line, f)) if (strstr(line, "ctxt_switches")) sum += (u64)atoll(strchr(line, ':') + 1);
        if (f) fclose(f);
    }
    closedir(d);
    return sum;
}
static u32 how_many; // from the command line; 0: the default
static void idle(void) {
    u32 seconds = how_many ? how_many : 60;
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("data"), NULL, false);
    sotto_player now;
    use_files(&f);
    sotto_add_folder(s, at("music"));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) && !scanning(s));
    sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0);
    WAIT(&f, 5000, (sotto_get_player(s, &now), now.playing && !now.waiting && now.track));
    usleep(1000000);
    sotto_get_player(s, &now);
    CHECK(now.playing && now.position > 500, "it was not playing before: %f", now.position);
    sotto_set_playing(s, 0);
    WAIT(&f, 5000, !scanning(s));
    // Files made a moment ago are checked once more after 11 s, and then everything is saved.
    usleep(12500000);
    u64 before = switches();
    usleep(seconds * 1000000);
    u64 n = switches() - before;
    CHECK(n == 0, "%llu times in %u s", (unsigned long long)n, seconds);
    sotto_close(s);
}

// Files and a server are used in turn, while playing, scanning, drawing and liking. Both use the ids 1, 2, 3..., and
// nothing of one may show up in the other.
static u32 source_of(sotto *s) { sotto_source o; sotto_get_source(s, &o); return o.type; }
static u64 all_plays(sotto *s, u32 *liked) {
    u64 plays = 0;
    sotto_track t;
    *liked = 0;
    for (sotto_id i = 1; i < 100; i++) if (sotto_get_tracks(s, &i, 1, &t) == 1) { plays += t.plays; *liked += t.liked != 0; }
    return plays;
}
// A folder is added at any moment around the start of a scan. It must be listed once, and all of it reported as added,
// even if a scan was requested as well.
static u32 listed;
static i32 count_list(void *user, const char *folder, sotto_file_add add, void *to) {
    (void)user;
    __atomic_add_fetch(&listed, 1, __ATOMIC_RELAXED);
    return so_system_files.list(NULL, folder, add, to);
}
static void asked_twice(void) {
    enum { folders = 4 }; // itself, the folder of the artist, two albums
    char data[40];
    sotto_files files = so_system_files;
    files.list = count_list;
    for (u32 a = 0; a < 2; a++) album_make(at("twice"), a, 5, 2, 0);
    for (u32 r = 0; r < 80; r++) {
        front f;
        sotto_scan_state scan;
        front_init(&f);
        snprintf(data, sizeof data, "twice data %u", r);
        listed = 0;
        sotto *s = open_it(&f, at(data), &files, false);
        CHECK(!sotto_use_files(s));
        usleep(r % 40 * 150);
        if (r & 1) sotto_scan(s, 0);
        CHECK(!sotto_add_folder(s, at("twice")));
        WAIT(&f, 5000, count_of(s, SOTTO_TRACK) == 10 && !scanning(s));
        sotto_get_scan(s, &scan);
        CHECK(scan.added == 10 && !scan.problem && listed == folders, "round %u: %u added, %u folders listed", r, scan.added, listed);
        sotto_close(s);
    }
}
static void change_of_source(void) {
    enum { ROUNDS = 12 };
    front f;
    fake k;
    front_init(&f);
    fake_start(&k, &f, true);
    k.slow = 15;
    for (u32 a = 0; a < 8; a++) album_make(at("near"), a, 5, 2, 100);
    sotto *s = open_it(&f, at("data source"), NULL, false);
    CHECK(!sotto_new_playlist(s, "Too early")); // no source yet that could keep it
    use_files(&f);
    CHECK(!sotto_add_folder(s, at("near")));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 40 && !scanning(s));
    // First, a play must count at all once half of the track was heard: 1 of 2 seconds.
    u32 liked;
    CHECK(!sotto_play(s, SOTTO_TRACK, 1, 0, 0));
    WAIT(&f, 5000, all_plays(s, &liked) == 1);
    u64 near_plays = 1;
    sotto_source known;
    CHECK(sotto_get_known(s, SOTTO_SOURCE_LOCAL, &known) == 1 && !sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &known) && !*known.address && !*known.user &&
        !sotto_get_known(s, 99, &known));
    CHECK(sotto_use_server(s, SOTTO_SOURCE_NAVIDROME) == SOTTO_SIGN_IN);
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"));
    WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_NAVIDROME && count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
    CHECK(!sotto_use_files(s));
    WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_LOCAL && !scanning(s));
    CHECK(sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &known) == 1 && !strcmp(known.address, "http://far.invalid") && !strcmp(known.user, "me") &&
            !known.connected,
        "%s, %s", known.address, known.user);
    memset(f.last, 0, sizeof f.last);
    unsigned long failed = test_failures;
    for (u32 r = 0; r < ROUNDS && test_failures == failed; r++) {
        sotto_player now;
        sotto_picture p;
        sotto_look look;
        sotto_lyrics words;
        // With files: play until about the moment when it counts, and leave while everything is going on.
        sotto_id played = 1 + r * 3 % 30, like = 1 + (r * 7 + 2) % 30;
        CHECK(!sotto_play(s, SOTTO_TRACK, played, 0, 0));
        WAIT(&f, 5000, (sotto_get_player(s, &now), now.track == played && !now.waiting));
        usleep((800 + r * 35) * 1000);
        if (r % 3 == 0) sotto_scan(s, 1);
        for (sotto_id c = 1; c <= 8; c++) { if (sotto_get_cover(s, c, 30 + r, &p) == 1) sotto_free_picture(&p); sotto_get_look(s, c, r & 1, &look); }
        sotto_get_lyrics(s, 1, &words);
        u32 change = sotto_like(s, SOTTO_TRACK, like, 1);
        CHECK(!sotto_use_server(s, SOTTO_SOURCE_NAVIDROME));
        WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_NAVIDROME && f.last[SOTTO_EVENT_SOURCE].type);
        memset(f.last, 0, sizeof f.last);

        // With the server: nothing plays, and everything shown comes from the server.
        for (u32 i = 0; i < 2; i++) {
            sotto_queue *q = sotto_get_queue(s);
            sotto_get_player(s, &now);
            CHECK(!now.track && !now.playing && q && !q->count, "round %u: track %u goes on, playing %d, %u in the queue", r, now.track, now.playing,
                q ? q->count : 0);
            sotto_free_queue(q);
            if (!i) usleep(100000);
        }
        CHECK(sotto_undo(s, change) == SOTTO_NOT_FOUND);
        WAIT(&f, 10000, !scanning(s) && count_of(s, SOTTO_TRACK) == FAR_TRACKS);
        u32 far = 0, near_words = 0, wrong = 0;
        for (sotto_id i = 1; i < 100; i++) {
            sotto_track t;
            if (sotto_get_tracks(s, &i, 1, &t) == 1) {
                far += !strncmp(t.title, "Far", 3);
                near_words += strncmp(t.title, "Far", 3) != 0;
            }
        }
        CHECK(far == FAR_TRACKS && !near_words, "round %u: %u, %u", r, far, near_words);
        for (sotto_id i = 1; i <= FAR_TRACKS; i++) {
            sotto_track t;
            if (sotto_get_tracks(s, &i, 1, &t) != 1) { wrong++; continue; }
            double end = so_now() + 5000;
            i32 got;
            while (!(got = sotto_get_cover(s, t.cover, 30 + r, &p)) && so_now() < end) front_wait(&f, end);
            wrong += got != 1 || near(rgb(p.rgba), far_colour((u32)atoi(t.title + 4) / FAR_EACH)) > 4;
            sotto_free_picture(&p);
        }
        CHECK(!wrong, "round %u: %u covers are not from there", r, wrong);
        sotto_id one = 1;
        WAIT(&f, 5000, sotto_get_lyrics(s, one, &words) == 1);
        CHECK(words.count == 1 && !strcmp(words.lines[0], "Far words"));
        sotto_list *recent = sotto_recent(s, 10);
        u64 plays = all_plays(s, &liked);
        CHECK(!plays && recent && !recent->count && liked == (r > 0), "round %u: %llu plays, %u recent, %u liked", r, (unsigned long long)plays,
            recent ? recent->count : 0, liked);
        sotto_free_list(recent);
        so_lock(&k.lock);
        u32 told = k.other_plays + k.other_stars;
        for (u32 i = 0; i < FAR_TRACKS; i++) told += k.plays[i];
        CHECK(!told, "round %u: the server was told of %u things from here", r, told);
        so_unlock(&k.lock);
        if (!r) {
            CHECK(sotto_like(s, SOTTO_TRACK, 5, 1));
            double end = so_now() + 5000;
            u32 stars = 0;
            while (!stars && so_now() < end) {
                usleep(5000);
                so_lock(&k.lock);
                stars = k.stars;
                so_unlock(&k.lock);
            }
            CHECK(stars == 1, "%u", stars);
        }

        // Back to the files, sometimes at once.
        CHECK(!sotto_use_files(s));
        WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_LOCAL && f.last[SOTTO_EVENT_SOURCE].type);
        memset(f.last, 0, sizeof f.last);
        WAIT(&f, 10000, !scanning(s) && count_of(s, SOTTO_TRACK) == 40);
        sotto_track t;
        plays = all_plays(s, &liked);
        CHECK(plays == near_plays || plays == near_plays + 1, "round %u: %llu plays after %llu", r, (unsigned long long)plays, (unsigned long long)near_plays);
        CHECK(sotto_get_tracks(s, &like, 1, &t) == 1 && t.liked && !strncmp(t.title, "Song", 4), "round %u: %s", r, t.title);
        if (r * 35 + 800 > 1150) CHECK(plays == near_plays + 1, "round %u: it was heard for long enough", r);
        near_plays = plays;
    }
    CHECK(test_failures != failed || near_plays > 1);
    // Sign in again to the server in use, while it is being read and lyrics are being loaded.
    k.slow = 60;
    CHECK(!sotto_use_server(s, SOTTO_SOURCE_NAVIDROME));
    WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_NAVIDROME);
    for (u32 r = 0; r < 8; r++) {
        sotto_lyrics words;
        CHECK(!sotto_scan(s, 1));
        CHECK(sotto_get_lyrics(s, 10 + r, &words) == 0);
        usleep(r * 12000);
        CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"));
        if (r & 1) usleep(150000);
        WAIT(&f, 5000, !scanning(s) && count_of(s, SOTTO_TRACK) == FAR_TRACKS);
        WAIT(&f, 5000, sotto_get_lyrics(s, 10 + r, &words) == 1);
    }
    // At the event that tells the end of a sync, "connected" is up to date.
    for (u32 r = 0; r < 40; r++) {
        sotto_scan_state now;
        sotto_source it;
        i32 end = r % 2 ? SOTTO_OK : SOTTO_NOT_TRUSTED;
        double until = so_now() + 5000;
        so_lock(&k.lock); k.slow = 0; k.failing = r % 2 ? 0 : 100; k.strange = true; so_unlock(&k.lock);
        CHECK(!sotto_scan(s, 0));
        do sotto_get_scan(s, &now); while ((now.running || now.problem != end) && so_now() < until);
        sotto_get_source(s, &it);
        CHECK(now.problem == end && it.connected == !end, "round %u: %d, %d", r, now.problem, it.connected);
    }
    fake_stop(&k, true);
    sotto_close(s);
    fake_free(&k);
}

// A server is left while everything is under way: a track is loading, the next one waits, downloads run and the library
// is being read. This is done in four ways, at many moments.
static void left_while_loading(void) {
    for (u32 r = 0; r < 60; r++) {
        front f;
        fake k;
        char data[30];
        front_init(&f);
        fake_start(&k, &f, true);
        snprintf(data, sizeof data, "data left %u", r % 5);
        sotto *s = open_it(&f, at(data), NULL, false);
        CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"));
        WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_NAVIDROME && count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
        so_lock(&k.lock); k.slow = 5 + r * 2; k.failing = r % 3 == 2 ? 10 : 0; so_unlock(&k.lock);
        CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, r % FAR_TRACKS, 0));
        sotto_download(s, SOTTO_ALBUM, 1 + r % FAR_ALBUMS, 1);
        sotto_scan(s, 1);
        usleep(r * 1500);
        if (r & 1) sotto_next(s);
        if (r % 4 == 0) { // the same account again: playback goes on, and nothing is lost
            CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"));
            sotto_player now;
            u32 failing = k.failing;
            for (u32 i = 0; i < 400 && (sotto_get_player(s, &now), !(now.playing && !now.waiting && now.position > 100)); i++) usleep(10000);
            CHECK(failing || (now.track && now.playing && now.position > 100), "round %u: at %f, waiting %d", r, now.position, now.waiting);
            WAIT(&f, 10000, !scanning(s) && count_of(s, SOTTO_TRACK) == FAR_TRACKS);
        }
        if (r % 4 == 1) { sotto_sign_out(s, SOTTO_SOURCE_NAVIDROME); WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_NONE); }
        if (r % 4 == 2) {
            CHECK(!sotto_use_files(s));
            WAIT(&f, 5000, source_of(s) == SOTTO_SOURCE_LOCAL);
            if (r & 8) sotto_use_server(s, SOTTO_SOURCE_NAVIDROME);
        }
        fake_stop(&k, true);
        sotto_close(s);
        fake_free(&k);
        so_cond_free(&f.more); so_mutex_free(&f.lock);
    }
}

// Manual mode with a server: opening a track says "not yet" until enough has arrived. Then it plays, and so does the
// next one.
static void far_by_hand(void) {
    front f;
    fake k;
    front_init(&f);
    fake_start(&k, &f, false);
    sotto *s = open_it(&f, at("data far"), NULL, true);
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"));
#define PUMP_UNTIL_(f, k, so)                                                                                                                                  \
    do {                                                                                                                                                       \
        double end_ = so_now() + 10000;                                                                                                                        \
        while (!(so) && so_now() < end_) {                                                                                                                     \
            i32 w_ = sotto_pump(s, 4);                                                                                                                         \
            double n_ = fake_step(k);                                                                                                                          \
            front_read(f);                                                                                                                                     \
            if (w_ && n_) usleep(1000);                                                                                                                        \
        }                                                                                                                                                      \
        CHECK(so, "still not");                                                                                                                                \
    } while (0)
#define PUMP_UNTIL(so) PUMP_UNTIL_(&f, &k, so)
    PUMP_UNTIL(count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
    k.slow = 120;
    sotto_player now;
    CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 3, 0));
    sotto_get_player(s, &now);
    sotto_id first = now.track;
    CHECK(first && now.waiting);
    PUMP_UNTIL((sotto_get_player(s, &now), now.track == first && !now.waiting && now.position > 300));
    PUMP_UNTIL((sotto_get_player(s, &now), now.track != first && !now.waiting && now.position > 300));
    sotto_track heard;
    CHECK(sotto_get_tracks(s, &first, 1, &heard) == 1 && heard.plays == 1, "%u plays here", heard.plays);
    PUMP_UNTIL(k.plays[atoi(heard.title + 4)] == 1);
    CHECK(!f.count[SOTTO_EVENT_PROBLEM] && !k.other_plays, "%s", sotto_problem_text(f.last[SOTTO_EVENT_PROBLEM].problem));
    // This server never reports how often a track was played. Its entry changes, everything is read again, and our
    // count must stay.
    CHECK(sotto_like(s, SOTTO_TRACK, first, !heard.liked));
    PUMP_UNTIL(k.liked[atoi(heard.title + 4)] == !heard.liked);
    CHECK(!sotto_scan(s, 1));
    PUMP_UNTIL(!scanning(s));
    CHECK(sotto_get_tracks(s, &first, 1, &heard) == 1 && heard.plays >= 1, "%u plays after a sync", heard.plays);
    // Closed while pictures are being loaded.
    k.slow = 1000000;
    sotto_picture p;
    for (u32 a = 1; a <= FAR_ALBUMS; a++) { sotto_album album; if (sotto_get_albums(s, &a, 1, &album)) sotto_get_cover(s, album.cover, 300 + a, &p); }
    for (u32 i = 0; i < 20; i++) sotto_pump(s, 4);
    CHECK(k.count, "none was asked for");
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
}

// Everything at once, from many threads, while the folders are scanned and the source changes.
static __thread u64 seed;
static u32 any(u32 n) { seed = seed * 6364136223846793005u + 1442695040888963407u; return (u32)((seed >> 33) % n); }
typedef struct player { front *f; u32 number, rounds; bool changes_source; } player;
static void play_about(void *user) {
    player *me = user;
    sotto *s = me->f->s;
    seed = me->number * 1234567 + 89;
    sotto_picture held[4] = { 0 };
    for (u32 i = 0; i < me->rounds; i++) {
        u32 kind = 1 + any(6), kinds[] = { SOTTO_TRACK, SOTTO_ALBUM, SOTTO_ARTIST, SOTTO_PLAYLIST };
        sotto_id id = 1 + any(80);
        switch (any(32)) {
            case 0: {
                sotto_list *l = sotto_get_list(s, kind, any(2) ? SOTTO_EVERYTHING : 1 + any(8), id, any(6), any(3), any(2) ? "" : "song");
                if (l) {
                    sotto_track t[8];
                    sotto_get_tracks(s, l->ids, SO_MIN(l->count, 8u), t);
                }
                sotto_free_list(l);
                break;
            }
        case 1: { sotto_track t; sotto_get_tracks(s, &id, 1, &t); CHECK(!t.id || *t.title); break; }
        case 2: { sotto_album a; sotto_get_albums(s, &id, 1, &a); break; }
        case 3: {
            sotto_free_picture(&held[any(4)]);
            sotto_picture p;
            if (sotto_get_cover(s, id, 32 + any(3) * 100, &p) == 1) {
                u32 k = any(4);
                sotto_free_picture(&held[k]);
                held[k] = p;
            }
            break;
        }
        case 4: { static __thread sotto_look look; sotto_get_look(s, id, (i32)any(2), &look); break; }
        case 5: sotto_free_results(sotto_search(s, any(2) ? "son" : "album 3 artst", 10)); break;
        case 6: sotto_play(s, kinds[any(4)], id, any(3), (i32)any(2)); break;
        case 7: sotto_set_playing(s, (i32)any(2)); break;
        case 8: any(2) ? sotto_next(s) : sotto_previous(s); break;
        case 9: sotto_seek(s, any(200000)); break;
        case 10: { u32 n = sotto_like(s, SOTTO_TRACK, id, (i32)any(2)); if (any(2)) sotto_undo(s, n); break; }
        case 11: {
            sotto_id p = sotto_new_playlist(s, "x");
            sotto_playlist_add(s, p, kinds[any(4)], id);
            if (any(2)) sotto_undo(s, sotto_delete_playlist(s, p));
            break;
        }
        case 12: {
            sotto_queue *q = sotto_get_queue(s);
            if (q && q->count) {
                u32 e = q->entries[any(q->count)];
                if (any(2)) sotto_undo(s, sotto_queue_remove(s, e));
                else sotto_queue_move(s, e, q->entries[any(q->count)]);
            }
            sotto_free_queue(q);
            break;
        }
        case 13: sotto_undo(s, any(300)); break;
        case 14: { sotto_player p; sotto_get_player(s, &p); CHECK(p.position >= 0 && p.volume >= 0 && p.volume <= 1); break; }
        case 15: if (!any(4)) sotto_scan(s, !any(4)); break;
        case 16: if (!any(10)) { sotto_remove_folder(s, at("music/Artist 1")); sotto_add_folder(s, at("music/Artist 1")); } break;
        case 17: sotto_set_note(s, "n", any(2) ? "a" : "b"); sotto_get_note(s, "n"); break;
        case 18: { sotto_sound d; sotto_get_sound(s, &d); d.crossfade = any(2) * 1000; d.same_volume = (i32)any(2); sotto_set_sound(s, &d); break; }
        case 19: { sotto_lyrics w; sotto_get_lyrics(s, id, &w); break; }
        case 20: if (!any(20)) sotto_rest(s); break;
        case 21: sotto_free_list(sotto_home(s, any(5), 7)); break;
        case 22: sotto_free_list(sotto_recent(s, 9)); sotto_free_list(sotto_pins(s)); break;
        case 23: sotto_undo(s, sotto_pin(s, kinds[any(4)], id, (i32)any(2))); break;
        case 24: { sotto_path p; sotto_get_path(s, &p); break; }
        case 25: sotto_set_shuffle(s, (i32)any(2)); sotto_set_repeat(s, any(3)); break;
        case 26: { sotto_output o; for (u32 k = sotto_output_count(s); k--;) sotto_get_output(s, k, &o); break; }
        case 27: {
            float db[SOTTO_EQ_BANDS];
            sotto_get_equaliser(s, db);
            db[any(10)] = (float)any(12);
            sotto_set_equaliser(s, db);
            sotto_set_volume(s, (float)any(10) / 10);
            break;
        }
        case 28: { const char *p; i32 r = sotto_cover_file(s, id, 64, &p); CHECK((r == SOTTO_READY) == (p && *p == '/')); break; }
        case 29: sotto_play_next(s, kinds[any(4)], id); break;
        case 30:
            if (me->changes_source && !any(20)) {
                if (any(2)) sotto_use_files(s);
                else {
                    if (!any(4)) sotto_sign_out(s, SOTTO_SOURCE_NAVIDROME);
                    if (sotto_use_server(s, SOTTO_SOURCE_NAVIDROME)) sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password");
                }
            }
            break;
        default: { sotto_scan_state c; sotto_get_scan(s, &c); sotto_source o; sotto_get_source(s, &o); CHECK(o.name && o.address); }
        }
    }
    for (u32 i = 0; i < 4; i++) sotto_free_picture(&held[i]);
}
static void reader(void *user) { front *f = user; while (!__atomic_load_n(&f->count[0], __ATOMIC_ACQUIRE)) front_wait(f, so_now() + 50); }
static void at_random(void) {
    u32 rounds = how_many ? how_many : 3000;
    front f;
    fake k;
    front_init(&f);
    fake_start(&k, &f, true);
    k.slow = 10;
    k.failing = 5;
    sotto *s = open_it(&f, at("data 2"), NULL, false);
    use_files(&f);
    sotto_add_folder(s, at("music"));
    so_thread t[5], r;
    player p[5];
    CHECK(so_thread_start(&r, reader, &f, "reader", SO_PRIORITY_NORMAL));
    for (u32 i = 0; i < 5; i++) { p[i] = (player){ &f, i, rounds, i == 0 }; CHECK(so_thread_start(&t[i], play_about, &p[i], "player", SO_PRIORITY_NORMAL)); }
    for (u32 i = 0; i < 5; i++) so_thread_join(&t[i]);
    __atomic_store_n(&f.count[0], 1, __ATOMIC_RELEASE);
    so_thread_join(&r);
    fake_stop(&k, true);
    sotto_close(s);
    fake_free(&k);
}

static void cycles(void) {
    u32 count = how_many ? how_many : 300;
    front f;
    front_init(&f);
    for (u32 i = 0; i < count; i++) {
        sotto *s = open_it(&f, at("data 3"), NULL, i % 5 == 4);
        if (!i) { sotto_use_files(s); sotto_add_folder(s, at("music")); }
        if (i & 1) sotto_scan(s, 0);
        if (i % 3 == 0) { sotto_picture p; sotto_get_cover(s, 1 + i % 20, 50, &p); sotto_free_picture(&p); }
        if (i % 7 == 0) sotto_play(s, SOTTO_EVERYTHING, 0, 0, 1);
        if (i % 4 == 0) usleep(i % 3000);
        if (i % 5 == 4) sotto_pump(s, 2);
        sotto_close(s);
        f.woken = false;
    }
    sotto *s = open_it(&f, at("data 3"), NULL, false);
    sotto_scan(s, 0);
    WAIT(&f, 10000, !scanning(s) && count_of(s, SOTTO_ALBUM) == 12);
    sotto_close(s);
}

// One track of each format, made by ffmpeg: its tags, length and cover must be right, and it must play.
static const struct { const char *end, *options; u32 codec; bool inside;
} formats[] = { { "mp3", "-c:a libmp3lame -b:a 128k", SOTTO_CODEC_MP3, true }, { "aac.m4a", "-c:a aac -b:a 128k", SOTTO_CODEC_AAC, true },
    { "alac.m4a", "-c:a alac", SOTTO_CODEC_ALAC, true }, { "opus", "-c:a libopus -b:a 96k", SOTTO_CODEC_OPUS, true },
    { "ogg", "-c:a libvorbis -q:a 4", SOTTO_CODEC_VORBIS, true }, { "flac", "-c:a flac", SOTTO_CODEC_FLAC, true },
    { "wav", "-c:a pcm_s16le", SOTTO_CODEC_PCM, false }, { "wv", "-c:a wavpack", SOTTO_CODEC_WAVPACK, false } };
static void format_make(u32 i) { // the cover is inside the file where ffmpeg can write one, otherwise beside it
    static const char sixty_four[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static flac png, block;
    static char command[60000], meta[45000];
    char folder[30], path[700], picture[800] = "";
    const char *end = formats[i].end;
    bool ogg = !strcmp(end, "opus") || !strcmp(end, "ogg");
    meta[0] = 0;
    snprintf(folder, sizeof folder, "formats/%u", i);
    folder_make(at(folder));
    png_make(&png, 80, colour_of(100 + i));
    snprintf(path, sizeof path, "%s/%s", formats[i].inside ? base : at(folder), formats[i].inside ? "picture.png" : "cover.png");
    file_make(path, png.at, png.size, 5000);
    if (formats[i].inside && !ogg) snprintf(picture, sizeof picture, "-i '%s' -map 0 -map 1 -c:v copy -disposition:v attached_pic", path);
    if (ogg) { // a FLAC picture block in base64
        size_t n = (size_t)snprintf(meta, sizeof meta, "-metadata:s:a METADATA_BLOCK_PICTURE=");
        block.size = 0;
        flac_big(&block, 3, 4); flac_big(&block, 9, 4); flac_put(&block, "image/png", 9); flac_big(&block, 0, 4);
        flac_big(&block, 80, 4);
        flac_big(&block, 80, 4);
        flac_big(&block, 24, 4);
        flac_big(&block, 0, 4);
        flac_big(&block, png.size, 4);
        flac_put(&block, png.at, png.size);
        flac_big(&block, 0, 3 - (int)(block.size % 3));
        CHECK(n + block.size / 3 * 4 < sizeof meta);
        for (size_t k = 0; k < block.size && n + 4 < sizeof meta; k += 3) for (int j = 0; j < 4; j++)
            meta[n++] = sixty_four[((u32)block.at[k] << 16 | (u32)block.at[k + 1] << 8 | block.at[k + 2]) >> (18 - 6 * j) & 63];
        meta[n] = 0;
    }
    int n = snprintf(command, sizeof command,
        "ffmpeg -nostdin -v error -y -threads 1 -f lavfi -i sine=f=440:r=48000:d=4 %s -ac 2 -metadata title='Tone %u' -metadata artist='Maker %u' "
        "-metadata album='Format %u' -metadata track=%u -metadata date=%u %s %s '%s/tone.%s'",
        picture, i, i, i, i + 1, 1990 + i, meta, formats[i].options, at(folder), end);
    CHECK(n > 0 && n < (int)sizeof command && !system(command), "%s could not be made", end);
}
static void all_formats(void) {
    front f;
    front_init(&f);
    for (u32 i = 0; i < SO_LEN(formats); i++) format_make(i);
    sotto *s = open_it(&f, at("data formats"), NULL, false);
    use_files(&f);
    char film[2000]; // a film is not music, and neither is a file that cannot be read
    snprintf(film, sizeof film,
        "ffmpeg -v error -y -f lavfi -i testsrc=duration=1:size=64x64 -f lavfi -i sine=duration=1 -c:v mpeg4 -c:a aac -metadata title=Film '%s/film.mp4'",
        at("formats"));
    CHECK(!system(film));
    CHECK(!sotto_add_folder(s, at("formats")));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == SO_LEN(formats) && !scanning(s));
    sotto_scan_state c;
    sotto_get_scan(s, &c);
    CHECK(c.done == SO_LEN(formats) + 1 && !c.unreadable, "%u read, %u not", c.done, c.unreadable);
    for (sotto_id id = 1; id <= SO_LEN(formats); id++) {
        sotto_track t;
        sotto_album a;
        sotto_picture p;
        sotto_player now = { 0 };
        if (sotto_get_tracks(s, &id, 1, &t) != 1) { CHECK(false, "no track %u", id); continue; }
        u32 i = (u32)atoi(strstr(sotto_track_path(s, id), "/formats/") + 9);
        const char *end = formats[i].end;
        char title[20], artist[20], album[20];
        snprintf(title, sizeof title, "Tone %u", i); snprintf(artist, sizeof artist, "Maker %u", i); snprintf(album, sizeof album, "Format %u", i);
        CHECK(!strcmp(t.title, title) && !strcmp(t.artist_name, artist) && !strcmp(t.album_title, album) && t.number == i + 1 && t.year == 1990 + i,
            "%s: %s, %s, %s, %u, %u", end, t.title, t.artist_name, t.album_title, t.number, t.year);
        CHECK(t.format.codec == formats[i].codec && t.format.rate == 48000 && t.format.channels == 2, "%s: %s, %u Hz, %u channels", end,
            sotto_codec_name(t.format.codec), t.format.rate, t.format.channels);
        CHECK(t.length >= 3990 && t.length <= 4060, "%s: %u ms", end, t.length);
        CHECK(t.cover && sotto_get_albums(s, &t.album, 1, &a) == 1 && a.cover, "%s: no cover", end);
        if (t.cover) {
            WAIT(&f, 5000, sotto_get_cover(s, t.cover, 40, &p) == 1);
            CHECK(p.width == 40 && near(rgb(p.rgba), colour_of(100 + i)) <= 4, "%s: %06x, not %06x", end, p.rgba ? rgb(p.rgba) : 0, colour_of(100 + i));
            sotto_free_picture(&p);
        }
        CHECK(!sotto_play(s, SOTTO_TRACK, id, 0, 0));
        for (u32 k = 0; k < 500 && !(now.track == id && !now.waiting && now.position > 200); k++) { usleep(10000); sotto_get_player(s, &now); }
        CHECK(now.track == id && now.playing && now.position > 200, "%s does not play: at %f, waiting %d", end, now.position, now.waiting);
        front_read(&f);
    }
    CHECK(!f.count[SOTTO_EVENT_PROBLEM], "%s", sotto_problem_text(f.last[SOTTO_EVENT_PROBLEM].problem));

    // An MP3 of loud noise and then silence, which does not state its length. The first length is a guess; once the
    // file has been measured, it is right.
    char guess[2000];
    snprintf(guess, sizeof guess,
        "mkdir -p '%s' && ffmpeg -v error -y -f lavfi -i anoisesrc=d=0.3:r=44100 -f lavfi -i anullsrc=d=99.7:r=44100 -filter_complex concat=n=2:v=0:a=1 -c:a libmp3lame -q:a 2 -write_xing 0 "
        "-metadata title=Guess '%s/guess.mp3'",
        at("guess"), at("guess"));
    CHECK(!system(guess) && !sotto_add_folder(s, at("guess")));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == SO_LEN(formats) + 1 && !scanning(s));
    sotto_id id = SO_LEN(formats) + 1;
    sotto_track t = { 0 };
    CHECK(sotto_get_tracks(s, &id, 1, &t) == 1 && !strcmp(t.title, "Guess") && (t.length < 99700 || t.length > 100300), "%u ms: this file tests nothing",
        t.length);
    // Nothing is measured while equal loudness is off.
    sotto_sound sound;
    sotto_get_sound(s, &sound);
    sound.same_volume = 0;
    sotto_set_sound(s, &sound);
    sotto_measure(s, 1);
    usleep(500000);
    CHECK(sotto_get_tracks(s, &id, 1, &t) == 1 && (t.length < 99700 || t.length > 100300), "%u ms", t.length);
    sound.same_volume = 1;
    sotto_set_sound(s, &sound);
    WAIT(&f, 60000, sotto_get_tracks(s, &id, 1, &t) == 1 && t.length >= 99900 && t.length <= 100100); // a thread of low priority
    CHECK(f.count[SOTTO_EVENT_LIBRARY] > 0);
    sotto_close(s);
}

// Two albums whose files have the same names, sizes and lengths. One is moved and the other deleted. The tags decide
// which is which.
static void moved_or_deleted(void) {
    front f;
    front_init(&f);
    album_make(at("two"), 1, 5, 180, 0);
    album_make(at("two"), 7, 5, 180, 0);
    for (u32 way = 0; way < 2; way++) {
        const char *stays = way ? "Artist 0/Album 1" : "Artist 2/Album 7", *goes = way ? "Artist 2/Album 7" : "Artist 0/Album 1",
                   *title = way ? "Song 1 of 1" : "Song 1 of 7";
        char data[20], folder[20], command[4000], from[700];
        snprintf(data, sizeof data, "data two %u", way);
        snprintf(folder, sizeof folder, "way %u", way);
        snprintf(command, sizeof command, "cp -rp '%s' '%s'", at("two"), at(folder));
        CHECK(!system(command));
        sotto *s = open_it(&f, at(data), NULL, true);
        CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at(folder)));
        for (u32 i = 0; i < 20000 && (count_of(s, SOTTO_TRACK) < 10 || scanning(s)); i++) sotto_pump(s, 4);
        snprintf(from, sizeof from, "%s/%s/01 - Song 1.flac", at(folder), stays);
        sotto_id id = 0;
        for (u32 i = 1; i <= 10; i++) if (!strcmp(sotto_track_path(s, i), from)) id = i;
        sotto_track t;
        CHECK(id && sotto_get_tracks(s, &id, 1, &t) == 1 && !strcmp(t.title, title), "%u", id);
        snprintf(command, sizeof command, "cd '%s' && mv '%s' Moved && rm -r '%s'", at(folder), stays, goes);
        CHECK(!system(command) && !sotto_scan(s, 0));
        for (u32 i = 0; i < 20000 && scanning(s); i++) sotto_pump(s, 4);
        CHECK(count_of(s, SOTTO_TRACK) == 5 && sotto_get_tracks(s, &id, 1, &t) == 1 && !t.gone && !strcmp(t.title, title) &&
                strstr(sotto_track_path(s, id), "/Moved/"),
            "way %u, track %u: %s, gone %d, %s", way, id, t.title, t.gone, sotto_track_path(s, id));
        sotto_close(s);
    }
}

// The picture behind a cover changes. This must be reported once, for that cover, and the old picture must not be
// returned again. In all other cases nothing may be reported.
static u32 album_colour(front *f, u32 a, sotto_id *cover) { // as it is shown now; 0: it has no cover
    char name[30];
    snprintf(name, sizeof name, "Album %u", a);
    sotto_list *l = sotto_get_list(f->s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    u32 colour = 0;
    *cover = 0;
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_album album;
        sotto_picture p = { 0 };
        if (!sotto_get_albums(f->s, &l->ids[i], 1, &album) || strcmp(album.title, name) || !album.cover) continue;
        *cover = album.cover;
        i32 r = 0;
        for (u32 k = 0; k < 5000 && !(r = sotto_get_cover(f->s, album.cover, 40, &p)); k++) sotto_pump(f->s, 4);
        if (r == 1) colour = (u32)p.rgba[0] << 16 | (u32)p.rgba[1] << 8 | p.rgba[2];
        sotto_free_picture(&p);
    }
    sotto_free_list(l);
    return colour;
}
// How many events about covers arrived, and how many of them about this one.
static u32 told_all;
static u32 scan_again(front *f, sotto_id cover) {
    u32 told = told_all = 0;
    front_read(f);
    CHECK(!sotto_scan(f->s, 0));
    for (u32 i = 0; i < 20000 && (i < 5 || scanning(f->s)); i++) {
        sotto_pump(f->s, 4);
        for (sotto_event e; sotto_next_event(f->s, &e);) if (e.type == SOTTO_EVENT_COVERS) { told_all++; told += e.id == cover; }
        f->woken = false;
    }
    return told;
}
static void covers_change(void) {
    front f;
    front_init(&f);
    flac png = { 0 };
    char path[800];
    for (u32 a = 1; a <= 2; a++) album_make(at("pictures"), a, 3, 60, 50); // 1: a file beside the tracks, 2: inside them
    album_make(at("pictures"), 4, 3, 60, 0);
    sotto *s = open_it(&f, at("data covers"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("pictures")));
    for (u32 i = 0; i < 20000 && (count_of(s, SOTTO_TRACK) < 9 || scanning(s)); i++) sotto_pump(s, 4);
    front_read(&f);
    sotto_id one, two, four, now;
    static sotto_look before, after;
    CHECK(near(album_colour(&f, 1, &one), colour_of(1)) < 6 && near(album_colour(&f, 2, &two), colour_of(2)) < 6 && !album_colour(&f, 4, &four) && one && two &&
        !four);
    CHECK(!f.count[SOTTO_EVENT_COVERS] && !scan_again(&f, 0) && !told_all, "new covers, or a scan that finds nothing");
#define LOOK(out) do { for (u32 k_ = 0; k_ < 5000 && !sotto_get_look(s, one, 0, out); k_++) sotto_pump(s, 4); } while (0)
    LOOK(&before);
    snprintf(path, sizeof path, "%s/Artist 0/Album 1/cover.png", at("pictures"));
    png_make(&png, 50, 0x20c040);
    file_make(path, png.at, png.size, 500); // the same size, another date
    CHECK(scan_again(&f, one) == 1 && told_all == 1, "%u events", told_all);
    CHECK(near(album_colour(&f, 1, &now), 0x20c040) < 6 && now == one);
    LOOK(&after);
    CHECK(memcmp(&before, &after, sizeof before));
    struct stat old;
    CHECK(!stat(path, &old));
    png_make(&png, 50, 0xc02040);
    file_make(path, png.at, png.size, 500);
    struct utimbuf same = { old.st_atime, old.st_mtime };
    CHECK(!utime(path, &same) && !scan_again(&f, one) && !told_all && near(album_colour(&f, 1, &now), 0x20c040) < 6, "the same size and date: cannot be seen");
    album_make(at("pictures"), 2, 3, 61, 50);
    CHECK(!scan_again(&f, two) && !told_all, "the same picture in a file that changed: %u", told_all);
    album_make(at("pictures"), 2, 3, 61, 64);
    CHECK(scan_again(&f, two) == 1, "another one inside: %u", told_all);
    album_make(at("pictures"), 2, 3, 61, 0); // the picture inside the files is removed
    CHECK(scan_again(&f, two) == 1 && !album_colour(&f, 2, &now), "%u events, cover %u", told_all, now);
    snprintf(path, sizeof path, "%s/Artist 1/Album 4/cover.png", at("pictures"));
    file_make(path, png.at, png.size, 500);
    CHECK(!scan_again(&f, 0) && !told_all && near(album_colour(&f, 4, &now), 0xc02040) < 6, "there was none before: %u", told_all);
    CHECK(!remove(path) && scan_again(&f, now) == 1 && !album_colour(&f, 4, &four), "it is gone: %u", told_all);
    for (u32 a = 10; a < 50; a++) album_make(at("pictures"), a, 1, 60, 50);
    CHECK(!scan_again(&f, 0) && !told_all, "40 new ones");
    CHECK(near(album_colour(&f, 12, &now), colour_of(12)) < 6);
    for (u32 a = 10; a < 50; a++) album_make(at("pictures"), a, 1, 60, 60);
    CHECK(scan_again(&f, 0) == 1 && told_all == 1, "40 at once: %u events", told_all);
    sotto_close(s);
    s = open_it(&f, at("data covers"), NULL, true);
    f.count[SOTTO_EVENT_COVERS] = 0;
    for (u32 i = 0; i < 20000 && (i < 50 || scanning(s)); i++) sotto_pump(s, 4);
    front_read(&f);
    CHECK(!f.count[SOTTO_EVENT_COVERS], "after a start");
    sotto_close(s);
    free(png.at);
}

// Manual mode: everything happens in sotto_pump, which keeps to its time budget.
static void by_hand(void) {
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("data 4"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("music")));
    double longest = 0;
    u32 pumps = 0;
    while (count_of(s, SOTTO_ALBUM) < 12 || scanning(s)) {
        double a = so_now();
        i32 wait = sotto_pump(s, 4);
        longest = SO_MAX(longest, so_now() - a);
        EXPECT(wait >= -1);
        if (++pumps > 20000) { CHECK(false, "it never ends"); break; }
        if (wait > 0) usleep(SO_MIN((u32)wait, 20u) * 1000);
    }
    // A file is added while a scan runs. The scan requested then must find it, however far the first one was.
    static flac music;
    u32 before = count_of(s, SOTTO_TRACK);
    for (u32 k = 0; k < 40; k++) {
        char tag[30], path[700];
        snprintf(tag, sizeof tag, "TITLE=Late %u", k);
        snprintf(path, sizeof path, "%s/Artist 0/Album 0/late %u.flac", at("music"), k);
        CHECK(!sotto_scan(s, 0) && scanning(s));
        for (u32 i = 0; i < k; i++) sotto_pump(s, 0);
        flac_make(&music, (const char *[]){ tag, "ARTIST=Artist 0", "ALBUM=Album 0", NULL }, NULL, 0, 10);
        file_make(path, music.at, music.size, 1000);
        CHECK(!sotto_scan(s, 0) && scanning(s));
        for (u32 i = 0; i < 20000 && scanning(s); i++) sotto_pump(s, 4);
        CHECK(count_of(s, SOTTO_TRACK) == before + k + 1, "%u, not %u, after %u steps", count_of(s, SOTTO_TRACK), before + k + 1, k);
    }
    sotto_player now;
    // A list is older than the library: missing rows are left out, and the chosen row is still the one that plays.
    sotto_list *all = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    CHECK(!sotto_play_tracks(s, (sotto_id[]){ 99999, all->ids[0], 88888, all->ids[1], all->ids[2] }, 5, 3, 0, SOTTO_NOTHING, 0));
    sotto_queue *q = sotto_get_queue(s);
    CHECK(q->count == 3 && q->current == 1 && q->tracks[1] == all->ids[1], "%u, %u", q->count, q->current);
    sotto_free_queue(q);
    CHECK(sotto_play_tracks(s, (sotto_id[]){ 99999 }, 1, 0, 0, SOTTO_NOTHING, 0) == SOTTO_NOT_FOUND);
    sotto_free_list(all);
    sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0);
    for (u32 i = 0; i < 500 && (sotto_get_player(s, &now), !now.track || now.waiting); i++) { sotto_pump(s, 4); usleep(1000); }
    CHECK(now.playing && now.track);
    sotto_picture p;
    u32 tries = 0;
    sotto_album a;
    sotto_id album = first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0);
    sotto_get_albums(s, &album, 1, &a);
    while (sotto_get_cover(s, a.cover, 80, &p) == 0 && ++tries < 1000) sotto_pump(s, 4);
    CHECK(p.width == 80);
    sotto_free_picture(&p);
    sotto_set_playing(s, 0);
    i32 wait = 0;
    for (u32 i = 0; i < 1000 && (wait = sotto_pump(s, 4)) >= 0; i++) usleep(SO_MIN((u32)wait, 1000u) * 1000);
    CHECK(wait == -1, "at rest it does not want to be called: %d", wait);
    // sotto_pump is called only when it asks for it, and still everything gets done.
    char late[700];
    snprintf(late, sizeof late, "%s/Artist 0/Album 0/late 7.flac", at("music"));
    before = count_of(s, SOTTO_TRACK);
    CHECK(!unlink(late) && !sotto_scan(s, 0));
    for (u32 i = 0; i < 1000 && (wait = sotto_pump(s, 4)) >= 0; i++) usleep(SO_MIN((u32)wait, 1000u) * 1000);
    CHECK(
        wait == -1 && !scanning(s) && count_of(s, SOTTO_TRACK) == before - 1, "%d, scanning %d, %u of %u", wait, scanning(s), count_of(s, SOTTO_TRACK), before);
    sotto_close(s);
    // With hardly any memory for pictures, one that was taken goes when the next one is made.
    for (picture_memory = 0; picture_memory < 2; picture_memory++) {
        s = open_it(&f, at("data 4"), NULL, true);
        for (i32 side = 80; side <= 90; side += 10) {
            for (tries = 0; sotto_get_cover(s, a.cover, side, &p) == 0 && ++tries < 1000;) sotto_pump(s, 4);
            sotto_free_picture(&p);
        }
        CHECK(sotto_get_cover(s, a.cover, 80, &p) == !picture_memory);
        sotto_free_picture(&p);
        sotto_close(s);
    }
    picture_memory = 0;
}

// ---- Accounts: signing out deletes what the library made for them, and nothing else ----
static bool there(const char *path) { struct stat t; return !lstat(path, &t); }
static u32 accounts_in(const char *folder, char *last) { // folders of accounts, whole or partly deleted, without those the test made
    u32 n = 0;
    DIR *d = opendir(folder);
    for (struct dirent *e; d && (e = readdir(d));)
        if (strstr(e->d_name, "navidrome-") && !strstr(e->d_name, "0123456789abcdef") && !strstr(e->d_name, "00000000000000")) {
            n++;
            if (last) snprintf(last, 300, "%s", e->d_name);
        }
    if (d) closedir(d);
    return n;
}
static u64 bytes_in(const char *folder) {
    char path[1400];
    struct stat t;
    u64 n = 0;
    DIR *d = opendir(folder);
    for (struct dirent *e; d && (e = readdir(d));) {
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        if (e->d_name[0] != '.' && !stat(path, &t) && S_ISREG(t.st_mode)) n += (u64)t.st_size;
    }
    if (d) closedir(d);
    return n;
}
static void text_make(const char *path, const char *text) { file_make(path, text, strlen(text), 100); }
static void sign_in_as(front *f, fake *k, const char *user) {
    sotto *s = f->s;
    sotto_source o;
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", user, "the password"));
    PUMP_UNTIL_(f, k, (sotto_get_source(s, &o), o.type == SOTTO_SOURCE_NAVIDROME && !strcmp(o.user, user)));
    PUMP_UNTIL_(f, k, count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
    for (u32 i = 0; i < 40; i++) { front_read(f); sotto_pump(s, 4); fake_step(k); } // the previous one is closed
}
static void sign_out_of(front *f, fake *k) {
    sotto *s = f->s;
    sotto_sign_out(s, SOTTO_SOURCE_NAVIDROME);
    PUMP_UNTIL_(f, k, source_of(s) == SOTTO_SOURCE_NONE);
    for (u32 i = 0; i < 40; i++) { front_read(f); sotto_pump(s, 4); fake_step(k); }
}
// A server refuses to send a cover, or something in its place sends a web page. The cover must appear when it is
// available again.
static void covers_refused(void) {
    static const u32 ways[] = { BAD_LOGIN, BAD_500, BAD_401, BAD_ELSEWHERE, BAD_EMPTY, BAD_PAGE };
    front f;
    fake k;
    sotto_picture p;
    front_init(&f);
    fake_start(&k, &f, false);
    for (u32 round = 0; round < 2; round++) {
        sotto *s = open_it(&f, at("data covers"), NULL, true);
        if (!round) sign_in_as(&f, &k, "me");
        PUMP_UNTIL_(&f, &k, count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
        for (u32 i = 0; i < SO_LEN(ways); i++) {
            sotto_album a;
            i32 r = 0;
            CHECK(sotto_get_albums(s, &(sotto_id){ i + 1 }, 1, &a) == 1 && a.cover);
            if (!round) { k.spoil = ways[i]; k.spoils = 1000; }
            PUMP_UNTIL_(&f, &k, r || (r = sotto_get_cover(s, a.cover, 50, &p)));
            k.spoils = 0;
            CHECK(round ? r == 1 : r < 0, "round %u, way %u: %d", round, ways[i], r);
            if (r == 1) sotto_free_picture(&p);
            if (round || ways[i] != BAD_LOGIN) continue;
            sign_in_as(&f, &k, "me"); // with the new password the cover comes at once
            PUMP_UNTIL_(&f, &k, r == 1 || (r = sotto_get_cover(s, a.cover, 50, &p)) == 1);
            sotto_free_picture(&p);
        }
        fake_stop(&k, false);
        sotto_close(s);
    }
    fake_free(&k);
}
// Changes to a playlist of a server are sent to the server, and undone there too.
static sotto_id list_called(sotto *s, const char *title) {
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_id found = 0;
    for (u32 i = 0; i < l->count; i++) { sotto_playlist p; if (sotto_get_playlists(s, &l->ids[i], 1, &p) && !strcmp(p.title, title)) found = l->ids[i]; }
    sotto_free_list(l);
    return found;
}
static void lists_far(void) {
    front f;
    fake k;
    front_init(&f);
    fake_start(&k, &f, false);
    sotto *s = open_it(&f, at("data lists"), NULL, true);
    f.s = s;
    sign_in_as(&f, &k, "me");
    sotto_id list = list_called(s, "Far list");
    sotto_playlist p;
    CHECK(list && !k.lists_deleted && !k.lists_made && !k.lists_changed);
    CHECK(sotto_playlist_add(s, list, SOTTO_TRACK, first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0)));
    PUMP_UNTIL_(&f, &k, k.lists_changed == 1);
    CHECK(sotto_rename_playlist(s, list, "Far lists"));
    PUMP_UNTIL_(&f, &k, k.lists_changed == 2);
    CHECK(sotto_rename_playlist(s, list, "Far list"));
    PUMP_UNTIL_(&f, &k, k.lists_changed == 3);
    // Undone at once: the server hears of no deletion. If the server has already deleted the list, it is created again
    // there, and deleted when it is deleted again.
    u32 change = sotto_delete_playlist(s, list);
    CHECK(change && !list_called(s, "Far list") && !sotto_undo(s, change));
    for (u32 i = 0; i < 40; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
    CHECK(!k.lists_made && !k.lists_deleted && list_called(s, "Far list") == list, "made %u, deleted %u", k.lists_made, k.lists_deleted);
    CHECK(sotto_get_playlists(s, &list, 1, &p) == 1 && p.tracks == 4, "%u", p.tracks);
    for (u32 i = 0; i < 40; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
    u32 deleted = k.lists_deleted;
    CHECK((change = sotto_delete_playlist(s, list)));
    PUMP_UNTIL_(&f, &k, k.lists_deleted == deleted + 1);
    for (u32 i = 0; i < 40; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
    CHECK(!sotto_undo(s, change) && !k.lists_made);
    PUMP_UNTIL_(&f, &k, k.lists_made == 1);
    CHECK(list_called(s, "Far list") == list && k.lists_deleted == deleted + 1);
    // Deleted just before another source is chosen: the server is told later.
    for (u32 i = 0; i < 40; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
    CHECK(sotto_delete_playlist(s, list) && !sotto_use_files(s));
    PUMP_UNTIL_(&f, &k, source_of(s) == SOTTO_SOURCE_LOCAL);
    CHECK(!sotto_use_server(s, SOTTO_SOURCE_NAVIDROME));
    PUMP_UNTIL_(&f, &k, k.lists_deleted == deleted + 2);
    CHECK(k.list_gone, "the server still has it");
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
}
// The server is gone while a queue plays: the app hears of it without asking, the queue goes on to the first track that
// is here, or stops in its place, and the server is found again without a call.
static void server_gone(bool hand) {
    front f;
    fake k;
    front_init(&f);
    fake_start(&k, &f, !hand);
    sotto *s = open_it(&f, at(hand ? "data gone hand" : "data gone"), NULL, hand);
    sotto_source o;
    sotto_player now;
    sotto_download_state d;
    f.s = s;
#define FAILS(percent) do { so_lock(&k.lock); k.failing = (percent); so_unlock(&k.lock); memset(f.count, 0, sizeof f.count); } while (0)
#define SOON(so) do { if (hand) PUMP_UNTIL_(&f, &k, so); else WAIT(&f, 10000, so); } while (0)
    CHECK(!sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"));
    SOON(count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
    CHECK((sotto_get_source(s, &o), o.connected));
    sotto_list *all = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    CHECK(all && all->count == FAR_TRACKS);
    sotto_download(s, SOTTO_TRACK, all->ids[20], 1);
    SOON((sotto_get_download(s, SOTTO_TRACK, all->ids[20], &d), d.done == 1));

    FAILS(100);
    CHECK(!sotto_play_tracks(s, all->ids, 25, 3, 0, SOTTO_NOTHING, 0));
    SOON((sotto_get_source(s, &o), !o.connected) && f.count[SOTTO_EVENT_SCAN]);
    SOON((sotto_get_player(s, &now), now.track == all->ids[20] && now.playing && !now.waiting));
    CHECK(f.count[SOTTO_EVENT_PROBLEM] == 1 && f.last[SOTTO_EVENT_PROBLEM].problem == SOTTO_NO_CONNECTION &&
            f.last[SOTTO_EVENT_PROBLEM].kind == SOTTO_TRACK && f.last[SOTTO_EVENT_PROBLEM].id == all->ids[3],
        "%u problems", f.count[SOTTO_EVENT_PROBLEM]);
    SOON((sotto_get_player(s, &now), !now.playing) && f.count[SOTTO_EVENT_PROBLEM] == 2); // the tracks after it are not here
    CHECK(now.track == all->ids[21], "track %u", now.track);

    // Known to be away: the answer comes at once, and once the server is back, pressing play is enough.
    double begun = so_now();
    memset(f.count, 0, sizeof f.count);
    CHECK(!sotto_play_tracks(s, all->ids, 5, 0, 0, SOTTO_NOTHING, 0));
    SOON((sotto_get_player(s, &now), !now.playing) && f.count[SOTTO_EVENT_PROBLEM]);
    CHECK(now.track == all->ids[0] && so_now() - begun < 2000, "track %u after %.0f ms", now.track, so_now() - begun);
    FAILS(0);
    sotto_set_playing(s, 1);
    SOON((sotto_get_player(s, &now), now.track == all->ids[0] && now.playing && !now.waiting));
    SOON((sotto_get_source(s, &o), o.connected));
    SOON(!scanning(s));
    sotto_set_playing(s, 0);

    // Nothing plays and nobody asks: a sync finds the server.
    FAILS(100);
    CHECK(!sotto_scan(s, 0));
    SOON((sotto_get_source(s, &o), !o.connected));
    FAILS(0);
    SOON((sotto_get_source(s, &o), o.connected));
    CHECK(!f.count[SOTTO_EVENT_PROBLEM]);
    sotto_free_list(all);
    fake_stop(&k, !hand);
    sotto_close(s);
    fake_free(&k);
}
static void gone(void) { server_gone(false); server_gone(true); }
// Files in the folder of downloads, in all accounts.
static u32 downloads_in(const char *data) {
    char command[2000];
    unsigned n = 0;
    snprintf(command, sizeof command, "find '%s' -path '*/files/*' -type f | wc -l", data);
    FILE *p = popen(command, "r");
    CHECK(p && fscanf(p, "%u", &n) == 1);
    if (p) pclose(p);
    return n;
}
// A removed download can be undone without the server. Its files go when that is over, when the app is closed, and at the
// next start if it was killed.
extern double so_removal_lasts; // see sotto_in.h
static void removed(void) {
    front f;
    fake k;
    char data[600], killed[600], command[2000], secret[sizeof k.secret];
    snprintf(data, sizeof data, "%s", at("removed"));
    snprintf(killed, sizeof killed, "%s", at("removed killed"));
    double lasts = so_removal_lasts;
    front_init(&f);
    fake_start(&k, &f, false);
    sotto *s = open_it(&f, data, NULL, true);
    sign_in_as(&f, &k, "me");
    sotto_id album = first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0), one = first_of(s, SOTTO_TRACK, SOTTO_ALBUM, album);
    sotto_download_state d;
#define SOME(n) do { for (u32 i_ = 0; i_ < (n); i_++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); } } while (0)
#define ALL_HERE() (sotto_get_download(s, SOTTO_ALBUM, album, &d), d.tracks && d.done == d.tracks && !d.running)
    sotto_download(s, SOTTO_ALBUM, album, 1);
    PUMP_UNTIL_(&f, &k, ALL_HERE());
    SOME(40);
    u32 files = d.tracks, asked = k.streams;
    CHECK(downloads_in(data) == files, "%u of %u", downloads_in(data), files);

    // A download waits on a metered connection, and says so.
    sotto_list *albums = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    sotto_id other = albums->ids[1];
    sotto_free_list(albums);
    sotto_set_metered(s, 1);
    sotto_download(s, SOTTO_ALBUM, other, 1);
    SOME(40);
    sotto_get_download(s, SOTTO_ALBUM, other, &d);
    CHECK(other != album && d.running && d.waiting && !d.done && k.streams == asked, "%d %d %u", d.running, d.waiting, d.done);
    sotto_get_download(s, SOTTO_ALBUM, album, &d);
    CHECK(!d.running && !d.waiting);
    f.count[SOTTO_EVENT_DOWNLOADS] = 0;
    sotto_set_metered(s, 0);
    front_read(&f);
    sotto_get_download(s, SOTTO_EVERYTHING, 0, &d);
    CHECK(f.count[SOTTO_EVENT_DOWNLOADS] == 1 && d.running && !d.waiting, "%u, %d %d", f.count[SOTTO_EVENT_DOWNLOADS], d.running, d.waiting);
    PUMP_UNTIL_(&f, &k, (sotto_get_download(s, SOTTO_ALBUM, other, &d), d.done == d.tracks && !d.running));
    SOME(40);
    u32 others = d.tracks;
    files += others;
    asked = k.streams;

    // Undone at once, and again after a track of it was removed alone: only that one is touched by its own undo.
    u32 change = sotto_download(s, SOTTO_ALBUM, album, 0);
    SOME(40);
    sotto_get_download(s, SOTTO_ALBUM, album, &d);
    CHECK(change && !d.done && !d.running && downloads_in(data) == files, "%u done, %u files", d.done, downloads_in(data));
    CHECK(!sotto_undo(s, change) && ALL_HERE() && k.streams == asked, "%u of %u, %u requests", d.done, d.tracks, k.streams - asked);
    u32 first = sotto_download(s, SOTTO_TRACK, one, 0), rest = sotto_download(s, SOTTO_ALBUM, album, 0);
    CHECK(first && rest && !sotto_undo(s, first) && (sotto_get_download(s, SOTTO_ALBUM, album, &d), d.done == 1), "%u", d.done);
    // Wanted again without undo: nothing is left to undo, and nothing is loaded.
    CHECK(!sotto_download(s, SOTTO_ALBUM, album, 1) && ALL_HERE() && sotto_undo(s, rest) == SOTTO_NOT_FOUND);
    SOME(40);
    CHECK(downloads_in(data) == files && k.streams == asked);

    // Killed after a removal: the copy is what the disk held then.
    change = sotto_download(s, SOTTO_ALBUM, album, 0);
    sotto_rest(s);
    SOME(40);
    snprintf(command, sizeof command, "cp -r '%s' '%s'", data, killed);
    CHECK(!system(command) && downloads_in(killed) == files);
    memcpy(secret, k.secret, sizeof secret);
    CHECK(!sotto_undo(s, change) && ALL_HERE());

    // The time is over. A second removal lasts longer than the first.
    so_removal_lasts = 300;
    change = sotto_download(s, SOTTO_TRACK, one, 0);
    so_removal_lasts = lasts;
    rest = sotto_download(s, SOTTO_ALBUM, album, 0);
    PUMP_UNTIL_(&f, &k, downloads_in(data) == files - 1);
    SOME(40);
    CHECK(downloads_in(data) == files - 1 && sotto_undo(s, change) == SOTTO_NOT_FOUND && !sotto_undo(s, rest));
    CHECK((sotto_get_download(s, SOTTO_ALBUM, album, &d), d.done == d.tracks - 1), "%u", d.done);
    // Too many other changes since.
    change = sotto_download(s, SOTTO_ALBUM, album, 0);
    for (u32 i = 0; i < 32; i++) sotto_like(s, SOTTO_TRACK, one, i % 2 == 0);
    PUMP_UNTIL_(&f, &k, downloads_in(data) == others);
    CHECK(sotto_undo(s, change) == SOTTO_NOT_FOUND);
    // Closed.
    sotto_download(s, SOTTO_ALBUM, album, 1);
    PUMP_UNTIL_(&f, &k, ALL_HERE());
    CHECK(downloads_in(data) == files && sotto_download(s, SOTTO_ALBUM, album, 0));
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
    CHECK(downloads_in(data) == others, "%u files are left", downloads_in(data));

    front_init(&f);
    fake_start(&k, &f, false);
    memcpy(k.secret, secret, sizeof secret);
    s = open_it(&f, killed, NULL, true);
    PUMP_UNTIL_(&f, &k, downloads_in(killed) == others);
    SOME(40);
    sotto_get_download(s, SOTTO_ALBUM, album, &d);
    CHECK(!d.done && !d.running && downloads_in(killed) == others && !k.streams, "%u done, %u files", d.done, downloads_in(killed));
#undef SOME
#undef ALL_HERE
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
}
static void accounts(void) {
    front f;
    fake k;
    char data[600], path[900], song[1000], command[2000], name[300] = "", secret[sizeof k.secret];
    sotto_source o;
    folder_make(at("accounts"));
    folder_make(at("outside/deep"));
    folder_make(at("outside/marked"));
    text_make(at("outside/precious"), "mine");
    text_make(at("outside/deep/precious"), "mine");
    text_make(at("outside/marked/sotto-account"), "sotto\n");
    text_make(at("outside/marked/precious"), "mine");
    // A folder that looks like an account but has no mark of the library, and a link with such a name to a folder that
    // has one.
    folder_make(at("accounts/navidrome-0123456789abcdef"));
    text_make(at("accounts/navidrome-0123456789abcdef/precious"), "mine");
    CHECK(!symlink(at("outside/marked"), at("accounts/navidrome-00000000000000aa")));
    snprintf(data, sizeof data, "%s", at("accounts link")); // the data folder itself is reached through a link
    CHECK(!symlink(at("accounts"), data));
    front_init(&f);
    fake_start(&k, &f, false);
    sotto *s = open_it(&f, data, NULL, true);

    // Two users of one server. The folder of the first one stays until someone signs out, but not the files that can be
    // loaded again.
    sign_in_as(&f, &k, "me");
    CHECK(accounts_in(at("accounts"), name) == 1);
    sign_in_as(&f, &k, "somebody else");
    CHECK(accounts_in(at("accounts"), NULL) == 2 && accounts_in(at("accounts/cache"), NULL) == 1, "%u, %u", accounts_in(at("accounts"), NULL),
        accounts_in(at("accounts/cache"), NULL));
    // Links in the folder of an account are deleted, but what they point to stays.
    snprintf(path, sizeof path, "%s/%s/link", at("accounts"), name);
    CHECK(!symlink(at("outside"), path));
    snprintf(path, sizeof path, "%s/%s/files/link", at("accounts"), name);
    CHECK(!symlink(at("outside/precious"), path));
    // Types that are not servers do nothing.
    sotto_sign_out(s, SOTTO_SOURCE_LOCAL);
    sotto_sign_out(s, SOTTO_SOURCE_NONE);
    sotto_sign_out(s, 99);
    for (u32 i = 0; i < 20; i++) { sotto_pump(s, 4); fake_step(&k); }
    CHECK(source_of(s) == SOTTO_SOURCE_NAVIDROME && there(at("accounts/app")) && accounts_in(at("accounts"), NULL) == 2);
    // The covers of the account are deleted too.
    sotto_picture shown = { 0 };
    sotto_id album = first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0);
    sotto_album a;
    CHECK(sotto_get_albums(s, &album, 1, &a) == 1 && a.cover);
    bool came = false;
    PUMP_UNTIL_(&f, &k, came = came || sotto_get_cover(s, a.cover, 300, &shown) == 1);
    for (u32 i = 0; i < 20; i++) sotto_pump(s, 4);
    sotto_free_picture(&shown);
    u64 pictures = bytes_in(at("accounts/cache/pictures"));
    // A like that was not sent yet reaches the server first.
    u32 stars = k.stars;
    CHECK(sotto_like(s, SOTTO_TRACK, first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0), 1));
    sign_out_of(&f, &k);
    CHECK(k.stars == stars + 1 && !*k.secret, "%u likes were sent, the token is %s", k.stars - stars, *k.secret ? "there" : "gone");
    CHECK(pictures > bytes_in(at("accounts/cache/pictures")) + 1000, "%llu bytes of covers, then %llu", (unsigned long long)pictures,
        (unsigned long long)bytes_in(at("accounts/cache/pictures")));
    CHECK(!sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &o));
    CHECK(!accounts_in(at("accounts"), name) && !accounts_in(at("accounts/cache"), name), "%s is left", name);
    CHECK(
        there(at("accounts/navidrome-0123456789abcdef/precious")) && there(at("accounts/navidrome-00000000000000aa")) && there(at("outside/marked/precious")));
    CHECK(there(at("outside/precious")) && there(at("outside/deep/precious")) && there(at("accounts/app")));

    // A folder inside the folder of an account that the user added as music stays completely.
    sign_in_as(&f, &k, "me");
    CHECK(accounts_in(at("accounts"), name) == 1);
    snprintf(path, sizeof path, "%s/%s/files/Music", at("accounts"), name);
    snprintf(song, sizeof song, "%s/song.flac", path);
    folder_make(path);
    text_make(song, "mine");
    CHECK(!sotto_add_folder(s, path));
    sign_out_of(&f, &k);
    CHECK(there(song) && !accounts_in(at("accounts/cache"), NULL) && !*k.secret);
    // Once it is no longer a folder of music, the next start deletes the rest.
    CHECK(!sotto_remove_folder(s, path));

    // Killed in the middle: signed out, but nothing deleted yet; and folders that were partly deleted.
    sign_in_as(&f, &k, "third");
    memcpy(secret, k.secret, sizeof secret);
    CHECK(sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &o) == 1 && *secret);
    sotto_id one = first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0);
    sotto_track t;
    CHECK(sotto_get_tracks(s, &one, 1, &t) == 1 && sotto_like(s, SOTTO_TRACK, one, !t.liked));
    sotto_sign_out(s, SOTTO_SOURCE_NAVIDROME);
    for (u32 i = 0; i < 10; i++) sotto_pump(s, 4); // the server does not answer
    CHECK(source_of(s) == SOTTO_SOURCE_NAVIDROME && !sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &o) &&
        accounts_in(at("accounts"), name) == 2); // and the one that was music until now
    snprintf(command, sizeof command, "cp -r '%s' '%s'", at("accounts"), at("killed"));
    CHECK(!system(command));
    fake_stop(&k, false);
    sotto_close(s);
    CHECK(accounts_in(at("killed/cache"), name) == 1);
    folder_make(at("killed/gone-navidrome-00000000000000bb/files"));
    text_make(at("killed/gone-navidrome-00000000000000bb/files/half"), "ours");
    text_make(at("killed/gone-navidrome-00000000000000bb/sotto-account"), "sotto\n");
    folder_make(at("killed/gone-navidrome-00000000000000cc")); // killed after the last file was deleted, but before the folder was
    folder_make(at("killed/gone-navidrome-00000000000000dd")); // not made by the library
    text_make(at("killed/gone-navidrome-00000000000000dd/precious"), "mine");
    fake_free(&k);
    front_init(&f);
    fake_start(&k, &f, false);
    memcpy(k.secret, secret, sizeof secret);
    s = open_it(&f, at("killed"), NULL, true);
    CHECK(source_of(s) == SOTTO_SOURCE_NONE && !*k.secret && !sotto_get_known(s, SOTTO_SOURCE_NAVIDROME, &o));
    CHECK(!accounts_in(at("killed"), name) && !accounts_in(at("killed/cache"), name), "%s is left", name);
    CHECK(!there(at("killed/gone-navidrome-00000000000000bb")) && !there(at("killed/gone-navidrome-00000000000000cc")));
    CHECK(there(at("killed/gone-navidrome-00000000000000dd/precious")) && there(at("outside/precious")) && there(at("outside/deep/precious")));
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
}

// ---- Damage to any file of the data folder ----
static void still(front *f) { // waits until nothing is left to do
    double end = so_now() + 10000;
    while ((sotto_pump(f->s, 4) >= 0 || scanning(f->s)) && so_now() < end) front_read(f);
    front_read(f);
    CHECK(!scanning(f->s));
}
static void harm(const char *path, u32 how) {
    u8 *all = NULL;
    size_t size = 0;
    CHECK(!so_file_load(path, 1u << 30, &all, &size));
    if (!all) return;
    u64 chance = 99 + how;
    if (how == 0) size = 0;
    else if (how == 2) size /= 2;
    else if (how == 3) memset(all, 0, SO_MIN(size, (size_t)4096)); // a lost sector
    else if (how == 4) for (size_t i = 0; i < size; i++) all[i] = (u8)(chance = chance * 6364136223846793005u + 1442695040888963407u, chance >> 56);
    else if (size && how > 4) all[size * (how - 4) / 9] ^= 16; // one bit
    if (how == 1) unlink(path); else { FILE *o = fopen(path, "wb"); CHECK(o && fwrite(all, 1, size, o) == size); if (o) fclose(o); }
    so_free(all);
}
static void damaged(u32 albums, u32 each) {
    char command[3000], (*file)[700] = NULL;
    front f;
    front_init(&f);
    delete_tree(at("harm 0"));
    for (u32 a = 0; a < albums; a++) album_make(at("harm music"), a, each, 1, 0);
    album_make(at("harm more"), 999, 2, 1, 0);
    u32 all = albums * each + 2;
    sotto *s = open_it(&f, at("harm 0"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("harm music")) && !sotto_add_folder(s, at("harm more")));
    still(&f);
    CHECK(count_of(s, SOTTO_TRACK) == all);
    sotto_id liked = first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0), list = sotto_new_playlist(s, "mine");
    CHECK(sotto_like(s, SOTTO_TRACK, liked, 1) && sotto_playlist_add(s, list, SOTTO_ALBUM, first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0)));
    sotto_sound sound;
    sotto_get_sound(s, &sound);
    sound.crossfade = 4000;
    sotto_set_sound(s, &sound);
    sotto_set_note(s, "theme", "dark");
    CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0));
    still(&f);
    sotto_close(s);
    // All files of the data folder.
    u32 files = 0;
    snprintf(command, sizeof command, "cd '%s' && find . -type f -not -path './cache/*'", at("harm 0"));
    FILE *found = popen(command, "r");
    file = calloc(64, sizeof *file);
    while (files < 64 && fgets(file[files], sizeof file[0], found)) { file[files][strcspn(file[files], "\n")] = 0; files++; }
    pclose(found);
    CHECK(files >= 3, "%u", files);
    sotto_playlist p = { 0 };
    s = open_it(&f, at("harm 0"), NULL, true);
    CHECK(sotto_get_playlists(s, &list, 1, &p) == 1 && p.tracks);
    u32 in_list = p.tracks;
    sotto_close(s);
    u32 tries = 0, unlucky = 0;
    for (u32 i = 0; i < files; i++) for (u32 how = 0; how < 13; how++, tries++) {
        char path[1500];
        delete_tree(at("harm 1"));
        snprintf(command, sizeof command, "cp -r '%s' '%s'", at("harm 0"), at("harm 1"));
        if (system(command)) CHECK(false, "%s", command);
        snprintf(path, sizeof path, "%s/%s", at("harm 1"), file[i]);
        harm(path, how);
        s = open_it(&f, at("harm 1"), NULL, true);
        still(&f);
        sotto_sound now;
        sotto_get_sound(s, &now);
        u32 tracks = count_of(s, SOTTO_TRACK);
        EXPECT(tracks == all && source_of(s) == SOTTO_SOURCE_LOCAL, "%s, way %u: %u tracks, source %u", file[i], how, tracks, source_of(s));
        EXPECT(now.crossfade == 4000 && !strcmp(sotto_get_note(s, "theme"), "dark"), "%s, way %u: crossfade %u, note %s", file[i], how, now.crossfade,
            sotto_get_note(s, "theme"));
        sotto_track t = { 0 };
        p = (sotto_playlist){ 0 };
        bool mine = sotto_get_tracks(s, &liked, 1, &t) && t.liked && sotto_get_playlists(s, &list, 1, &p) && p.tracks == in_list;
        unlucky += !mine;
        if (!mine) printf("  %s, way %u: likes %u, playlist %u\n", file[i], how, t.liked, p.tracks);
        sotto_close(s);
        // The next start must have nothing to repair.
        f.count[SOTTO_EVENT_PROBLEM] = 0;
        s = open_it(&f, at("harm 1"), NULL, true);
        still(&f);
        EXPECT(!f.count[SOTTO_EVENT_PROBLEM] && count_of(s, SOTTO_TRACK) == all, "%s, way %u: %u problems again, %u tracks", file[i], how,
            f.count[SOTTO_EVENT_PROBLEM], count_of(s, SOTTO_TRACK));
        sotto_close(s);
    }
    printf("  %u files, damaged %u times; likes or playlists lost %u times\n", files, tries, unlucky);
    CHECK(tries == files * 13);
    CHECK(!unlucky, "%u times", unlucky);
    free(file);
}
// The second settings file is written again when it is older than the first (because the disk was full at the end), and
// only then.
static void old_copy(void) {
    char command[1500];
    delete_tree(at("copy"));
    front f;
    struct stat first = { 0 }, now = { 0 };
    for (u32 i = 0; i < 5; i++) {
        front_init(&f);
        sotto *s = open_it(&f, at("copy"), NULL, true);
        if (i < 2) sotto_set_note(s, "theme", i ? "dark" : "light");
        CHECK(!strcmp(sotto_get_note(s, "theme"), i ? "dark" : "light"), "start %u: %s", i, sotto_get_note(s, "theme"));
        still(&f);
        sotto_close(s);
        CHECK(!stat(at("copy/settings"), &now));
        if (i == 2) CHECK(now.st_ino == first.st_ino, "written again without need");
        first = now;
        snprintf(command, sizeof command, "cd '%s' && %s", at("copy"),
            (const char *[]){ "cp settings old", "true", "cp old settings", "rm app/store.*", "true" }[i]);
        if (system(command)) CHECK(false, "%s", command);
    }
}
static size_t bytes_of(const char *path, u8 *out, size_t room) {
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(out, 1, room, f) : 0;
    if (f) fclose(f);
    return n;
}
// The journal of the settings loses its end, at any place, so the second file is newer. A second file that is older,
// damaged or has an impossible number must never win against a whole journal. A note and the other changes of the same
// step belong together.
static void cut_settings(void) {
    enum { STEPS = 9, OLDER = 5 };
    static u8 all[1 << 20], second[4][4000];
    size_t size, used, sizes[4];
    char path[1000];
    front f;
    front_init(&f);
    delete_tree(at("cut 0"));
    folder_make(at("cut music"));
    sotto *s = open_it(&f, at("cut 0"), NULL, true);
    CHECK(!sotto_use_files(s));
    snprintf(path, sizeof path, "%s/settings", at("cut 0"));
    for (u32 i = 1; i <= STEPS; i++) {
        char step[4];
        snprintf(step, sizeof step, "%u", i);
        sotto_set_note(s, "step", step);
        if (i == 3) CHECK(!sotto_add_folder(s, at("cut music")));
        if (i == 6) CHECK(!sotto_remove_folder(s, at("cut music")));
        if (i == 7 || i == 8) sotto_set_note(s, "other", i == 7 ? "there" : NULL);
        sotto_rest(s);
        if (i == OLDER || i == STEPS) sizes[i == STEPS] = bytes_of(path, second[i == STEPS], sizeof second[0]);
    }
    sotto_close(s);
    snprintf(path, sizeof path, "%s/app/store.0", at("cut 0"));
    for (used = size = bytes_of(path, all, sizeof all); used && !all[used - 1];) used--;
    enum { OLD, NEW, HARMED, ABSURD };
    for (u32 i = HARMED; i <= ABSURD; i++) memcpy(second[i], second[i == HARMED ? NEW : OLD], sizes[i] = sizes[i == HARMED ? NEW : OLD]);
    second[HARMED][sizes[HARMED] / 2] ^= 4;
    u8 *number = memmem(second[ABSURD], sizes[ABSURD], "snumber", 8);
    CHECK(number, "no number");
    if (number) memset(number + 8, 255, 8);
    u64 hash = so_hash(second[ABSURD] + 8, sizes[ABSURD] - 8, 0);
    memcpy(second[ABSURD], &hash, 8);
    u32 wrong = 0, starts = 0, reached = 0;
    unsigned long checks = test_checks; // the paths differ in length, so the number of places varies
    // way 1: the rest is zeros
    for (u32 kind = 0; kind < 4; kind++) for (size_t cut = 0; cut <= used + 7; cut += cut < 8192 ? 2048 : 8) for (u32 way = 0; way < 2; way++, starts++) {
        delete_tree(at("cut 1"));
        folder_make(at("cut 1/app"));
        snprintf(path, sizeof path, "%s/settings", at("cut 1"));
        file_make(path, second[kind], sizes[kind], 0);
        static u8 part[sizeof all];
        size_t n = SO_MIN(cut, used);
        memcpy(part, all, n);
        memset(part + n, 0, size - n);
        snprintf(path, sizeof path, "%s/app/store.0", at("cut 1"));
        file_make(path, part, way ? size : n, 0);
        u32 seen[2];
        for (u32 again = 0; again < 2; again++) {
            front_init(&f);
            s = open_it(&f, at("cut 1"), NULL, true);
            u32 step = seen[again] = (u32)atoi(sotto_get_note(s, "step"));
            bool good = sotto_folder_count(s) == (step >= 3 && step < 6) && (step == 7) == !strcmp(sotto_get_note(s, "other"), "there");
            good &= kind == NEW || cut >= used ? step == STEPS : kind != OLD || step >= OLDER;
            if ((!good || seen[0] != step) && !wrong++)
                printf(
                    "  second file %u, cut at %zu of %zu, way %u, start %u: step %u, %u folders\n", kind, cut, used, way, again, step, sotto_folder_count(s));
            reached |= 1u << step;
            sotto_close(s);
        }
    }
    test_checks = checks;
    printf("  settings cut %u times, wrong %u times\n", starts, wrong);
    CHECK(!wrong && starts > 500, "%u of %u", wrong, starts);
    CHECK((reached & 0x3e0) == 0x3e0, "%x", reached); // every step from the older second file on was seen
}
// The library of a server is lost, but its downloads are still there. They must be recognised, and nothing may be
// loaded twice. Signing out while the library is read again must leave nothing behind.
static void damaged_far(void) {
    char command[2500], name[300] = "", secret[sizeof ((fake *)0)->secret];
    front f;
    fake k;
    front_init(&f);
    fake_start(&k, &f, false);
    sotto *s = open_it(&f, at("far 0"), NULL, true);
    sign_in_as(&f, &k, "me");
    CHECK(accounts_in(at("far 0"), name) == 1);
    sotto_id album = first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0), liked = first_of(s, SOTTO_TRACK, SOTTO_ALBUM, album);
    sotto_download_state d;
    sotto_download(s, SOTTO_ALBUM, album, 1);
    PUMP_UNTIL_(&f, &k, (sotto_get_download(s, SOTTO_ALBUM, album, &d), d.tracks && d.done == d.tracks && !d.running));
    u32 kept = d.tracks;
    CHECK(sotto_like(s, SOTTO_TRACK, liked, 1));
    PUMP_UNTIL_(&f, &k, k.stars == 1);
    for (u32 i = 0; i < 40; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
    memcpy(secret, k.secret, sizeof secret);
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
    static const char *const ways[] = { "rm -f store.*", "rm -f store.* mine", "for i in store.*; do head -c 3000 /dev/zero > $i; done",
        "rm -f store.*; echo no > mine", "mv files elsewhere; ln -s nowhere files",
        "rm \"$(find files -type f | head -1)\"" }; // a disk that is not mounted; a missing file
    for (u32 way = 0; way < 2 * SO_LEN(ways); way++) {
        delete_tree(at("far 1"));
        snprintf(command, sizeof command, "cp -r '%s' '%s' && cd '%s/%s' && { %s; }", at("far 0"), at("far 1"), at("far 1"), name, ways[way / 2]);
        if (system(command)) CHECK(false, "%s", command);
        front_init(&f);
        fake_start(&k, &f, false);
        memcpy(k.secret, secret, sizeof secret);
        s = open_it(&f, at("far 1"), NULL, true);
        if (way & 1) { // no answer has arrived yet
            for (u32 i = 0; i < 3; i++) sotto_pump(s, 4);
            sign_out_of(&f, &k);
            CHECK(!accounts_in(at("far 1"), command) && !accounts_in(at("far 1/cache"), command) && !*k.secret, "%s, signed out: %s is left", ways[way / 2],
                command);
        } else {
            PUMP_UNTIL_(&f, &k, count_of(s, SOTTO_TRACK) == FAR_TRACKS && !scanning(s));
            for (u32 i = 0; i < 60; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
            u32 done = 0;
            sotto_list *l = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
            for (u32 i = 0; i < l->count; i++) { sotto_get_download(s, SOTTO_ALBUM, l->ids[i], &d); done += d.done; CHECK(!d.running); }
            sotto_free_list(l);
            CHECK(done == kept - (way / 2 == SO_LEN(ways) - 1) && !k.streams, "%s: %u of %u downloads known, %u fetched again", ways[way / 2], done, kept,
                k.streams);
        }
        fake_stop(&k, false);
        sotto_close(s);
        fake_free(&k);
    }
}
// The disk may have kept the settings, which say that a scan was completed, and lost the library, so there is an empty
// one. The music must come back by itself.
static void library_lost(void) {
    char command[2500], name[300] = "";
    front f;
    fake k;
    front_init(&f);
    album_make(at("lost music"), 1, 5, 1, 0);
    sotto *s = open_it(&f, at("lost none"), NULL, true); // the empty one
    CHECK(!sotto_use_files(s));
    still(&f);
    sotto_close(s);
    fake_start(&k, &f, false);
    s = open_it(&f, at("lost"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("lost music")));
    PUMP_UNTIL_(&f, &k, count_of(s, SOTTO_TRACK) == 5 && !scanning(s));
    sign_in_as(&f, &k, "me");
    CHECK(count_of(s, SOTTO_TRACK) == FAR_TRACKS && accounts_in(at("lost"), name) == 1);
    for (u32 server = 0; server < 2; server++) {
        if (!server) { CHECK(!sotto_use_files(s)); PUMP_UNTIL_(&f, &k, source_of(s) == SOTTO_SOURCE_LOCAL && !scanning(s)); }
        else { CHECK(!sotto_use_server(s, SOTTO_SOURCE_NAVIDROME)); PUMP_UNTIL_(&f, &k, source_of(s) == SOTTO_SOURCE_NAVIDROME && !scanning(s)); }
        for (u32 i = 0; i < 100; i++) { front_read(&f); sotto_pump(s, 4); fake_step(&k); }
        char secret[sizeof k.secret];
        memcpy(secret, k.secret, sizeof secret);
        fake_stop(&k, false);
        sotto_close(s);
        fake_free(&k);
        snprintf(command, sizeof command, "cd '%s' && rm -f %s/store.* %s/mine && cp '%s'/local/store.* %s", at("lost"), server ? name : "local",
            server ? name : "local", at("lost none"), server ? name : "local");
        CHECK(!system(command), "%s", command);
        front_init(&f);
        fake_start(&k, &f, false);
        memcpy(k.secret, secret, sizeof secret);
        s = open_it(&f, at("lost"), NULL, true);
        CHECK(!count_of(s, SOTTO_TRACK));
        PUMP_UNTIL_(&f, &k, count_of(s, SOTTO_TRACK) == (server ? FAR_TRACKS : 5) && !scanning(s));
    }
    fake_stop(&k, false);
    sotto_close(s);
    fake_free(&k);
}
// What the app has to free stays valid after sotto_close, and may be freed then.
static void freed_later(void) {
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("data freed"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("music")));
    still(&f);
    sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0);
    sotto_id album = first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0);
    sotto_album row = { 0 };
    sotto_picture picture = { 0 };
    CHECK(sotto_get_albums(s, &album, 1, &row) == 1);
    for (double end = so_now() + 5000; so_now() < end && sotto_get_cover(s, row.cover, 64, &picture) == 0; usleep(1000)) sotto_pump(s, 4);
    sotto_list *list = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_results *results = sotto_search(s, "a", 10);
    sotto_queue *queue = sotto_get_queue(s);
    sotto_close(s);
    u64 sum = picture.rgba && picture.width == 64 ? picture.rgba[64 * 64 * 4 - 1] : 0;
    for (u32 i = 0; i < list->count; i++) sum += list->ids[i];
    CHECK(sum > 255 && list->count == 60 && queue->count == 60 && queue->tracks[59] && results);
    sotto_free_picture(&picture);
    sotto_free_list(list);
    sotto_free_results(results);
    sotto_free_queue(queue);
}
// DSD through sotto.h: without DoP it is converted to PCM, and the signal path says so. test_dop.c and test_player.c
// test with simulated cards what a card receives as DoP, and that the setting is saved. There is no card here.
// One second in two channels, DSD64 or `times` as fast, with the pattern of silence. cut: this many bytes are missing.
static void dsd_make(const char *path, u32 times, u32 cut) {
    const u32 data = 87 * times * 2 * 4096, samples = 2822400 * times, size = 92 + data;
    const u32 head[23] = { so_l32("DSD "), 28, 0, size, 0, 0, 0, so_l32("fmt "), 52, 0, 1, 0, 2, 2, samples, 1, samples, 0, 4096, 0, so_l32("data"), 12 + data,
        0 };
    u8 *all = malloc(size);
    memset(all, 0x69, size);
    memcpy(all, head, sizeof head);
    file_make(path, all, size - cut, 1000);
    free(all);
}
static void dsd(void) {
    front f;
    front_init(&f);
    folder_make(at("dsd"));
    dsd_make(at("dsd/cut.dsf"), 1, 300000);
    for (u32 t = 1; t <= 16; t *= 2) { char name[30]; snprintf(name, sizeof name, "dsd/%u.DSF", t * 64); dsd_make(at(name), t, 0); } // DSD64 to DSD1024
    char pack[1600];
    snprintf(pack, sizeof pack, "wavpack -q -y '%s' -o '%s'", at("dsd/64.DSF"), at("dsd/packed.wv"));
    CHECK(!system(pack));
    sotto *s = open_it(&f, at("data dsd"), NULL, false); // silent: no card is listed or opened
    CHECK(sotto_set_dsd(s, NULL, SOTTO_DSD_DOP) == SOTTO_NOT_FOUND && sotto_set_dsd(s, "none such", SOTTO_DSD_DOP) == SOTTO_NOT_FOUND);
    CHECK(!sotto_set_dsd(s, NULL, SOTTO_DSD_CONVERT) && sotto_set_dsd(s, NULL, 7) == SOTTO_BAD_ARGUMENT);
    CHECK(sotto_get_dsd(s, NULL) == SOTTO_DSD_CONVERT && sotto_get_dsd(s, "none such") == SOTTO_DSD_CONVERT);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("dsd")));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 7 && !scanning(s));
    for (sotto_id id = 1; id <= 7; id++) {
        sotto_track t = { 0 };
        sotto_path p = { 0 };
        CHECK(sotto_get_tracks(s, &id, 1, &t) == 1 && t.length == 1000 && !sotto_play(s, SOTTO_TRACK, id, 0, 0), "%u ms", t.length);
        for (u32 k = 0; k < 2500 && !(p.file.rate == t.format.rate && p.rate); k++) { usleep(2000); sotto_get_path(s, &p); }
        CHECK(p.file.rate == t.format.rate && p.rate, "%s does not play", t.title);
        CHECK(p.file.codec == SOTTO_CODEC_DSD && p.steps & SOTTO_PATH_FROM_DSD && !(p.steps & (SOTTO_PATH_DOP | SOTTO_PATH_DSD_REFUSED)) && !p.exact,
            "codec %u, steps %x", p.file.codec, p.steps);
        front_read(&f);
    }
    CHECK(!f.count[SOTTO_EVENT_PROBLEM], "%s", sotto_problem_text(f.last[SOTTO_EVENT_PROBLEM].problem));
    // After a restart the track is there, paused. The output is not known yet, and must not be invented.
    sotto_play(s, SOTTO_TRACK, 1, 0, 0);
    sotto_set_playing(s, 0);
    sotto_close(s);
    s = open_it(&f, at("data dsd"), NULL, false);
    sotto_path p = { 0 };
    WAIT(&f, 5000, count_of(s, SOTTO_TRACK) == 7);
    for (u32 k = 0; k < 2500 && !p.file.rate; k++) { usleep(2000); sotto_get_path(s, &p); }
    usleep(100000);
    sotto_get_path(s, &p);
    CHECK(p.file.codec == SOTTO_CODEC_DSD && p.steps == SOTTO_PATH_NOT_KNOWN && !p.exact, "codec %u, steps %x", p.file.codec, p.steps);
    sotto_close(s);
}
// The second copy of what the user made ("mine") is damaged, and later the store as well. It must be written again as
// soon as the damage is noticed, but never from a library that is itself lost.
static void mine_is(sotto *s, front *f, sotto_id list, u64 plays, const char *when) {
    u32 liked;
    sotto_playlist p = { 0 };
    still(f);
    u64 now = all_plays(s, &liked);
    sotto_get_playlists(s, &list, 1, &p);
    CHECK(count_of(s, SOTTO_TRACK) == 6 && now == plays && liked == 2 && p.tracks == 3, "%s: %llu plays, %u liked, %u in the list", when,
        (unsigned long long)now, liked, p.tracks);
}
static void second_file(void) {
    static u8 old[1 << 16], now[1 << 16];
    static const char *const harms[] = { "rm mine", "truncate -s 100 mine", "printf x | dd of=mine bs=1 seek=60 conv=notrunc 2> /dev/null",
        "truncate -s 0 mine" };
    char command[2500], mine[800];
    front f;
    front_init(&f);
    for (u32 a = 0; a < 2; a++) album_make(at("second music"), a, 3, 1, 0);
    sotto *s = open_it(&f, at("second 0"), NULL, true); // new and empty: saving it for the first time harms nothing
    still(&f);
    sotto_close(s);
    s = open_it(&f, at("second 0"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("second music")));
    still(&f);
    CHECK(!f.count[SOTTO_EVENT_PROBLEM]);
    sotto_id list = sotto_new_playlist(s, "mine"), one = first_of(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0);
    CHECK(sotto_like(s, SOTTO_TRACK, one, 1) && sotto_like(s, SOTTO_TRACK, one + 1, 1) &&
        sotto_playlist_add(s, list, SOTTO_ALBUM, first_of(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0)));
    CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0));
    u32 liked;
    u64 plays = 0;
    for (double end = so_now() + 10000; so_now() < end && plays < 2; plays = all_plays(s, &liked)) { front_read(&f); sotto_pump(s, 4); usleep(1000); }
    sotto_set_playing(s, 0);
    still(&f);
    plays = all_plays(s, &liked);
    CHECK(plays >= 2);
    sotto_close(s);
    // The folder is removed and comes back: a complete snapshot, which knows that the other file holds everything.
    s = open_it(&f, at("second 0"), NULL, true);
    CHECK(!sotto_remove_folder(s, at("second music")));
    still(&f);
    sotto_rest(s);
    CHECK(!sotto_add_folder(s, at("second music")));
    mine_is(s, &f, list, plays, "the folder is back");
    sotto_close(s);
    snprintf(mine, sizeof mine, "%s/local/mine", at("second 1"));
    for (u32 way = 0; way < SO_LEN(harms) * 2; way++) {
        bool store_too = way >= SO_LEN(harms);
        const char *harm_it = harms[way % SO_LEN(harms)];
        delete_tree(at("second 1"));
        snprintf(command, sizeof command, "cp -r '%s' '%s' && cd '%s/local' && %s && %s", at("second 0"), at("second 1"), at("second 1"), harm_it,
            store_too ? "rm store.*" : "true");
        CHECK(!system(command), "%s", command);
        size_t before = bytes_of(mine, old, sizeof old);
        s = open_it(&f, at("second 1"), NULL, true);
        if (!store_too) mine_is(s, &f, list, plays, harm_it);
        still(&f);
        sotto_close(s);
        size_t after = bytes_of(mine, now, sizeof now);
        if (store_too) { CHECK(after == before && !memcmp(old, now, after), "%s, and the store: another file is there", harm_it); continue; }
        CHECK(after > 100, "%s: not written again", harm_it);
        for (u32 file = 0; file < 2; file++) { // then the store, one file after the other, with a start after each
            snprintf(command, sizeof command, "rm -f '%s/local/store.%u'", at("second 1"), file);
            CHECK(!system(command));
            s = open_it(&f, at("second 1"), NULL, true);
            mine_is(s, &f, list, plays, command);
            sotto_close(s);
        }
        snprintf(command, sizeof command, "rm '%s/local'/store.*", at("second 1"));
        CHECK(!system(command));
        s = open_it(&f, at("second 1"), NULL, true);
        mine_is(s, &f, list, plays, "all of the store");
        sotto_close(s);
    }
    u32 parts = 0;
    unsigned long checks = test_checks; // how many follow depends on the files
    // One file of the store alone, with damage in one part after the other: the music may be intact and the playlists
    // not.
    for (u32 file = 0; file < 3; file++) {
        static u8 bytes[1 << 20];
        char path[800], what[64];
        snprintf(path, sizeof path, "%s/local/store.%u", at("second 0"), file);
        size_t size = bytes_of(path, bytes, sizeof bytes);
        CHECK(size < sizeof bytes, "store.%u: %zu bytes", file, size);
        for (size_t place = 0; place < size; place += 64) {
            u32 k = 0;
            while (k < 64 && place + k < size && !bytes[place + k]) k++;
            if (k == 64 || place + k == size) continue; // there is nothing at this place
            parts++;
            delete_tree(at("second 1"));
            snprintf(command, sizeof command, "cp -r '%s' '%s' && cd '%s/local' && mv store.%u it && rm -f store.* && mv it store.%u", at("second 0"),
                at("second 1"), at("second 1"), file, file);
            CHECK(!system(command), "%s", command);
            snprintf(path, sizeof path, "%s/local/store.%u", at("second 1"), file);
            FILE *out = fopen(path, "r+b");
            CHECK(out && !fseek(out, (long)(place + k), SEEK_SET) && fputc(bytes[place + k] ^ 16, out) != EOF && !fclose(out));
            snprintf(what, sizeof what, "store.%u alone, damaged at %zu", file, place + k);
            s = open_it(&f, at("second 1"), NULL, true);
            bool right = false;
            // Not until nothing is left to do: that would take a second for each of 300.
            for (double end = so_now() + 5000; !right && so_now() < end;) {
                front_read(&f);
                sotto_pump(s, 4);
                sotto_playlist p = { 0 };
                right = !scanning(s) && count_of(s, SOTTO_TRACK) == 6 && all_plays(s, &liked) == plays && liked == 2 && sotto_get_playlists(s, &list, 1, &p) &&
                    p.tracks == 3;
            }
            CHECK(right, "%s: something is gone", what);
            sotto_close(s);
            if (parts % 16) continue;
            s = open_it(&f, at("second 1"), NULL, true); // and it must stay
            mine_is(s, &f, list, plays, what);
            sotto_close(s);
        }
    }
    test_checks = checks;
    CHECK(parts > 100, "%u parts", parts);
}
static void damage(void) { damaged(4, 3); damaged(60, 10); damaged_far(); old_copy(); cut_settings(); second_file(); }

// The data folder of an earlier version: tests/libraries/v1 and so on. "test_sotto write v2" adds the parts "app" and
// "settings" to v2, once its "local" is there.
static void as_written(sotto *s, front *f, bool write) {
    sotto_sound sound;
    sotto_get_sound(s, &sound);
    if (write) {
        for (u32 i = 0; i < 100; i++) { front_read(f); sotto_pump(s, 4); }
        CHECK(count_of(s, SOTTO_TRACK) == 42); // the music is missing, and nothing is forgotten
        sotto_set_note(s, "a", "Größe 12");
        sound.crossfade = 4;
        sotto_set_sound(s, &sound);
        CHECK(!sotto_play_tracks(s, (sotto_id[]){ 37, 38, 39 }, 3, 1, 0, SOTTO_NOTHING, 0));
        sotto_set_playing(s, 0);
        return;
    }
    sotto_source source;
    sotto_get_source(s, &source);
    sotto_queue *q = sotto_get_queue(s);
    sotto_playlist liked = { 0 };
    CHECK(source.type == SOTTO_SOURCE_LOCAL && sotto_folder_count(s) == 1 && !strcmp(sotto_get_note(s, "a"), "Größe 12") && sound.crossfade == 4);
    CHECK(q->count == 3 && q->tracks[0] == 37 && q->current == 1, "%u in the queue, the %u", q->count, q->current);
    CHECK(count_of(s, SOTTO_TRACK) == 42 && sotto_get_playlists(s, (sotto_id[]){ SOTTO_LIKED }, 1, &liked) && liked.tracks == 9 &&
            count_of(s, SOTTO_PLAYLIST) == 3,
        "%u tracks, %u liked, %u playlists", count_of(s, SOTTO_TRACK), liked.tracks, count_of(s, SOTTO_PLAYLIST));
    CHECK(!f->count[SOTTO_EVENT_PROBLEM]);
    sotto_free_queue(q);
}
static void versions(void) {
    char command[1200];
    CHECK(!system("cd tests/libraries && sha256sum -c SHA256SUMS > /dev/null && test $(find v* -type f | wc -l) = $(wc -l < SHA256SUMS)"),
        "they are never written again; a new one: add it to SHA256SUMS");
    for (u32 v = 1; v < 100; v++) {
        snprintf(command, sizeof command, "test -d tests/libraries/v%u", v);
        if (system(command)) { CHECK(v > 1, "no tests/libraries here"); break; }
        for (u32 way = 0; way < 2; way++) { // 1: from the second settings file
            delete_tree(at("old"));
            snprintf(command, sizeof command, "cp -r tests/libraries/v%u '%s' && cd '%s' && %s", v, at("old"), at("old"), way ? "rm -r app" : "true");
            CHECK(!system(command));
            front f;
            front_init(&f);
            sotto *s = open_it(&f, at("old"), NULL, true);
            front_read(&f);
            if (!way) as_written(s, &f, false); else CHECK(sotto_folder_count(s) == 1 && !strcmp(sotto_get_note(s, "a"), "Größe 12"));
            sotto_close(s);
        }
    }
}
static void write_version(const char *v) { // on top of its "local"
    char command[1200];
    snprintf(command, sizeof command, "mkdir '%s' && cp -r tests/libraries/%s/local '%s'", at("new"), v, at("new"));
    if (system(command)) return;
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("new"), NULL, true);
    CHECK(!sotto_add_folder(s, "/music") && !sotto_use_files(s));
    as_written(s, &f, true);
    sotto_rest(s);
    sotto_close(s);
    snprintf(command, sizeof command, "cp -r '%s/app' '%s/settings' tests/libraries/%s/", at("new"), at("new"), v);
    CHECK(!system(command));
}

// The disk accepts nothing for a while: every file of this process is limited to 0 bytes.
static void disk_full(bool full) {
    static struct rlimit before;
    struct rlimit none;
    signal(SIGXFSZ, SIG_IGN);
    if (full) { CHECK(!getrlimit(RLIMIT_FSIZE, &before)); none = before; none.rlim_cur = 0; }
    CHECK(!setrlimit(RLIMIT_FSIZE, full ? &none : &before));
}
static void full_disk(void) {
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("data full"), NULL, false);
    use_files(&f);
    CHECK(!sotto_add_folder(s, at("music")));
    WAIT(&f, 10000, count_of(s, SOTTO_TRACK) == 60 && !scanning(s));
    CHECK(sotto_like(s, SOTTO_TRACK, 1, 1));
    sotto_rest(s);
    front_read(&f);
    CHECK(!f.count[SOTTO_EVENT_PROBLEM]);

    // This is reported, everything goes on from memory, and when there is room again nothing was lost.
    disk_full(true);
    sotto_id list = sotto_new_playlist(s, "While full");
    CHECK(list && sotto_like(s, SOTTO_TRACK, 2, 1) && sotto_playlist_add(s, list, SOTTO_TRACK, 3));
    sotto_rest(s);
    WAIT(&f, 5000, f.count[SOTTO_EVENT_PROBLEM] > 0);
    CHECK(f.last[SOTTO_EVENT_PROBLEM].problem != SOTTO_OK);
    // The next change that cannot be saved is reported as well, at once. Trying again without a change is not.
    f.count[SOTTO_EVENT_PROBLEM] = 0;
    CHECK(sotto_like(s, SOTTO_TRACK, 4, 1));
    WAIT(&f, 5000, f.count[SOTTO_EVENT_PROBLEM] > 0);
    sotto_rest(s);
    sotto_rest(s);
    usleep(1000000);
    front_read(&f);
    CHECK(f.count[SOTTO_EVENT_PROBLEM] == 1, "%u problems", f.count[SOTTO_EVENT_PROBLEM]);
    sotto_player now = { 0 };
    CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 0));
    WAIT(&f, 10000, (sotto_get_player(s, &now), now.playing && now.track && !now.waiting));
    CHECK(count_of(s, SOTTO_TRACK) == 60);
    disk_full(false);
    sotto_rest(s);
    sotto_close(s);

    front_init(&f);
    s = open_it(&f, at("data full"), NULL, false);
    WAIT(&f, 5000, count_of(s, SOTTO_TRACK) == 60);
    sotto_track t[2];
    CHECK(sotto_get_tracks(s, (sotto_id[]){ 1, 2 }, 2, t) == 2 && t[0].liked && t[1].liked);
    sotto_playlist p;
    CHECK(sotto_get_playlists(s, &list, 1, &p) == 1 && !strcmp(p.title, "While full") && p.tracks == 1);

    // The disk stays full until the library is closed. What was saved before must still be there, and it must open.
    disk_full(true);
    CHECK(sotto_like(s, SOTTO_TRACK, 5, 1));
    sotto_close(s);
    front_init(&f);
    sotto_host host = { .user = &f, .wake = front_wake };
    s = NULL;
    i32 r = sotto_open(&(sotto_config){ .layout = SOTTO_LAYOUT, .data_folder = at("data full"), .host = &host, .silent = 1 }, &s);
    CHECK(!r == !!s, "%d", r);
    disk_full(false);
    if (s) { f.s = s; sotto_close(s); }
    front_init(&f);
    s = open_it(&f, at("data full"), NULL, false);
    WAIT(&f, 5000, count_of(s, SOTTO_TRACK) == 60);
    CHECK(sotto_get_tracks(s, (sotto_id[]){ 1, 2 }, 2, t) == 2 && t[0].liked && t[1].liked);
    sotto_close(s);

    // A data folder without write permission: an error, not a crash.
    folder_make(at("locked"));
    CHECK(!chmod(at("locked"), 0500));
    s = NULL;
    r = sotto_open(&(sotto_config){ .layout = SOTTO_LAYOUT, .data_folder = at("locked"), .host = &host, .silent = 1 }, &s);
    CHECK(!r == !!s && *sotto_problem_text(r), "%d", r);
    if (s) sotto_close(s);
    CHECK(!chmod(at("locked"), 0700));
}

// While folders are read, the numbers only go up.
static void progress(void) {
    front f;
    front_init(&f);
    sotto *s = open_it(&f, at("data 9"), NULL, true);
    CHECK(!sotto_use_files(s) && !sotto_add_folder(s, at("music")));
    sotto_scan_state now = { 0 }, was = { 0 };
    u32 half = 0;
    bool back = false;
    for (u32 i = 0; i < 20000 && (!was.done || scanning(s)); i++) {
        sotto_pump(s, 0);
        sotto_get_scan(s, &now);
        half += now.running && now.done && now.done < now.total && now.added;
        back |= now.done < was.done || now.added < was.added;
        was = now;
    }
    CHECK(half > 3 && !back && now.done == 60 && now.total == 60 && now.added == 60, "%u times, %u of %u, %u", half, now.done, now.total, now.added);
    sotto_close(s);
}

// Runs one part of the test. A part that always does the same makes the same number of checks, so checks that silently
// stop running are noticed.
// checks: how many the part makes; 0: this varies.
static void part(const char *only, const char *name, void (*run)(void), unsigned long checks) {
    if (*only && strcmp(only, name)) return;
    unsigned long before = test_checks, failed = test_failures;
    delete_tree(at("music")); // the same for every part, whether it runs alone or after others
    for (u32 a = 0; a < 12; a++) album_make(at("music"), a, 5, 180, 400);
    run();
    unsigned long made = test_checks - before;
    if (checks && test_failures == failed && made != checks) CHECK(false, "%s: %lu checks were made, not %lu", name, made, checks);
}
int main(int argc, char **argv) {
    const char *only = argc > 1 ? argv[1] : "";
    u32 n = argc > 2 ? (u32)atoi(argv[2]) : 0;
    snprintf(base, sizeof base, "%s", work_make("sotto_test"));
    if (!strcmp(only, "write") && argc > 2) write_version(argv[2]);
    part(only, "versions", versions, 29);
    part(only, "daily", daily_use, 88);
    if (!system("ffmpeg -version > /dev/null 2>&1")) part(only, "formats", all_formats, 88); else printf("no ffmpeg here: the formats were not tested\n");
    part(only, "moved", moved_or_deleted, 12);
    part(only, "covers", covers_change, 29);
    part(only, "refused", covers_refused, 47);
    part(only, "hand", by_hand, 134);
    part(only, "progress", progress, 0);
    part(only, "source", change_of_source, 370);
    part(only, "twice", asked_twice, 400);
    part(only, "left", left_while_loading, 390);
    part(only, "far", far_by_hand, 16);
    part(only, "lists", lists_far, 24);
    part(only, "gone", gone, 0);
    part(only, "removed", removed, 0);
    part(only, "disk", full_disk, 34);
    part(only, "accounts", accounts, 45);
    part(only, "damage", damage, 1007);
    part(only, "lost", library_lost, 22);
    part(only, "dsd", dsd, 32);
    part(only, "freed", freed_later, 5);
    how_many = n;
    part(only, "random", at_random, 0);
    part(only, "cycles", cycles, 0);
    if (*only) part(only, "idle", idle, 0);
    char name[60];
    snprintf(name, sizeof name, "sotto (%u events)", events_read);
    return test_end(name);
}
