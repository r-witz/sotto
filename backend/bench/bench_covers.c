// Covers while an app scrolls, for the choice of sotto_config.picture_memory.
// usage: bench_covers DATA SIDE COLUMNS ROWS KEEP HOW LIMIT
//   DATA    a data folder with a library; its picture cache is used and filled
//   SIDE    of a cover in physical pixels; COLUMNS and ROWS of them are on the screen
//   KEEP    MB of pictures that the app keeps itself
//   HOW     desktop: 120 frames a second. Two rows ahead are taken, two covers in a frame, and four more only asked for, so that they
//                    wait in the library. A frame takes three new covers for the screen
//           phone:   60 frames, 2 threads; takes all that is ready, one row ahead
//           web:     manual mode, steps of 8 ms; takes all that is ready after each step, more than a screen ahead
//   LIMIT   picture_memory in MB, 0: the default
// Asks as the apps do, and copies what is ready. Scrolls down and back up at several speeds, in short turns, and jumps. Prints for each: how many
// covers were made, how many of them for a second time, the time until a cover on the screen was there, how many places were empty, processor time.
//
//   KINDS=fast tests/run.sh WORK test_base    # builds WORK/fast/all.a
//   clang -O2 -isystem vendor bench/bench_covers.c WORK/fast/all.a -o WORK/bench_covers -Wl,--wrap=so_cache_get
//       -Lvendor/ffmpeg/out/linux-x86_64/lib -laeffmpeg -Wl,-rpath,vendor/ffmpeg/out/linux-x86_64/lib -lm -ldl -pthread
#include "../src/base.h"
#include "../src/image.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#define MOST 20000
static u32 side, columns, rows_, count, step_ms;
static u64 key_of[MOST * 2]; // the keys of the pictures that were made, and how often, at the same places
static u32 made[MOST * 2];
static u32 makes, again;
static so_mutex lock;

// Every picture that is made begins with a look into the cache on disk.
bool __real_so_cache_get(so_cache *c, u64 key, u32 variant, u8 **out, size_t *size);
bool __wrap_so_cache_get(so_cache *c, u64 key, u32 variant, u8 **out, size_t *size) {
    if (variant == side) {
        so_lock(&lock);
        u32 i = (u32)(key % (MOST * 2));
        while (key_of[i] && key_of[i] != key) i = (i + 1) % (MOST * 2);
        key_of[i] = key;
        makes++;
        again += made[i]++ != 0;
        so_unlock(&lock);
    }
    return __real_so_cache_get(c, key, variant, out, size);
}

static double cpu(void) {
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}
static double pss(void) {
    FILE *f = fopen("/proc/self/smaps_rollup", "r");
    char line[200];
    double kb = 0;
    while (f && fgets(line, sizeof line, f)) if (sscanf(line, "Pss: %lf", &kb) == 1) break;
    if (f) fclose(f);
    return kb / 1024;
}
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

// What the app holds itself: a copy of each picture, those drawn last.
typedef struct held { u8 *copy; size_t bytes; u64 used; double wanted; } held;
static held have[MOST];
static size_t held_bytes, keep;
static u64 frame;
static sotto *s;
static const sotto_id *ids;
static sotto_album album[MOST];
static bool manual, desktop;
static double *waits;
static u32 wait_count, empty, places;
static double worst_call;

