// The whole library through sotto.h. The input is a list of calls, in manual mode, with a silent output. The files are
// in memory; they are added, changed and deleted, and reading them fails. The server is tests/fake_server.h, slow and
// failing. Memory runs out, and the app is closed and opened again. The clock is simulated, so an hour takes no time.
// After every call the state must be consistent. In the end, when nothing fails any more, everything must come to rest
// and be the same after a restart.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdarg.h>
#include "../tests/world.h"
#include "../tests/fake_server.h"

enum { ALBUMS = 4, EACH = 3, FILES = ALBUMS * EACH };
static int delete_one(const char *path, const struct stat *t, int what, struct FTW *w) { (void)t; (void)what; (void)w; return remove(path); }
static double clock_ms = 1e6;
double __wrap_so_now(void) { return clock_ms += 0.02; } // every look at the clock takes a moment, so that work with a time limit ends
i64 __wrap_so_date(void) { return 1800000000 + (i64)(clock_ms / 1000); }

// Blocks of memory in use: finds leaks without the slow check of the leak sanitizer.
static i64 blocks;
void *__real_malloc(size_t), *__real_calloc(size_t, size_t), *__real_realloc(void *, size_t), __real_free(void *);
void *__wrap_malloc(size_t n) { void *p = __real_malloc(n); __atomic_add_fetch(&blocks, p != NULL, __ATOMIC_RELAXED); return p; }
void *__wrap_calloc(size_t n, size_t size) { void *p = __real_calloc(n, size); __atomic_add_fetch(&blocks, p != NULL, __ATOMIC_RELAXED); return p; }
void *__wrap_realloc(void *old, size_t n) { void *p = __real_realloc(old, n); __atomic_add_fetch(&blocks, !old && p, __ATOMIC_RELAXED); return p; }
char *__real_realpath(const char *path, char *out);
// the C library allocates the result itself when out is NULL
char *__wrap_realpath(const char *path, char *out) { char *p = __real_realpath(path, out); __atomic_add_fetch(&blocks, p && !out, __ATOMIC_RELAXED); return p; }
void __wrap_free(void *p) { __atomic_sub_fetch(&blocks, p != NULL, __ATOMIC_RELAXED); __real_free(p); }

double __real_so_now(void);
static double spent[60];    // real ms spent in each kind of call, printed with PROFILE=1

// The disk: after some more calls it is full for a while. The first write that fails has written a part.
static bool refused; // a write failed
static u32 disk_good, disk_bad;
static bool full(void) {
    if (!disk_bad) return false;
    if (disk_good) { disk_good--; return false; }
    disk_bad--;
    refused = true;
    errno = ENOSPC;
    return true;
}
ssize_t __real_write(int, const void *, size_t), __real_pwrite(int, const void *, size_t, off_t);
int __real_fsync(int), __real_fdatasync(int), __real_ftruncate(int, off_t), __real_rename(const char *, const char *);
// After this many more calls that change a file, the files are copied as a process killed at that moment would leave
// them.
static u32 kill_in;
static void changed(void);
// Returns r, the result of the call that was made.
static ssize_t made_it(ssize_t r) { if (kill_in && !--kill_in) changed(); return r; }
ssize_t __wrap_write(int file, const void *p, size_t n) {
    return file > 2 && full() ? n > 1 && disk_bad & 1 ? __real_write(file, p, n / 2) : -1 : made_it(__real_write(file, p, n));
}
ssize_t __wrap_pwrite(int file, const void *p, size_t n, off_t at) {
    return full() ? n > 1 && disk_bad & 1 ? __real_pwrite(file, p, n / 2, at) : -1 : made_it(__real_pwrite(file, p, n, at));
}
int __real_mkdir(const char *, mode_t);
int __wrap_mkdir(const char *path, mode_t mode) { return full() ? -1 : __real_mkdir(path, mode); }
int __wrap_fsync(int file) { return full() ? -1 : __real_fsync(file); }
int __wrap_fdatasync(int file) { return full() ? -1 : __real_fdatasync(file); }
int __wrap_ftruncate(int file, off_t size) { return full() ? -1 : (int)made_it(__real_ftruncate(file, size)); }
int __wrap_rename(const char *from, const char *to) { return full() ? -1 : (int)made_it(__real_rename(from, to)); }

static flac content[FILES][2], cover;
static struct { bool there; u8 version; i64 since; } files[FILES];
static bool cover_there;
static u32 late;            // a file that did not exist before, /m/A0/101.flac and so on. 0: none yet
static u32 failing;         // this many of the next calls for files fail
static char base[200];
static front f;
static fake k;
static sotto *s;
static bool dry;            // memory may have run out, so an answer may be missing
static bool waits;          // reading may wait for a server: http_now
// A sign-out was requested. It is on the disk at once, and visible a few seconds later, when the changes have been
// sent.
static bool leaving;
// The library may have been damaged. Until its scan has ended, the queue keeps tracks that are not known yet.
static bool mending;
// Memory ran out while a library was being read. That library accepts no changes until it is opened again.
static bool poor;

#define MUST(ok, ...)                                                                                                                                          \
    do {                                                                                                                                                       \
        if (!(ok)) {                                                                                                                                           \
            fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok);                                                                                            \
            fprintf(stderr, " " __VA_ARGS__);                                                                                                                  \
            fputc('\n', stderr);                                                                                                                               \
            abort();                                                                                                                                           \
        }                                                                                                                                                      \
    } while (0)

