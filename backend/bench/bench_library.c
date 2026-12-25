// The library compared with SQLite, which has an index for every screen. usage: bench_library FOLDER [ALBUMS [calls]]
// With "calls" it also makes every call of library.h with all arguments, prints the cycles, and counts those over 2
// million (about a millisecond on a phone). There are ten tracks on an album, and names are made of a few hundred
// words. SQLite gets its albums and artists ready made; only our times include finding them from the tags.
// Times are medians in microseconds unless marked ms; "worst" is the longest single call.
#include "../src/library_data.h"
#include "../src/store.h"
#include "../src/text.h"
#include <malloc.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/syscall.h>
#endif

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3; }
static int by_time(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double took[4096];
#define TIMES(n, ...) (__extension__({ \
    for (u32 i = 0; i < (n); i++) { double t0_ = now(); { __VA_ARGS__; } took[i] = now() - t0_; } \
    qsort(took, (n), sizeof *took, by_time); \
    took[(n) / 2]; }))
static void line(const char *what, double us, double sqlite) {
    printf("%-44s %10.1f", what, us);
    if (sqlite >= 0) printf(" %12.1f %8.1fx", sqlite, sqlite / us);
    putchar('\n');
    fflush(stdout);
}

// ---- Music ----
static const char *const words[] = { "night", "river", "Blue", "the", "Heart", "of", "Glass", "run", "Electric", "Garden", "under", "Moon", "love", "City",
    "Echo", "slow", "Fire", "and", "Dust", "Paper", "Little",
    "Golden", "Ghost", "summer", "Machine", "Home", "Silver", "Black", "Star", "Road", "Winter", "Dream", "Ocean", "Sleep", "Light", "Wild", "Stone", "Song",
        "Letters", "Mirror", "Sweet", "Rain", "Hour", "Dance",
    "Mountain", "Red", "Sister", "Young", "Lost", "Bird", "Noise", "Signal", "\xc3\x89t\xc3\xa9", "Z\xc3\xbcrich", "Caf\xc3\xa9", "Pi\xc3\xb1on", "Tokyo",
        "Two", "Seven", "Morning" };
static const char *const styles[] = { "Rock", "Jazz", "Techno", "Hip Hop", "Folk", "Metal", "Ambient", "Pop", "Classical", "Reggae", "Soul", "Indie Rock",
    "House", "Blues", "Country", "Punk" };
static u32 random_(u32 a, u32 b, u32 below) { u32 v[2] = { a, b }; return (u32)(so_hash(v, 8, 7) % below); }
static const char *name_of(u32 what, u32 id, u32 many, char out[96]) {
    u32 n = 0;
    for (u32 i = 0; i < 1 + random_(what, id, many); i++)
        n += (u32)snprintf(out + n, 96 - n, "%s%s", i ? " " : "", words[random_(what * 100 + i, id, SO_LEN(words))]);
    return out;
}
typedef struct made { char key[200], title[96], artist[110], album[110]; so_track_in t; } made;
static void make(u32 i, made *m) {
    u32 album = i / 10, r = random_(9, album, 1000), who = r * r / 250 + (r & 1 ? random_(3, album, 40) : 0); // some artists have many albums
    name_of(1, i, 4, m->title);
    u32 n = (u32)strlen(name_of(2, who, 2, m->artist));
    snprintf(m->artist + n, sizeof m->artist - n, " %u", who % 97);
    n = (u32)strlen(name_of(3, album, 3, m->album));
    if (random_(4, album, 3)) snprintf(m->album + n, sizeof m->album - n, " %u", album % 89);
    snprintf(m->key, sizeof m->key, "/storage/emulated/0/Music/%s/%s (%u)/%02u - %s.flac", m->artist, m->album, album, i % 10 + 1, m->title);
    m->t = (so_track_in){ .key = so_str_of(m->key), .title = so_str_of(m->title), .artist = so_str_of(m->artist), .album = so_str_of(m->album),
        .album_artist = so_str_of(m->artist), .genre = so_str_of(styles[random_(5, who, 16)]),
        .year = 1955 + random_(6, album, 70), .number = i % 10 + 1, .length_ms = 90000 + random_(7, i, 300000), .size = 8000000 + random_(8, i, 40000000),
            .modified = 1600000000 + album, .added = 1600000000 + random_(10, album, 1 << 27),
        .format = { SOTTO_CODEC_FLAC, 44100, 16, 2, 900, 1 }, .here = true, .plays = -1, .liked = -1, .track_gain = -7.5f, .track_peak = 0.98f,
            .album_gain = -7, .album_peak = 1, .cover = SO_STR("in") };
}

