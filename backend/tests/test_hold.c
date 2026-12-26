// Measures how long the lock of the library is held during a scan of 20,000 files while an app draws, with a disk that
// takes 200 ms for each write. Linked with --wrap.
// The time is counted in processor cycles of the thread that holds the lock, so a busy machine does not change it. A
// sleeping thread uses no cycles, so a separate check makes sure that nobody writes to the disk while holding the lock.
// usage: test_hold [ALBUMS]
#include "world.h"
#include "../src/sotto_in.h"
#include <execinfo.h>
#include <linux/perf_event.h>
#include <sys/syscall.h>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) ||                                                                                           \
    (defined(__has_feature) && (__has_feature(address_sanitizer) || __has_feature(thread_sanitizer)))
#define MOST 40e6
#else
#define MOST 2e6
#endif
#define EACH 12u

// ---- Processor cycles of this thread, outside the kernel ----
static int counter(void) {
    u32 type = 0;
    // On processors with two kinds of cores this counts on one kind only: run it there.
    FILE *f = fopen("/sys/bus/event_source/devices/cpu_core/type", "r");
    if (f) { if (fscanf(f, "%u", &type) != 1) type = 0; fclose(f); }
    struct perf_event_attr a = {
        .type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = (u64)type << 32 | PERF_COUNT_HW_CPU_CYCLES, .exclude_kernel = 1, .exclude_hv = 1
    };
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
static double cycles(void) {
    static __thread int file = -2;
    u64 n = 0;
    if (file == -2) file = counter();
    return file >= 0 && read(file, &n, sizeof n) == sizeof n ? (double)n : 0;
}

// ---- The lock ----
static so_mutex *watched;
static __thread bool mine;
static double since, most, most_search;
static __thread bool searching; // a search takes longer in a larger library, so it has its own limit
static u32 times, writes, bad_writes;
static void *place[24], *bad_place[24];
static int deep, bad_deep;
void __real_so_lock(so_mutex *m), __real_so_unlock(so_mutex *m);
bool __real_so_cond_wait(so_cond *c, so_mutex *m, i64 ms);
static void got(so_mutex *m) { if (m == __atomic_load_n(&watched, __ATOMIC_RELAXED)) { mine = true; since = cycles(); } }
static void lets_go(so_mutex *m) {
    if (m != __atomic_load_n(&watched, __ATOMIC_RELAXED) || !mine) return;
    double t = cycles() - since;
    if (searching) most_search = SO_MAX(most_search, t);
    else if (t > most) { most = t; deep = backtrace(place, 24); }
    times++;
    mine = false;
}
void __wrap_so_lock(so_mutex *m) { __real_so_lock(m); got(m); }
void __wrap_so_unlock(so_mutex *m) { lets_go(m); __real_so_unlock(m); }
bool __wrap_so_cond_wait(so_cond *c, so_mutex *m, i64 ms) { lets_go(m); bool r = __real_so_cond_wait(c, m, ms); got(m); return r; }

// ---- The disk ----
static bool slow;
static void disk(void) {
    if (!__atomic_load_n(&slow, __ATOMIC_RELAXED)) return;
    __atomic_add_fetch(&writes, 1, __ATOMIC_RELAXED);
    if (mine) { if (!bad_writes++) bad_deep = backtrace(bad_place, 24); return; }
    usleep(200000);
}
ssize_t __real_pwrite(int file, const void *p, size_t n, off_t at);
int __real_fsync(int file), __real_fdatasync(int file), __real_rename(const char *from, const char *to);
ssize_t __wrap_pwrite(int file, const void *p, size_t n, off_t at) { disk(); return __real_pwrite(file, p, n, at); }
int __wrap_fsync(int file) { disk(); return __real_fsync(file); }
int __wrap_fdatasync(int file) { disk(); return __real_fdatasync(file); }
int __wrap_rename(const char *from, const char *to) { disk(); return __real_rename(from, to); }

// ---- The music files, generated when they are opened ----
static u32 albums = 1667;
static i32 list(void *user, const char *folder, sotto_file_add add, void *to) {
    char path[60];
    u32 a;
    (void)user;
    if (!strcmp(folder, "/m")) { for (a = 0; a < albums; a++) { snprintf(path, sizeof path, "/m/%05u", a); add(to, path, 1, 0, 0); } return SOTTO_OK; }
    if (sscanf(folder, "/m/%u", &a) != 1) return SOTTO_NOT_FOUND;
    for (u32 i = 0; i < EACH; i++) { snprintf(path, sizeof path, "/m/%05u/%02u.flac", a, i + 1); add(to, path, 0, 1000, 1700000000); }
    return SOTTO_OK;
}
static void *open_file(void *user, const char *path, uint64_t *size) {
    u32 a, n;
    (void)user;
    if (sscanf(path, "/m/%u/%u.flac", &a, &n) != 2) return NULL;
    flac *f = calloc(1, sizeof *f);
    char title[40], artist[40], album[40], number[40];
    snprintf(title, sizeof title, "TITLE=Song %u of %u", n, a); snprintf(artist, sizeof artist, "ARTIST=Artist %u", a / 5);
    snprintf(album, sizeof album, "ALBUM=Album %u", a); snprintf(number, sizeof number, "TRACKNUMBER=%u", n);
    flac_make(f, (const char *[]){ title, artist, album, number, NULL }, NULL, 0, 100);
    *size = f->size;
    return f;
}
static i64 read_file(void *user, void *file, uint64_t offset, void *buffer, size_t size) {
    const flac *f = file;
    (void)user;
    size_t n = offset < f->size ? SO_MIN(size, (size_t)(f->size - offset)) : 0;
    memcpy(buffer, f->at + offset, n);
    return (i64)n;
}
static void close_file(void *user, void *file) { (void)user; free(((flac *)file)->at); free(file); }
static const sotto_files music = { list, open_file, read_file, close_file };

static void draw(sotto *s, u32 i) { // what an app asks for during normal use
    sotto_list *l = sotto_get_list(
        s, i % 3 ? SOTTO_ALBUM : SOTTO_TRACK, SOTTO_EVERYTHING, 0, i % 2 ? SOTTO_SORT_ADDED : SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
    sotto_row rows[40];
    u8 kinds[40];
    u32 n = SO_MIN(l->count, 40u);
    memset(kinds, i % 3 ? SOTTO_ALBUM : SOTTO_TRACK, sizeof kinds);
    sotto_get_rows(s, kinds, l->ids, n, rows);
    if (n) sotto_like(s, SOTTO_TRACK, 1 + i % (n * EACH), i & 1);
    sotto_free_list(l);
    searching = true;
    sotto_free_results(sotto_search(s, "song 7", 10));
    searching = false;
    sotto_free_list(sotto_home(s, i % 4, 10));
}
static void result(const char *name) {
    __real_so_lock(watched);
    printf("hold: %-12s %8.2f M cycles at most, a search %.2f, %u times, %u writes\n", name, most / 1e6, most_search / 1e6, times,
        __atomic_exchange_n(&writes, 0, __ATOMIC_RELAXED));
    fflush(stdout);
    CHECK(most <= MOST, "%s", name);
    CHECK(most_search <= 2 * MOST, "%s", name);
    if (most > MOST) backtrace_symbols_fd(place, deep, 2);
    CHECK(!bad_writes, "%s: the disk was used %u times with the lock", name, bad_writes);
    if (bad_writes) backtrace_symbols_fd(bad_place, bad_deep, 2);
    most = most_search = 0;
    times = bad_writes = 0;
    __real_so_unlock(watched);
}

int main(int argc, char **argv) {
    if (argc > 1) albums = (u32)atoi(argv[1]);
    if (cycles() == 0) printf("hold: cycles cannot be counted here, only the use of the disk is tested\n");
    const char *base = work_make("sotto_hold");
    front f;
    front_init(&f);
    sotto_host host = { .user = &f, .wake = front_wake, .files = &music };
    sotto_config c = { .layout = SOTTO_LAYOUT, .data_folder = base, .host = &host, .silent = 1 };
    sotto *s;
    CHECK(!sotto_open(&c, &s));
    f.s = s;
    __atomic_store_n(&watched, &s->lock, __ATOMIC_RELAXED);
    sotto_source o;
    CHECK(!sotto_use_files(s));
    WAIT(&f, 5000, (sotto_get_source(s, &o), o.type == SOTTO_SOURCE_LOCAL));
    __atomic_store_n(&slow, true, __ATOMIC_RELAXED);
    CHECK(!sotto_add_folder(s, "/m"));
    double end = so_now() + 300000;
    for (u32 i = 0; (scanning(s) || i < 40) && so_now() < end; i++) { draw(s, i); front_read(&f); usleep(2000); }
    CHECK(count_of(s, SOTTO_TRACK) == albums * EACH, "%u", count_of(s, SOTTO_TRACK));
    usleep(1500000); // the library saves a moment after the last change
    result("first scan");
    CHECK(!sotto_scan(s, 0));
    for (u32 i = 0; scanning(s) && so_now() < end; i++) { draw(s, i); front_read(&f); usleep(2000); }
    result("second scan");
    CHECK(!sotto_play(s, SOTTO_EVERYTHING, 0, 0, 1));
    for (u32 i = 0; i < 40; i++) { draw(s, i); front_read(&f); usleep(2000); }
    sotto_rest(s);
    result("play, rest");
    CHECK(!sotto_remove_folder(s, "/m"));
    while (scanning(s) && so_now() < end) {
        sotto_free_list(sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, ""));
        front_read(&f);
        usleep(2000);
    }
    CHECK(!count_of(s, SOTTO_TRACK), "%u", count_of(s, SOTTO_TRACK));
    result("all removed");
    __atomic_store_n(&slow, false, __ATOMIC_RELAXED);
    __atomic_store_n(&watched, NULL, __ATOMIC_RELAXED);
    sotto_close(s);
    return test_end("hold");
}