static void drop_old(void) {
    while (held_bytes > keep) {
        u32 old = UINT32_MAX;
        for (u32 i = 0; i < count; i++) if (have[i].copy && have[i].used < frame && (old == UINT32_MAX || have[i].used < have[old].used)) old = i;
        if (old == UINT32_MAX) return;
        held_bytes -= have[old].bytes;
        free(have[old].copy);
        have[old].copy = NULL;
    }
}
// Asks for a cover and copies it if it is ready.
static bool get(u32 i) {
    held *h = &have[i];
    sotto_picture p;
    double begun = so_now();
    i32 r = sotto_get_cover(s, album[i].cover, side, &p);
    worst_call = SO_MAX(worst_call, so_now() - begun);
    if (r != 1) return false;
    h->bytes = (size_t)p.width * p.height * 4;
    h->copy = memcpy(malloc(h->bytes), p.rgba, h->bytes);
    held_bytes += h->bytes;
    sotto_free_picture(&p);
    if (h->wanted) waits[wait_count++] = so_now() - h->wanted;
    h->wanted = 0;
    return true;
}
static bool upwards;
static u32 first, last, from, to; // what is on the screen, and what is wanted with the rows ahead
static void take_ready(void) { for (u32 i = from; i < to; i++) if (!have[i].copy) get(i); }
// One frame with the row at in the first place. opens: the page has just been opened, so it takes everything at once.
// Returns how many places on the screen are empty.
static u32 draw(double at, bool opens) {
    double now = so_now();
    u32 rows = (count + columns - 1) / columns, row = (u32)at, end = SO_MIN(row + rows_ + 1, rows), missing = 0, taken = 0;
    frame++;
    for (sotto_event e; sotto_next_event(s, &e);) {}
    first = row * columns;
    last = SO_MIN(end * columns, count);
    if (desktop) {
        for (u32 step = 0; step < 6; step++) {
            if (upwards ? row < step + 1 : end + step >= rows) break;
            u32 r = upwards ? row - step - 1 : end + step;
            for (u32 i = r * columns; i < SO_MIN((r + 1) * columns, count); i++) {
                if (have[i].copy) { have[i].used = frame; continue; }
                sotto_picture p;
                if (step >= 2) { sotto_get_cover(s, album[i].cover, side, &p); sotto_free_picture(&p); }
                else if (taken < 2) taken += get(i);
            }
        }
    } else {
        u32 more = manual ? rows_ * 5 / 4 : 1, less = manual ? rows_ / 2 : 1, up = upwards ? more : less, down = upwards ? less : more;
        from = (row > up ? row - up : 0) * columns;
        to = SO_MIN((end + down) * columns, count);
    }
    for (u32 i = first; i < last; i++) if (!have[i].copy && !have[i].wanted) have[i].wanted = now;
    if (!desktop) take_ready();
    else for (u32 i = first; i < last; i++) if (!have[i].copy) {
        if (taken < 3 || opens) taken += get(i);
        else { sotto_picture p; sotto_get_cover(s, album[i].cover, side, &p); sotto_free_picture(&p); }
    }
    for (u32 i = first; i < last; i++) { have[i].used = frame; missing += !have[i].copy; }
    places += last - first;
    empty += missing;
    for (u32 i = 0; i < count; i++) if (have[i].wanted && have[i].used != frame) have[i].wanted = 0; // it has scrolled away without a picture
    drop_old();
    return missing;
}
static void rest_of_frame(double begun) {
    if (manual) while (so_now() - begun < step_ms - 1) {
        i32 wait = sotto_pump(s, 8);
        take_ready();
        if (wait) break;
    }
    double left = step_ms - (so_now() - begun);
    if (left > 0) usleep((useconds_t)(left * 1000));
}

static double cpu0, peak;
static void begin(void) {
    makes = again = empty = places = wait_count = 0;
    worst_call = peak = 0;
    memset(made, 0, sizeof made);
    memset(key_of, 0, sizeof key_of);
    cpu0 = cpu();
}
static void report(const char *name) {
    qsort(waits, wait_count, sizeof *waits, by_size);
    #define AT(share) (wait_count ? waits[(u32)((wait_count - 1) * (share))] : 0)
    printf("%-22s made %5u  again %5u  there after %3.0f ms, 99%% %4.0f, worst %4.0f  empty %5.1f%%  cpu %5.0f ms  call %4.2f ms  pss %5.1f MB\n",
        name, makes, again, AT(0.5),
        AT(0.99), AT(1), 100.0 * empty / SO_MAX(places, 1u), cpu() - cpu0, worst_call, peak);
    fflush(stdout);
}
static double top; // the row where the screen is
static void scroll(double speed, double seconds) { // rows in a second; less than 0: up
    double begun = so_now(), start = top;
    upwards = speed < 0;
    for (double t; (t = so_now() - begun) < seconds * 1000;) {
        double now = so_now();
        top = start + speed * t / 1000;
        draw(top, false);
        if (frame % 16 == 0) peak = SO_MAX(peak, pss());
        rest_of_frame(now);
    }
}

