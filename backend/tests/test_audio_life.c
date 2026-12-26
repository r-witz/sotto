// Tests how the player behaves over time: storage that hangs, events delivered by a callback, sleeping when there is
// nothing to do, and the position that is really heard.
// usage: test_life CORPUS_DIR
#define _GNU_SOURCE
#include "../src/audio_in.h"
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static int checks, failures;
static const char *corpus;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double wall(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

// ---- Storage that stops answering ----

typedef struct {
    uint8_t *bytes;
    size_t size;
    _Atomic size_t stuck_at; // reads from here on hang
    pthread_mutex_t lock;
    pthread_cond_t wake;
    bool on;
    _Atomic int waiting, closed, stops;
} net;
static int64_t net_read(void *u, uint64_t at, void *out, size_t n) {
    net *k = u;
    if (at >= k->size) return 0;
    if (n > k->size - at) n = k->size - at;
    pthread_mutex_lock(&k->lock);
    while (at + n > k->stuck_at && !k->on) { atomic_store(&k->waiting, 1); pthread_cond_wait(&k->wake, &k->lock); }
    atomic_store(&k->waiting, 0);
    bool stop = k->on;
    pthread_mutex_unlock(&k->lock);
    if (stop) return -1;
    memcpy(out, k->bytes + at, n);
    return (int64_t)n;
}
static void net_interrupt(void *u, int on) {
    net *k = u;
    pthread_mutex_lock(&k->lock);
    k->on = on;
    if (on) atomic_fetch_add(&k->stops, 1);
    pthread_cond_broadcast(&k->wake);
    pthread_mutex_unlock(&k->lock);
}
static void net_close(void *u) { atomic_store(&((net *)u)->closed, 1); }
static void net_open(net *k) { // 10 s of noise as a WAV file
    enum { FRAMES = 10 * 44100 };
    memset(k, 0, sizeof *k);
    k->size = 44 + FRAMES * 4;
    k->bytes = malloc(k->size);
    uint32_t h[11] = {0x46464952, (uint32_t)k->size - 8, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, 44100, 44100 * 4, 4 | 16 << 16, 0x61746164, FRAMES * 4};
    memcpy(k->bytes, h, 44);
    unsigned seed = 1;
    for (size_t i = 44; i < k->size; i += 2) { int16_t v = (int16_t)(rand_r(&seed) % 20000 - 10000); memcpy(k->bytes + i, &v, 2); }
    k->stuck_at = SIZE_MAX;
    pthread_mutex_init(&k->lock, NULL);
    pthread_cond_init(&k->wake, NULL);
}
static ae_source *net_source(net *k) {
    ae_source *s = NULL;
    ae_result r = ae_source_open_io(&(ae_io){.user = k, .read = net_read, .size = k->size, .close = net_close, .interrupt = net_interrupt}, &s);
    if (r != AE_OK) { printf("cannot open: %s\n", ae_result_text(r)); exit(2); }
    return s;
}
static ae_source *open_file(const char *name) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", corpus, name);
    ae_source *s = NULL;
    if (ae_source_open_path(path, &s) != AE_OK) { printf("cannot open %s\n", path); exit(2); }
    return s;
}

