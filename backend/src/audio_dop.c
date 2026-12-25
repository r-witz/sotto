// Sends DSD to a sound card unconverted, as DoP 1.1, directly through ALSA and without miniaudio. Also asks ALSA what a
// card is and can do.
//
// A card that is open here gets DoP and nothing else, from the first frame to the last. It starts when its buffer is
// full, stops by itself when it runs dry, and gets DSD silence in a pause. A card that does not accept exactly what is
// asked for is not opened.
#include "audio_in.h"
#include <stdlib.h>

// Packs DSD as DoP 1.1. Each sample is 24 bits: a mark on top, then 16 bits of DSD with the oldest first. The mark
// alternates between 0x05 and 0xFA from frame to frame; *mark is the next one to use. dsd holds two bytes per channel
// for each DoP frame.
void ae_dop_pack(const uint8_t *dsd, size_t frames, uint32_t channels, ae_dop_width width, uint8_t *mark, uint8_t *out) {
    for (size_t i = 0; i < frames; i++, *mark ^= 0xFF, dsd += 2 * channels) for (uint32_t c = 0; c < channels; c++) {
        if (width == AE_DOP_HIGH_IN_32) *out++ = 0;
        *out++ = dsd[channels + c];
        *out++ = dsd[c];
        *out++ = *mark;
        if (width == AE_DOP_LOW_IN_32) *out++ = (uint8_t)(*mark & 0x80 ? 0xFF : 0); // extends the sign, as in any 24-bit sample
    }
}

#ifndef AE_NO_THREADS
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#if defined __linux__ && !defined __ANDROID__
#define DOP_ALSA
#include <dlfcn.h>
#endif

#ifdef AE_TEST
int ae_dop_test_way; // 1, 2 or 3: the card takes only S32_LE, S24_3LE or S24_LE
const char *ae_test_cards = "/proc/asound";
const char *ae_dop_test_card; // what ae_alsa_card answers, instead of asking ALSA
#endif
// The ALSA functions used here, each without its prefix snd_pcm_. They are looked up at run time, so the library does
// not link to ALSA.
#define FUNCTIONS(F) F(open, int, (void **, const char *, int, int)) F(close, int, (void *)) F(nonblock, int, (void *, int)) F(prepare, int, (void *)) \
    F(drop, int, (void *)) F(delay, int, (void *, long *)) F(writei, long, (void *, const void *, unsigned long)) \
    F(hw_params_malloc, int, (void **)) F(hw_params_free, void, (void *)) F(hw_params_any, int, (void *, void *)) F(hw_params, int, (void *, void *)) \
    F(hw_params_set_rate_resample, int, (void *, void *, unsigned)) F(hw_params_set_access, int, (void *, void *, int)) \
    F(hw_params_set_format, int, (void *, void *, int)) F(hw_params_set_channels, int, (void *, void *, unsigned)) \
    F(hw_params_set_rate, int, (void *, void *, unsigned, int)) F(hw_params_set_period_size_near, int, (void *, void *, unsigned long *, int *)) \
    F(hw_params_set_buffer_size_near, int, (void *, void *, unsigned long *)) F(hw_params_get_sbits, int, (const void *)) \
    F(hw_params_test_format, int, (void *, void *, int)) F(hw_params_get_rate_max, int, (const void *, unsigned *, int *)) \
    F(hw_params_get_period_size, int, (const void *, unsigned long *, int *)) F(hw_params_get_buffer_size, int, (const void *, unsigned long *)) \
    F(sw_params_malloc, int, (void **)) F(sw_params_free, void, (void *)) F(sw_params_current, int, (void *, void *)) F(sw_params, int, (void *, void *)) \
    F(sw_params_set_start_threshold, int, (void *, void *, unsigned long)) F(sw_params_set_stop_threshold, int, (void *, void *, unsigned long))

#define F(name, result, args) result (*name) args;
typedef struct { FUNCTIONS(F) } functions;
#undef F
struct ae_dop_card {
    ae_player *p;
    void *pcm; // NULL: a test card that only keeps time
    functions alsa;
    uint32_t rate, channels; // rate: DoP frames per second
    unsigned long period;    // frames
    ae_dop_width width;
    uint8_t mark, *dsd, *out;
    void (*lost)(void *);
    void *user;
    pthread_t thread;
    bool runs;
    _Atomic int quit;
};

