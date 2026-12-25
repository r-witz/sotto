// Tries to make the engine send loud noise to the loudspeakers through DSD. The cards are simulated: the null backend
// of a build with -DAE_TEST, and audio_fake_card.c. No real output is ever opened.
// usage: test_dop_faults FAKE_CARD.so EMPTY_DIR [ONLY]    ONLY: the name of one test, as in main
#include "../src/audio_in.h"
#include "audio_dsd.h"
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

extern uint32_t ae_device_test_rate;
extern const char *ae_dop_test_card;
extern void (*ae_device_test_tap)(const void *, size_t, uint32_t, uint32_t);
extern void (*ae_device_test_opened)(uint32_t rate, uint32_t channels, ae_format format, int dop);
void ae_device_test_notify(ae_device *d, int type);
struct fake {
    int trouble, kinds, odd_buffer, bits, only_format, fail_prepare;
    unsigned long frames, runs, wrong, foreign, buffer;
    int opened, started;
    unsigned last;
    uint32_t seed;
};

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t dice(uint32_t n) { static uint32_t x = 77; x = x * 1664525u + 1013904223u; return (x >> 8) % n; }
static double seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

// ---------------------------------------------------------------- what the simulated card receives
static struct {
    pthread_mutex_t lock;
    bool dop, allowed;
    unsigned mark;
    unsigned long dop_frames, wrong, forbidden, opens, dop_opens, still, longest; // still: consecutive DSD frames that are all 0 or all 1
    double pcm[1 << 20], peak;
    size_t pcm_n;
} card = {.lock = PTHREAD_MUTEX_INITIALIZER};
static void on_opened(uint32_t rate, uint32_t channels, ae_format f, int dop) {
    (void)rate; (void)channels; (void)f;
    pthread_mutex_lock(&card.lock);
    card.dop = dop; card.mark = 0; card.opens++; card.dop_opens += dop != 0;
    if (dop && !card.allowed) card.forbidden++;
    pthread_mutex_unlock(&card.lock);
}
static void on_samples(const void *p, size_t n, uint32_t rate, uint32_t ch) {
    (void)rate;
    pthread_mutex_lock(&card.lock);
    if (card.dop) {
        const uint8_t *x = p;
        for (size_t i = 0; i < n; i++, x += 4 * ch) {
            bool flat = true;
            for (uint32_t c = 0; c < ch; c++) {
                if ((x[4 * c + 3] != 0x05 && x[4 * c + 3] != 0xFA) || x[4 * c + 3] == card.mark || x[4 * c]) card.wrong++;
                flat &= x[4 * c + 1] == x[4 * c + 2] && (x[4 * c + 1] == 0 || x[4 * c + 1] == 0xFF);
            }
            card.mark = x[3];
            card.still = flat ? card.still + 1 : 0;
            if (card.still > card.longest) card.longest = card.still;
        }
        card.dop_frames += n;
    } else for (size_t i = 0; i < n; i++) {
        double v = ((const float *)p)[i * ch];
        if (card.pcm_n < sizeof card.pcm / sizeof *card.pcm) card.pcm[card.pcm_n++] = v;
        if (fabs(v) > card.peak) card.peak = fabs(v);
    }
    pthread_mutex_unlock(&card.lock);
}
static void clean(bool allowed) {
    pthread_mutex_lock(&card.lock);
    card.allowed = allowed; card.wrong = card.forbidden = card.opens = card.dop_opens = card.dop_frames = card.still = card.longest = 0;
    card.pcm_n = 0; card.peak = 0;
    pthread_mutex_unlock(&card.lock);
}
#define GET(f) ({ pthread_mutex_lock(&card.lock); __typeof__(card.f) v_ = card.f; pthread_mutex_unlock(&card.lock); v_; })
#define UNTIL(c) do { bool ok_ = false; for (int i_ = 0; i_ < 4000 && !(ok_ = (c)); i_++) usleep(1000); CHECK(ok_, "does not come: %s", #c); } while (0)

static ae_player *player(void) { ae_player *p; ae_player_create(&(ae_player_config){.format = AE_F32}, &p); return p; }
static ae_device *device(ae_player *p, bool direct, bool dop) {
    ae_device *d = NULL;
    ae_result r = ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .direct = direct, .latency = 0.03, .dop = dop}, &d);
    CHECK(r == AE_OK, "open: %s", ae_result_text(r));
    return d;
}