// An hour of MP3 or ADTS. These formats have no seek table, and the first jump must not cost as much as reading the
// whole file. The file repeats itself, so every jump must give what a straight read gave in its second round.
static double worked(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static void far_jumps(const char *name, uint32_t packet) {
    enum { PACKETS = 150000, READ = 20000 };
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", corpus, name);
    FILE *f = fopen(path, "rb");
    if (!f) { printf("cannot open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    size_t size = (size_t)ftell(f), got;
    rewind(f);
    ae_source *s = open_file(name);
    ae_info i;
    static float x[READ * 2];
    uint64_t round = 0;
    while (ae_source_read(s, x, READ, AE_F32, &got) == AE_OK) round += got;
    ae_source_info(s, &i);
    ae_source_close(s);
    CHECK(round % packet == 0 && i.channels == 2, "%s: %d samples in %d channels", name, (int)round, (int)i.channels);
    size_t rounds = PACKETS / (size_t)(round / packet);
    uint8_t *b = malloc(size * rounds);
    if (fread(b, 1, size, f) != size) exit(2);
    fclose(f);
    for (size_t k = 1; k < rounds; k++) memcpy(b + k * size, b, size);
    float *once = malloc((size_t)round * 3 * 2 * sizeof *once);
    for (int hole = 0; hole < 2; hole++) {
        if (hole) memset(b + rounds / 2 * size + 100, 0, 3000);
        CHECK(ae_source_open_memory(b, size * rounds, &s) == AE_OK, "%s: not opened", name);
        double t = worked();
        if (!hole)
            for (size_t n = 0; n < round * 3; n += got)
                if (ae_source_read(s, once + n * 2, round * 3 - n < READ ? round * 3 - n : READ, AE_F32, &got) != AE_OK) exit(2);
        double read = worked() - t;
        ae_source_close(s);
        ae_source_open_memory(b, size * rounds, &s);
        // jumps from one end to the other, over the hole, and back
        static const double places[] = {0.95, 0.1, 0.9, 0.3, 0.05, 0.7, 0.45, 0.99};
        for (int k = 0; k < 8; k++) {
            uint64_t n = (uint64_t)(places[k] * (double)rounds), at = n * round + (uint64_t)k * 1777 % (round - 1);
            t = worked();
            CHECK(ae_source_seek(s, at) == AE_OK && ae_source_read(s, x, 1, AE_F32, &got) == AE_OK, "%s: seek to %d", name, (int)at);
            t = worked() - t;
            if (!k && !hole)
                CHECK(t < read * 40 * i.rate / (double)(round * 3), "%s: the first jump took %g ms, 40 s of music %g ms", name, t * 1e3,
                    read * 4e4 * i.rate / (double)(round * 3));
            CHECK(ae_source_seek(s, at) == AE_OK && ae_source_read(s, x, READ, AE_F32, &got) == AE_OK && got == READ, "%s: read at %d", name, (int)at);
            // after the hole, FFmpeg does not know how many packets it lost
            int off = hole && at > rounds / 2 * round ? 8 : 0, d = -off;
            while (d <= off && memcmp(x, once + ((int64_t)(round + at % round) + d * (int64_t)packet) * 2, sizeof x)) d++;
            CHECK(d <= off, "%s: other samples at %d, hole %d", name, (int)at, hole);
        }
        ae_source_close(s);
    }
    free(once);
    free(b);
}
static bool wait_true(_Atomic int *x, double seconds) {
    for (double t = wall(); wall() - t < seconds; usleep(500)) if (atomic_load(x)) return true;
    return atomic_load(x);
}

static _Atomic int news;
static void changed(void *u) { (void)u; atomic_fetch_add(&news, 1); }

static void *interrupt_later(void *u) { usleep(30000); ae_source_interrupt(u, 1); return NULL; }
static void sources_stop(void) {
    // A read, a seek and a measurement that hang can be cancelled, report it, and continue when they are allowed to.
    for (int what = 0; what < 3; what++) {
        net k;
        net_open(&k);
        ae_source *s = net_source(&k);
        ae_info i;
        ae_source_info(s, &i);
        k.stuck_at = k.size / 2;
        static float x[4096 * AE_MAX_CHANNELS];
        size_t got;
        pthread_t t;
        pthread_create(&t, NULL, interrupt_later, s);
        double t0 = wall(), lufs, peak;
        ae_result r = AE_OK;
        if (what == 0) while ((r = ae_source_read(s, x, 4096, AE_F32, &got)) == AE_OK) {}
        else if (what == 1) { r = ae_source_seek(s, i.frames - 2000); if (r == AE_OK) r = ae_source_read(s, x, 4096, AE_F32, &got); }
        else r = ae_source_loudness(s, &lufs, &peak, NULL, NULL);
        CHECK(r == AE_ERR_STOPPED, "%d: %s", what, ae_result_text(r));
        CHECK(wall() - t0 < 0.5, "%d: took %g s", what, wall() - t0);
        pthread_join(t, NULL);
        CHECK(ae_source_read(s, x, 4096, AE_F32, &got) == AE_ERR_STOPPED, "%d: later calls go on", what);
        k.stuck_at = SIZE_MAX;
        ae_source_interrupt(s, 0);
        CHECK(ae_source_seek(s, 1000) == AE_OK && ae_source_read(s, x, 4096, AE_F32, &got) == AE_OK && got, "%d: not usable afterwards", what);
        CHECK(ae_source_loudness(s, &lufs, &peak, NULL, NULL) == AE_OK && peak > 0, "%d: loudness afterwards", what);
        ae_source_close(s);
        CHECK(atomic_load(&k.closed), "not closed");
        free(k.bytes);
    }
}

typedef struct { ae_player *p; _Atomic int quit; _Atomic long given; long waits, faults; } card;
static __attribute__((noinline)) void touch_stack(void) { volatile char s[64 << 10]; for (size_t i = 0; i < sizeof s; i += 1024) s[i] = 1; }
static void *render_thread(void *u) { // a sound card with 5 ms periods; counts how often rendering gave up the processor
    card *c = u;
    static float x[8192 * AE_MAX_CHANNELS];
    memset(x, 1, sizeof x); // the first use of memory can make the kernel wait, which would be counted as ours
    touch_stack();
    while (!atomic_load(&c->quit)) {
        struct rusage a, b;
        getrusage(RUSAGE_THREAD, &a);
        size_t got = ae_player_render(c->p, x, 240);
        getrusage(RUSAGE_THREAD, &b);
        c->waits += b.ru_nvcsw - a.ru_nvcsw;
        if (b.ru_nvcsw != a.ru_nvcsw) c->faults += b.ru_minflt - a.ru_minflt + b.ru_majflt - a.ru_majflt;
        atomic_fetch_add(&c->given, (long)got);
        ae_player_set_latency(c->p, 0);
        usleep(5000);
    }
    return NULL;
}

static void players_do_not_wait(void) {
    net k, k2;
    net_open(&k);
    net_open(&k2);
    ae_player *p;
    CHECK(ae_player_create(&(ae_player_config){.format = AE_F32, .rate = 48000, .channels = 2, .changed = changed}, &p) == AE_OK, "create");
    card c = {.p = p};
    pthread_t t;
    pthread_create(&t, NULL, render_thread, &c);
    ae_source *s = net_source(&k);
    k.stuck_at = k.size / 2;
    ae_player_set_current(p, s, &(ae_track){.id = 1});
    ae_player_play(p);
    CHECK(wait_true(&k.waiting, 2), "never got stuck");
    double t0 = wall();
    ae_player_state st;
    ae_output o;
    ae_event e;
    for (int i = 0; i < 1000; i++) { ae_player_get_state(p, &st); ae_player_get_output(p, &o); ae_player_poll_event(p, &e); }
    ae_player_pause(p);
    ae_player_play(p);
    CHECK(wall() - t0 < 0.1, "calls waited %g s", wall() - t0);
    // Seeking back works while the read hangs.
    long before = atomic_load(&c.given);
    k.stuck_at = SIZE_MAX;
    t0 = wall();
    ae_player_seek(p, 100);
    for (; wall() - t0 < 2 && (atomic_load(&c.given) == before || !atomic_load(&k.stops)); usleep(500)) {}
    CHECK(atomic_load(&k.stops) == 1 && atomic_load(&c.given) > before, "the seek did not end the read (%d)", atomic_load(&k.stops));
    // So does changing to another track.
    k.stuck_at = 0;
    ae_player_seek(p, 30000);
    CHECK(wait_true(&k.waiting, 2), "never got stuck again");
    s = net_source(&k2);
    ae_player_set_current(p, s, &(ae_track){.id = 2});
    CHECK(wait_true(&k.closed, 1), "the old one is not closed");
    for (t0 = wall(); wall() - t0 < 2; usleep(500)) { ae_player_get_state(p, &st); if (st.track == 2 && st.position) break; }
    CHECK(st.track == 2 && st.position > 0, "track %d at %d", (int)st.track, (int)st.position);
    // A next track that hangs does not disturb the current one, and destroying the player does not wait for it.
    net k3;
    net_open(&k3);
    s = net_source(&k3);
    k3.stuck_at = 0;
    ae_player_set_next(p, s, &(ae_track){.id = 3});
    ae_player_seek(p, 9 * 44100);
    CHECK(wait_true(&k3.waiting, 5), "the next one was not started");
    for (t0 = wall(); wall() - t0 < 5; usleep(1000)) { ae_player_get_state(p, &st); if (st.waiting) break; }
    CHECK(st.waiting && st.playing && !st.ended, "waiting %d, playing %d, ended %d, track %d at %d of %d", st.waiting, st.playing, st.ended, (int)st.track,
        (int)st.position, (int)st.frames);
    CHECK(st.underrun_frames > 0, "a gap is not counted");
    atomic_store(&c.quit, 1);
    pthread_join(t, NULL);
    CHECK(c.waits == 0, "rendering waited %ld times, with %ld page faults in those calls", c.waits, c.faults);
    t0 = wall();
    ae_player_destroy(p);
    CHECK(wall() - t0 < 0.2 && atomic_load(&k3.closed) && atomic_load(&k2.closed), "destroying took %g s", wall() - t0);
    free(k.bytes); free(k2.bytes); free(k3.bytes);
}

static long switches(void) { // context switches of all threads but this one
    long sum = 0;
    DIR *d = opendir("/proc/self/task");
    char path[300], line[200], me[32];
    snprintf(me, sizeof me, "%ld", (long)syscall(SYS_gettid));
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, me)) continue;
        snprintf(path, sizeof path, "/proc/self/task/%s/status", e->d_name);
        FILE *f = fopen(path, "r");
        long n;
        while (f && fgets(line, sizeof line, f)) if (sscanf(line, "voluntary_ctxt_switches: %ld", &n) == 1) sum += n;
        if (f) fclose(f);
    }
    if (d) closedir(d);
    return sum;
}