#ifdef DOP_ALSA
// Tries one sample format. False unless the card accepts exactly this format, rate and number of channels.
static bool set_up(ae_dop_card *c, void *hw, void *sw, int format, double latency) {
    unsigned long buffer = (unsigned long)(latency * c->rate), period = buffer / 2;
    void *pcm = c->pcm;
    return c->alsa.hw_params_any(pcm, hw) >= 0 && c->alsa.hw_params_set_rate_resample(pcm, hw, 0) >= 0
        && c->alsa.hw_params_set_access(pcm, hw, 3) >= 0 // SND_PCM_ACCESS_RW_INTERLEAVED
        && c->alsa.hw_params_set_format(pcm, hw, format) >= 0 && c->alsa.hw_params_set_channels(pcm, hw, c->channels) >= 0
        && c->alsa.hw_params_set_rate(pcm, hw, c->rate, 0) >= 0
        && c->alsa.hw_params_set_period_size_near(pcm, hw, &period, NULL) >= 0 && c->alsa.hw_params_set_buffer_size_near(pcm, hw, &buffer) >= 0
        && c->alsa.hw_params(pcm, hw) >= 0
        && c->alsa.hw_params_get_sbits(hw) >= 24 // with fewer real bits the marks would arrive, but not all of the music
        && c->alsa.hw_params_get_period_size(hw, &c->period, NULL) >= 0 && c->alsa.hw_params_get_buffer_size(hw, &buffer) >= 0
        && c->period && c->period <= buffer
        && buffer % 2 == 0 // a card that overruns repeats frames from one buffer ago: the marks still alternate
        && c->alsa.sw_params_current(pcm, sw) >= 0 && c->alsa.sw_params_set_start_threshold(pcm, sw, buffer) >= 0
        && c->alsa.sw_params_set_stop_threshold(pcm, sw, buffer) >= 0 && c->alsa.sw_params(pcm, sw) >= 0;
}

static bool load(functions *f, void *lib) {
#define F(n, result, args) if (!(*(void **)&f->n = dlsym(lib, "snd_pcm_" #n))) return false;
    FUNCTIONS(F)
#undef F
    return true;
}
// Opens a card without waiting when another program holds it, and without ALSA's own conversions and volume control.
// The flags are SND_PCM_NONBLOCK and SND_PCM_NO_AUTO_RESAMPLE, _CHANNELS, _FORMAT and SND_PCM_NO_SOFTVOL.
static void *open_now(const functions *f, const char *name) {
    void *pcm;
    if (f->open(&pcm, name, 0, 0x1 | 0x10000 | 0x20000 | 0x40000 | 0x80000) < 0) return NULL;
    if (f->nonblock(pcm, 0) >= 0) return pcm;
    f->close(pcm);
    return NULL;
}

// Appends the names of the screens connected to a card, as the screens report them (ELD). Drivers differ in which
// socket belongs to which output, so all sockets are listed: a different screen in any of them then counts as a
// different card.
static void screens(int card, char *out, size_t room) {
    char path[256], line[128];
    for (int codec = 0; codec < 16; codec++) for (int i = 0; ; i++) {
        snprintf(path, sizeof path, "%s/card%d/eld#%d.%d", AE_CARDS, card, codec, i);
        FILE *f = fopen(path, "re");
        if (!f) break;
        while (fgets(line, sizeof line, f)) {
            if (strncmp(line, "monitor_name", 12)) continue;
            const char *name = line + 12 + strspn(line + 12, " \t");
            size_t used = strlen(out);
            if (*name && *name != '\n') snprintf(out + used, room - used, ", %d.%d %.*s", codec, i, (int)strcspn(name, "\n"), name);
        }
        fclose(f);
    }
}