// ---- Files ----
static bool fail(void) { if (!failing) return false; failing--; return true; }
static i32 list(void *user, const char *folder, sotto_file_add add, void *to) {
    char path[60];
    u32 a;
    (void)user;
    if (fail()) return SOTTO_NOT_FOUND;
    if (!strcmp(folder, "/m")) { for (a = 0; a < ALBUMS; a++) { snprintf(path, sizeof path, "/m/A%u", a); add(to, path, 1, 0, 0); } return SOTTO_OK; }
    if (sscanf(folder, "/m/A%u", &a) != 1 || a >= ALBUMS) return SOTTO_NOT_FOUND;
    for (u32 i = a * EACH; i < (a + 1) * EACH; i++) if (files[i].there) {
        snprintf(path, sizeof path, "/m/A%u/%02u.flac", a, i % EACH + 1);
        add(to, path, 0, content[i][files[i].version].size, files[i].since);
        if (fail()) return SOTTO_NOT_FOUND;
    }
    if (!a && late) { snprintf(path, sizeof path, "/m/A0/%u.flac", 100 + late); add(to, path, 0, content[0][1].size, 1700000000 + late); }
    if (a == 1 && cover_there) add(to, "/m/A1/cover.png", 0, cover.size, 1700000000);
    return SOTTO_OK;
}
static void *open_file(void *user, const char *path, uint64_t *size) {
    u32 a, n;
    (void)user;
    if (fail()) return NULL;
    const flac *c = !strcmp(path, "/m/A1/cover.png") && cover_there ? &cover : NULL;
    if (!c && sscanf(path, "/m/A%u/%u.flac", &a, &n) == 2 && a < ALBUMS && n - 1 < EACH && files[a * EACH + n - 1].there)
        c = &content[a * EACH + n - 1][files[a * EACH + n - 1].version];
    if (!c && late && sscanf(path, "/m/A0/%u.flac", &n) == 1 && n == 100 + late) c = &content[0][1];
    if (c) *size = c->size;
    return (void *)(size_t)c;
}
static int64_t read_file(void *user, void *file, uint64_t offset, void *buffer, size_t size) {
    const flac *c = file;
    (void)user;
    if (fail()) return -1;
    size_t n = offset < c->size ? SO_MIN(size, (size_t)(c->size - offset)) : 0;
    memcpy(buffer, c->at + offset, n);
    return (int64_t)n;
}
static void close_file(void *user, void *file) { (void)user; (void)file; }
static const sotto_files memory_files = { list, open_file, read_file, close_file };

// ---- The app ----
static u64 state_of(void);
static bool same(u64 before) {
    sotto_source o;
    sotto_get_source(s, &o);
    return poor || state_of() == before || (leaving && o.type == SOTTO_NOTHING);
}
static void woken(void *user) { front *w = user; MUST(!w->woken, "woken twice"); w->woken = true; }
static void open_it(void) {
    sotto_host host = { .user = &f,
        .wake = woken,
        .files = &memory_files,
        .http = fake_http,
        .http_cancel = fake_cancel,
        .http_now = waits ? fake_now : NULL,
        .secret_get = fake_secret,
        .secret_set = fake_keep_secret };
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = base, .host = &host, .silent = 1, .manual = 1 };
    f.woken = false;
    i32 r = sotto_open(&c, &s);
    if (r && dry) { MUST(!s); so_fail_alloc(0); r = sotto_open(&c, &s); }
    MUST(!r && s, "%s", sotto_problem_text(r));
    fake_opened(&k, s);
}
static void close_it(void) { mending |= refused || disk_bad; k.s = NULL; sotto_close(s); s = NULL; while (k.count) free(k.asks[--k.count].with); }
static u32 sources; // how often another source was reported
static void read_events(void) {
    sotto_event e;
    f.woken = false;
    while (sotto_next_event(s, &e)) {
        MUST(e.type > 0 && e.type <= SOTTO_EVENT_COVERS && e.problem <= 0, "%d %d", e.type, e.problem);
        sources += e.type == SOTTO_EVENT_SOURCE;
    }
}
static i32 pump(i32 budget) { i32 wait = sotto_pump(s, budget); MUST(wait >= -1); if (k.s) fake_step(&k); return wait; }

static void look_around(void) {
    sotto_event e;
    if (!f.woken) MUST(!sotto_next_event(s, &e), "an event came and nobody was woken: %d", e.type);
    sotto_player p;
    sotto_get_player(s, &p);
    MUST(p.position >= 0 && (!p.length || p.position <= p.length + 0.5) && p.volume >= 0 && p.volume <= 1 && p.repeat <= SOTTO_REPEAT_ONE, "%f of %u",
        p.position, p.length);
    MUST(!p.playing || p.track, "nothing is playing");
    sotto_queue *q = sotto_get_queue(s);
    if (q) {
        MUST(q->current <= q->count && (q->current == q->count) == !p.track, "%u of %u, track %u", q->current, q->count, p.track);
        MUST(q->current == q->count || (q->tracks[q->current] == p.track && q->entries[q->current] == p.entry), "%u %u", q->tracks[q->current], p.track);
        for (u32 i = 0; i < q->count; i++) {
            sotto_track t;
            MUST(q->entries[i] && (mending || ((i32)(sotto_get_tracks(s, &q->tracks[i], 1, &t)) == 1 && *t.title)), "track %u in the queue is not known",
                q->tracks[i]);
            for (u32 j = 0; j < i && i < 40; j++) MUST(q->entries[i] != q->entries[j]);
        }
    } else MUST(dry);
    sotto_free_queue(q);
    sotto_scan_state scan;
    sotto_get_scan(s, &scan);
    MUST(scan.done <= scan.total || !scan.total, "%u of %u", scan.done, scan.total);
    sotto_source o;
    sotto_get_source(s, &o);
    MUST(o.name && o.address && o.user && o.type <= SOTTO_SOURCE_NAVIDROME);
    // Every row must belong to the source in use, and what it refers to must exist.
    sotto_list *all = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    MUST(all || dry);
    for (u32 i = 0; all && i < all->count; i++) {
        sotto_track t;
        sotto_album a;
        MUST(sotto_get_tracks(s, &all->ids[i], 1, &t) == 1 && !t.gone && t.id == all->ids[i]);
        MUST(mending || (k.garbled && o.type == SOTTO_SOURCE_NAVIDROME) ||
                !strncmp(t.title, o.type == SOTTO_SOURCE_NAVIDROME ? "Far" : "Song", o.type == SOTTO_SOURCE_NAVIDROME ? 3 : 4),
            "%s, source %u", t.title, o.type);
        MUST(!t.album || (sotto_get_albums(s, &t.album, 1, &a) == 1 && a.tracks && !strcmp(a.title, t.album_title)), "%s is on %u", t.title, t.album);
    }
    sotto_free_list(all);
}