// ---- Unloading everything ----

typedef struct { uint8_t bytes[44 + 4410 * 4]; size_t size; } wav; // up to 0.1 s
static _Atomic long opened, shut;
static int64_t wav_read(void *u, uint64_t at, void *out, size_t n) {
    wav *f = u;
    if (at >= f->size) return 0;
    if (n > f->size - at) n = f->size - (size_t)at;
    memcpy(out, f->bytes + at, n);
    return (int64_t)n;
}
static void wav_close(void *u) { free(u); atomic_fetch_add(&shut, 1); }
static ae_source *short_file(unsigned *seed) {
    wav *f = calloc(1, sizeof *f);
    uint32_t frames = 500 + (uint32_t)rand_r(seed) % 3900, rate = rand_r(seed) % 4 ? 44100 : 48000;
    f->size = 44 + frames * 4;
    uint32_t h[11] = {0x46464952, (uint32_t)f->size - 8, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, rate, rate * 4, 4 | 16 << 16, 0x61746164, frames * 4};
    memcpy(f->bytes, h, 44);
    for (size_t i = 44; i < f->size; i++) f->bytes[i] = (uint8_t)(i * 7);
    ae_source *s = NULL;
    atomic_fetch_add(&opened, 1);
    if (ae_source_open_io(&(ae_io){.user = f, .read = wav_read, .size = f->size, .close = wav_close}, &s) != AE_OK) { printf("cannot open\n"); exit(2); }
    return s;
}
static bool nothing(ae_player *p) {
    ae_player_state s;
    ae_output o;
    ae_player_get_state(p, &s);
    ae_player_get_output(p, &o);
    return !s.rate && !s.frames && !s.position && !s.track && !s.ended && !s.waiting && (o.why & AE_WHY_NOTHING_PLAYING) && !o.bit_perfect;
}
static bool wait_nothing(ae_player *p, double seconds) {
    for (double t = wall(); wall() - t < seconds; usleep(500)) if (nothing(p)) return true;
    return nothing(p);
}
static long ends(ae_player *p) { long n = 0; ae_event e; while (ae_player_poll_event(p, &e)) n += e.type == AE_EVENT_ENDED; return n; }