// Describes the card that has this name now, in the words of its driver. With where: maker, model, the port it is
// plugged into and, for HDMI, the screens. An HDMI card without a screen name counts as unknown: "".
void ae_alsa_card(void *lib, const char *name, bool where, char out[256]) {
    int (*index)(const char *) = (int (*)(const char *))dlsym(lib, "snd_card_get_index");
    int (*words)(int, char **) = (int (*)(int, char **))dlsym(lib, where ? "snd_card_get_longname" : "snd_card_get_name");
    char *text = NULL, card[64];
    out[0] = 0;
#ifdef AE_TEST
    if (ae_dop_test_card) { snprintf(out, 256, "%s", ae_dop_test_card); return; }
#endif
    name += !strncmp(name, "hw:CARD=", 8) ? 8 : !strncmp(name, "hw:", 3) ? 3 : 0;
    snprintf(card, sizeof card, "%.*s", (int)strcspn(name, ","), name);
    int n = index && words ? index(card) : -1;
    if (n >= 0 && words(n, &text) >= 0 && text) snprintf(out, 256, "%s", text);
    free(text);
    if (!where || !*out) return;
    const char *comma = strchr(name, ',');
    int dev = !comma ? 0 : atoi(comma + 1 + (!strncmp(comma + 1, "DEV=", 4) ? 4 : 0));
    char path[256], line[128];
    snprintf(path, sizeof path, "%s/card%d/pcm%dp/info", AE_CARDS, n, dev);
    FILE *f = fopen(path, "re");
    bool known = false, screen = false;
    while (f && fgets(line, sizeof line, f)) {
        known |= !strncmp(line, "id: ", 4);
        screen |= strstr(line, "HDMI") || strstr(line, "DisplayPort") || strstr(line, "DP ");
    }
    if (f) fclose(f);
    size_t used = strlen(out);
    if (screen) screens(n, out + used, 256 - used);
    if (!known || (screen && !out[used])) out[0] = 0;
}

void ae_alsa_ask(void *lib, const char *name, uint32_t *rate, uint32_t *bits) {
    // S16_LE, S24_LE, S24_3LE and S32_LE
    static const struct { int format; uint32_t bits; } all[] = {{2, 16}, {6, 24}, {32, 24}, {10, 32}};
    functions f;
    void *hw = NULL, *pcm = load(&f, lib) ? open_now(&f, name) : NULL;
    unsigned most;
    if (pcm && f.hw_params_malloc(&hw) >= 0 && f.hw_params_any(pcm, hw) >= 0) {
        if (f.hw_params_get_rate_max(hw, &most, NULL) >= 0) *rate = most < AE_MAX_RATE ? most : AE_MAX_RATE;
        for (int i = 0; i < 4; i++) if (f.hw_params_test_format(pcm, hw, all[i].format) >= 0) *bits = all[i].bits;
    }
    if (hw) f.hw_params_free(hw);
    if (pcm) f.close(pcm);
}

static bool open_alsa(ae_dop_card *c, void *lib, const char *name, double latency) {
    if (!load(&c->alsa, lib)) return false;
    // S32_LE, S24_3LE and S24_LE
    static const struct { int format; ae_dop_width width; } ways[] = {{10, AE_DOP_HIGH_IN_32}, {32, AE_DOP_24}, {6, AE_DOP_LOW_IN_32}};
    void *hw = NULL, *sw = NULL;
    bool ok = false;
    if (c->alsa.hw_params_malloc(&hw) >= 0 && c->alsa.sw_params_malloc(&sw) >= 0) for (int i = 0; i < 3 && !ok; i++) {
#ifdef AE_TEST
        if (ae_dop_test_way && i != ae_dop_test_way - 1) continue;
#endif
        if (!(c->pcm = open_now(&c->alsa, name))) break;
        c->width = ways[i].width;
        ok = set_up(c, hw, sw, ways[i].format, latency);
        if (!ok) { c->alsa.close(c->pcm); c->pcm = NULL; }
    }
    if (hw) c->alsa.hw_params_free(hw);
    if (sw) c->alsa.sw_params_free(sw);
    return ok;
}

// Writes one period and waits until the card has room for it. False: the card does not recover.
static bool give(ae_dop_card *c) {
    size_t size = c->channels * (c->width == AE_DOP_24 ? 3 : 4);
    int trouble = 0;
    for (unsigned long at = 0; at < c->period && !atomic_load(&c->quit);) {
        long n = c->alsa.writei(c->pcm, c->out + at * size, c->period - at);
        if (n > 0) { at += (unsigned long)n; trouble = 0; }
        else if (++trouble > 10 || (n < 0 && n != -EINTR && n != -EAGAIN && !(n == -EPIPE && c->alsa.prepare(c->pcm) >= 0))) return false;
    }
    return true;
}
#endif