// ---- SQLite ----
static sqlite3 *db;
static void sql(const char *s) { char *e = NULL; if (sqlite3_exec(db, s, NULL, NULL, &e)) { fprintf(stderr, "%s: %s\n", s, e); exit(1); } }
static sqlite3_stmt *prepare(const char *s) {
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(db, s, -1, &q, NULL)) { fprintf(stderr, "%s: %s\n", s, sqlite3_errmsg(db)); exit(1); } return q;
}
static u32 rows(sqlite3_stmt *q) { // reads every row, as a screen would
    u32 n = 0;
    while (sqlite3_step(q) == SQLITE_ROW) {
        n++;
        for (int c = 0; c < sqlite3_column_count(q); c++) if (sqlite3_column_type(q, c) == SQLITE_TEXT) sqlite3_column_text(q, c);
        else sqlite3_column_int64(q, c);
    }
    sqlite3_reset(q);
    return n;
}
static void fill_sqlite(so_library *l, const char *file, u32 count) {
    remove(file);
    if (sqlite3_open(file, &db)) exit(1);
    sql("pragma journal_mode=wal; pragma synchronous=normal; pragma cache_size=-65536; pragma mmap_size=1073741824;"
        "create table artists(id integer primary key, name text, sort text, albums int, tracks int);"
        "create table albums(id integer primary key, title text, sort text, artist int, artist_name text, year int, added int, tracks int, length int, cover "
            "int, liked int default 0, genre text);"
        "create table tracks(id integer primary key, path text, title text, sort text, album int, artist int, artist_name text, album_title text, disc int, "
            "number int, year int, added int, length int, plays int default 0, last int default 0, liked int default 0, size int, modified int);"
        "begin");
    sqlite3_stmt *t = prepare("insert into tracks(id,path,title,sort,album,artist,artist_name,album_title,disc,number,year,added,length,size,modified) "
        "values(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    for (u32 i = 0; i < count; i++) {
        made m;
        make(i, &m);
        sotto_id id = so_track_with_key(l, m.t.key);
        sotto_track x;
        so_library_tracks(l, &id, 1, &x);
        u8 sort[400];
        u32 n = so_text_sort_key(m.t.title, true, sort, sizeof sort);
        sqlite3_bind_int64(t, 1, id);
        sqlite3_bind_text(t, 2, m.key, -1, SQLITE_STATIC); sqlite3_bind_text(t, 3, m.title, -1, SQLITE_STATIC);
        sqlite3_bind_blob(t, 4, sort, (int)n, SQLITE_STATIC);
        sqlite3_bind_int64(t, 5, x.album); sqlite3_bind_int64(t, 6, x.artist); sqlite3_bind_text(t, 7, m.artist, -1, SQLITE_STATIC);
        sqlite3_bind_text(t, 8, m.album, -1, SQLITE_STATIC);
        sqlite3_bind_int64(t, 9, 0); sqlite3_bind_int64(t, 10, m.t.number); sqlite3_bind_int64(t, 11, m.t.year); sqlite3_bind_int64(t, 12, m.t.added);
        sqlite3_bind_int64(t, 13, m.t.length_ms);
        sqlite3_bind_int64(t, 14, (i64)m.t.size); sqlite3_bind_int64(t, 15, m.t.modified);
        sqlite3_step(t); sqlite3_reset(t);
    }
    sqlite3_finalize(t);
    sotto_list *a = so_library_list(l, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, ""),
        *r = so_library_list(l, SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, "");
    t = prepare("insert into albums(id,title,sort,artist,artist_name,year,added,tracks,length,cover,genre) values(?,?,?,?,?,?,?,?,?,?,?)");
    for (u32 i = 0; i < a->count; i++) {
        sotto_album x;
        so_library_albums(l, &a->ids[i], 1, &x);
        sqlite3_bind_int64(t, 1, x.id); sqlite3_bind_text(t, 2, x.title, -1, SQLITE_TRANSIENT); sqlite3_bind_int64(t, 3, i);
        sqlite3_bind_int64(t, 4, x.artist); sqlite3_bind_text(t, 5, x.artist_name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(t, 6, x.year); sqlite3_bind_int64(t, 7, (i64)x.added); sqlite3_bind_int64(t, 8, x.tracks); sqlite3_bind_int64(t, 9, (i64)x.length);
        sqlite3_bind_int64(t, 10, x.cover); sqlite3_bind_text(t, 11, x.genre, -1, SQLITE_TRANSIENT);
        sqlite3_step(t); sqlite3_reset(t);
    }
    sqlite3_finalize(t);
    t = prepare("insert into artists values(?,?,?,?,?)");
    for (u32 i = 0; i < r->count; i++) {
        sotto_artist x;
        so_library_artists(l, &r->ids[i], 1, &x);
        sqlite3_bind_int64(t, 1, x.id); sqlite3_bind_text(t, 2, x.name, -1, SQLITE_TRANSIENT); sqlite3_bind_int64(t, 3, i); sqlite3_bind_int64(t, 4, x.albums);
        sqlite3_bind_int64(t, 5, x.tracks);
        sqlite3_step(t); sqlite3_reset(t);
    }
    sqlite3_finalize(t);
    so_free(a); so_free(r);
    sql("commit; create index t_album on tracks(album, disc, number); create index t_artist on tracks(artist, year desc); create index t_sort on tracks(sort); "
        "create index t_added on tracks(added desc); create unique index t_path on tracks(path);"
        "create index t_plays on tracks(plays desc) where plays > 0; create index a_sort on albums(sort); create index a_added on albums(added desc); create "
            "index a_artist on albums(artist, year desc);"
        "create index a_year on albums(year, sort); create index r_sort on artists(sort); create index t_liked on tracks(liked) where liked; analyze; pragma "
            "wal_checkpoint(truncate)");
}

static void memory(const so_library *l, u32 count) { // where the memory goes, in bytes per track; mapped memory counts too
    double rows_ = 0, maps = 0, orders = 0, texts = 0;
    for (u32 t = 0; t < TABLES; t++) for (u32 i = 0; i < l->table[t].pieces; i++) rows_ += l->table[t].piece[i].size;
    for (u32 m = 0; m < MAPS; m++) for (u32 i = 0; i < SO_SHARDS; i++) maps += l->map[m].shard[i].size;
    for (u32 o = 0; o < ORDERS; o++) for (u32 i = 0; i < l->order[o].runs; i++) orders += l->order[o].run[i].ids.size;
    for (u32 i = 0; i < l->texts.chunks; i++) texts += l->texts.chunk[i].size ? l->texts.chunk[i].size : 65536;
    printf("  rows %.0f, maps %.0f, orders %.0f, texts %.0f\n", rows_ / count, maps / count, orders / count, texts / count);
}

// ---- Every call with every argument, in cycles of this thread outside the kernel: how long the lock is held ----
static int counter[2] = { -1, -1 }; // cycles, instructions
static void counters(void) {
#if defined(__linux__)
    for (u32 i = 0; i < 2; i++) {
        struct perf_event_attr a = { .type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = i ? PERF_COUNT_HW_INSTRUCTIONS : PERF_COUNT_HW_CPU_CYCLES,
            .exclude_kernel = 1, .exclude_hv = 1 };
        counter[i] = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
    }
#endif
    if (counter[1] < 0) { fprintf(stderr, "no counters here\n"); exit(1); }
}
static u64 count_of(u32 i) { u64 v = 0; return read(counter[i], &v, sizeof v) == sizeof v ? v : 0; }
#define OVER 2000000u
#ifndef FINDS
#define FINDS SO_LEN(finds)
#endif
static struct { char name[40], worst[100]; u64 cycles, instructions, all; u32 calls, over; } call[160];
static u32 calls_used;
static void record(const char *name, const char *with, u64 cycles, u64 instructions) {
    u32 i = 0;
    while (i < calls_used && strcmp(call[i].name, name)) i++;
    if (i == SO_LEN(call)) return;
    if (i == calls_used) snprintf(call[calls_used++].name, sizeof call->name, "%s", name);
    call[i].calls++;
    call[i].over += cycles > OVER;
    call[i].all += cycles;
    if (cycles <= call[i].cycles) return;
    call[i].cycles = cycles;
    call[i].instructions = instructions;
    snprintf(call[i].worst, sizeof call->worst, "%s", with);
}
// Runs something several times and records the least cost, which is the cost of the call itself. With 1 it is that
// single call.
#define COST(times, name, with, ...) do { \
    u64 least_ = UINT64_MAX, of_ = 0; \
    for (u32 n_ = 0; n_ < (times); n_++) { \
        u64 i_ = count_of(1), c_ = count_of(0); \
        { __VA_ARGS__; } \
        c_ = count_of(0) - c_; i_ = count_of(1) - i_; \
        if (c_ < least_) { least_ = c_; of_ = i_; } \
    } \
    record(name, with, least_, of_); \
} while (0)

