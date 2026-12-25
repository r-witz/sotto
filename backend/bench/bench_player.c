// bench_player                       the cost of the queue with 100,000 tracks, and of "shuffle all" for the calling
// thread
// bench_player FILE FILE [SECONDS]   the time from play and from next to sound, and the cost of playing, without a
// sound card
#include "../src/player.h"
#include <dirent.h>
#include <linux/perf_event.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static int by_time(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void show(const char *name, double *ms, u32 n)
{
    qsort(ms, n, sizeof *ms, by_time);
    printf("%-28s median %10.4f ms, best %10.4f, worst %10.4f\n", name, ms[n / 2], ms[0], ms[n - 1]);
}

// ---- Queue ----
#define N 100000
static u32 by[N + 1], on[N + 1], tracks[N];
static void lookup(void *user, const u32 *t, u32 n, u32 *a, u32 *b) { (void)user; for (u32 i = 0; i < n; i++) { a[i] = by[t[i]]; b[i] = on[t[i]]; } }
#define TIME(name, times, ...) do { \
    double v[times]; \
    for (u32 i = 0; i < times; i++) { double from = so_now(); __VA_ARGS__; v[i] = so_now() - from; } \
    show(name, v, times); } while (0)

static void queue(void)
{
    for (u32 t = 1, a = 1; t <= N; a++) for (u32 k = 0, m = 1 + 3000 / a + (u32)rand() % 20; k < m && t <= N; k++, t++) { by[t] = a; on[t] = a * 30 + k / 11; }
    for (u32 i = 0; i < N; i++) tracks[i] = i + 1;
    so_queue q;
    so_queue_init(&q, 5);
    TIME("play", 51, so_queue_play(&q, tracks, N, 0, false));
    TIME("play shuffled", 51, so_queue_play(&q, tracks, N, SO_ANY, true));
    TIME("mix, on another thread", 51, so_queue_set_shuffle(&q, false); so_queue_set_shuffle(&q, true); so_queue_mix(&q, lookup, NULL));
    TIME("move one", 501, so_queue_move(&q, q.item[(u32)rand() % N].entry, q.item[(u32)rand() % N].entry));
    TIME("play one next", 501, so_queue_add(&q, tracks, 1, true));
    TIME("remove one", 501, so_queue_remove(&q, q.item[N / 2 + (u32)rand() % 1000].entry));
    TIME("undo", 30, so_queue_undo(&q, q.last_change - i));
    TIME("next", 501, so_queue_step(&q, true));
    u8 *bytes;
    size_t size;
    so_queue_mix(&q, NULL, NULL);
    TIME("save", 51, so_queue_save(&q, &bytes, &size); so_free(bytes));
    so_queue_save(&q, &bytes, &size);
    TIME("load", 51, so_queue_load(&q, bytes, size));
    printf("saved: %zu bytes\n", size);
    so_free(bytes);
    so_queue_free(&q);
}