int main(int argc, char **argv) {
    if (argc < 8) return 1;
    side = (u32)atoi(argv[2]);
    columns = (u32)atoi(argv[3]);
    rows_ = (u32)atoi(argv[4]);
    keep = (size_t)(atof(argv[5]) * 1048576);
    manual = !strcmp(argv[6], "web");
    bool phone = !strcmp(argv[6], "phone");
    step_ms = phone ? 16 : 8;
    desktop = !manual && !phone;
    so_mutex_init(&lock);
    waits = malloc(sizeof *waits * 2000000);
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = argv[1], .manual = manual, .threads = phone ? 2 : 0, .silent = 1,
        .picture_memory = (u64)(atof(argv[7]) * 1048576) };
    i32 r = sotto_open(&c, &s);
    if (r) { fprintf(stderr, "%s\n", sotto_problem_text(r)); return 1; }
    sotto_list *list = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    count = SO_MIN(list->count, (u32)MOST);
    ids = list->ids;
    sotto_get_albums(s, ids, count, album);
    for (double t = so_now(); so_now() - t < 1500;) { if (manual) sotto_pump(s, 8); usleep(1000); } // the search index
    printf("%s, %u covers of %u, %u on the screen, limit %s MB; at rest %.1f MB\n", argv[6], count, side, columns * (rows_ + 1), argv[7], pss());

    // A page opens: all of its covers at once. Then jumps, as with a fast scroll bar.
    begin();
    double open_[40];
    for (u32 i = 0; i < 40; i++) {
        top = 20 + i * 23 % (count / columns - rows_ - 40);
        double begun = so_now();
        for (;;) {
            double now = so_now();
            if (!draw(top, true) || so_now() - begun > 5000) break;
            rest_of_frame(now);
        }
        open_[i] = so_now() - begun;
        peak = SO_MAX(peak, pss());
    }
    qsort(open_, 40, sizeof *open_, by_size);
    report("40 pages opened");
    printf("%-22s complete after %.0f ms, worst %.0f\n", "", open_[20], open_[39]);

    static const double speeds[] = { 4, 13, 40, 100 };
    for (u32 i = 0; i < SO_LEN(speeds); i++) {
        double seconds = speeds[i] < 100 ? 4 : 3;
        char name[40];
        top = 100 + 250 * i;
        if (top + speeds[i] * seconds + rows_ + 1 > count / columns) top = SO_MAX(1.0, count / columns - rows_ - 1 - speeds[i] * seconds);
        for (u32 k = 0; k < 60; k++) { double now = so_now(); draw(top, true); rest_of_frame(now); }
        begin();
        scroll(speeds[i], seconds);
        snprintf(name, sizeof name, "down %.0f rows/s", speeds[i]);
        report(name);
        begin();
        scroll(-speeds[i], seconds);
        snprintf(name, sizeof name, "up %.0f rows/s", speeds[i]);
        report(name);
    }
    // Down two screens and back, several times: what was just there comes again.
    begin();
    for (u32 i = 0; i < 6; i++) { scroll(rows_ * 4, 0.5); scroll(-(double)rows_ * 4, 0.5); }
    report("short turns");
    struct mallinfo2 m = mallinfo2();
    printf("at the end: heap in use %.1f MB, of it the app's copies %.1f MB; free %.1f MB; pss %.1f MB\n",
        (double)(m.uordblks + m.hblkhd) / 1048576, (double)held_bytes / 1048576,
        (double)m.fordblks / 1048576, pss());
    sotto_rest(s);
    m = mallinfo2();
    printf("after sotto_rest: heap in use %.1f MB; pss %.1f MB\n", (double)(m.uordblks + m.hblkhd) / 1048576, pss());
    fflush(stdout);
    _exit(0); // the data folder is a copy
}