static void lets_go(void) {
    ae_player *p;
    ae_device *d;
    ae_player_state st;
    ae_player_create(&(ae_player_config){.format = AE_F32, .changed = changed}, &p);
    CHECK(ae_player_set_current(p, NULL, NULL) == AE_OK && ae_player_set_current(p, NULL, NULL) == AE_OK && wait_nothing(p, 1), "before anything was loaded");
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.02}, &d) == AE_OK, "null device");
    for (int how = 0; how < 4; how++) { // in the middle; while a read hangs; paused; twice in a row
        net k, k2;
        net_open(&k);
        net_open(&k2);
        ae_source *s = net_source(&k), *s2 = net_source(&k2);
        if (how == 1) k.stuck_at = k.size / 2;
        ae_player_set_current(p, s, &(ae_track){.id = 1});
        ae_player_set_next(p, s2, &(ae_track){.id = 2});
        ae_player_play(p);
        double t = wall();
        do { usleep(1000); ae_player_get_state(p, &st); } while (!(st.track == 1 && st.position > 2000) && wall() - t < 3);
        CHECK(st.position > 2000, "%d: does not play", how);
        if (how == 1) CHECK(wait_true(&k.waiting, 2), "it does not wait");
        if (how == 2) { ae_player_pause(p); usleep(50000); }
        int before = atomic_load(&news);
        t = wall();
        CHECK(ae_player_set_current(p, NULL, NULL) == AE_OK, "%d: refused", how);
        if (how == 3) CHECK(ae_player_set_current(p, NULL, NULL) == AE_OK, "refused the second time");
        CHECK(wait_nothing(p, 2), "%d: something is loaded", how);
        CHECK(atomic_load(&k.closed) && atomic_load(&k2.closed), "%d: nothing is loaded, but closed are %d and %d", how, k.closed, k2.closed);
        CHECK(wall() - t < 0.5, "%d: took %g s", how, wall() - t);
        usleep(100000);
        CHECK(atomic_load(&news) > before, "%d: nobody was told", how);
        CHECK(ends(p) == 0, "%d: said to have ended", how);
        CHECK(nothing(p), "%d: something came back", how);
        if (!atomic_load(&k.closed) || !atomic_load(&k2.closed)) { ae_device_close(d); ae_player_destroy(p); return; }
        free(k.bytes); free(k2.bytes);
    }
    usleep(300000); // playing, but with nothing loaded: everything sleeps
    long a = switches();
    usleep(1000000);
    long b = switches();
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
    b = a;