static uint8_t **files; // kept to the end, because a player may still read any of them
static size_t files_n;
static ae_source *of(uint8_t *f, size_t n) {
    ae_source *s = NULL;
    files = realloc(files, (files_n + 1) * sizeof *files);
    files[files_n++] = f;
    CHECK(ae_source_open_memory(f, n, &s) == AE_OK, "a file");
    return s;
}
// DSD that repeats one value from frame `from` on. Before that, the bytes that audio_dsd.h makes. DSF, two channels,
// 2.8 MHz.
static ae_source *dsd_of(uint32_t frames, uint32_t from, uint8_t value) {
    size_t n;
    uint8_t *f = dsd_file(1, 1, 2822400, 2, frames, &n);
    for (uint32_t i = from; i < frames; i++) for (uint32_t c = 0; c < 2; c++) f[92 + (i / 4096 * 2 + c) * 4096 + i % 4096] = value;
    return of(f, n);
}
static ae_source *wav_of(uint32_t rate, uint32_t frames, int16_t value) {
    size_t data = frames * 4;
    uint8_t *f = calloc(1, 44 + data), *p = f;
    p = dsd_text(p, "RIFF"); p = dsd_put(p, 36 + data, 4, false); p = dsd_text(p, "WAVEfmt "); p = dsd_put(p, 16, 4, false); p = dsd_put(p, 1, 2, false);
    p = dsd_put(p, 2, 2, false); p = dsd_put(p, rate, 4, false); p = dsd_put(p, rate * 4, 4, false); p = dsd_put(p, 4, 2, false); p = dsd_put(p, 16, 2, false);
    p = dsd_text(p, "data"); p = dsd_put(p, data, 4, false);
    for (uint32_t i = 0; i < frames * 2; i++) p = dsd_put(p, (uint16_t)value, 2, false);
    return of(f, 44 + data);
}

// ---------------------------------------------------------------- the attacks

// An unfinished file: the size is right, but from frame 100,000 on every byte has the same value, 0 or 0xFF. In PCM a
// run of zeros is silence; in DSD both values are full direct voltage.
static void unfinished(void) {
    for (int way = 0; way < 4; way++) {
        uint8_t value = way & 1 ? 0xFF : 0;
        bool dop = way < 2;
        clean(dop);
        ae_player *p = player();
        ae_device *d = device(p, true, dop);
        ae_player_set_current(p, dsd_of(352800, 100000, value), &(ae_track){.id = 1});
        ae_player_play(p);
        ae_player_state s;
        UNTIL((ae_player_get_state(p, &s), s.ended));
        ae_device_close(d);
        ae_player_destroy(p);
        size_t n = GET(pcm_n), flat = 0;
        // The longest stretch beyond half of full scale on one side. The bytes of audio_dsd.h are loud noise
        // themselves.
        for (size_t i = 0, run = 0; i < n; i++) {
            run = fabs(card.pcm[i]) > 0.5 ? (run && (card.pcm[i] > 0) == (card.pcm[i - 1] > 0) ? run + 1 : 1) : 0;
            if (run > flat) flat = run;
        }
        printf(
            "unfinished: %s, bytes 0x%02x: %lu DoP frames in a row without a single change of bit (%.0f ms); PCM peak %.3f, at most %zu frames in a row beyond 0.5\n",
            dop ? "DoP" : "PCM", value, GET(longest), (double)GET(longest) / 176.4, GET(peak), flat);
        CHECK(GET(longest) <= 16, "the card is given %.0f ms of full direct voltage", (double)GET(longest) / 176.4);
        CHECK(flat < 400, "the converted file gives %.0f ms beyond half of full scale", (double)flat / 352.8);
    }
}