static sotto_id some_id(u8 b) { return b % 40; }
static u32 some_kind(u8 b) {
    static const u32 kinds[] = { SOTTO_TRACK, SOTTO_ALBUM, SOTTO_ARTIST, SOTTO_PLAYLIST, SOTTO_EVERYTHING, SOTTO_GENRE, SOTTO_DECADE, SOTTO_NOTHING };
    return kinds[b % SO_LEN(kinds)];
}
static bool is_liked(sotto_id id, bool *known) { sotto_track t; *known = sotto_get_tracks(s, &id, 1, &t) == 1; return *known && t.liked; }
static void undo(u32 n) { if (n) { i32 r = sotto_undo(s, n); (void)r; MUST(sotto_undo(s, n) == SOTTO_NOT_FOUND, "undone twice"); } }

static char spare[220];
static int copy_one(const char *path, const struct stat *t, int what, struct FTW *w) { // copies from base to spare
    (void)w;
    char to[500], some[16384];
    snprintf(to, sizeof to, "%s%s", spare, path + strlen(base));
    if (what == FTW_D) return mkdir(to, 0700);
    int in = open(path, O_RDONLY), out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    MUST(in >= 0 && out >= 0);
    for (ssize_t n; (n = read(in, some, sizeof some)) > 0;) MUST(__real_write(out, some, (size_t)n) == n);
    close(in); close(out);
    (void)t;
    return 0;
}
static void changed(void) { nftw(base, copy_one, 8, FTW_PHYS); }
// The next start finds the files that are in spare, if it exists.
static void from_copy(void) {
    bool there = !access(spare, F_OK);
    char secret[sizeof k.secret];
    memcpy(secret, k.secret, sizeof secret);
    // A killed process does not do what this call still does, so the files and the secret from before are restored.
    close_it();
    memcpy(k.secret, secret, sizeof secret);
    nftw(base, delete_one, 8, FTW_DEPTH | FTW_PHYS);
    MUST(!there || !__real_rename(spare, base));
    open_it();
}
static u64 account_of(const sotto_source *o) { return so_hash(o->user, strlen(o->user), so_hash(o->address, strlen(o->address), o->type)); }
// The process is killed: only what is in the files now remains.
static void crash(bool saved) {
    u64 before = 0, whose = 0;
    sotto_source o;
    mending |= refused; // some of it was not written, and is read again
    refused = false;
    disk_bad = 0;
    if (saved) { sotto_rest(s); before = state_of(); sotto_get_source(s, &o); whose = account_of(&o); }
    if (!access(base, F_OK)) nftw(base, copy_one, 8, FTW_PHYS); // it does not exist when the disk was full until now
    from_copy();
    // It may be another one: the user had just signed in there, and the change of source was still to come.
    sotto_get_source(s, &o);
    MUST(!saved || dry || whose != account_of(&o) || same(before), "saved, and not there after a crash");
    leaving = false;
}
// The app is killed at any change of a file, while a new track and a queue with it are saved. The queue must be one of
// the two that existed, and not one without its tracks.
static u64 queue_sum(u32 *count) { // in any order, because the order of a shuffled queue may still change
    u64 sum = 0;
    sotto_queue *q = sotto_get_queue(s);
    MUST(q);
    for (u32 i = 0; i < q->count; i++) sum += so_hash(&q->tracks[i], 4, 1);
    *count = q->count;
    sotto_free_queue(q);
    return sum;
}
static void calm(void);
static bool play_some(u32 most) {
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    bool ok = l && l->count && !sotto_play_tracks(s, l->ids, SO_MIN(l->count, most), 0, 0, SOTTO_NOTHING, 0);
    sotto_free_list(l);
    return ok;
}
static void killed_while_saving(u8 b) {
    u32 first, count;
    sotto_source o, o2;
    calm();
    if (poor || mending || refused || k.garbled || !play_some(2)) return;
    calm();
    sotto_rest(s);
    u64 seen[2] = { queue_sum(&first) }; // on the disk
    sotto_get_source(s, &o);
    kill_in = 1 + b % 8; // there are 3 or a few more
    late++;
    sotto_scan(s, 0);
    u32 all = count_of(s, SOTTO_TRACK);
    for (u32 i = 0; i < 40 && count_of(s, SOTTO_TRACK) == all; i++) { clock_ms += 1; pump(50); } // both are saved together
    bool ok = play_some(~0u);
    seen[1] = queue_sum(&count);
    if (b & 8) for (u32 i = 0; i < 40; i++) { clock_ms += 10; pump(50); }
    sotto_rest(s);
    sotto_get_source(s, &o2);
    if (getenv("SHOW")) fprintf(stderr, "queue of %u, then %u, killed at %u, %u left\n", first, count, 1 + b % 8, kill_in);
    if (kill_in) { kill_in = 0; changed(); }
    from_copy();
    u64 now = queue_sum(&count);
    MUST(!ok || o.type != o2.type || !first || now == seen[0] || now == seen[1], "%u tracks in the queue, %u before", count, first);
    leaving = false;
}
// One file of the data folder is damaged between two starts. The library must open, and folders and notes must be
// there, because they are stored in two files.
static char found_files[40][300];
static u32 found_count;
static int find_one(const char *path, const struct stat *t, int what, struct FTW *w) {
    (void)t; (void)w;
    if (what == FTW_F && !strstr(path, "/cache/") && found_count < SO_LEN(found_files)) snprintf(found_files[found_count++], sizeof found_files[0], "%s", path);
    return 0;
}
static int by_name(const void *a, const void *b) { return strcmp(a, b); }
static void settle(void);
static u32 all_plays;
// A server sent broken answers at some time. It may have both the old playlist and the one that was created again after
// an undo, which the next full sync shows.
static bool spoilt;
// Likes and playlists as one number, in any order and without their ids, because those are assigned anew. Plays are
// counted separately: a track that was paused at its very end counts when the next start goes on to the next track, so
// there can be one play more, but never one less.
static u64 made(void) {
    u64 sum = 0;
    all_plays = 0;
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_track t;
        if (!sotto_get_tracks(s, &l->ids[i], 1, &t) || (!t.liked && !t.plays)) continue;
        if (getenv("SHOW")) fprintf(stderr, "made: %s, liked %d, plays %u\n", t.title, t.liked, t.plays);
        all_plays += t.plays;
        if (t.liked) sum += so_hash(t.title, strlen(t.title), 1);
    }
    sotto_free_list(l);
    l = spoilt ? NULL : sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && i < l->count; i++) {
        sotto_playlist p;
        if (!sotto_get_playlists(s, &l->ids[i], 1, &p)) continue;
        if (getenv("SHOW")) fprintf(stderr, "made: \"%s\" with %u tracks\n", p.title, p.tracks);
        sum += so_hash(p.title, strlen(p.title), 1000 + p.tracks);
    }
    sotto_free_list(l);
    return sum;
}
static void calm(void) { // until nothing plays, nothing fails, and the library is what is in the folders
    failing = k.failing = k.slow = k.spoils = disk_bad = 0;
    so_fail_alloc(0);
    sotto_set_playing(s, 0);
    settle();
    sotto_scan(s, 0);
    settle();
    if (getenv("SHOW")) {
        sotto_source o;
        sotto_get_source(s, &o);
        fprintf(stderr, "calm: source %u of %s, %u tracks, connected %d\n", o.type, o.user, count_of(s, SOTTO_TRACK), o.connected);
    }
}
static void show_player(void) {
    sotto_player o;
    sotto_get_player(s, &o);
    if (getenv("SHOW"))
        fprintf(stderr, "player: entry %u, track %u, playing %d, at %.0f of %.0f ms\n", o.entry, o.track, o.playing, (double)o.position, (double)o.length);
}
static void damage(u8 a, u8 b) {
    char notes[3][8];
    calm();
    show_player();
    // This server accepts new playlists but never lists them, so they disappear with the next sync. That must not be
    // the sync below.
    if (k.lists_made) { sotto_scan(s, 1); settle(); }
    u64 before = made();
    u32 plays = all_plays;
    bool sure = !poor && !k.garbled;
    mending = true;
    disk_bad = 0;
    so_fail_alloc(0);
    sotto_rest(s);
    for (u32 i = 0; i < 3; i++) snprintf(notes[i], sizeof notes[i], "%s", sotto_get_note(s, (const char *[]){ "a", "b", "c" }[i]));
    u32 folders = sotto_folder_count(s);
    close_it();
    found_count = 0;
    nftw(base, find_one, 8, FTW_PHYS);
    qsort(found_files, found_count, sizeof found_files[0], by_name);
    if (found_count) {
        static u8 all[1 << 22];
        const char *path = found_files[(b & 15) % found_count], *other = found_files[(b >> 4) % found_count];
        u32 way = a >> 1 & 7;
        // an older file of the same store; files of different stores are kept apart
        if (strncmp(path, other, (size_t)(strrchr(path, '/') + 1 - path))) other = path;
        int in = open(way == 7 ? other : path, O_RDONLY);
        ssize_t n = in < 0 ? 0 : read(in, all, sizeof all);
        if (in >= 0) close(in);
        u64 chance = so_hash(&b, 1, a);
        size_t at = n > 0 ? chance % (u64)n : 0;
        if (way == 0) n = 0;
        else if (way == 2) n = (ssize_t)at;
        else if (way == 3) memset(all + at, 0, SO_MIN((size_t)n - at, (size_t)4096));
        else if (way == 4) for (ssize_t i = 0; i < n; i++) all[i] = (u8)(chance = chance * 6364136223846793005u + 1442695040888963407u, chance >> 32);
        else if (n > 0 && (way == 5 || way == 6)) all[at] ^= (u8)(1u << (chance >> 40 & 7));
        if (getenv("SHOW")) fprintf(stderr, "damage: %s, way %u, at %zu of %zd\n", path, way, at, n);
        if (way == 1) unlink(path);
        else { int out = open(path, O_WRONLY | O_TRUNC); MUST(out >= 0 && __real_write(out, all, (size_t)n) == n); close(out); }
    }
    open_it();
    show_player();
    MUST(sotto_folder_count(s) == folders, "%u folders, and there were %u", sotto_folder_count(s), folders);
    for (u32 i = 0; i < 3; i++)
        MUST(!strcmp(notes[i], sotto_get_note(s, (const char *[]){ "a", "b", "c" }[i])), "note %u is \"%s\" after \"%s\"", i,
            sotto_get_note(s, (const char *[]){ "a", "b", "c" }[i]), notes[i]);
    calm();
    show_player();
    MUST(!sure || (made() == before && all_plays >= plays && all_plays <= plays + 1), "likes, plays or playlists are not the same after damage");
}
// So many tracks that they are mixed in the background. The part of the order that was shown must stay, and in the end
// each entry must be there once.
static void mixed(u8 a, u8 b) {
    static sotto_id ids[513 + 255];
    read_events();
    u32 n = 513 + a, times[60] = { 0 }, before = sources;
    sotto_list *l = sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    for (u32 i = 0; l && l->count && i < n; i++) ids[i] = l->ids[i % l->count];
    i32 problem = l && l->count ? sotto_play_tracks(s, ids, n, b % 32, 1, SOTTO_NOTHING, 0) : SOTTO_NOT_FOUND;
    sotto_free_list(l);
    sotto_queue *q = problem ? NULL : sotto_get_queue(s), *now = NULL;
    if (!q) return;
    MUST(q->count <= n);
    switch (b >> 5) {
    case 1: sotto_rest(s); break;
    case 2: undo(sotto_queue_clear(s)); break;
    case 3: sotto_next(s); break;
    case 4: sotto_scan(s, 0); pump(1); break;
    case 5: undo(sotto_play_next(s, SOTTO_TRACK, ids[0])); break;
    case 6: if (q->current + 1 < q->count) undo(sotto_queue_remove(s, q->entries[q->current + 1])); break;
    case 7: if (q->current + 2 < q->count) undo(sotto_queue_move(s, q->entries[q->current + 2], q->entries[q->current + 1])); break;
    }
    for (u32 i = 0; i < 2000; i++) {
        sotto_free_queue(now);
        now = sotto_get_queue(s);
        if (!now || now->count >= n) break;
        clock_ms += 1;
        pump(1);
    }
    MUST(now || dry);
    if (getenv("SHOW")) fprintf(stderr, "mixed: %u asked, %u at first, %u now\n", n, q->count, now ? now->count : 0);
    read_events();
    static sotto_track known[SO_LEN(ids)];
    // not when files are missing, or when another source is in use now
    if (now && !dry && sources == before && sotto_get_tracks(s, ids, n, known) == n) {
        MUST(now->count == n, "%u of %u entries", now->count, n);
        for (u32 i = 0; i < q->count; i++) MUST(q->entries[i] == now->entries[i] && q->tracks[i] == now->tracks[i], "place %u of %u was changed", i, q->count);
        for (u32 i = 0; i < n; i++) if (ids[i] < 60) times[ids[i]]++;
        for (u32 i = 0; i < n; i++) if (now->tracks[i] < 60) times[now->tracks[i]]--;
        for (u32 i = 0; i < 60; i++) MUST(!times[i], "track %u is there %d times less", i, (int)times[i]);
    }
    sotto_free_queue(q);
    sotto_free_queue(now);
}
// Changes of playlists and pins, some of them undone again.
static void change_list(u8 a, u8 b) {
    sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, ""), *t = NULL;
    sotto_id p = l && l->count ? l->ids[a % l->count] : 0;
    u32 n = 0, i = b & 7, to = b >> 3 & 7;
    if (p) t = sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, p, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    if (t && i < t->count) n = a & 64 ? sotto_playlist_remove(s, p, i, 1 + to) : sotto_playlist_move(s, p, i, to);
    else if (p) n = sotto_rename_playlist(s, p, b & 1 ? "another name" : "");
    if (a & 128) undo(n);
    sotto_free_list(t);
    sotto_free_list(l);
}
static void look_at_rows(u8 a) {
    u8 kinds[8];
    sotto_id ids[8];
    sotto_row rows[8];
    for (u32 i = 0; i < 8; i++) { kinds[i] = (u8)some_kind((u8)(a + i)); ids[i] = some_id((u8)(a * 7 + i * 3)); }
    u32 n = sotto_get_rows(s, kinds, ids, 8, rows), found = 0;
    for (u32 i = 0; i < 8; i++) {
        found += rows[i].kind != SOTTO_NOTHING;
        MUST(rows[i].title && rows[i].subtitle && (!rows[i].kind || (rows[i].kind == kinds[i] && rows[i].id == ids[i])));
        sotto_track t;
        sotto_tile e;
        sotto_artist r;
        if (kinds[i] == SOTTO_TRACK) MUST(sotto_get_tracks(s, &ids[i], 1, &t) == (rows[i].kind != 0) && (!rows[i].kind || !strcmp(t.title, rows[i].title)));
        if (kinds[i] == SOTTO_ARTIST) MUST(sotto_get_artists(s, &ids[i], 1, &r) == (rows[i].kind != 0) && (!rows[i].kind || r.albums == rows[i].count));
        if (kinds[i] == SOTTO_GENRE) MUST(sotto_get_tiles(s, SOTTO_GENRE, &ids[i], 1, &e) == (rows[i].kind != 0));
    }
    MUST(n == found);
}
static void look_at_player(u8 a, u8 b) {
    float db[SOTTO_EQ_BANDS];
    sotto_output o;
    sotto_path p;
    for (u32 i = 0; i < SOTTO_EQ_BANDS; i++) db[i] = a & 1 ? (float)((b + i * 7) % 25) - 12 : 0;
    sotto_set_equaliser(s, db);
    sotto_get_equaliser(s, db);
    for (u32 i = 0; i < SOTTO_EQ_BANDS; i++) MUST(db[i] >= -12 && db[i] <= 12, "band %u: %f", i, db[i]);
    for (u32 i = 0; i < sotto_output_count(s); i++) {
        MUST(!sotto_get_output(s, i, &o) && o.id && o.name);
        if (a & 2 && i == b % 4u) sotto_use_output(s, o.id);
    }
    if (a & 4) sotto_use_output(s, a & 8 ? "" : "none such");
    // DoP is refused in manual mode.
    MUST(sotto_set_dsd(s, a & 8 ? "" : "none such", b & 3) != SOTTO_OK || !(b & 3));
    MUST(sotto_get_dsd(s, a & 16 ? NULL : "none such") == SOTTO_DSD_CONVERT);
    sotto_get_path(s, &p);
    MUST(!p.exact == ((p.steps & ~(u32)SOTTO_PATH_DOP) != 0));
}