#endif
#endif
    CHECK(a == b, "%ld wake-ups in a second with nothing loaded", b - a);
    // Paused exactly when the last track has ended, while the card still runs: the card stops all the same.
    ae_player_set_current(p, short_file(&(unsigned){1}), &(ae_track){.id = 4});
    long over = 0;
    for (double t = wall(); wall() - t < 3 && !over; usleep(200)) over = ends(p);
    ae_player_pause(p);
    CHECK(over == 1, "%ld ends", over);
    usleep(500000);
    a = switches();
    usleep(1000000);
    b = switches();
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
    b = a;
#endif
#endif
    CHECK(a == b, "%ld wake-ups in a second, paused at the end", b - a);
    ae_player_set_current(p, NULL, NULL);
    ae_player_play(p);
    ae_player_set_next(p, open_file("b.wav"), &(ae_track){.id = 5}); // starts at once, as in a new player
    for (double t = wall(); wall() - t < 3; usleep(1000)) { ae_player_get_state(p, &st); if (st.track == 5 && st.position) break; }
    CHECK(st.track == 5 && st.position, "nothing plays afterwards: track %d at %d", (int)st.track, (int)st.position);
    ae_device_close(d);
    ae_player_destroy(p);

    // Unloading is never refused, however many requests are waiting.
    ae_player_create(&(ae_player_config){.format = AE_F32, .manual = 1}, &p);
    unsigned seed = 1;
    ae_player_set_current(p, short_file(&seed), &(ae_track){.id = 1});
    for (int i = 0; i < 300; i++) ae_player_set_gain(p, &(ae_track){.id = (uint64_t)i, .gain_db = -1});
    CHECK(ae_player_set_current(p, NULL, NULL) == AE_OK, "refused when much waits");
    while (ae_player_pump(p)) {}
    CHECK(opened == shut && nothing(p), "%ld opened, %ld closed", opened, shut);
    ae_player_destroy(p);
}

// Two threads set tracks, seek and unload while short tracks end. Every file that was opened must be closed exactly
// once.
typedef struct { ae_player *p; unsigned seed; _Atomic int *quit; } hand;
static void *hands(void *u) {
    hand *h = u;
    while (!atomic_load(h->quit)) {
        int k = rand_r(&h->seed) % 8;
        if (k < 2) ae_player_set_current(h->p, NULL, NULL);
        else if (k < 4) ae_player_set_current(h->p, short_file(&h->seed), &(ae_track){.id = 1});
        else if (k < 6) ae_player_set_next(h->p, short_file(&h->seed), &(ae_track){.id = 2});
        else if (k == 6) ae_player_seek(h->p, (uint64_t)rand_r(&h->seed) % 5000);
        else { ae_player_state s; ae_player_get_state(h->p, &s); ends(h->p); }
        usleep((useconds_t)(rand_r(&h->seed) % 3000));
    }
    return NULL;
}
static void *fast_card(void *u) {
    hand *h = u;
    static float x[480 * AE_MAX_CHANNELS];
    while (!atomic_load(h->quit)) {
        if (ae_player_format_changed(h->p, NULL, NULL)) ae_player_accept_format(h->p, NULL, NULL);
        ae_player_render(h->p, x, 480);
        usleep(500);
    }
    return NULL;
}
static void lets_go_at_any_moment(void) {
    ae_player *p;
    _Atomic int quit = 0, quit_card = 0;
    ae_player_create(&(ae_player_config){.format = AE_F32, .buffer_seconds = 0.1}, &p);
    ae_player_play(p);
    hand h[3] = {{p, 1, &quit}, {p, 2, &quit}, {p, 3, &quit_card}};
    pthread_t t[3];
    for (int i = 0; i < 3; i++) pthread_create(&t[i], NULL, i < 2 ? hands : fast_card, &h[i]);
    usleep(3000000);
    atomic_store(&quit, 1);
    pthread_join(t[0], NULL);
    pthread_join(t[1], NULL);
    CHECK(ae_player_set_current(p, NULL, NULL) == AE_OK && wait_nothing(p, 2), "something is loaded");
    CHECK(opened > 200 && opened == shut, "%ld opened, %ld closed", opened, shut);
    ends(p); // discards events of tracks that ended earlier
    usleep(50000);
    CHECK(ends(p) == 0 && nothing(p), "it goes on");
    atomic_store(&quit_card, 1);
    pthread_join(t[2], NULL);
    ae_player_destroy(p);
    CHECK(opened == shut, "%ld opened, %ld closed", opened, shut);
}