// The volume goes down while DSD plays. The first samples of the converted music must already have the new volume.
static void ramp(void) {
    static const char *const what[] = {"volume 0.01", "volume 0", "equaliser", "volume 0.01, PCM played before", "volume 0, PCM played before",
        "volume 0.01 and the next track is PCM", "volume 0.01 in a pause", "volume 0.01 after another output"};
    for (int way = 0; way < 8; way++) {
        clean(true);
        ae_player *p = player();
        ae_device *d = device(p, true, true);
        bool before = way >= 3;
        if (before) {
            ae_player_set_current(p, wav_of(48000, 9600, 32767), &(ae_track){.id = 9});
            ae_player_set_next(p, dsd_of(352800 * 4, 0, 0xFE), &(ae_track){.id = 1});
        } else ae_player_set_current(p, dsd_of(352800 * 4, 0, 0xFE), &(ae_track){.id = 1});
        ae_player_play(p);
        UNTIL(GET(dop_frames) > 30000);
        pthread_mutex_lock(&card.lock); card.pcm_n = 0; card.peak = 0; pthread_mutex_unlock(&card.lock);
        double want = way == 1 || way == 4 ? 0 : way == 2 ? 1 : 0.01;
        if (way == 5) ae_player_set_current(p, wav_of(48000, 96000, 32767), &(ae_track){.id = 3});
        if (way == 6) { ae_player_pause(p); usleep(50000); }
        if (way == 7) { ae_device_close(d); ae_player_set_volume(p, want); d = device(p, false, false); ae_player_play(p); }
        if (way == 2) ae_player_set_equaliser(p, (double[AE_EQ_BANDS]){-6});
        else ae_player_set_volume(p, want);
        if (way == 6) { usleep(50000); ae_player_play(p); }
        UNTIL(GET(pcm_n) > 20000);
        double peak = GET(peak);
        printf("ramp: %s: highest sample %.4f, should be at most %.4f; first samples", what[way], peak, want);
        for (int i = 0, k = 0; i < 20000 && k < 5; i++) if (card.pcm[i] != 0) { printf(" %.4f", card.pcm[i]); k++; }
        printf("\n");
        CHECK(peak <= want * 1.05 + 1e-6, "%s: %.4f", what[way], peak);
        CHECK(!GET(wrong) && !GET(forbidden), "%lu wrong frames", GET(wrong));
        ae_device_close(d);
        ae_player_destroy(p);
    }
}

// A PCM track follows a DSD track, and the user turns the volume down somewhere around the join.
static void join(void) {
    unsigned loud = 0, rounds = 0;
    double worst = 0, longest = 0;
    for (int first = 0; first < 2; first++) for (int ms = -150; ms <= 60; ms += 10, rounds++) {
        clean(true);
        ae_player *p = player();
        ae_device *d = device(p, true, true);
        ae_player_state s;
        if (first) { // PCM at full loudness was played shortly before
            ae_player_set_current(p, wav_of(48000, 9600, 32767), &(ae_track){.id = 9});
            ae_player_set_next(p, dsd_of(150000, 0, 0x55), &(ae_track){.id = 1});
            ae_player_play(p);
            UNTIL((ae_player_get_state(p, &s), s.track == 1));
        } else { ae_player_set_current(p, dsd_of(150000, 0, 0x55), &(ae_track){.id = 1}); ae_player_play(p); }
        ae_player_set_next(p, wav_of(48000, 24000, 32767), &(ae_track){.id = 2});
        UNTIL((ae_player_get_state(p, &s), s.track != 1 || s.position > 60000));
        ae_player_get_state(p, &s);
        double wait = (150000 - (double)s.position) / 352800 + ms * 1e-3;
        if (wait > 0) usleep((unsigned)(wait * 1e6));
        pthread_mutex_lock(&card.lock);
        ae_player_set_volume(p, 0.001);
        bool still = card.dop;
        size_t from = card.pcm_n;
        pthread_mutex_unlock(&card.lock);
        UNTIL(GET(pcm_n) > from + 5000);
        size_t over = 0;
        double peak = 0;
        for (size_t i = from; i < from + 5000; i++) { double v = fabs(card.pcm[i]); over += v > 0.0011; peak = fmax(peak, v); }
        if (still && over) { loud++; worst = fmax(worst, peak); longest = fmax(longest, (double)over / 48); }
        ae_device_close(d);
        ae_player_destroy(p);
    }
    printf("join: volume 0.001 set while the card was open for DoP: too loud in %u of %u rounds, highest sample %.3f, at most %.1f ms\n", loud, rounds, worst,
        longest);
    CHECK(!loud, "%u rounds too loud", loud);
}

