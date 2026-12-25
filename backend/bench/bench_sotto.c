// The whole library as an app uses it. usage: bench_sotto WORK_FOLDER [ALBUMS [SIDE]]
// Makes ALBUMS * 12 small FLAC files in the folder (1667 albums: 20,000 files) with covers of SIDE pixels (800; 0:
// none), and keeps them for the next run. Pin it to one kind of processor core.
// Prints the first and the second scan, how long the lock of the library is held meanwhile, opening, the calls of each
// page, and pictures. Cycles are those of the calling thread outside the kernel; unlike the time, they hardly change
// with the clock rate and the load.
#include "../tests/world.h"
#include "../src/image.h"
#include "../src/sotto_in.h"
#include <linux/perf_event.h>
#include <math.h>
#include <sys/resource.h>
#include <sys/syscall.h>

static char base[500];
static const char *at(const char *name) { static char p[4][700]; static int i; i = (i + 1) & 3; snprintf(p[i], sizeof p[i], "%s/%s", base, name); return p[i]; }
static double cpu(void) {
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}
static double mb(void) {
    FILE *f = fopen("/proc/self/statm", "r");
    long a = 0, b = 0;
    if (f) {
        if (fscanf(f, "%ld %ld", &a, &b) != 2) b = 0;
        fclose(f);
    }
    return (double)b * 4096 / 1e6;
}
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