// ---- Events by callback ----

static pthread_mutex_t told_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t told = PTHREAD_COND_INITIALIZER;
static int told_n;
static void tell(void *u) { (void)u; pthread_mutex_lock(&told_lock); told_n++; pthread_cond_signal(&told); pthread_mutex_unlock(&told_lock); }
static void told_not_asked(void) {
    ae_player *p;
    ae_device *d;
    ae_player_create(&(ae_player_config){.format = AE_F32, .changed = tell}, &p);
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL}, &d) == AE_OK, "null device");
    ae_player_set_current(p, open_file("g_a.flac"), &(ae_track){.id = 1});
    ae_player_set_next(p, open_file("b.wav"), &(ae_track){.id = 2});
    ae_player_play(p);
    int order[8] = {0}, n = 0, calls = 0;
    struct timespec end;
    clock_gettime(CLOCK_REALTIME, &end);
    end.tv_sec += 12;
    // This thread sleeps until the callback wakes it, and never polls.
    pthread_mutex_lock(&told_lock);
    for (bool over = false, late = false; !over && !late;) {
        while (!told_n && !late) late = pthread_cond_timedwait(&told, &told_lock, &end) != 0;
        calls += told_n;
        told_n = 0;
        pthread_mutex_unlock(&told_lock);
        ae_event e;
        while (n < 8 && ae_player_poll_event(p, &e)) { order[n++] = (int)e.type * 10 + (int)e.track; over |= e.type == AE_EVENT_ENDED; }
        pthread_mutex_lock(&told_lock);
    }
    pthread_mutex_unlock(&told_lock);
    CHECK(n == 3 && order[0] == 11 && order[1] == 12 && order[2] == 22, "%d events: %d %d %d", n, order[0], order[1], order[2]);
    CHECK(calls <= 6, "called %d times for 3 events", calls);
    ae_device_close(d);
    ae_player_destroy(p);
}

// ---- Sleeping ----

static void sleeps_when_paused(void) {
    ae_player *p;
    ae_device *d;
    ae_player_create(&(ae_player_config){.format = AE_F32, .changed = changed}, &p);
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL}, &d) == AE_OK, "null device");
    for (int round = 0; round < 4; round++) {
        if (round == 0) {} // nothing was ever played
        else if (round == 1) { ae_player_set_current(p, open_file("b.wav"), NULL); ae_player_play(p); usleep(300000); ae_player_pause(p); }
        else if (round == 2) { ae_player_seek(p, 500); } // while paused
        else { ae_player_play(p); usleep(100000); ae_player_seek(p, 60000); usleep(1200000); } // to the end of the queue
        usleep(700000);
        long a = switches();
        usleep(1000000);
        long b = switches();
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
        b = a; // the sanitizer has a thread of its own that wakes up
#endif
#endif
        CHECK(b == a, "round %d: %ld wake-ups in a second with nothing to do", round, b - a);
    }
    ae_player_state st;
    ae_player_get_state(p, &st);
    CHECK(st.ended, "not ended, at %d of %d", (int)st.position, (int)st.frames);
    ae_device_close(d);
    ae_player_destroy(p);
}

// ---- Manual mode: the position that is heard, the gain ----

static ae_player *manual(ae_format f, uint32_t rate, double buffer) {
    ae_player *p;
    CHECK(ae_player_create(&(ae_player_config){.format = f, .rate = rate, .channels = rate ? 2 : 0, .manual = 1, .buffer_seconds = buffer}, &p) == AE_OK,
        "create");
    return p;
}
static void pump(ae_player *p) { while (ae_player_pump(p)) {} }
static void heard_later(void) {
    ae_player *p = manual(AE_F64, 48000, 1);
    static double x[48000 * 2];
    ae_player_state st;
    ae_player_play(p);
    ae_player_set_current(p, open_file("c_48000_16_2.wav"), &(ae_track){.id = 1});
    pump(p);
    ae_player_render(p, x, 24000);
    ae_player_get_state(p, &st);
    CHECK(st.position == 24000, "no latency: %d", (int)st.position);
    ae_player_set_latency(p, 0.2); // the last of these samples is now heard in 0.2 s
    ae_player_render(p, x, 4800);
    ae_player_set_latency(p, 0.3);
    ae_player_get_state(p, &st);
    CHECK(st.position >= 24000 && st.position < 24000 + 480, "went back, or is not late: %d", (int)st.position); // the position never goes back
    CHECK(fabs(st.latency - 0.3) < 1e-6, "latency %g", st.latency);
    usleep(200000);
    ae_player_get_state(p, &st);
    CHECK(fabs((double)st.position - (28800 - 14400 + 9600)) < 960 || st.position == 24000, "after 0.2 s: %d", (int)st.position);
    usleep(150000);
    ae_player_get_state(p, &st);
    CHECK(st.position == 28800, "after all of it: %d", (int)st.position);
    // A seek is reported at once, not when it is heard.
    ae_player_seek(p, 1000);
    ae_player_get_state(p, &st);
    CHECK(st.position == 1000, "sought: %d", (int)st.position);
    pump(p);
    ae_player_render(p, x, 480);
    ae_player_set_latency(p, 0.05);
    ae_player_get_state(p, &st);
    CHECK(st.position >= 1000 && st.position <= 1480, "after the seek: %d", (int)st.position);
    ae_player_destroy(p);
}