// Every error that a card can return, given to the thread that writes DoP. The fake card checks every frame.
static _Atomic int lost;
static void on_lost(void *u) { (void)u; atomic_store(&lost, 1); }
static void troubles(const char *so) {
    void *lib = dlopen(so, RTLD_NOW | RTLD_LOCAL);
    struct fake *f = lib ? dlsym(lib, "fake") : NULL;
    CHECK(f, "%s", dlerror());
    if (!f) return;
    unsigned long all = 0, broke = 0, gone = 0;
    static const int formats[] = {10, 32, 6};
    for (int round = 0; round < 240; round++) {
        uint32_t seed = f->seed;
        *f = (struct fake){ .trouble = (int)dice(60),
            .kinds = round % 3 ? (int)dice(32) : (int)dice(128),
            .bits = 24 + 8 * (int)dice(2),
            .only_format = formats[dice(3)],
            .seed = seed + 1 };
        ae_player *p = player();
        ae_player_dop(p, AE_DOP_ON);
        uint32_t ch = 1 + dice(6);
        size_t n;
        uint8_t *bytes = dsd_file((int)dice(3), 5, 2822400, ch, 40000 + dice(9), &n);
        ae_player_set_current(p, of(bytes, n), &(ae_track){.id = 5});
        ae_player_play(p);
        uint32_t r, c;
        for (int i = 0; i < 2000 && !ae_player_format_changed(p, &r, &c); i++) usleep(200);
        CHECK(ae_player_accept_as(p, r, c, r, c, true) == AE_OK, "accept");
        atomic_store(&lost, 0);
        ae_dop_card *k = ae_dop_open(lib, "hw:CARD=none,DEV=0", r / 2, c, 0.01 + dice(100) * 1e-4, p, on_lost, NULL);
        CHECK(k, "round %d: does not open", round);
        if (k) {
            for (int again = 0; again < 3; again++) {
                if (!ae_dop_start(k)) break;
                usleep(3000 + dice(30000));
                if (dice(2)) ae_player_pause(p); else ae_player_play(p);
                usleep(dice(9000));
                ae_dop_stop(k);
            }
            ae_dop_close(k);
        }
        CHECK(!f->wrong && !f->opened, "round %d: %lu wrong frames of %lu, %d open", round, f->wrong, f->frames, f->opened);
        all += f->frames; broke += f->runs; gone += (unsigned long)atomic_load(&lost);
        ae_player_destroy(p);
    }
    *f = (struct fake){.bits = 24, .odd_buffer = 1, .seed = 1};
    ae_player *p = player();
    CHECK(!ae_dop_open(lib, "hw:CARD=none,DEV=0", 176400, 2, 0.02, p, on_lost, NULL), "a buffer that is odd");
    f->odd_buffer = 0; f->bits = 16;
    CHECK(!ae_dop_open(lib, "hw:CARD=none,DEV=0", 176400, 2, 0.02, p, on_lost, NULL), "16 real bits");
    CHECK(!f->opened, "left open");
    ae_player_destroy(p);
    printf("troubles: %lu frames, started %lu times, lost %lu times\n", all, broke, gone);
}

// Another card has the name now, or the card cannot be identified.
static void names(const char *dir) {
    char conf[4200];
    snprintf(conf, sizeof conf, "%s/asound.conf", dir);
    FILE *f = fopen(conf, "w");
    if (!f) { CHECK(false, "cannot write %s", conf); return; }
    fprintf(f, "ctl.hw { @args [ CARD ] @args.CARD { type string } type hw card $CARD }\n"
        "pcm.hw { @args [ CARD DEV ] @args.CARD { type string } @args.DEV { type integer default 0 } type null }\n");
    fclose(f);
    setenv("ALSA_CONFIG_PATH", conf, 1); // from here on ALSA knows no real card
    static const struct { const char *was, *now, *text; bool may; } way[] = {{"A DAC at usb-1", "A DAC at usb-1", "the same", true},
        {"A DAC at usb-1", "Another at usb-1", "another one", false}, {"A DAC at usb-1", "", "nobody can say which", false},
        {"", "", "it was not known when it was allowed, and is not known now", false}, {NULL, "", "asked for without a card, and not known", false}};
    for (int i = 0; i < 5; i++) {
        clean(way[i].may);
        ae_dop_test_card = way[i].now;
        ae_player *p = player();
        ae_device *d = NULL;
        ae_result r = ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_ALSA, .name = "hw:CARD=nobody,DEV=0", .direct = 1, .latency = 0.03, .dop = 1,
            .dop_card = way[i].was}, &d);
        CHECK(r == AE_OK, "open: %s", ae_result_text(r));
        if (r != AE_OK) { ae_player_destroy(p); continue; }
        ae_player_set_current(p, dsd_of(352800 * 4, 0, 0x55), &(ae_track){.id = 1});
        ae_player_play(p);
        for (int k = 0; k < 400 && !GET(opens); k++) usleep(1000);
        usleep(100000);
        printf("names: %s: opened for DoP %lu times\n", way[i].text, GET(dop_opens));
        CHECK((GET(dop_opens) > 0) == way[i].may, "%s: DoP %s", way[i].text, way[i].may ? "is not given" : "is given");
        ae_device_close(d);
        ae_player_destroy(p);
    }
    ae_dop_test_card = NULL;
}