// Makes a JPEG with soft colours and some grain, about as large as the covers in real files.
static void jpeg_make(flac *f, u32 side, u32 a) {
    static u8 *pixels;
    if (!pixels) pixels = malloc((size_t)side * side * 4);
    u32 chance = a * 77 + 1, colour = colour_of(a);
    for (u32 y = 0; y < side; y++) for (u32 x = 0; x < side; x++) for (u32 c = 0; c < 4; c++) {
        chance = chance * 1664525 + 1013904223;
        double v = (colour >> (c * 8) & 255) + 50 * sin(x * 0.01 * (c + 1) + a) + 40 * cos(y * 0.013 + c) + (chance >> 28);
        pixels[((size_t)y * side + x) * 4 + c] = c == 3 ? 255 : (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    u8 *out;
    size_t size;
    if (so_image_jpeg(&(so_image){ .width = side, .height = side, .rgba = pixels }, 88, &out, &size)) abort();
    f->size = 0;
    flac_put(f, out, size);
    so_free(out);
}

// ---- Cycles ----
static int counter(void) { // of this thread; -1: not allowed
    u32 type = 0;
    FILE *f = fopen("/sys/bus/event_source/devices/cpu_core/type", "r"); // processors with two kinds of cores
    if (f) { if (fscanf(f, "%u", &type) != 1) type = 0; fclose(f); }
    struct perf_event_attr a = {
        .type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = (u64)type << 32 | PERF_COUNT_HW_CPU_CYCLES, .exclude_kernel = 1, .exclude_hv = 1
    };
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
static double cycles(void) {
    static int file = -2;
    u64 n = 0;
    if (file == -2) file = counter();
    return file >= 0 && read(file, &n, sizeof n) == sizeof n ? (double)n : 0;
}

// ---- How long the lock of the library is held (linked with --wrap) ----
static so_mutex *watched;
static double held_since, held_most, held_sum;
static u32 held_times, held_long; // long: over 1 ms
void __real_so_lock(so_mutex *m), __real_so_unlock(so_mutex *m);
bool __real_so_cond_wait(so_cond *c, so_mutex *m, i64 ms);
static void let_go(void) { double t = so_now() - held_since; held_most = SO_MAX(held_most, t); held_sum += t; held_times++; held_long += t > 1; }
void __wrap_so_lock(so_mutex *m) { __real_so_lock(m); if (m == watched) held_since = so_now(); }
void __wrap_so_unlock(so_mutex *m) { if (m == watched) let_go(); __real_so_unlock(m); }
bool __wrap_so_cond_wait(so_cond *c, so_mutex *m, i64 ms) {
    if (m == watched) let_go();
    bool r = __real_so_cond_wait(c, m, ms);
    if (m == watched) held_since = so_now();
    return r;
}

static sotto *open_at(front *f) {
    sotto *s;
    sotto_host host = { .user = f, .wake = front_wake };
    f->woken = false;
    i32 r = sotto_open(&(sotto_config){ .size = sizeof(sotto_config), .data_folder = at("data"), .host = &host, .silent = 1 }, &s);
    if (r) { fprintf(stderr, "%s\n", sotto_problem_text(r)); exit(1); }
    watched = &s->lock;
    return f->s = s;
}
// The page of albums, as a front end draws it: the list, and the visible rows.
static void draw(sotto *s) {
    sotto_album rows[40];
    sotto_list *l = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_get_albums(s, l->ids, SO_MIN(l->count, 40u), rows);
    sotto_free_list(l);
}
static void scan(front *f, const char *name) {
    static double waits[1000000];
    u32 n = 0;
    double a = so_now(), c = cpu(), drawn = 0;
    so_enter(f->s);
    held_most = held_sum = held_times = held_long = 0;
    so_leave(f->s);
    while (scanning(f->s)) {
        double t = so_now();
        draw(f->s);
        waits[n] = so_now() - t;
        drawn += waits[n];
        if (n + 1 < SO_LEN(waits)) n++;
        front_wait(f, so_now() + 4);
    }
    a = so_now() - a;
    c = cpu() - c - drawn;
    sotto_scan_state t;
    sotto_get_scan(f->s, &t);
    qsort(waits, n, sizeof *waits, by_size);
    printf("%-30s %8.0f ms, %.0f ms of processor time, %u added, %u changed. Drawn %u times meanwhile: half in %.2f ms, 99 of 100 in %.2f, the longest %.2f\n",
        name, a, c, t.added, t.changed, n, n ? waits[n / 2] : 0, n ? waits[n * 99 / 100] : 0, n ? waits[n - 1] : 0);
    so_enter(f->s);
    printf("%-30s %8.2f ms at most, %u of %u times over 1 ms, %.0f ms in all\n", "  the lock was held", held_most, held_long, held_times, held_sum);
    so_leave(f->s);
}
#define TIME(name, times, ...) do { double c_ = cycles(), a_ = so_now(); for (u32 i = 0; i < (times); i++) { __VA_ARGS__; } a_ = so_now() - a_; \
    printf("%-30s %8.4f ms %12.0f cycles\n", name, a_ / (times), (cycles() - c_) / (times)); } while (0)
static void show(sotto *s, sotto_list *l) { // the rows on one screen of a list of any kind
    sotto_row rows[40];
    u8 kinds[40];
    u32 n = SO_MIN(l->count, 40u);
    for (u32 i = 0; i < n; i++) kinds[i] = l->kinds ? l->kinds[i] : (u8)l->kind;
    sotto_get_rows(s, kinds, l->ids, n, rows);
    sotto_free_list(l);
}
static double cover(sotto *s, sotto_id id, u32 side) { // waits until the cover is there, asking all the time
    sotto_picture p;
    double a = so_now();
    while (!sotto_get_cover(s, id, side, &p)) sched_yield();
    sotto_free_picture(&p);
    return so_now() - a;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "bench_sotto WORK_FOLDER [ALBUMS [SIDE]]\n"); return 2; }
    snprintf(base, sizeof base, "%s", argv[1]);
    u32 albums = argc > 2 ? (u32)atoi(argv[2]) : 1667;
    u32 side = argc > 3 ? (u32)atoi(argv[3]) : 800;
    char last[60];
    snprintf(last, sizeof last, "music/Artist %u/Album %u", (albums - 1) / 3, albums - 1);
    picture_make = jpeg_make;
    if (access(at(last), F_OK)) for (u32 a = 0; a < albums; a++) album_make(at("music"), a, 12, 180, side);
    delete_tree(at("data"));
    front f;
    front_init(&f);
    double a = so_now(), before = mb();
    sotto *s = open_at(&f);
    printf("%-30s %8.2f ms\n", "opened, empty", so_now() - a);
    sotto_use_files(s);
    for (sotto_source o; sotto_get_source(s, &o), o.type != SOTTO_SOURCE_LOCAL;) front_wait(&f, so_now() + 100);
    sotto_add_folder(s, at("music"));
    scan(&f, "first scan");
    printf("%-30s %8.1f MB\n", "memory for it", mb() - before);
    sotto_scan(s, 0);
    scan(&f, "second scan, nothing new");
    sotto_close(s);
    a = so_now();
    s = open_at(&f);
    printf("%-30s %8.2f ms\n", "opened, with all of it", so_now() - a);
    TIME("page of albums, first", 1, draw(s));
    TIME("page of albums", 200, draw(s));
    sotto_list *l = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    TIME("page of an album", 1000, sotto_track rows[12];
        sotto_list *t = sotto_get_list(s, SOTTO_TRACK, SOTTO_ALBUM, l->ids[i * 7 % l->count], SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
        sotto_get_tracks(s, t->ids, SO_MIN(t->count, 12u), rows); sotto_free_list(t));
    TIME("all tracks, sorted by name", 10, show(s, sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "")));
    TIME("all tracks, a word typed", 10, show(s, sotto_get_list(s, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "song 7")));
    TIME("artists", 20, show(s, sotto_get_list(s, SOTTO_ARTIST, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "")));
    TIME("genres", 100, show(s, sotto_get_list(s, SOTTO_GENRE, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "")));
    TIME("page of an artist", 200, sotto_id who = 1 + i % (l->count / 3);
        show(s, sotto_get_list(s, SOTTO_ALBUM, SOTTO_ARTIST, who, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "")); show(s, sotto_most_played(s, who, 5));
        show(s, sotto_similar(s, SOTTO_ARTIST, who, 7)));
    TIME("search, first", 1, sotto_free_results(sotto_search(s, "song", 8)));
    static const char *const typed[] = { "a", "al", "alb", "albu", "album", "album 1", "album 12", "sonf 3 of 77" };
    TIME("search, each key", 400, sotto_free_results(sotto_search(s, typed[i % SO_LEN(typed)], 8)));
    TIME("home, all sections", 200, for (u32 k = 0; k < 4; k++) sotto_free_list(sotto_home(s, k, 7)));
    TIME("a like, and taken back", 200, sotto_undo(s, sotto_like(s, SOTTO_TRACK, 1 + i, 1)));
    sotto_id mine = sotto_new_playlist(s, "all");
    TIME("everything into a playlist", 1, sotto_playlist_add(s, mine, SOTTO_EVERYTHING, 0));
    TIME("page of that playlist", 20, show(s, sotto_get_list(s, SOTTO_TRACK, SOTTO_PLAYLIST, mine, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "")));
    TIME("play everything, mixed", 20, sotto_play(s, SOTTO_EVERYTHING, 0, SOTTO_ANY, 1));
    TIME("the queue", 100, sotto_free_queue(sotto_get_queue(s)));
    TIME("the state of the player", 100000, sotto_player p; sotto_get_player(s, &p));
    sotto_set_playing(s, 0);
    if (!side) { sotto_free_list(l); sotto_close(s); return 0; }
    double t[3][50];
    sotto_id id[50];
    for (u32 i = 0; i < 50; i++) { sotto_album r; sotto_get_albums(s, &l->ids[i * 31 % l->count], 1, &r); id[i] = r.cover; }
    for (u32 i = 0; i < 50; i++) t[0][i] = cover(s, id[i], 320);
    for (u32 i = 0; i < 50; i++) t[2][i] = cover(s, id[i], 320);
    sotto_free_list(l);
    sotto_close(s);
    s = open_at(&f);
    for (u32 i = 0; i < 50; i++) t[1][i] = cover(s, id[i], 320);
    static const char *const from[] = { "cover of 320 px, from the file", "from the cache", "from memory" };
    for (u32 k = 0; k < 3; k++) { qsort(t[k], 50, sizeof *t[k], by_size); printf("%-30s %8.3f ms in the middle, %.3f at most\n", from[k], t[k][25], t[k][49]); }
    static sotto_look look;
    TIME("look of a cover, first", 20, while (!sotto_get_look(s, id[i], 0, &look)) sched_yield());
    TIME("look of a cover, again", 1000, sotto_get_look(s, id[i % 20], 0, &look));
    TIME("closed and opened", 20, sotto_close(s); s = open_at(&f));
    sotto_close(s);
    return 0;
}