static double loudest(const double *x, size_t n) { double m = 0; for (size_t i = 0; i < n; i++) m = fmax(m, fabs(x[i])); return m; }
static void gains(void) {
    static double x[48000 * 2], plain[48000 * 2];
    ae_player *p = manual(AE_F64, 48000, 1);
    ae_player_play(p);
    ae_player_set_current(p, open_file("c_48000_16_2.wav"), &(ae_track){.id = 1});
    pump(p);
    ae_player_render(p, plain, 9600);
    double top = loudest(plain, 9600 * 2);
    ae_player_destroy(p);
    // A gain that would clip is lowered until the peak fits.
    p = manual(AE_F64, 48000, 1);
    ae_player_play(p);
    ae_player_set_current(p, open_file("c_48000_16_2.wav"), &(ae_track){.id = 1, .gain_db = 40, .peak = top});
    pump(p);
    ae_player_render(p, x, 9600);
    CHECK(loudest(x, 9600 * 2) <= 1 && loudest(x, 9600 * 2) > 0.999, "peak %g with a safe gain", loudest(x, 9600 * 2));
    // Without a known peak the gain is used as given. A change during playback applies to decoded and to not yet
    // decoded music.
    ae_player_set_gain(p, &(ae_track){.id = 1, .gain_db = 0});
    pump(p);
    ae_player_render(p, x, 9600);
    ae_player_render(p, x, 9600);
    ae_output o;
    ae_player_get_output(p, &o);
    CHECK(!(o.why & AE_WHY_TRACK_GAIN), "still says that a gain is applied");
    CHECK(ae_player_set_gain(p, &(ae_track){.id = 1, .peak = -1}) == AE_ERR_ARGUMENT, "a negative peak");
    CHECK(ae_player_set_gain(p, &(ae_track){.id = 1, .peak = NAN}) == AE_ERR_ARGUMENT, "a peak that is no number");
    ae_player_destroy(p);
}

static void idle_times(void) {
    static double x[48000 * 2];
    ae_player *p = manual(AE_F64, 48000, 1);
    CHECK(ae_player_idle(p) < 0, "empty: %g", ae_player_idle(p));
    ae_player_set_current(p, open_file("s_noise_16.wav"), NULL);
    CHECK(ae_player_idle(p) == 0, "a command waits: %g", ae_player_idle(p));
    pump(p);
    CHECK(ae_player_idle(p) < 0, "paused: %g", ae_player_idle(p));
    ae_player_play(p);
    pump(p);
    double s = ae_player_idle(p);
    CHECK(s > 0.4 && s < 2, "a full second: %g", s);
    ae_player_render(p, x, 45000);
    s = ae_player_idle(p);
    CHECK(s == 0 || s < 0.01, "almost empty: %g", s);
    ae_player_destroy(p);
}

// After a seek the resampler gives the same samples as without one, apart from rounding, because its blocks start
// elsewhere.
static void sought_resampled(void) {
    static double all[200000 * 2], x[200000 * 2];
    size_t n = 0, got;
    ae_player *p = manual(AE_F64, 48000, 0.5);
    ae_player_play(p);
    ae_player_set_current(p, open_file("g_all.wav"), NULL);
    for (int quiet = 0; quiet < 4 && n < 190000;) { pump(p); got = ae_player_render(p, all + n * 2, 1000); n += got; quiet = got ? 0 : quiet + 1; }
    ae_player_destroy(p);
    for (int k = 0; k < 5; k++) {
        p = manual(AE_F64, 48000, 0.5);
        ae_player_play(p);
        ae_player_set_current(p, open_file("g_all.wav"), NULL);
        ae_player_seek(p, (uint64_t)k * 7919 + 1);
        size_t m = 0;
        for (int quiet = 0; quiet < 4 && m < 190000;) { pump(p); got = ae_player_render(p, x + m * 2, 1000); m += got; quiet = got ? 0 : quiet + 1; }
        double worst = 0;
        if (m > n) { CHECK(false, "seek %d gave %zu frames of %zu", k, m, n); break; }
        // Starting in the middle of the music means a fade of 8 ms, even for the first thing that is played.
        for (size_t i = 0; i < m; i++) if (m - i <= n) worst = fmax(worst, fabs(x[i * 2] - all[(n - m + i) * 2] * (i < 384 ? (double)(i + 1) / 384 : 1)));
        CHECK(m > 1000 && worst < 1e-10, "seek to %d: %zu frames, differs by %g", k * 7919 + 1, m, worst);
        ae_player_destroy(p);
    }
}

