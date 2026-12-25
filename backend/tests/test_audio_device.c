// Tests sound cards that disappear, change or are interrupted, on miniaudio's silent null device. The test sends the
// notifications that the system would send; whether miniaudio delivers them on real systems is not tested here. Built
// with -DAE_TEST.
// usage: test_device TONES_DIR
#include "../src/audio.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern uint32_t ae_device_test_rate;
extern void (*ae_device_test_tap)(const void *, size_t, uint32_t, uint32_t);
extern _Atomic int ae_device_test_stalled;
void ae_device_test_notify(ae_device *d, int type);
enum { STOPPED = 1, REROUTED, BEGAN, ENDED };
static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double h[4], worst;
static _Atomic long heard;
static _Atomic uint32_t rate_now;
static uint32_t last_rate;
static ae_device *_Atomic dies; // this card disappears as soon as it asks for samples
static void tap(const void *p, size_t n, uint32_t rate, uint32_t channels) {
    const float *x = p;
    ae_device *card = atomic_exchange(&dies, NULL);
    if (card) ae_device_test_notify(card, STOPPED);
    if (rate != last_rate) memset(h, 0, sizeof h);
    last_rate = rate;
    atomic_store(&rate_now, rate);
    for (size_t i = 0; i < n; i++) {
        double v = x[i * channels], d = v - 4 * h[0] + 6 * h[1] - 4 * h[2] + h[3];
        worst = fmax(worst, fabs(d));
        h[3] = h[2]; h[2] = h[1]; h[1] = h[0]; h[0] = v;
        if (v != 0) atomic_fetch_add(&heard, 1);
    }
}
static uint64_t position(ae_player *p) { ae_player_state s; ae_player_get_state(p, &s); return s.position; }
static int playing(ae_player *p) { ae_player_state s; ae_player_get_state(p, &s); return s.playing; }
static ae_device_event wait_event(ae_device *d) {
    ae_device_event e = AE_DEVICE_NOTHING;
    for (int i = 0; i < 1000 && !(e = ae_device_poll_event(d)); i++) usleep(1000);
    return e;
}
static bool sounds(void) {
    long a = atomic_load(&heard);
    for (int i = 0; i < 1000; i++) { usleep(1000); if (atomic_load(&heard) > a + 500) return true; } return false;
}

// Everything at once: the app skips through tracks of several rates while cards come, go and change, and closes the
// output in between.
static _Atomic int storm;
static void *signs(void *u) {
    static const int all[] = {STOPPED, REROUTED, BEGAN, ENDED, REROUTED};
    for (unsigned i = 0; atomic_load(&storm); i++) { ae_device_test_notify(u, all[i * 7 % 5]); usleep(1000 + i * 977 % 9000); }
    return NULL;
}
static uint32_t dice(uint32_t n) { static uint32_t x = 1; x = x * 1664525u + 1013904223u; return (x >> 8) % n; }
static void storms(const char *dir) {
    static const char *const names[] = {"soft.flac", "soft.opus", "soft.wav", "soft.mp3"};
    static const uint32_t rates[] = {0, 44100, 48000, 96000};
    char path[4096];
    ae_player *p;
    ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
    for (int round = 0; round < 30; round++) {
        ae_device *d = NULL;
        pthread_t t;
        ae_result r = ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.02}, &d);
        CHECK(r == AE_OK, "open: %s", ae_result_text(r));
        if (r != AE_OK) break;
        atomic_store(&storm, 1);
        pthread_create(&t, NULL, signs, d);
        for (int i = 0; i < 30; i++) {
            ae_source *s = NULL;
            uint32_t what = dice(8);
            snprintf(path, sizeof path, "%s/%s", dir, names[dice(4)]);
            if (what < 3) ae_source_open_path(path, &s);
            if (what < 2 && s) ae_player_set_current(p, s, &(ae_track){.id = 1});
            else if (what == 2) ae_player_set_next(p, s, &(ae_track){.id = 2});
            else if (what == 3) ae_player_seek(p, dice(200000));
            else if (what == 4) ae_player_pause(p);
            else if (what == 5) ae_device_rest(d, (int)dice(2));
            else ae_player_play(p);
            usleep(dice(4) ? dice(3000) : dice(20000));
        }
        atomic_store(&storm, 0);
        pthread_join(t, NULL);
        if (round & 1) ae_device_test_notify(d, round & 2 ? STOPPED : REROUTED); // closed right after the notification
        ae_device_close(d);
        ae_device_test_rate = rates[dice(4)];
    }
    // After all that, the player must play to the end as if nothing had happened.
    ae_device *d = NULL;
    ae_source *s = NULL;
    ae_device_test_rate = 0;
    snprintf(path, sizeof path, "%s/soft.flac", dir);
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.02}, &d) == AE_OK, "opening after the storm");
    CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
    if (!d || !s) return;
    ae_info info;
    ae_source_info(s, &info);
    ae_player_set_next(p, NULL, NULL);
    ae_player_set_current(p, s, &(ae_track){.id = 9});
    ae_player_seek(p, info.frames - 8000);
    ae_player_play(p);
    ae_player_state st = {0};
    for (int i = 0; i < 3000 && !(st.ended && st.track == 9); i++) { usleep(1000); ae_player_get_state(p, &st); }
    CHECK(st.ended && st.track == 9 && st.position == info.frames, "track %d at %llu", (int)st.track, (unsigned long long)st.position);
    ae_device_close(d);
    ae_player_destroy(p);
}