static u32 number_of(u8 what) { return what < 200 ? what % 40u : 40 + (what - 200u) % 14; }
static void call(u8 what, u8 a, u8 b) {
    switch (number_of(what)) {
    case 0: case 1: case 2: clock_ms += a; pump(b % 5); break;
    case 3: clock_ms += a * 20.0; pump(b % 20); break;
    case 4: read_events(); break;
    case 5: sotto_use_files(s); break;
    case 6: if (sotto_use_server(s, SOTTO_SOURCE_NAVIDROME)) sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, "http://far.invalid", "me", "the password"); break;
    case 7: if (a & 1) { sotto_sign_out(s, SOTTO_SOURCE_NAVIDROME); leaving = true; } else sotto_cancel_sign_in(s); break;
    case 8: if (a & 3) sotto_add_folder(s, "/m"); else sotto_remove_folder(s, "/m"); break;
    case 9: sotto_scan(s, a & 1); break;
    case 10: {
        u32 i = a % FILES;
        files[i].there = b & 1;
        if (b & 2) {
            files[i].version ^= 1;
            files[i].since = 1700000000 + b;
        }
        if (b & 4) files[i].since = so_date();
        break;
    }
    case 11: cover_there = a & 1; break;
    case 12: failing = a % 16; break;
    case 13: k.failing = a % 101; k.slow = b * 20u; break;
    case 14: sotto_play(s, some_kind(a), some_id(b), b >> 5, a >> 7); break;
    case 15: {
        sotto_id ids[5] = { some_id(a), some_id(b), 3, some_id(a ^ b), 5 };
        sotto_play_tracks(s, ids, a % 6, b % 7, b >> 7, some_kind(a >> 3), some_id(b));
        break;
    }
    case 16: undo(a & 1 ? sotto_play_next(s, some_kind(b), some_id(a >> 1)) : 0); sotto_play_last(s, some_kind(b), some_id(a >> 1)); break;
    case 17: sotto_set_playing(s, a & 1); break;
    case 18: if (a & 1) sotto_next(s); else sotto_previous(s); break;
    case 19: sotto_seek(s, (u32)a * 20 * (b ? 1 : 100000)); break;
    case 20: { // a like is visible at once, and undoing it restores the state before
        sotto_id id = some_id(a);
        bool known, before = is_liked(id, &known);
        u32 n = sotto_like(s, SOTTO_TRACK, id, b & 1);
        // Memory ran out a moment ago and the library is not open again yet: the change comes after that.
        if (known && !poor && !dry && !n && is_liked(id, &known) != (b & 1)) {
            settle();
            before = is_liked(id, &known);
            n = sotto_like(s, SOTTO_TRACK, id, b & 1);
        }
        if (known && !poor && !dry) {
            MUST(is_liked(id, &known) == (b & 1));
            if (n && b & 2) {
                MUST(!sotto_undo(s, n));
                MUST(is_liked(id, &known) == before);
            }
        }
        break;
    }
    case 21: undo(sotto_like(s, some_kind(a), some_id(b), a >> 7)); break;
    case 22: { sotto_id p = sotto_new_playlist(s, a & 1 ? "one" : ""); if (p) sotto_playlist_add(s, p, some_kind(a >> 1), some_id(b)); break; }
    case 23: {
        sotto_list *l = sotto_get_list(s, SOTTO_PLAYLIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
        if (l && l->count) {
            u32 n = sotto_delete_playlist(s, l->ids[a % l->count]);
            if (b & 1) undo(n);
        }
        sotto_free_list(l);
        break;
    }
    case 24: {
        sotto_queue *q = sotto_get_queue(s);
        if (q && q->count) {
            u32 e = q->entries[a % q->count];
            u32 n = b & 1 ? sotto_queue_remove(s, e) : b & 2 ? sotto_queue_move(s, e, b & 4 ? 0 : q->entries[b % q->count]) : 0;
            if (b & 8) undo(n);
            if (b & 16) sotto_queue_go(s, e);
        }
        sotto_free_queue(q);
        break;
    }
    case 25: sotto_undo(s, a); break;
    case 26: sotto_set_repeat(s, a); sotto_set_shuffle(s, b & 1); break;
    case 27: sotto_set_volume(s, (float)a / 200); sotto_set_muted(s, b & 1); break;
    case 28: {
        sotto_sound d;
        sotto_get_sound(s, &d);
        d.crossfade = a * 50u;
        d.same_volume = b & 1;
        d.quality = b & 2 ? 128 : 0;
        sotto_set_sound(s, &d);
        break;
    }
    case 29: {
        sotto_picture p;
        i32 r = sotto_get_cover(s, some_id(a), b * 3u, &p);
        MUST((r == 1) == (p.held != NULL) && (r != 1 || (p.width && p.width <= SO_MAX(b * 3u, 1u))));
        sotto_free_picture(&p);
        break;
    }
    case 30: {
        static sotto_look look;
        sotto_get_look(s, some_id(a), b & 1, &look);
        const char *path;
        MUST((sotto_cover_file(s, some_id(b), 64, &path) == SOTTO_READY) == (path && *path == '/'));
        break;
    }
    case 31: { sotto_lyrics w; i32 r = sotto_get_lyrics(s, some_id(a), &w); MUST(r != 1 || (w.count && w.lines)); break; }
    case 32: {
        char text[3] = { (char)(a % 95 + 32), (char)(b % 95 + 32), 0 };
        sotto_free_results(sotto_search(s, a & 1 ? text : "song fr", b % 20));
        sotto_track of;
        u32 id = some_id(b), marks[6];
        if (sotto_get_tracks(s, &id, 1, &of) != 1) break;
        u32 n = sotto_highlight(of.title, a & 1 ? text : "song", marks, 3), end = 0;
        MUST(n <= 3);
        for (u32 k = 0; k < n; k++) { MUST(marks[2 * k] >= end && marks[2 * k + 1], "pair %u", k); end = marks[2 * k] + marks[2 * k + 1]; }
        MUST(end <= strlen(of.title));
        break;
    }
    case 33: {
        sotto_list *l = sotto_get_list(s, some_kind(a), some_kind(a >> 3), some_id(b), a >> 6, b >> 6, b & 1 ? "so" : "");
        for (u32 i = 0; l && i < l->count; i++) MUST(l->ids[i]);
        sotto_free_list(l);
        break;
    }
    case 34:
        sotto_free_list(sotto_home(s, a % 6, b));
        sotto_free_list(sotto_recent(s, b));
        undo(sotto_pin(s, some_kind(a), some_id(b), b >> 7));
        sotto_free_list(sotto_pins(s));
        break;
    case 35: {
        char key[2] = { (char)('a' + a % 3), 0 }, value[2] = { (char)('a' + b % 26), 0 };
        sotto_set_note(s, key, value);
        const char *now = sotto_get_note(s, key);
        MUST(poor || dry || !strcmp(now, value));
        break;
    }
    case 36:
        undo(sotto_download(s, some_kind(a), some_id(b), b >> 7));
        {
            sotto_download_state d;
            sotto_get_download(s, SOTTO_EVERYTHING, 0, &d);
            MUST(d.done <= d.tracks);
        }
        break;
    case 37: sotto_rest(s); break;
    case 38: close_it(); open_it(); break;
    case 40: sotto_set_metered(s, a & 1); sotto_measure(s, a >> 1 & 1); break;
    case 41: look_at_player(a, b); break;
    case 42: look_at_rows(a); break;
    case 43: change_list(a, b); break;
    case 44: { u32 n = sotto_move_pin(s, a % 10, b % 10); if (b & 128) undo(n); break; }
    case 45: {
        u8 order[4], shown[4];
        for (u32 i = 0; i < 4; i++) { order[i] = (u8)((i + a) % (4 + (b & 1))); shown[i] = b >> i & 1; }
        sotto_set_home_order(s, order, shown);
        sotto_get_home_order(s, order, shown);
        for (u32 i = 0, seen = 0; i < 4; i++) { MUST(order[i] < 4 && !(seen & 1u << order[i]) && shown[i] < 2); seen |= 1u << order[i]; }
        break;
    }
    case 46:
        sotto_remember_search(s, some_kind(a), some_id(b));
        if (b & 64) undo(sotto_forget_search(s, b & 128 ? SOTTO_NOTHING : some_kind(a), some_id(b)));
        sotto_free_list(sotto_recent_searches(s));
        break;
    case 47: if (b & 128) { mixed(a, (u8)(b << 1)); break; } else { u32 n = sotto_queue_clear(s); if (a & 1) undo(n); break; }
    case 48: sotto_free_list(sotto_most_played(s, some_id(a), b % 20)); sotto_free_list(sotto_similar(s, some_kind(a), some_id(b), b >> 4)); break;
    case 49: {
        sotto_source o;
        sotto_sign_in_state g;
        i32 r = sotto_get_known(s, a % 6, &o);
        MUST((r == 0 || r == 1) && o.name && o.address && o.user);
        sotto_get_sign_in(s, &g);
        MUST(g.code && g.link && sotto_folder(s, b) && sotto_track_path(s, some_id(b)) && *sotto_problem_text((int8_t)a) && sotto_codec_name(b));
        break;
    }
    case 50: spoilt = true; k.spoil = 1 + a % (BAD_WAYS - 1); k.spoils = 1 + (b & 31); break;
    case 51: disk_good = a & 63; disk_bad = 1 + (b & 63); break;
    case 52: if (a & 128) damage(a, b); else if ((a & 0x60) == 0x60) killed_while_saving(b); else crash(a & 1); break;
    case 53:
        sotto_sign_in(s, SOTTO_SOURCE_NAVIDROME, a & 1 ? "far.invalid/music/" : "http://far.invalid", b & 1 ? "me" : "somebody else", "the password");
        break;
    default: so_fail_alloc(1 + a + (b & 7) * 256u); dry = true; // for the next call
    }
}

