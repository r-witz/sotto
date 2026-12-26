// Libraries that earlier versions wrote: every later version must open them, with everything that the user made.
// tests/libraries/v1 and so on each contain local (files) and server, with a snapshot, a journal after it, and the
// second copy ("mine"). NAME.txt says what the library holds.
// When the format has changed, make the next one before a release: test_library_versions write FOLDER
#include "../src/library.h"
#include "test.h"
#include <math.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { TRACKS_ = 42 };
static void import_all(so_library *l, bool server, bool first) { // never change this: the stored libraries hold this music
    static const char *const band[4] = { "Low", "Björk", "山口 百恵", "Nick Cave & The Bad Seeds" }, *const genre[4] = { "Slowcore\x1fIndie Rock",
        "Electronic", "J-Pop", "" };
    static const char *const word[7] = { "Sun", "Rain", "Two", "Über", "Night", "Kid A", "夢" };
    so_import *m = so_import_begin(l, true);
    CHECK(m);
    for (u32 i = 0; i < TRACKS_; i++) {
        u32 a = i / 6, b = a % 4;
        char key[64], title[64], album[64], album_key[16], artist_key[16];
        snprintf(key, 64, server ? "tr-%u" : "/music/%u/%02u.flac", server ? i : a, i % 6 + 1);
        snprintf(title, 64, "%s %s", word[i % 7], word[(i / 7 + 2) % 7]);
        snprintf(album, 64, "%s %u", word[a % 7], a);
        snprintf(album_key, 16, "al-%u", a);
        snprintf(artist_key, 16, "ar-%u", b);
        so_track_in t = { .key = so_str_of(key), .title = so_str_of(title), .artist = so_str_of(band[i == 9 ? 3 : b]), .album = so_str_of(album),
            .album_artist = so_str_of(band[b]), .genre = so_str_of(genre[b]), .label = so_str_of(a & 1 ? "4AD" : ""), .cover = so_str_of(a & 1 ? "in" : ""),
            .year = 1994 + a, .disc = 1, .discs = 1, .number = i % 6 + 1, .length_ms = 180000 + i * 1013, .here = !server, .size = 20000000 + i,
                .modified = 1600000000 + i,
            .added = 1700000000 + a * 86400, .format = { SOTTO_CODEC_FLAC, 44100, 16, 2, 900, 1 }, .plays = server && first ? (i32)i % 3 : -1,
                .liked = server && first ? i == 11 : -1,
            .track_gain = -7.5f, .track_peak = 0.9f, .album_gain = -7, .album_peak = 1,
                .lyrics = so_str_of(i == 5 ? "[00:01.00]the sun is on the water" : "") };
        if (server) { t.album_key = so_str_of(album_key); t.artist_key = so_str_of(artist_key); }
        CHECK(!so_import_track(m, &t));
    }
    so_import_folder(m, SO_STR("/music"));
    if (server) so_import_playlist(m, SO_STR("pl-1"), SO_STR("From the server"), (so_str[]){ SO_STR("tr-3"), SO_STR("tr-1"), SO_STR("tr-3") }, 3, true);
    so_import_end(m, true, NULL);
}

static char out[1 << 16];
static u32 used;
static bool dated = true; // false: the text was written before v3, and the dates found from the plays since are not in it
#define SAY(...) (used += (u32)snprintf(out + used, used < sizeof out ? sizeof out - used : 0, __VA_ARGS__), used = SO_MIN(used, (u32)sizeof out - 1))
static void entries(so_library *l, const char *name, sotto_list *x) {
    SAY("%s:", name);
    for (u32 i = 0; x && i < x->count; i++) {
        u32 kind = x->kinds ? x->kinds[i] : x->kind;
        SAY(" %u %s", kind, so_library_key(l, kind, x->ids[i]));
        i64 when = so_library_last_from(l, kind, x->ids[i]);
        if (when && dated) SAY(" at %lld", (long long)when);
        SAY(";");
    }
    SAY("\n");
    so_free(x);
}
static void made(so_library *l) { // actions of the user
    entries(l, "pins", so_library_pins(l));
    entries(l, "searches", so_library_recent_searches(l));
    entries(l, "recent", so_library_recent(l, 20));
    entries(l, "liked", so_library_list(l, SOTTO_TRACK, SOTTO_PLAYLIST, SOTTO_LIKED, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, ""));
    sotto_list *x = so_library_list(l, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; x && i < x->count; i++) {
        sotto_playlist p;
        CHECK(so_library_playlists(l, x->ids + i, 1, &p));
        SAY("%u ", p.can_edit);
        entries(l, p.title, so_library_list(l, SOTTO_TRACK, SOTTO_PLAYLIST, x->ids[i], SOTTO_SORT_OWN, SOTTO_FILTER_NONE, ""));
    }
    so_free(x);
    x = so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; x && i < x->count; i++) {
        sotto_track t;
        CHECK(so_library_tracks(l, x->ids + i, 1, &t));
        if (t.plays || t.liked) SAY("%s: %u plays, liked %d\n", so_library_key(l, SOTTO_TRACK, t.id), t.plays, t.liked);
    }
    so_free(x);
    u8 section[4], shown[4];
    so_library_home_order(l, section, shown);
    for (u32 i = 0; i < 4; i++) SAY("%u%u ", section[i], shown[i]);
    SAY("%s\n", so_library_note(l, "volume"));
}
static void music(so_library *l) { // with the ids, because an app keeps them
    sotto_list *x = so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; x && i < x->count; i++) {
        sotto_track t;
        CHECK(so_library_tracks(l, x->ids + i, 1, &t));
        SAY("%u %s|%s|%s|%s|%u|%u.%u|%u|%u %u|here %d\n", t.id, so_library_key(l, SOTTO_TRACK, t.id), t.title, t.artist_name, t.album_title, t.year,
            t.disc, t.number, t.length,
            t.format.codec, t.format.rate, t.here);
    }
    so_free(x);
    x = so_library_list(l, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; x && i < x->count; i++) {
        sotto_album a;
        CHECK(so_library_albums(l, x->ids + i, 1, &a));
        SAY("%u %s|%s|%s|%s|%u tracks|%u|added %lld|liked %d\n", a.id, a.title, a.artist_name, a.genre, a.label, a.tracks, a.year, (long long)a.added, a.liked);
    }
    so_free(x);
}