// The limits of one card are forgotten with that card. A player with a fixed rate keeps that rate on every card.
static void cards_differ(const char *dir) {
    char path[4096];
    snprintf(path, sizeof path, "%s/soft.flac", dir); // 44100 Hz
    for (int fixed = 0; fixed < 2; fixed++) {
        ae_player *p;
        ae_player_create(&(ae_player_config){.format = AE_F32, .rate = fixed ? 48000 : 0, .channels = fixed ? 2 : 0}, &p);
        for (int k = 0; k < 4; k++) { // odd cards support only 48000; the last two are opened in the middle of a track
            ae_device *d = NULL;
            ae_source *s = NULL;
            ae_device_test_rate = k & 1 ? 48000 : 0;
            CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.02}, &d) == AE_OK, "open");
            if (!d) return;
            if (k < 2) { ae_source_open_path(path, &s); ae_player_set_current(p, s, &(ae_track){.id = 1}); }
            ae_player_play(p);
            CHECK(sounds(), "nothing is heard");
            uint32_t want = fixed || k & 1 ? 48000 : 44100;
            ae_output o = {0};
            for (int i = 0; i < 500 && o.rate != want; i++) { usleep(1000); ae_player_get_output(p, &o); }
            CHECK(o.rate == want && !!(o.why & AE_WHY_RESAMPLED) == (want == 48000), "card %d, fixed %d: plays at %u, why 0x%x", k, fixed, o.rate, o.why);
            ae_device_test_notify(d, REROUTED); // reopens the same card
            CHECK(wait_event(d) == AE_DEVICE_CHANGED && sounds() && ae_device_error(d) == AE_OK, "card %d, fixed %d: does not go on", k, fixed);
            ae_device_close(d);
            ae_player_seek(p, 0);
        }
        ae_player_destroy(p);
    }
    ae_device_test_rate = 0;
}

// A card that disappears while it is being started must be reported as lost.
static void dies_at_once(const char *dir) {
    char path[4096];
    ae_player *p;
    ae_device *d;
    ae_source *s;
    snprintf(path, sizeof path, "%s/soft.flac", dir);
    ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
    CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
    ae_player_set_current(p, s, &(ae_track){.id = 1});
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.02}, &d) == AE_OK, "open");
    int told = 0;
    for (int k = 0; k < 200; k++) {
        atomic_store(&dies, d);
        ae_player_seek(p, 0);
        ae_player_play(p);
        if (wait_event(d) != AE_DEVICE_LOST) break;
        told += !playing(p);
    }
    atomic_store(&dies, NULL);
    CHECK(told == 200, "noticed only %d times", told);
    ae_device_close(d);
    ae_player_destroy(p);
}