// When nothing fails any more, the library must come to rest: no call is due, nothing is being read, and no request is
// open.
static void settle(void) {
    for (u32 i = 0; i < 6000; i++) {
        i32 wait = pump(50);
        if (getenv("SHOW")) {
            sotto_scan_state t;
            sotto_get_scan(s, &t);
            fprintf(stderr, "rest: wait %d, asks %u, scan %d %u of %u, problem %d\n", wait, k.count, t.running, t.done, t.total, t.problem);
        }
        read_events();
        if (wait < 0 && !k.count && !f.woken) { sotto_scan_state t; sotto_get_scan(s, &t); mending = mending && t.problem; return; }
        clock_ms += k.count ? 5 : wait < 0 ? 1 : SO_MIN(SO_MAX(wait, 1), 600000);
    }
    sotto_scan_state t;
    sotto_get_scan(s, &t);
    MUST(false, "it never rests: scanning %d, %u asks, it wants to be called in %d ms", t.running, k.count, sotto_pump(s, 50));
}
static u64 mix(u64 h, u64 v) { return so_hash(&v, sizeof v, h); }
static u64 state_of(void) { // likes, playlists, notes and the queue as one number
    u64 h = 1;
    for (sotto_id i = 1; i < 60; i++) {
        sotto_track t;
        sotto_playlist p;
        if (getenv("SHOW") && sotto_get_tracks(s, &i, 1, &t) == 1 && (t.liked || t.gone || t.plays))
            fprintf(stderr, "state: track %u %s, liked %d, gone %d, plays %u\n", i, t.title, t.liked, t.gone, t.plays);
        if (getenv("SHOW") && sotto_get_playlists(s, &i, 1, &p) == 1) fprintf(stderr, "state: playlist %u \"%s\", %u tracks\n", i, p.title, p.tracks);
        if (sotto_get_tracks(s, &i, 1, &t) == 1) h = so_hash(t.title, strlen(t.title), mix(h, i * 4 + (t.liked != 0) * 2 + (t.gone != 0)) + t.plays);
        if (sotto_get_playlists(s, &i, 1, &p) == 1) h = so_hash(p.title, strlen(p.title), mix(h, i * 1000 + p.tracks));
    }
    for (char key[2] = "a"; *key < 'd'; ++*key) { const char *v = sotto_get_note(s, key); h = so_hash(v, strlen(v), h); }
    sotto_queue *q = sotto_get_queue(s);
    MUST(q);
    if (getenv("SHOW")) {
        sotto_source o;
        sotto_get_source(s, &o);
        fprintf(stderr, "state: source %u, queue of %u at %u:", o.type, q->count, q->current);
        for (u32 i = 0; i < q->count; i++) {
            sotto_track t;
            fprintf(stderr, " %u%s", q->tracks[i], sotto_get_tracks(s, &q->tracks[i], 1, &t) ? t.gone ? " gone" : "" : " unknown");
        }
        fprintf(stderr, "\n");
    }
    h = mix(so_hash(q->tracks, q->count * 4, h), q->current);
    sotto_free_queue(q);
    return h;
}

