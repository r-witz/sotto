// The store compared with SQLite (WAL) and LMDB, doing the same work in the same folder, by turns: open and read
// 100,000 tracks, 1,000 likes with and without sync, and write everything anew. Prints medians. usage: bench_store
// FOLDER [ROUNDS]
// Link with -lsqlite3 -llmdb.
#include "../src/store.h"
#include <lmdb.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

#define TRACKS 100000u
#define LIKES 1000
#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); exit(1); } } while (0)
typedef struct track { u32 title, artist, album, path, cover, length, year, number, rate, bits, kbps, plays; u64 size, modified, added; float gain[4]; } track;
static track tracks[TRACKS];
static char *text;
static u32 text_size;
static char folder[512];
static const char *in(const char *name) {
    static char p[4][600];
    static int i;
    i = (i + 1) & 3;
    snprintf(p[i], sizeof p[i], "%s/%s", folder, name);
    return p[i];
}

static u32 put_text(const char *format, u32 a, u32 b) {
    u32 at = text_size;
    text_size += (u32)sprintf(text + at, format, a, b) + 1;
    return at;
}
static void make(void) {
    text = malloc(TRACKS * 200u);
    for (u32 i = 0; i < TRACKS; i++) {
        u32 h = (u32)so_hash(&i, 4, 1);
        tracks[i] = (track){
            .title = put_text("A title of a song, number %u of %x", i, h),
            .artist = put_text("Artist %u and friends %.0u", i / 120, 0),
            .album = put_text("The album called %u %.0u", i / 12, 0),
            .path = put_text("/home/someone/Music/Artist %u/The album/%u title.flac", i / 120, i),
            .length = 180000 + h % 100000, .year = 1960 + h % 65, .number = i % 12, .rate = 44100, .bits = 16, .kbps = 900,
            .size = h, .modified = h, .added = i };
    }
}

static u64 sum; // keeps the compiler from removing work
static u64 look(const track *t, const char *strings, u32 count) { // reads every track, including its title
    u64 s = 0;
    for (u32 i = 0; i < count; i++) s += t[i].length + t[i].album + (u8)strings[t[i].title];
    return s;
}

// ---- The three stores ----
static void count_record(void *user, u32 type, const void *bytes, u32 size) { (void)bytes; *(u64 *)user += type + size; }
static double store_open(void) {
    double t = so_now();
    so_store *s;
    size_t size;
    MUST(!so_store_open(in("store"), &s, NULL));
    const track *all = so_store_section(s, 1, &size);
    MUST(all && size == sizeof tracks);
    sum += look(all, so_store_section(s, 2, &size), TRACKS);
    so_store_replay(s, count_record, &sum);
    t = so_now() - t;
    so_store_close(s);
    return t;
}
static double store_open_only(void) {
    double t = so_now();
    so_store *s;
    MUST(!so_store_open(in("store"), &s, NULL));
    t = so_now() - t;
    so_store_close(s);
    return t;
}
static double store_write(void) {
    double t = so_now();
    so_store *s;
    so_snapshot *n;
    MUST(!so_store_open(in("store"), &s, NULL) && !so_store_begin(s, &n));
    so_store_cut(n);
    MUST(!so_store_put(n, 1, tracks, sizeof tracks) && !so_store_put(n, 2, text, text_size) && !so_store_finish(n, true));
    so_store_close(s);
    return so_now() - t;
}
static double store_likes(bool sync) {
    so_store *s;
    MUST(!so_store_open(in("store"), &s, NULL));
    double t = so_now();
    for (u32 i = 0; i < LIKES; i++) { u32 like[3] = { i * 97, 1, i }; MUST(!so_store_add(s, 1, like, sizeof like) && !so_store_commit(s, sync)); }
    t = so_now() - t;
    so_store_close(s);
    return t;
}
static double store_likes_synced(void) { return store_likes(true); }
static double store_likes_later(void) { return store_likes(false); }