#ifndef DOP_ALSA
void ae_alsa_card(void *lib, const char *name, bool where, char out[256]) { (void)lib; (void)name; (void)where; out[0] = 0; }
void ae_alsa_ask(void *lib, const char *name, uint32_t *rate, uint32_t *bits) { (void)lib; (void)name; (void)rate; (void)bits; }
#endif

static void *run(void *u) {
    ae_dop_card *c = u;
    size_t lead = c->rate / 20; // 50 ms of DSD silence first, so that the converter can recognise DoP
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    uint64_t next = (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
    while (!atomic_load(&c->quit)) {
        size_t bytes = c->period * 2, got = 0;
        if (lead) { memset(c->dsd, AE_DSD_SILENCE, bytes * c->channels); lead -= lead < c->period ? lead : c->period; }
        else got = ae_player_render_dsd(c->p, c->dsd, bytes, c->channels);
        ae_dop_pack(c->dsd, c->period, c->channels, c->width, &c->mark, c->out);
        long queued = 0;
#ifdef DOP_ALSA
        if (c->pcm && c->alsa.delay(c->pcm, &queued) < 0) queued = 0;
#endif
        if (got) ae_player_set_latency(c->p, ((double)(queued > 0 ? queued : 0) + (double)got / 2) / c->rate);
#ifdef AE_TEST
        if (ae_device_test_tap) ae_device_test_tap(c->out, c->period, c->rate, c->channels);
#endif
#ifdef DOP_ALSA
        if (c->pcm) { if (!give(c)) { c->lost(c->user); break; } continue; }
#endif
        next += (uint64_t)c->period * 1000000000u / c->rate;
        clock_gettime(CLOCK_MONOTONIC, &t);
        int64_t wait = (int64_t)(next - (uint64_t)t.tv_sec * 1000000000u - (uint64_t)t.tv_nsec);
        if (wait > 0) nanosleep(&(struct timespec){wait / 1000000000, wait % 1000000000}, NULL);
    }
    return NULL;
}

ae_dop_card *ae_dop_open(void *lib, const char *name, uint32_t rate, uint32_t channels, double latency, ae_player *p, void (*lost)(void *), void *user) {
    ae_dop_card *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    *c = (ae_dop_card){.p = p, .rate = rate, .channels = channels, .period = (unsigned long)(latency * rate / 2), .width = AE_DOP_HIGH_IN_32, .mark = 0x05,
        .lost = lost, .user = user};
    bool ok = !lib;
#ifdef DOP_ALSA
    if (lib) ok = open_alsa(c, lib, name, latency);
#endif
    if (ok) { c->dsd = malloc(c->period * 2 * channels); c->out = malloc(c->period * 4 * channels); }
    if (c->dsd && c->out) return c;
    ae_dop_close(c);
    return NULL;
}
ae_format ae_dop_format(const ae_dop_card *c) { return c->width == AE_DOP_HIGH_IN_32 ? AE_S32 : AE_S24; }

bool ae_dop_start(ae_dop_card *c) {
    atomic_store(&c->quit, 0);
#ifdef DOP_ALSA
    if (c->pcm && c->alsa.prepare(c->pcm) < 0) return false;
#endif
    return c->runs = pthread_create(&c->thread, NULL, run, c) == 0;
}
// Call it only after the last music has left the speaker: snd_pcm_drop throws away what is still queued, which must be
// silence by then.
void ae_dop_stop(ae_dop_card *c) {
    if (!c->runs) return;
    atomic_store(&c->quit, 1);
    pthread_join(c->thread, NULL);
    c->runs = false;
#ifdef DOP_ALSA
    if (c->pcm) c->alsa.drop(c->pcm);
#endif
}
void ae_dop_close(ae_dop_card *c) {
    if (!c) return;
    ae_dop_stop(c);
#ifdef DOP_ALSA
    if (c->pcm) c->alsa.close(c->pcm);
#endif
    free(c->dsd);
    free(c->out);
    free(c);
}
#endif