// Measures how long it takes to close or change an output. No play or pause by the app may be lost in that time.
static double ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
static _Atomic int pressing;
static _Atomic long pressed;
static void *presses(void *u) { while (atomic_load(&pressing)) { ae_player_play(u); atomic_fetch_add(&pressed, 1); usleep(500); } return NULL; }
static double longest;
static void closing(const char *dir) {
    enum { PLAYS, PAUSED, GONE, STALLED, PRESSED, KINDS };
    static const char *const names[KINDS] = {"plays", "is paused", "is gone", "asks for no more", "gets a press on play"};
    char path[4096];
    snprintf(path, sizeof path, "%s/soft.flac", dir);
    ae_player *p;
    ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
    for (int k = 0; k < KINDS * 6; k++) {
        int kind = k % KINDS;
        ae_device *d;
        ae_source *s;
        pthread_t t;
        CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
        ae_player_set_current(p, s, &(ae_track){.id = 1});
        CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.06}, &d) == AE_OK, "open");
        memset(h, 0, sizeof h);
        worst = 0;
        ae_player_play(p);
        CHECK(sounds(), "nothing is heard");
        if (kind == PAUSED || kind == PRESSED) { ae_player_pause(p); if (k >= KINDS) usleep(200000); }
        if (kind == GONE) ae_device_test_notify(d, STOPPED);
        if (kind == GONE || kind == STALLED) atomic_store(&ae_device_test_stalled, 1);
        if (kind == PRESSED) {
            long before = atomic_load(&pressed);
            atomic_store(&pressing, 1);
            pthread_create(&t, NULL, presses, p);
            while (atomic_load(&pressed) == before) usleep(100);
        }
        double start = ms_now();
        ae_device_close(d);
        double took = ms_now() - start;
        longest = fmax(longest, took);
        CHECK(took < 400, "an output that %s was closed after %.0f ms", names[kind], took);
        CHECK(kind == GONE || kind == STALLED || (worst < 0.01 && fabs(h[0]) < 1e-4), "an output that %s: a click of %g, cut off at %g",
            names[kind], worst, h[0]);
        atomic_store(&ae_device_test_stalled, 0);
        if (kind == PRESSED) { atomic_store(&pressing, 0); pthread_join(t, NULL); }
        CHECK(kind == GONE || playing(p) == (kind != PAUSED), "an output that %s: closing it changed what plays", names[kind]);
        ae_player_pause(p);
    }
    for (int k = 0; k < 20; k++) { // pause while the system switches to another output
        ae_device *d;
        ae_source *s;
        CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
        ae_player_set_current(p, s, &(ae_track){.id = 1});
        CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.06}, &d) == AE_OK, "open");
        ae_player_play(p);
        CHECK(sounds(), "nothing is heard");
        ae_device_test_notify(d, REROUTED);
        usleep((useconds_t)k * 3000);
        ae_player_pause(p);
        CHECK(wait_event(d) == AE_DEVICE_CHANGED, "no event");
        usleep(5000);
        CHECK(!playing(p), "it plays on after a pause %d ms after the change", k * 3);
        ae_device_close(d);
    }
    ae_player_destroy(p);
}