static sqlite3 *sql_open(bool full) {
    sqlite3 *db;
    MUST(!sqlite3_open(in("sqlite"), &db) && !sqlite3_exec(db, "pragma journal_mode=wal; pragma mmap_size=1000000000", NULL, NULL, NULL));
    MUST(!sqlite3_exec(db, full ? "pragma synchronous=full" : "pragma synchronous=normal", NULL, NULL, NULL));
    return db;
}
static double sql_read(void) {
    double t = so_now();
    sqlite3 *db = sql_open(true);
    sqlite3_stmt *q;
    MUST(!sqlite3_prepare_v2(db, "select id,title,artist,album,path,length,year,number,rate,bits,kbps,plays,size,modified,added from track", -1, &q, NULL));
    u32 count = 0;
    for (; sqlite3_step(q) == SQLITE_ROW; count++) sum += (u64)sqlite3_column_int(q, 5) + sqlite3_column_text(q, 1)[0];
    MUST(count == TRACKS);
    t = so_now() - t;
    sqlite3_finalize(q);
    sqlite3_close(db);
    return t;
}
static double sql_write(void) {
    double t = so_now();
    sqlite3 *db = sql_open(true);
    MUST(!sqlite3_exec(db, "begin; drop table if exists track; "
        "create table track(id integer primary key, title, artist, album, path, length, year, number, rate, bits, kbps, plays, size, modified, added);"
        "create table if not exists liked(id integer primary key, at integer)", NULL, NULL, NULL));
    sqlite3_stmt *q;
    MUST(!sqlite3_prepare_v2(db, "insert into track values(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", -1, &q, NULL));
    for (u32 i = 0; i < TRACKS; i++) {
        const track *k = &tracks[i];
        const u32 words[4] = { k->title, k->artist, k->album, k->path };
        const i64 numbers[10] = { k->length, k->year, k->number, k->rate, k->bits, k->kbps, k->plays, (i64)k->size, (i64)k->modified, (i64)k->added };
        sqlite3_bind_int(q, 1, (int)i);
        for (int c = 0; c < 4; c++) sqlite3_bind_text(q, 2 + c, text + words[c], -1, SQLITE_STATIC);
        for (int c = 0; c < 10; c++) sqlite3_bind_int64(q, 6 + c, numbers[c]);
        MUST(sqlite3_step(q) == SQLITE_DONE);
        sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    MUST(!sqlite3_exec(db, "commit", NULL, NULL, NULL));
    sqlite3_close(db);
    return so_now() - t;
}
static double sql_likes(bool full) {
    sqlite3 *db = sql_open(full);
    sqlite3_stmt *q;
    MUST(!sqlite3_prepare_v2(db, "insert or replace into liked values(?,?)", -1, &q, NULL));
    double t = so_now();
    for (int i = 0; i < LIKES; i++) { sqlite3_bind_int(q, 1, i * 97); sqlite3_bind_int(q, 2, i); MUST(sqlite3_step(q) == SQLITE_DONE); sqlite3_reset(q); }
    t = so_now() - t;
    sqlite3_finalize(q);
    sqlite3_close(db);
    return t;
}
static double sql_likes_synced(void) { return sql_likes(true); }
static double sql_likes_later(void) { return sql_likes(false); }

static MDB_env *mdb_open_env(unsigned flags) {
    MDB_env *e;
    mkdir(in("lmdb"), 0700);
    MUST(!mdb_env_create(&e) && !mdb_env_set_mapsize(e, 1u << 28) && !mdb_env_set_maxdbs(e, 2) && !mdb_env_open(e, in("lmdb"), flags, 0600));
    return e;
}
static double mdb_all(bool write) { // one value for each track: its numbers, then its texts
    double t = so_now();
    MDB_env *e = mdb_open_env(0);
    MDB_txn *x;
    MDB_dbi d;
    MUST(!mdb_txn_begin(e, NULL, write ? 0 : MDB_RDONLY, &x) && !mdb_dbi_open(x, "track", MDB_INTEGERKEY | (write ? MDB_CREATE : 0), &d));
    if (write) {
        MUST(!mdb_drop(x, d, 0));
        for (u32 i = 0; i < TRACKS; i++) {
            u32 end = i + 1 < TRACKS ? tracks[i + 1].title : text_size;
            MDB_val k = { sizeof i, &i }, v = { sizeof(track) + end - tracks[i].title, NULL };
            MUST(!mdb_put(x, d, &k, &v, MDB_RESERVE | MDB_APPEND));
            memcpy(v.mv_data, &tracks[i], sizeof(track));
            memcpy((char *)v.mv_data + sizeof(track), text + tracks[i].title, end - tracks[i].title);
        }
        MUST(!mdb_txn_commit(x));
    } else {
        MDB_cursor *c;
        MDB_val k, v;
        u32 count = 0;
        MUST(!mdb_cursor_open(x, d, &c));
        while (!mdb_cursor_get(c, &k, &v, MDB_NEXT)) { const track *one = v.mv_data; sum += one->length + ((u8 *)(one + 1))[0]; count++; }
        MUST(count == TRACKS);
        t = so_now() - t;
        mdb_cursor_close(c);
        mdb_txn_abort(x);
        mdb_env_close(e);
        return t;
    }
    mdb_env_close(e);
    return so_now() - t;
}
static double mdb_read(void) { return mdb_all(false); }
static double mdb_write(void) { return mdb_all(true); }
static double mdb_likes(unsigned flags) {
    MDB_env *e = mdb_open_env(flags);
    double t = so_now();
    for (u32 i = 0; i < LIKES; i++) {
        MDB_txn *x;
        MDB_dbi d;
        u32 id = i * 97;
        MDB_val k = { 4, &id }, v = { 4, &i };
        MUST(!mdb_txn_begin(e, NULL, 0, &x) && !mdb_dbi_open(x, "liked", MDB_INTEGERKEY | MDB_CREATE, &d) && !mdb_put(x, d, &k, &v, 0) && !mdb_txn_commit(x));
    }
    t = so_now() - t;
    mdb_env_close(e);
    return t;
}
static double mdb_likes_synced(void) { return mdb_likes(0); }
static double mdb_likes_later(void) { return mdb_likes(MDB_NOSYNC); }

static int rising(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
int main(int argc, char **argv) {
    MUST(argc > 1);
    int rounds = argc > 2 ? atoi(argv[2]) : 11;
    snprintf(folder, sizeof folder, "%s", argv[1]);
    mkdir(folder, 0700);
    make();
    struct { const char *name; double (*run)(void); } jobs[] = {
        { "write everything new   store ", store_write }, { "                       SQLite", sql_write }, { "                       LMDB  ", mdb_write },
        { "open                   store ", store_open_only }, { "open, look at all      store ", store_open },
        { "                       SQLite", sql_read }, { "                       LMDB  ", mdb_read },
        { "1000 likes, synced     store ", store_likes_synced }, { "                       SQLite", sql_likes_synced },
        { "                       LMDB  ", mdb_likes_synced },
        { "1000 likes, not synced store ", store_likes_later }, { "                       SQLite", sql_likes_later },
        { "                       LMDB  ", mdb_likes_later } };
    static double times[16][100];
    for (int r = 0; r < SO_MIN(rounds, 100); r++) for (u32 j = 0; j < SO_LEN(jobs); j++) times[j][r] = jobs[j].run();
    printf("%u tracks, %.1f MB\n", TRACKS, (double)(sizeof tracks + text_size) / 1e6);
    for (u32 j = 0; j < SO_LEN(jobs); j++) {
        qsort(times[j], (size_t)rounds, sizeof(double), rising);
        printf("%s %9.3f ms   (%.3f to %.3f)\n", jobs[j].name, times[j][rounds / 2], times[j][0], times[j][rounds - 1]);
    }
    return sum == 0;
}