int LLVMFuzzerInitialize(int *argc, char ***argv) {
    (void)argc; (void)argv;
    snprintf(base, sizeof base, "%s/fuzz_sotto_%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    snprintf(spare, sizeof spare, "%s_copy", base);
    flac picture = { 0 };
    for (u32 i = 0; i < FILES; i++) for (u32 v = 0; v < 2; v++) {
        char title[40], artist[40], album[40], number[40];
        snprintf(title, sizeof title, "TITLE=Song %u%s", i, v ? " again" : ""); snprintf(artist, sizeof artist, "ARTIST=Artist %u", i / EACH / 2);
        snprintf(album, sizeof album, "ALBUM=Album %u", i / EACH); snprintf(number, sizeof number, "TRACKNUMBER=%u", i % EACH + 1);
        png_make(&picture, 40, colour_of(i / EACH));
        content[i][v].rate = i ? 48000 : 0; // one that has to be converted, which costs the most here
        flac_make(&content[i][v], (const char *[]){ title, artist, album, number, "LYRICS=[00:01.00]one\n[00:02.00]two", NULL },
            i / EACH == 1 ? NULL : picture.at, i / EACH == 1 ? 0 : picture.size, !i || i == 5 ? 2 : 0);
    }
    free(picture.at);
    png_make(&cover, 50, colour_of(1));
    return 0;
}

static void run(const u8 *data, size_t size) {
    nftw(base, delete_one, 8, FTW_DEPTH | FTW_PHYS);
    clock_ms = 1e6;
    failing = disk_bad = 0;
    waits = size && *data & 4;
    dry = poor = leaving = mending = refused = spoilt = false;
    late = 0;
    cover_there = true;
    for (u32 i = 0; i < FILES; i++) { files[i].there = true; files[i].version = 0; files[i].since = 1700000000 + i; }
    front_init(&f);
    fake_start(&k, &f, false);
    disk_good = 0;
    if (size && *data & 8) disk_bad = 1 + (*data & 0xf0) * 4; // full from the first start on
    open_it();
    if (size && *data & 1) { sotto_use_files(s); sotto_add_folder(s, "/m"); if (*data & 2) for (u32 i = 0; i < 30; i++) { clock_ms += 5; pump(50); } }
    for (size_t i = 1; i + 2 < size && i < 3 * 200; i += 3) {
        bool was = dry;
        u32 n = number_of(data[i]);
        poor |= dry && (n < 10 || n == 38 || n == 52);
        if (getenv("SHOW")) fprintf(stderr, "%zu: call %u, %u %u, at %.0f\n", i, n, data[i + 1], data[i + 2], clock_ms);
        double t0 = __real_so_now();
        call(data[i], data[i + 1], data[i + 2]);
        spent[n] += __real_so_now() - t0;
        if (was) { so_fail_alloc(0); dry = false; }
        if (!dry) look_around();
    }
    double t1 = __real_so_now();
    so_fail_alloc(0);
    dry = false;
    failing = k.failing = k.slow = k.spoils = disk_bad = 0;
    sotto_set_playing(s, 0);
    settle();
    look_around();
    sotto_source o;
    sotto_get_source(s, &o);
    if (o.type == SOTTO_SOURCE_LOCAL && sotto_folder_count(s)) { // the library must be what is in the folders
        sotto_scan(s, 0);
        settle();
        u32 there = late != 0, found = count_of(s, SOTTO_TRACK);
        for (u32 i = 0; i < FILES; i++) there += files[i].there;
        sotto_scan_state c;
        sotto_get_scan(s, &c);
        if (getenv("SHOW"))
            fprintf(
                stderr, "scan: %u of %u, +%u ~%u -%u, unreadable %u, problem %d\n", c.done, c.total, c.added, c.changed, c.removed, c.unreadable, c.problem);
        MUST(poor || found == there || !there, "%u files, %u tracks", there, found);
    }
    double t2 = __real_so_now();
    spent[57] += t2 - t1;
    u64 before = state_of();
    close_it();
    open_it();
    MUST(same(before), "not the same after a restart");
    close_it();
    fake_free(&k);
    so_cond_free(&f.more);
    so_mutex_free(&f.lock);
    spent[58] += __real_so_now() - t2;
    spent[59] += 1;
    if (getenv("PROFILE")) { for (u32 i = 0; i < 60; i++) fprintf(stderr, "%u:%.0f ", i, spent[i]); fputc('\n', stderr); }
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    i64 before = blocks;
    run(data, size);
    if (blocks == before) return 0;
    before = blocks; // the test itself keeps some memory the first time
    run(data, size);
    MUST(blocks == before, "%lld blocks of memory are lost", (long long)(blocks - before));
    return 0;
}