static bool copy_file(const char *from, const char *to) {
    FILE *a = fopen(from, "rb"), *b = a ? fopen(to, "wb") : NULL;
    static char buffer[1 << 16];
    for (size_t n; b && (n = fread(buffer, 1, sizeof buffer, a));) if (fwrite(buffer, 1, n, b) != n) { fclose(b); b = NULL; }
    if (a) fclose(a);
    return b && !fclose(b);
}
static char *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *at = calloc(1, (1 << 20) + 1);
    *size = fread(at, 1, 1 << 20, f);
    fclose(f);
    return at;
}
static bool compare(const char *what, const char *is, const char *should) {
    u32 i = 0;
    while (is[i] && is[i] == should[i]) i++;
    while (i && is[i - 1] != '\n') i--;
    bool same = is[i] == should[i] && !is[i];
    CHECK(same, "%s\n  is     %.300s\n  should %.300s", what, is + i, should + i);
    return same;
}

// way 0: the store; 1: the store is lost and only the second copy is there; 2: as 0, but closed and opened once more
static void check(const char *folder, bool server) {
    char path[600], from[600];
    size_t size, copy_size;
    snprintf(path, sizeof path, "%s/%s.txt", folder, server ? "server" : "local");
    char *should = read_file(path, &size);
    snprintf(path, sizeof path, "%s/%s/mine", folder, server ? "server" : "local");
    char *copy = read_file(path, &copy_size), *cut = should ? strstr(should, "\n\n") : NULL;
    CHECK(should && copy && cut, "%s", folder);
    dated = should && strstr(should, " at 17");
    for (u32 way = 0; way < 3 && cut; way++) {
        const char *tmp = getenv("TMPDIR");
        char work[300];
        snprintf(work, sizeof work, "%s/sotto-version-XXXXXX", tmp ? tmp : "/tmp");
        if (!mkdtemp(work)) { CHECK(false, "no folder"); break; }
        for (u32 i = 0; i < 2 && way != 1; i++) {
            snprintf(from, sizeof from, "%s/%s/store.%u", folder, server ? "server" : "local", i);
            snprintf(path, sizeof path, "%s/store.%u", work, i);
            if (!access(from, R_OK)) CHECK(copy_file(from, path), "%s", from);
        }
        so_library *l;
        so_store_report report;
        for (u32 round = 0; round < (way == 2 ? 2u : 1u); round++) {
            CHECK(!so_library_open(work, server, &l, &report));
            CHECK(!report.records_lost && (way == 1 || (!so_library_rebuilt(l) && !so_library_lost(l)))); // with its music, whatever the format of its rows
            CHECK(!so_library_mine_restore(l, (const u8 *)copy, copy_size));
            if (so_library_rebuilt(l)) import_all(l, server, false); // rebuilt from an older format: what is known is attached when the music is scanned
            used = 0;
            made(l);
            u32 half = used;
            SAY("\n");
            music(l);
            if (way == 1) { out[half] = 0; cut[1] = 0; }
            compare(way == 1 ? "only the second copy" : folder, out, should);
            cut[1] = '\n';
            so_library_close(l);
        }
        static const char *const left[] = { "store.0", "store.1", "store.2", "store.3", "store.refused", "store.lock", "store.new" };
        for (u32 i = 0; i < SO_LEN(left); i++) { snprintf(path, sizeof path, "%s/%s", work, left[i]); unlink(path); }
        CHECK(!rmdir(work), "%s", work);
    }
    free(should);
    free(copy);
}