static u32 largest(so_library *l, u32 kind) { // the album, artist and so on with the most tracks
    sotto_list *x = so_library_list(l, kind, SOTTO_EVERYTHING, 0, 0, 0, "");
    u32 best = 0, most = 0;
    for (u32 i = 0; i < x->count; i++) {
        u32 n = 0;
        sotto_album a; sotto_artist r; sotto_playlist p; sotto_tile t;
        if (kind == SOTTO_ALBUM) { so_library_albums(l, &x->ids[i], 1, &a); n = a.tracks; }
        else if (kind == SOTTO_ARTIST) { so_library_artists(l, &x->ids[i], 1, &r); n = r.tracks; }
        else if (kind == SOTTO_PLAYLIST) { so_library_playlists(l, &x->ids[i], 1, &p); n = p.tracks; }
        else { so_library_tiles(l, kind, &x->ids[i], 1, &t); n = t.albums; }
        if (n > most) { most = n; best = x->ids[i]; }
    }
    so_free(x);
    return best;
}
static void import_steps(so_library *l, so_import *m, const char *what) {
    char name[48];
    snprintf(name, sizeof name, "import step, %s", what);
    for (bool more = true; more;) COST(1, name, "", more = so_import_step(m, true));
    snprintf(name, sizeof name, "import end, %s", what);
    COST(1, name, "", so_import_end(m, true, NULL));
    so_library_group(l);
}
static void every_call(const char *folder, u32 count) {
    static const char *const kinds[] = { "", "track", "album", "artist", "playlist", "genre", "decade", "everything" }, *const sorts[] = { "own", "added",
        "name", "artist", "year",
        "count" }, *const finds[] = { "", "r", "ri", "river", "river glass", "zzzz", "elctric" };
    char with[100];
    so_library *l;
    so_store_report report;
    counters();
    if (so_library_open(folder, false, &l, &report)) exit(1);
    made *all = malloc(sizeof *all);
    // The work of a scan.
    for (u32 round = 0; round < 4; round++) {
        static const char *const rounds[] = { "first", "unchanged", "moved", "new tags" };
        so_import *m;
        COST(1, "import begin", rounds[round], m = so_import_begin(l, true));
        for (u32 i = 0; i < count; i++) {
            make(i, all);
            if (round >= 2) memcpy(all->key + 21, "Tunes", 5);
            if (round == 3) { all->t.year++; all->t.modified++; }
            if (round == 1) COST(1, "import keep", "", so_import_keep(m, all->t.key, all->t.size, all->t.modified));
            else COST(1, "import track", rounds[round], so_import_track(m, &all->t));
            if (i % 500 == 499) { COST(1, "group", "500 tracks", so_library_group(l)); so_library_write(l, false); }
        }
        import_steps(l, m, rounds[round]);
        so_library_write(l, false);
        if (!so_library_wants_save(l)) continue;
        so_library_save *w;
        COST(1, "save begin", rounds[round], w = so_library_save_begin(l));
        so_library_save_write(w);
        COST(1, "save end", rounds[round], so_library_save_end(l, w));
    }
    for (bool more = true; more;) COST(1, "work", "", more = so_library_work(l));
    COST(1, "a track after a save", "", so_library_like(l, SOTTO_TRACK, count / 2, true));
    for (u32 i = 0; i < count; i += 7) { u32 t = 1 + i; COST(1, "played", "", so_library_played(l, t, 1700000000 + i, true)); }

    // Large cases: a playlist of 10,000 tracks, and the largest album, artist, genre and decade.
    u32 id[8] = { 0, count / 2, largest(l, SOTTO_ALBUM), largest(l, SOTTO_ARTIST), so_library_new_playlist(l, "river"), largest(l, SOTTO_GENRE),
        largest(l, SOTTO_DECADE) };
    sotto_list *some = so_library_list(l, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_YEAR, 0, "");
    for (u32 i = 0; i < SO_MIN(some->count, 1000u); i++) COST(1, "add to a playlist", "an album, to 10,000",
        so_library_playlist_add(l, id[4], SOTTO_ALBUM, some->ids[i]));
    so_free(some);
    for (u32 what = 1; what < 7; what++) for (u32 of = 1; of < 8; of++) for (u32 sort = 0; sort < 6; sort++) for (u32 filter = 0; filter < 3; filter++)
        for (u32 f = 0; f < FINDS; f++) {
            char name[40];
            snprintf(name, sizeof name, "%ss of %s%s", kinds[what], kinds[of], f ? ", find" : "");
            snprintf(with, sizeof with, "by %s, filter %u, \"%s\"", sorts[sort], filter, finds[f]);
            COST(3, name, with, so_free(so_library_list(l, what, of, id[of], sort, filter, finds[f])));
        }
    for (u32 kind = 1; kind < 7; kind++) {
        static union { sotto_track t; sotto_album a; sotto_artist r; sotto_playlist p; sotto_tile s; } out[1000];
        sotto_list *x = so_library_list(l, kind, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, "");
        u32 n = SO_MIN(x->count, 30u);
        for (u32 at = 0; at + n <= x->count && at < 3000; at += n) {
            snprintf(with, sizeof with, "%u %ss", n, kinds[kind]);
            COST(1, "rows, first time", with, kind == 1 ? so_library_tracks(l, x->ids + at, n, &out->t)
                : kind == 2 ? so_library_albums(l, x->ids + at, n, &out->a)
                : kind == 3 ? so_library_artists(l, x->ids + at, n, &out->r) : kind == 4 ? so_library_playlists(l, x->ids + at, n, &out->p)
                : so_library_tiles(l, kind, x->ids + at, n, &out->s));
        }
        so_free(x);
    }
    for (u32 i = 0; i < SOTTO_HOME_SECTIONS; i++) for (u32 limit = 12; limit < 201; limit += 188) {
        snprintf(with, sizeof with, "section %u, %u", i, limit);
        COST(3, "home", with, so_free(so_library_home(l, i, limit, id[2])));
    }
    COST(1, "a play makes tiles new", "", so_library_played(l, 5, 1700000000, true); so_free(so_library_list(l, SOTTO_GENRE, 0, 0, 0, 0, "")));
    for (u32 i = 1; i < 900; i += 13) { COST(2, "similar albums", "", so_free(so_library_similar(l, SOTTO_ALBUM, i, 12))); COST(2, "similar artists", "",
        so_free(so_library_similar(l, SOTTO_ARTIST, i, 12))); }
    COST(3, "most played", "of all", so_free(so_library_most_played(l, 0, 50)));
    COST(3, "most played", "of the largest artist", so_free(so_library_most_played(l, id[3], 5)));
    for (u32 i = 1; i < SO_LEN(finds); i++) for (u32 limit = 30; limit <= 1000; limit += 970) {
        snprintf(with, sizeof with, "\"%s\", %u", finds[i], limit);
        COST(3, limit == 30 ? "search" : "search, 1000 of each", with, so_free(so_library_search(l, finds[i], limit)));
    }
    COST(3, "pins", "", so_free(so_library_pins(l)));
    COST(3, "recent", "", so_free(so_library_recent(l, 0)));
    COST(3, "recent searches", "", so_free(so_library_recent_searches(l)));

    // Changes, each followed by its undo.
    u32 n;
#define CHANGE(name, with, ...) do { COST(1, name, with, n = __VA_ARGS__); COST(1, "undo", name, so_library_undo(l, n)); } while (0)
    for (u32 i = 0; i < 9; i++) {
        for (u32 kind = 1; kind < 4; kind++) CHANGE("like", kinds[kind], so_library_like(l, kind, id[kind], true));
        CHANGE("add to a playlist", "the largest artist", so_library_playlist_add(l, id[4], SOTTO_ARTIST, id[3]));
        CHANGE("add to a playlist", "itself, 10,000", so_library_playlist_add(l, id[4], SOTTO_PLAYLIST, id[4]));
        CHANGE("remove from a playlist", "5,000 of 10,000", so_library_playlist_remove(l, id[4], 100, 5000));
        CHANGE("move in a playlist", "of 10,000", so_library_playlist_move(l, id[4], 9000, 10));
        CHANGE("rename a playlist", "", so_library_rename_playlist(l, id[4], "p"));
        CHANGE("delete a playlist", "of 10,000", so_library_delete_playlist(l, id[4]));
        CHANGE("pin", "", so_library_pin(l, SOTTO_ALBUM, id[2], true));
        COST(1, "played from", "", so_library_played_from(l, SOTTO_ALBUM, id[2], 1700000000 + i));
        COST(1, "remember a search", "", so_library_remember_search(l, SOTTO_ALBUM, id[2]));
        COST(1, "set gain, length, here, lyrics", "", so_library_set_gain(l, 9 + i, -5, 1); so_library_set_length(l, 9 + i, 1234 + i);
            so_library_set_here(l, 9 + i, false);
            so_library_set_lyrics(l, 9 + i, SO_STR("la la")));
        COST(1, "set a note", "", so_library_set_note(l, "a", i & 1 ? "b" : "c"));
    }
    so_library_save *w;
    COST(1, "save begin", "at the end", w = so_library_save_begin(l));
    // The first change of each block of rows copies the block, because the snapshot still reads it.
    for (u32 i = 0; i < count; i += count / 200) COST(1, "a like beside a save", "", so_library_like(l, SOTTO_TRACK, 1 + i, !(i & 1)));
    so_library_save_write(w);
    COST(1, "save end", "at the end", so_library_save_end(l, w));
    so_import *m = so_import_begin(l, true);
    so_import_folder(m, SO_STR("/storage/emulated/0/Tunes"));
    import_steps(l, m, "all gone");
    printf("%-34s %7s %6s %12s %12s %12s  %s\n", "", "calls", "over", "all cycles", "cycles", "instructions", "the longest one");
    for (u32 i = 0; i < calls_used; i++) printf("%-34s %7u %6u %12llu %12llu %12llu  %s\n", call[i].name, call[i].calls, call[i].over,
        (unsigned long long)call[i].all, (unsigned long long)call[i].cycles, (unsigned long long)call[i].instructions, call[i].worst);
    so_library_close(l);
    free(all);
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    u32 count = (argc > 2 ? (u32)atoi(argv[2]) : 10000) * 10;
    char folder[400], file[440], cmd[1000];
    snprintf(folder, sizeof folder, "%s/library", argv[1]);
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s'", folder, folder);
    if (system(cmd)) return 1;
    if (argc > 3 && !strcmp(argv[3], "calls")) { every_call(folder, count); return 0; }
    so_library *l;
    so_store_report report;
    size_t before = mallinfo2().uordblks + mallinfo2().hblkhd;
    if (so_library_open(folder, false, &l, &report)) return 1;
    made *all = malloc(1000 * sizeof *all);

    // Import everything.
    double t0 = now(), worst = 0, making = 0, t;
    so_import *m = so_import_begin(l, true);
    for (u32 i = 0; i < count; i++) {
        t = now();
        if (i % 1000 == 0) for (u32 k = 0; k < 1000 && i + k < count; k++) make(i + k, &all[k]);
        double t1 = now();
        making += t1 - t;
        so_import_track(m, &all[i % 1000].t);
        worst = SO_MAX(worst, now() - t1);
        if (i % 500 == 499) so_library_commit(l, false); // as the scanner does
    }
    for (bool more = true; more;) { t = now(); more = so_import_step(m, true); worst = SO_MAX(worst, now() - t); }
    t = now();
    so_import_end(m, true, NULL);
    worst = SO_MAX(worst, now() - t);
    double all_in = now() - t0 - making;
    so_library_commit(l, true);
    size_t bytes = mallinfo2().uordblks + mallinfo2().hblkhd - before;
    printf("%u tracks\n%-44s %10s %12s\n", count, "", "ours", "SQLite");
    line("first import, a track", all_in / count, -1);
    line("  worst call", worst, -1);
    printf("%-44s %10.1f\n", "memory after it, bytes a track, texts too", (double)bytes / count);
    memory(l, count);

    // Import the same files again: nothing changed. Then one in a hundred changed.
    t0 = now(); making = 0; worst = 0;
    m = so_import_begin(l, true);
    for (u32 i = 0; i < count; i++) {
        t = now();
        if (i % 1000 == 0) for (u32 k = 0; k < 1000 && i + k < count; k++) make(i + k, &all[k]);
        double t1 = now();
        making += t1 - t;
        so_import_keep(m, all[i % 1000].t.key, all[i % 1000].t.size, all[i % 1000].t.modified);
    }
    double kept = now() - t0 - making;
    t0 = now();
    for (bool more = true; more;) { t = now(); more = so_import_step(m, true); worst = SO_MAX(worst, now() - t); }
    so_import_end(m, true, NULL);
    line("scan without changes, a file", (kept + now() - t0) / count, -1);
    line("  worst step at the end", worst, -1);

    // Moved: the whole folder has another name.
    t0 = now(); making = 0; worst = 0;
    m = so_import_begin(l, true);
    for (u32 i = 0; i < count; i++) {
        made *x = &all[i % 1000];
        t = now();
        if (i % 1000 == 0) for (u32 k = 0; k < 1000 && i + k < count; k++) { make(i + k, &all[k]); memcpy(all[k].key + 21, "Tunes", 5); }
        double t1 = now();
        making += t1 - t;
        so_import_track(m, &x->t);
        worst = SO_MAX(worst, now() - t1);
    }
    for (bool more = true; more;) { t = now(); more = so_import_step(m, true); worst = SO_MAX(worst, now() - t); }
    sotto_scan_state moved = { 0 };
    so_import_end(m, true, &moved);
    line("everything moved, a track", (now() - t0 - making) / count, -1);
    line("  worst call", worst, -1);
    if (moved.added || moved.removed) printf("  %u were not known again\n", moved.added);
    for (u32 i = 0; i < count; i += 7) so_library_played(l, 1 + i, 1700000000 + i, true);
    so_library_commit(l, true);
    so_library_close(l);
    t0 = now();
    if (so_library_open(folder, false, &l, &report)) return 1;
    line("open after all that, ms", (now() - t0) / 1000, -1);
    printf("  %u records\n", (u32)report.records);
    so_library_save *first = so_library_save_begin(l);
    so_library_save_write(first);
    so_library_save_end(l, first);
    so_library_close(l);
    before = mallinfo2().uordblks + mallinfo2().hblkhd;

    for (u32 i = 0; i < 9; i++) {
        t0 = now();
        if (so_library_open(folder, false, &l, &report)) return 1;
        took[i] = now() - t0;
        if (i < 8) so_library_close(l);
    }
    qsort(took, 9, sizeof *took, by_time);
    line("open, ms", took[4] / 1000, -1);
    printf("%-44s %10.1f\n", "memory of its own after opening, bytes a track", (double)(mallinfo2().uordblks + mallinfo2().hblkhd - before) / count);
    worst = 0;
    t0 = now();
    for (bool more = true; more;) { t = now(); more = so_library_work(l); worst = SO_MAX(worst, now() - t); }
    line("search index after opening, ms", (now() - t0) / 1000, -1);
    line("  worst step", worst, -1);

    // SQLite, with the same rows.
    snprintf(file, sizeof file, "%s/bench.db", argv[1]);
    m = so_import_begin(l, true);
    for (u32 i = 0; i < count; i++) { made x; make(i, &x); so_import_track(m, &x.t); }
    so_import_end(m, true, NULL);
    fill_sqlite(l, file, count);

    sotto_list *x;
    sqlite3_stmt *q;
    static sotto_track row[1000];
    static sotto_album page[100];
    x = so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, "");
    u32 at = 0, n = x->count;
    q = prepare("select id,title,artist,artist_name,album,album_title,disc,number,year,length,plays,liked from tracks where id=?");
    line("a track row (of a page of 30)", TIMES(999, at = (at + 7919) % (n - 30); so_library_tracks(l, x->ids + at, 30, row)) / 30,
        TIMES(999, at = (at + 7919) % (n - 30); for (u32 k = 0; k < 30; k++) { sqlite3_bind_int64(q, 1, x->ids[at + k]); rows(q); }) / 30);
    so_free(x);
    q = prepare("select id from tracks order by sort");
    line("all tracks by name", TIMES(99, so_free(so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, ""))), TIMES(9, rows(q)));
    q = prepare("select t.id from tracks t join albums a on a.id=t.album order by a.sort, disc, number");
    line("all tracks by album artist", TIMES(99, so_free(so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_ARTIST, 0, ""))), TIMES(9, rows(q)));
    q = prepare("select id from albums order by sort");
    line("all albums by name", TIMES(999, so_free(so_library_list(l, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, ""))), TIMES(99, rows(q)));
    q = prepare("select id,title,artist_name,year,cover from albums order by added desc limit 30");
    line("30 albums last added, with rows",
        TIMES(999, x = so_library_list(l, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, 0, ""); so_library_albums(l, x->ids, 30, page); so_free(x)),
            TIMES(999, rows(q)));
    q = prepare("select id from albums where year between 1990 and 1999 order by sort");
    line("albums of the nineties by name", TIMES(999, so_free(so_library_list(l, SOTTO_ALBUM, SOTTO_DECADE, 1990, SOTTO_SORT_NAME, 0, ""))),
        TIMES(99, rows(q)));
    q = prepare("select id from albums where genre in ('Jazz') order by sort");
    line("albums of a genre by name", TIMES(999, so_free(so_library_list(l, SOTTO_ALBUM, SOTTO_GENRE, 1, SOTTO_SORT_NAME, 0, ""))), TIMES(99, rows(q)));
    x = so_library_list(l, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, 0, "");
    n = x->count;
    q = prepare("select id,title,artist_name,disc,number,length,liked from tracks where album=? order by disc, number");
    line("an album page: tracks with rows",
        TIMES(999, at = (at + 7919) % n; sotto_list *y = so_library_list(l, SOTTO_TRACK, SOTTO_ALBUM, x->ids[at], 0, 0, ""); so_library_tracks(l, y->ids,
            y->count, row); so_free(y)),
        TIMES(999, at = (at + 7919) % n; sqlite3_bind_int64(q, 1, x->ids[at]); rows(q)));
    so_free(x);
    x = so_library_list(l, SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_COUNT, 0, "");
    n = SO_MIN(x->count, 200u);
    sqlite3_stmt *q2 = prepare("select id,title,year,cover from albums where artist=? order by year desc"),
        *q3 = prepare("select id from tracks where artist=? order by plays desc limit 5");
    line("an artist page of the 200 with most albums",
        TIMES(999, at = (at + 7919) % n; sotto_list *y = so_library_list(l, SOTTO_ALBUM, SOTTO_ARTIST, x->ids[at], 0, 0, ""); so_library_albums(l, y->ids,
            SO_MIN(y->count, 100u), page); so_free(y);
        so_free(so_library_most_played(l, x->ids[at], 5))), TIMES(999, at = (at + 7919) % n; sqlite3_bind_int64(q2, 1, x->ids[at]); rows(q2);
        sqlite3_bind_int64(q3, 1, x->ids[at]); rows(q3)));
    so_free(x);
    for (u32 s = 0; s < SOTTO_HOME_SECTIONS; s++) {
        char what[48];
        t0 = now();
        so_free(so_library_home(l, s, 12, 0));
        snprintf(what, sizeof what, "section %u of Home, first time", s);
        line(what, now() - t0, -1);
        line("  then", TIMES(99, so_free(so_library_home(l, s, 12, 0))), -1);
    }
    t0 = now();
    so_free(so_library_list(l, SOTTO_GENRE, SOTTO_EVERYTHING, 0, 0, 0, ""));
    line("genre tiles, first time", now() - t0, -1);
    line("genre tiles, then", TIMES(99, so_free(so_library_list(l, SOTTO_GENRE, SOTTO_EVERYTHING, 0, 0, 0, ""))), -1);
    line("albums like this one", TIMES(299, so_free(so_library_similar(l, SOTTO_ALBUM, 1 + i * 13 % 9000, 12))), -1);
    line("artists like this one", TIMES(299, so_free(so_library_similar(l, SOTTO_ARTIST, 1 + i * 13 % 900, 12))), -1);
    static const char *const asked[] = { "r", "ri", "river", "river glass", "blue moon", "zurich", "golden ghost machine", "elctric" };
    line("search as one types, middle", TIMES(200, so_free(so_library_search(l, asked[i % 8], 30))), -1);
    line("  worst of these", took[199], -1);

    // Changes.
    q = prepare("update tracks set liked=1-liked where id=?");
    line("a like, written to the journal", TIMES(999, so_library_like(l, SOTTO_TRACK, 1 + i * 31 % count, true); so_library_commit(l, false)),
        TIMES(999, sqlite3_bind_int64(q, 1, 1 + i * 31 % count); rows(q)));
    line("  and taken back", TIMES(30, so_library_undo(l, so_library_like(l, SOTTO_TRACK, 2 + i * 31 % count, true))), -1);
    u32 p = so_library_new_playlist(l, "p");
    for (u32 i = 0; i < 1000; i++) so_library_playlist_add(l, p, SOTTO_ALBUM, 1 + i);
    line("a track moved in a playlist of 10000", TIMES(999, so_library_playlist_move(l, p, 5000, 100)), -1);
    t0 = now();
    so_library_save *w = so_library_save_begin(l);
    double begin = now() - t0;
    t = now();
    so_library_save_write(w);
    double write = now() - t;
    t = now();
    so_library_save_end(l, w);
    line("a snapshot: with the lock", begin + now() - t, -1);
    line("  without it, ms", write / 1000, -1);
    so_library_close(l);
    struct stat s;
    snprintf(cmd, sizeof cmd, "du -sk '%s'", folder);
    if (system(cmd)) return 1;
    if (!stat(file, &s)) printf("SQLite: %lld KB\n", (long long)s.st_size / 1024);
    return 0;
}