// How loud is DoP when a converter that does not know it plays it as PCM? Full scale is 0 dB.
static void loudness(void) {
    enum { N = 1 << 16 };
    static double x[N];
    for (int music = 0; music < 2; music++) {
        uint8_t mark = 0x05, out[4], in[2];
        double peak = 0, sum = 0, low = 0;
        for (int i = 0; i < N; i++) {
            in[0] = music ? dsd_byte(1, 0, 2 * (uint64_t)i) : 0x69; in[1] = music ? dsd_byte(1, 0, 2 * (uint64_t)i + 1) : 0x69;
            ae_dop_pack(in, 1, 1, AE_DOP_HIGH_IN_32, &mark, out);
            x[i] = (int32_t)((uint32_t)out[0] | (uint32_t)out[1] << 8 | (uint32_t)out[2] << 16 | (uint32_t)out[3] << 24) / 2147483648.0;
            if (fabs(x[i]) > peak) peak = fabs(x[i]);
            sum += x[i] * x[i];
        }
        // roughly the part below 22 kHz of 88
        for (int i = 4; i < N; i++) { double m = (x[i] + 2 * x[i - 1] + 2 * x[i - 2] + 2 * x[i - 3] + x[i - 4]) / 8; low += m * m; }
        printf("loudness: DoP taken for PCM, %s: peak %.1f dB, all %.1f dB, about what can be heard %.1f dB\n", music ? "random bytes" : "silence",
            20 * log10(peak), 10 * log10(sum / N), 10 * log10(low / N + 1e-30));
    }
}

// Headers with hostile values. Reads beyond the end show only with the address sanitizer.
static void heads(double length) {
    static const uint64_t odd[] = { 0, 1, 2, 3, 7, 8, 9, 255, 256, 4095, 4096, 4097, 65535, 65536, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 1ull << 50,
        (1ull << 50) + 1, 1ull << 61, 1ull << 63, ~0ull, ~0ull - 7, ~0ull - 11, ~0ull - 4096 };
    static uint8_t out[8192 * 256];
    static double pcm[1024 * 256];
    unsigned long tried = 0, opened = 0, dsd = 0;
    for (double end = seconds() + length; seconds() < end; tried++) {
        int kind = (int)dice(3);
        size_t n, got;
        uint32_t ch = 1 + dice(6);
        uint8_t *f = dsd_file(kind, 3, 2822400u << dice(4), ch, 1 + dice(20000), &n);
        size_t head = kind == 2 ? 140 : 92;
        for (int k = 1 + (int)dice(3); k > 0; k--) {
            uint64_t v = odd[dice(sizeof odd / sizeof *odd)];
            if (kind != 2) {
                static const uint8_t at[][2] = { { 4, 8 }, { 12, 8 }, { 20, 8 }, { 32, 8 }, { 40, 4 }, { 44, 4 }, { 48, 4 }, { 52, 4 }, { 56, 4 }, { 60, 4 },
                    { 64, 8 }, { 72, 4 }, { 84, 8 } };
                const uint8_t *a = at[dice(13)]; dsd_put(f + a[0], v, a[1], false);
            } else if (dice(5) == 0) {
                uint8_t *c = memmem(f, head < n ? head : n, "CMPR", 4);
                if (c && c + 16 < f + n) memcpy(c + 12, "DST ", 4);
            } else {
                size_t at = 4 + dice((uint32_t)head - 12);
                int size = 1 << dice(4);
                if (at + 8 < n) dsd_put(f + at, v, size, true);
            }
        }
        if (dice(3) == 0) n = 1 + dice((uint32_t)n); // cut short
        uint8_t *whole = malloc(n); // an exact allocation, so that the sanitizer sees a read one byte beyond it
        memcpy(whole, f, n);
        free(f);
        ae_source *s = NULL;
        if (ae_source_open_memory(whole, n, &s) == AE_OK) {
            opened++;
            ae_info i;
            ae_source_info(s, &i);
            CHECK(i.channels && i.channels <= AE_MAX_CHANNELS && i.rate, "%u channels, %u Hz", i.channels, i.rate);
            bool has = ae_source_has_dsd(s);
            dsd += has;
            if (has) CHECK(i.frames_exact && i.frames * i.channels <= n, "more DSD than the file has");
            for (int k = 0; k < 12; k++) {
                uint64_t at = dice(3) ? dice(30000) : odd[dice(25)];
                if (dice(3) == 0) ae_source_seek(s, at);
                if (has && dice(2)) { got = 0; ae_source_read_dsd(s, out, 1 + dice(8192), &got); }
                else ae_source_read(s, pcm, 1 + dice(1024), AE_F64, &got);
            }
        }
        ae_source_close(s);
        free(whole);
    }
    printf("heads: %lu files, %lu open, %lu with DSD\n", tried, opened, dsd);
}