static u32 track_(so_library *l, bool server, u32 i) {
    char key[64];
    snprintf(key, 64, server ? "tr-%u" : "/music/%u/%02u.flac", server ? i : i / 6, i % 6 + 1);
    sotto_list *x = so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    u32 id = 0;
    for (u32 k = 0; k < x->count; k++) if (!strcmp(so_library_key(l, SOTTO_TRACK, x->ids[k]), key)) id = x->ids[k];
    so_free(x);
    CHECK(id);
    return id;
}
static void write_one(const char *folder, bool server) {
    char path[600];
    so_library *l;
    so_store_report report;
    mkdir(folder, 0777);
    snprintf(path, sizeof path, "%s/%s", folder, server ? "server" : "local");
    CHECK(!so_library_open(path, server, &l, &report));
    import_all(l, server, true);
    for (u32 i = 0; i < 9; i++) so_library_like(l, SOTTO_TRACK, track_(l, server, i * 4), true);
    sotto_track t;
    u32 id = track_(l, server, 13), p = so_library_new_playlist(l, "Für unterwegs ☂"), empty = so_library_new_playlist(l, "Empty");
    CHECK(so_library_tracks(l, &id, 1, &t) && t.album && empty);
    so_library_like(l, SOTTO_ALBUM, t.album, true);
    so_library_playlist_add(l, p, SOTTO_ALBUM, t.album);
    so_library_playlist_add(l, p, SOTTO_TRACK, track_(l, server, 40));
    so_library_playlist_add(l, p, SOTTO_TRACK, track_(l, server, 40)); // the same track twice
    so_library_pin(l, SOTTO_ALBUM, t.album, true);
    so_library_pin(l, SOTTO_ARTIST, t.artist, true);
    so_library_played(l, id, 1766500000, true);
    so_library_played_from(l, SOTTO_ALBUM, t.album, 1766500000);
    so_library_set_note(l, "volume", "0.5");
    so_library_save *w = so_library_save_begin(l);
    CHECK(w && !so_library_save_write(w));
    so_library_save_end(l, w);
    // From here on, changes are only in the journal.
    so_library_like(l, SOTTO_TRACK, track_(l, server, 4), false);
    so_library_like(l, SOTTO_TRACK, track_(l, server, 17), true);
    so_library_group(l);
    so_library_playlist_move(l, p, 0, 5);
    so_library_playlist_remove(l, p, 1, 1);
    so_library_rename_playlist(l, empty, "Still empty");
    so_library_pin(l, SOTTO_PLAYLIST, p, true);
    so_library_played(l, track_(l, server, 20), 1766600000, true);
    so_library_played(l, track_(l, server, 20), 1766700000, true);
    so_library_played_from(l, SOTTO_PLAYLIST, p, 1766700000);
    u32 first = track_(l, server, 0);
    CHECK(so_library_tracks(l, &first, 1, &t));
    so_library_played_from(l, SOTTO_ARTIST, t.artist, 1766800000); // the only one that is not pinned
    so_library_tracks(l, &id, 1, &t);
    so_library_remember_search(l, SOTTO_ARTIST, t.artist);
    so_library_set_home_order(l, (u8[]){ 2, 0, 1, 3 }, (u8[]){ 1, 1, 0, 1 });
    so_library_set_note(l, "volume", "0.75");
    if (server) so_library_set_here(l, track_(l, server, 30), true);
    CHECK(!so_library_commit(l, true));
    u8 *bytes = NULL;
    size_t size = 0;
    w = so_library_mine_begin(l);
    CHECK(w && !so_library_mine_write(w, &bytes, &size));
    so_library_mine_end(l, w, true);
    snprintf(path, sizeof path, "%s/%s/mine", folder, server ? "server" : "local");
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(bytes, 1, size, f) == size && !fclose(f));
    so_free(bytes);
    used = 0;
    made(l);
    SAY("\n");
    music(l);
    snprintf(path, sizeof path, "%s/%s.txt", folder, server ? "server" : "local");
    f = fopen(path, "wb");
    CHECK(f && fwrite(out, 1, used, f) == used && !fclose(f));
    CHECK(!so_library_commit(l, true)); // not closed here, because closing would put everything into one snapshot
}

int main(int argc, char **argv) {
    if (argc > 2 && !strcmp(argv[1], "write")) {
        for (u32 server = 0; server < 2; server++) write_one(argv[2], server);
        int bad = test_end("written");
        fflush(stdout);
        _exit(bad);
    }
    u32 found = 0;
    for (u32 v = 1; v < 100; v++) {
        char folder[64];
        snprintf(folder, sizeof folder, "tests/libraries/v%u", v);
        if (access(folder, R_OK)) break;
        found++;
        for (u32 server = 0; server < 2; server++) check(folder, server);
    }
    CHECK(found, "no tests/libraries here");
    return test_end("library_versions");
}