static void outputs(void) {
    ae_outputs *o;
    ae_result r = ae_outputs_open(changed, NULL, &o);
    if (r != AE_OK) return; // no sound system on this machine
    ae_output_info list[32];
    uint32_t n = 0, two = 0;
    double t = wall();
    CHECK(ae_outputs_list(o, list, 32, &n) == AE_OK, "list");
    CHECK(wall() - t < 3, "listing took %g s", wall() - t);
    CHECK(ae_outputs_list(o, NULL, 0, &two) == AE_OK && two == n, "%u, then %u outputs", n, two);
    int defaults = 0;
    for (uint32_t i = 0; i < n && i < 32; i++) { CHECK(list[i].id[0] && list[i].name[0], "without a name"); defaults += list[i].is_default; }
    CHECK(defaults <= 1, "%d defaults", defaults);
    CHECK(ae_outputs_list(o, list, 1, NULL) == AE_ERR_ARGUMENT, "count is NULL");
    ae_outputs_close(o);
}

// The same tone in all four channels. The two rear channels count 1.41 times as much (ITU-R BS.1770).
static void loudness_of_four(void) {
    enum { FRAMES = 96000 };
    static uint8_t w[44 + FRAMES * 8];
    double lufs[2], peak;
    for (int back = 0; back < 2; back++) {
        memcpy(w, "RIFF\x24\xb8\x0b\0WAVEfmt \x10\0\0\0\1\0\4\0\x80\xbb\0\0\0\xdc\5\0\x08\0\x10\0data\0\xb8\x0b", 44);
        int16_t *x = (int16_t *)(void *)(w + 44);
        for (int i = 0; i < FRAMES; i++) for (int c = 0; c < 4; c++) x[i * 4 + c] = c / 2 == back ? (int16_t)lrint(8000 * sin(2 * M_PI * 997 * i / 48000)) : 0;
        ae_source *s;
        CHECK(ae_source_open_memory(w, sizeof w, &s) == AE_OK && ae_source_loudness(s, &lufs[back], &peak, NULL, NULL) == AE_OK, "four channels");
        ae_source_close(s);
    }
    CHECK(fabs(lufs[1] - lufs[0] - 10 * log10(1.41)) < 0.01, "behind %.2f LUFS, in front %.2f", lufs[1], lufs[0]);
}

// Silence after music takes no longer to measure than the music, and changes nothing.
static void loudness_of_silence(void) {
    enum { RATE = 48000, SECONDS = 20 };
    static double x[RATE * 2], nothing[RATE * 2];
    for (int i = 0; i < RATE * 2; i++) x[i] = 0.1 * sin(i * 0.1);
    ae_loudness *l = ae_loudness_new(RATE, 2);
    double peak, took[2] = { 0 }, lufs[2];
    for (int quiet = 0; quiet < 2; quiet++) {
        double start = worked();
        for (int i = 0; i < SECONDS; i++) CHECK(ae_loudness_add(l, quiet ? nothing : x, RATE), "no memory");
        took[quiet] = worked() - start;
        lufs[quiet] = ae_loudness_result(l, &peak);
    }
    ae_loudness_free(l);
    CHECK(took[1] < took[0] * 3, "silence took %.1f ms, music %.1f ms", took[1] * 1e3, took[0] * 1e3);
    CHECK(fabs(lufs[1] - lufs[0]) < 0.05, "%.3f LUFS with silence, %.3f without", lufs[1], lufs[0]);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    corpus = argv[1];
    far_jumps("m_notag.mp3", 1152);
    far_jumps("q_00.aac", 1024);
    sources_stop();
    loudness_of_four();
    loudness_of_silence();
    players_do_not_wait();
    lets_go();
    lets_go_at_any_moment();
    told_not_asked();
    sleeps_when_paused();
    heard_later();
    gains();
    idle_times();
    sought_resampled();
    outputs();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