// Permission for DoP comes and goes while the sound thread fills its buffer, and cards come and go.
static void storm(double length) {
    clean(true);
    unsigned long rounds = 0;
    ae_player *p = player();
    ae_device *d = device(p, true, true);
    for (double end = seconds() + length; seconds() < end; rounds++) {
        switch (dice(13)) {
            case 0: case 1: ae_player_set_current(p, dsd_of(1 + dice(90000), 0, 0x55), &(ae_track){.id = 1 + dice(99)}); break;
            case 2: ae_player_set_current(p, wav_of(dice(2) ? 176400 : 48000, 1 + dice(20000), 9999), &(ae_track){.id = 1 + dice(99)}); break;
            case 3:
                ae_player_set_next(p, dice(2) ? dsd_of(1 + dice(90000), 0, 0x55) : wav_of(352800, 1 + dice(20000), 9999), &(ae_track){ .id = 1 + dice(99) });
                break;
            case 4: ae_player_dop(p, (ae_dop)dice(3)); break;
            case 5: ae_player_set_volume(p, dice(2) ? 1 : 0.3); break;
            case 6: ae_player_seek(p, dice(99999)); break;
            case 7: ae_player_pause(p); break;
            case 8: ae_device_test_notify(d, 1 + (int)dice(2)); break;
            case 9: {
                bool dop = dice(2);
                ae_device_close(d);
                pthread_mutex_lock(&card.lock);
                card.allowed = dop;
                pthread_mutex_unlock(&card.lock);
                d = device(p, dop || dice(2), dop);
                break;
            }
            default: ae_player_play(p);
        }
        usleep(dice(4) ? dice(2000) : dice(40000));
    }
    ae_device_close(d);
    ae_player_destroy(p);
    CHECK(!GET(wrong) && !GET(forbidden), "%lu wrong frames, opened %lu times where it is forbidden", GET(wrong), GET(forbidden));
    printf("storm: %lu steps, %lu frames of DoP, %lu cards, %lu for DoP\n", rounds, GET(dop_frames), GET(opens), GET(dop_opens));
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *only = argc > 3 ? argv[3] : "";
    setvbuf(stdout, NULL, _IOLBF, 0);
    ae_device_test_tap = on_samples;
    ae_device_test_opened = on_opened;
#define RUN(name, call) if (!*only || !strcmp(only, name)) call
    RUN("loudness", loudness());
    RUN("ramp", ramp());
    RUN("join", join());
    RUN("unfinished", unfinished());
    RUN("troubles", troubles(argv[1]));
    RUN("heads", heads(20));
    RUN("storm", storm(30));
    RUN("names", names(argv[2]));
    printf("test_audio_dop_faults: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