// The next track has another rate, and play is pressed again and again. The card must change as soon as the old sound
// has left it.
static void changes_at_once(const char *dir) {
    char path[4096];
    double slowest = 0;
    ae_player *p;
    ae_device *d;
    ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.06}, &d) == AE_OK, "open");
    for (int k = 0; k < 11; k++) {
        ae_source *s;
        uint32_t want = k & 1 ? 48000 : 44100;
        snprintf(path, sizeof path, "%s/%s", dir, k & 1 ? "soft.opus" : "soft.flac");
        CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
        double start = ms_now();
        ae_player_set_current(p, s, &(ae_track){.id = 1});
        for (int i = 0; i < 30; i++) { ae_player_play(p); usleep(1000); }
        for (int i = 0; i < 3000 && atomic_load(&rate_now) != want; i++) usleep(1000);
        if (k) slowest = fmax(slowest, ms_now() - start);
        CHECK(sounds() && atomic_load(&rate_now) == want, "the card runs at %u", atomic_load(&rate_now));
    }
    CHECK(slowest < 500, "a card changed its rate after %.0f ms", slowest);
    ae_device_close(d);
    ae_player_destroy(p);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    alarm(300); // a hang counts as a failure
    char path[4096];
    ae_device_test_tap = tap;
    for (int round = 0; round < 3; round++) {
        ae_player *p;
        ae_device *d;
        ae_source *s;
        ae_device_test_rate = round == 1 ? 48000 : 0; // round 1: the card does not support the rate of the file
        ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
        snprintf(path, sizeof path, "%s/soft.flac", argv[1]);
        CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
        ae_player_set_current(p, s, &(ae_track){.id = 1});
        CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.02}, &d) == AE_OK, "open");
        ae_player_play(p);
        CHECK(sounds(), "nothing is heard");
        ae_output o;
        ae_player_get_output(p, &o);
        CHECK(o.rate == (round == 1 ? 48000u : 44100u) && atomic_load(&rate_now) == o.rate, "the card runs at %u, the player at %u", atomic_load(&rate_now),
            o.rate);
        CHECK(!!(o.why & AE_WHY_RESAMPLED) == (round == 1), "why 0x%x", o.why);
        // Unplugged.
        ae_device_test_notify(d, STOPPED);
        CHECK(wait_event(d) == AE_DEVICE_LOST, "no event");
        CHECK(!playing(p), "still playing");
        uint64_t at = position(p);
        usleep(30000);
        CHECK(position(p) == at, "the place moved while nothing was heard");
        memset(h, 0, sizeof h); // the sound was cut off; from here on it must fade in
        ae_player_play(p);
        CHECK(sounds(), "nothing is heard after playing again");
        CHECK(position(p) >= at && position(p) < at + 44100, "went from %llu to %llu", (unsigned long long)at, (unsigned long long)position(p));
        // A phone call.
        ae_device_test_notify(d, BEGAN);
        CHECK(wait_event(d) == AE_DEVICE_INTERRUPTED && !playing(p), "the interruption");
        at = position(p);
        ae_device_test_notify(d, ENDED);
        CHECK(wait_event(d) == AE_DEVICE_AVAILABLE && !playing(p), "the end of the interruption");
        CHECK(position(p) == at, "the place moved");
        ae_player_seek(p, 20000);
        ae_player_play(p);
        CHECK(sounds(), "nothing is heard after the interruption");
        // Another output with another rate, in the middle of the track.
        ae_device_test_rate = round == 1 ? 44100 : 48000;
        at = position(p);
        ae_device_test_notify(d, REROUTED);
        CHECK(wait_event(d) == AE_DEVICE_CHANGED, "no event");
        CHECK(sounds() && playing(p), "nothing is heard on the other output");
        for (int i = 0; i < 500 && atomic_load(&rate_now) != ae_device_test_rate; i++) usleep(1000);
        ae_player_get_output(p, &o);
        CHECK(o.rate == ae_device_test_rate && atomic_load(&rate_now) == o.rate, "the card runs at %u, the player at %u", atomic_load(&rate_now), o.rate);
        CHECK(position(p) + 4410 >= at && position(p) < at + 44100, "went from %llu to %llu", (unsigned long long)at, (unsigned long long)position(p));
        // The next track, and closing in the middle of it.
        CHECK(ae_player_set_current(p, NULL, NULL) == AE_OK, "letting go");
        snprintf(path, sizeof path, "%s/soft.opus", argv[1]);
        CHECK(ae_source_open_path(path, &s) == AE_OK, "%s", path);
        ae_player_set_current(p, s, &(ae_track){.id = 2});
        ae_player_play(p);
        CHECK(sounds(), "nothing is heard of the next track");
        CHECK(!ae_device_finished(d) && ae_device_error(d) == AE_OK, "the device stopped");
        ae_device_close(d);
        CHECK(playing(p), "closing the device stopped the player");
        ae_player_destroy(p);
    }
    double loudest = worst; // a card that disappears causes a click that cannot be avoided
    cards_differ(argv[1]);
    dies_at_once(argv[1]);
    storms(argv[1]);
    closing(argv[1]);
    changes_at_once(argv[1]);
    worst = loudest;
    CHECK(worst < 0.01, "a click of %g", worst);
    printf("%d checks, %d failures; loudest click %.5f where 0.01 counts as one; the longest closing %.0f ms\n", checks, failures, worst, longest);
    return failures != 0;
}