// ---- Player ----
static so_player *player;
static const char *const *files;
static double sounds_at; // when the player reported that it no longer waits
static i32 open_file(void *user, sotto_id t, const volatile bool *stop, so_sound_in *out)
{
    (void)user; (void)stop;
    return ae_source_open_path(files[t & 1], &out->source) == AE_OK ? SOTTO_OK : SOTTO_NOT_FOUND;
}
static u32 length(void *user, sotto_id t) { (void)user; (void)t; return 0; }
static sotto_id album(void *user, sotto_id t) { (void)user; (void)t; return 0; }
static void event(void *user, u32 type, sotto_id id, i32 problem)
{
    (void)user; (void)type; (void)id;
    if (problem) printf("problem %d\n", problem);
    sotto_player s;
    so_player_get(player, &s);
    double at = s.playing && !s.waiting ? so_now() : 0;
    __atomic_store(&sounds_at, &at, __ATOMIC_RELEASE);
}
static void played(void *user, sotto_id t, u32 heard, u32 kind, sotto_id from) { (void)user; (void)t; (void)heard; (void)kind; (void)from; }
static void save(void *user) { (void)user; }
static double until_sound(double from)
{
    for (double at; so_now() < from + 5000;) {
        nanosleep(&(struct timespec){ 0, 100000 }, NULL);
        __atomic_load(&sounds_at, &at, __ATOMIC_ACQUIRE);
        if (at > from) return at - from;
    }
    return 5000;
}
static void rest(double s) { nanosleep(&(struct timespec){ (time_t)s, (long)((s - (double)(time_t)s) * 1e9) }, NULL); }
static u64 wake_ups(void) // of all threads
{
    u64 all = 0;
    DIR *d = opendir("/proc/self/task");
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[300], line[200];
        snprintf(path, sizeof path, "/proc/self/task/%s/status", e->d_name);
        FILE *f = fopen(path, "r");
        while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "voluntary_ctxt_switches:", 24)) all += strtoull(line + 24, NULL, 10);
        if (f) fclose(f);
    }
    if (d) closedir(d);
    return all;
}
static double cpu_ms(void)
{
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (double)(r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (double)(r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3;
}

// ---- Shuffle all: millions of cycles of the calling thread, for the call and for each one after it. The cost must not
// move to a later call. ----
static int counter;
static double cycles(void) { u64 v = 0; return read(counter, &v, sizeof v) == sizeof v ? (double)v / 1e6 : 0; }
static i32 open_slowly(void *user, sotto_id t, const volatile bool *stop, so_sound_in *out)
{
    (void)t; (void)out;
    if (user) return SO_OPEN_NOT_YET;
    while (!*stop) nanosleep(&(struct timespec){ 0, 1000000 }, NULL);
    return SOTTO_NOT_FOUND;
}
static u32 whole;
static void told(void *user, u32 type, sotto_id id, i32 problem)
{
    (void)user; (void)id; (void)problem;
    if (type == SOTTO_EVENT_QUEUE) __atomic_store_n(&whole, 1, __ATOMIC_RELEASE);
}
static void shuffle_all(u32 n, bool manual)
{
    enum { TIMES = 11 };
    static const char *const names[] = { "play all, mixed", "  get", "  queue", "  next", "  queue, when it is whole", "  the longest pump" };
    double cost[6][TIMES] = { 0 };
    so_player *p;
    so_player_env env = { manual ? &whole : NULL, open_slowly, length, album, told, played, save, lookup, NULL };
    if (so_player_new(&env, manual, true, &p) != SOTTO_OK) return;
    printf("%u tracks, %s: million cycles of the thread that calls\n", n, manual ? "manual mode" : "with threads");
    for (u32 i = 0; i < TIMES; i++) {
        sotto_player s;
        whole = 0;
        double at = cycles();
        #define COUNT(k, call) do { call; double now = cycles(); cost[k][i] = SO_MAX(cost[k][i], now - at); at = cycles(); } while (0)
        COUNT(0, so_player_play(p, tracks, n, SO_ANY, true, SOTTO_NOTHING, 0));
        COUNT(1, so_player_get(p, &s));
        COUNT(2, so_free(so_player_queue(p)));
        COUNT(3, so_player_next(p));
        if (manual) for (u32 k = 0; k < 60; k++) COUNT(5, so_player_pump(p));
        else for (u32 k = 0; k < 2000 && !__atomic_load_n(&whole, __ATOMIC_ACQUIRE); k++) nanosleep(&(struct timespec){ 0, 1000000 }, NULL);
        at = cycles();
        COUNT(4, so_free(so_player_queue(p)));
    }
    for (u32 k = 0; k < 5u + manual; k++) {
        qsort(cost[k], TIMES, sizeof(double), by_time);
        printf("%-28s median %8.3f, worst %8.3f\n", names[k], cost[k][TIMES / 2], cost[k][TIMES - 1]);
    }
    so_player_free(p);
}

static int play(int seconds)
{
    so_player_env env = { NULL, open_file, length, album, event, played, save, NULL, NULL };
    if (so_player_new(&env, false, true, &player) != SOTTO_OK) return 2;
    enum { TIMES = 21 };
    double cold[TIMES], again[TIMES], next[TIMES], far[TIMES];
    sotto_id t[100];
    for (u32 i = 0; i < 100; i++) t[i] = i + 1;
    for (u32 i = 0; i < TIMES; i++) {
        double from = so_now();
        so_player_play(player, t, 100, i, false, 0, 0);
        (i ? again : cold)[i] = until_sound(from);
        if (!i) again[0] = cold[0];
        rest(0.5);
        from = so_now();
        so_player_next(player); // this track is already open
        next[i] = until_sound(from);
        rest(0.5);
        from = so_now();
        so_player_seek(player, 20000);
        far[i] = until_sound(from);
        rest(0.1);
    }
    printf("%-28s %17.4f ms\n", "first play, card closed", cold[0]);
    show("play another list", again + 1, TIMES - 1);
    show("next", next, TIMES);
    show("seek", far, TIMES);
    rest(5);
    so_player_rest(player);
    rest(1);
    u64 woken = wake_ups();
    double cpu = cpu_ms();
    rest(seconds);
    printf("playing for %d s: %.3f %% of one core, %llu wake-ups, nearly all of the simulated sound card (test_player counts those of the player)\n", seconds,
        (cpu_ms() - cpu) / (seconds * 10.0), (unsigned long long)(wake_ups() - woken));
    so_player_free(player);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        queue();
        struct perf_event_attr a = { .type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = PERF_COUNT_HW_CPU_CYCLES, .exclude_kernel = 1, .exclude_hv = 1 };
        counter = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0ul);
        if (counter < 0) { puts("cycles cannot be counted here"); return 0; }
        for (u32 k = 0; k < 4; k++) shuffle_all(k & 1 ? 100000 : 20000, k & 2);
        return 0;
    }
    files = (const char *const *)argv + 1;
    return play(argc > 3 ? atoi(argv[3]) : 20);
}
