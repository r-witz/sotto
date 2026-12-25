// The outputs: sound cards, through miniaudio, which knows the systems; and a raw file, for tests and for rendering.
// miniaudio is only ever given samples in the device's own format, so it converts nothing. The samples come from audio_player.c.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // dladdr
#endif
#include "audio_in.h"
#include <stdlib.h>
#ifdef AE_NO_THREADS
ae_result ae_device_open(ae_player *p, const ae_device_config *c, ae_device **o) { (void)p; (void)c; if (o) *o = NULL; return AE_ERR_UNSUPPORTED; }
void ae_device_close(ae_device *d) { (void)d; }
void ae_device_rest(ae_device *d, int on) { (void)d; (void)on; }
int ae_device_finished(ae_device *d) { (void)d; return 1; }
ae_result ae_device_error(ae_device *d) { (void)d; return AE_ERR_UNSUPPORTED; }
ae_device_event ae_device_poll_event(ae_device *d) { (void)d; return AE_DEVICE_NOTHING; }
ae_result ae_outputs_open(void (*changed)(void *), void *u, ae_outputs **o) { (void)changed; (void)u; if (o) *o = NULL; return AE_ERR_UNSUPPORTED; }
void ae_outputs_close(ae_outputs *o) { (void)o; }
ae_result ae_outputs_list(ae_outputs *o, ae_output_info *l, uint32_t room, uint32_t *n) {
    (void)o;
    (void)l;
    (void)room;
    if (n) *n = 0;
    return AE_ERR_UNSUPPORTED;
}
#else
#include "audio_miniaudio.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/time.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#ifndef O_CLOEXEC // Windows
#define O_CLOEXEC (_O_NOINHERIT | _O_BINARY)
#endif

// Signs for the card's thread, set by sign().
enum { SIGN_WAKE = 1, SIGN_STOPPED = 2, SIGN_REROUTED = 4, SIGN_INTERRUPTED = 8 };
#define REST_LATENCY 0.5 // seconds, while the screen is off
#ifdef __ANDROID__
#define DEFAULT_LATENCY 0.2
#else
#define DEFAULT_LATENCY 0.1 // pausing seems immediate, with only 20 wake-ups a second
#endif

struct ae_device {
    ae_player *p;
    ae_backend backend;
    char *name;
    bool direct, exact_mixer, have_context, open, running;
    bool dop_allowed, dop_can;   // by the application; and possible with this card
    ae_dop_card *dop;            // open instead of dev, for DSD that is not converted
    char card[256];              // the card that DoP was allowed for, as ae_alsa_card describes it
    char *app;
    double latency;
    int fd;
    uint32_t rate, channels;     // of the file, or of the DSD bytes while dop is open
    void *buf;
    ma_context context;
    ma_device dev;
    pthread_t thread;            // opens, starts and stops the card, whose samples are rendered on another thread; or writes the file
    pthread_mutex_t lock;        // guards the events
    _Atomic uint32_t signs;
    _Atomic int quit, finished, error, expected; // expected: we stopped the card ourselves
    ae_device_event events[16];
    unsigned event_a, event_n;
    _Atomic int rest;
    _Atomic uint64_t dry_at;     // ns: when the card has played all it was given, if it asks for no more; 0: not known
    // The system's functions for the time a sample takes to reach the speaker, and for the size of the buffer. Looked
    // up when the card is opened, used on the rendering thread.
    struct { void *delay, *aux, *update, *attr; uint32_t asked; bool rests, set; } sys;
};

static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
static void nap(double s) {
    struct timespec t = {(time_t)s, (long)((s - (double)(time_t)s) * 1e9)};
    while (nanosleep(&t, &t) != 0 && errno == EINTR) {}
}
static void stop(ae_device *d, ae_result r) { atomic_store(&d->error, (int)r); atomic_store(&d->finished, 1); }

static void report(ae_device *d, ae_device_event e) {
    pthread_mutex_lock(&d->lock);
    if (d->event_n == 16) { d->event_a = (d->event_a + 1) % 16; d->event_n--; }
    d->events[(d->event_a + d->event_n++) % 16] = e;
    pthread_mutex_unlock(&d->lock);
    ae_player_poke(d->p, true);
}

static void sign(ae_device *d, uint32_t what) {
    atomic_fetch_or(&d->signs, what);
    ae_player_poke(d->p, false);
}

// ------------------------------------------------------------------------------------------------ sound cards

#ifdef AE_TEST
_Atomic int ae_device_test_stalled;                                                          // the card asks for no more samples, and does not say so
uint32_t ae_device_test_rate;                                                                // the only rate that the null device pretends to know
void (*ae_device_test_tap)(const void *samples, size_t frames, uint32_t rate, uint32_t channels);
void (*ae_device_test_opened)(uint32_t rate, uint32_t channels, ae_format format, int dop);
static void opened(uint32_t rate, uint32_t channels, ae_format f, int dop) { if (ae_device_test_opened) ae_device_test_opened(rate, channels, f, dop); }
#else
#define opened(rate, channels, f, dop) (void)0
#endif

// What miniaudio does not offer: how long a sample given now takes to reach the speaker, and buffers that change size
// while the music plays. The functions come from the libraries that miniaudio has loaded.
#if defined MA_HAS_ALSA || defined MA_HAS_PULSEAUDIO || defined MA_HAS_AAUDIO
static void *find(void *lib, const char *name) { return lib ? dlsym(lib, name) : NULL; }
#endif
typedef struct { uint32_t maxlength, tlength, prebuf, minreq, fragsize; } pa_attr;

#ifdef MA_HAS_PULSEAUDIO
// The sound server has ended or was restarted. libpulse tells only those who ask: without this callback, the music
// would stop while the player still said that it was playing.
static void link_state(void *link, void *u) {
    ae_device *d = u;
    int (*state)(void *) = (int (*)(void *))find(d->context.pulse.pulseSO, "pa_context_get_state");
    void (*quit)(void *, int) = (void (*)(void *, int))find(d->context.pulse.pulseSO, "pa_mainloop_quit");
    if (state && quit && state(link) >= 5 && !atomic_load(&d->expected)) { // PA_CONTEXT_FAILED or PA_CONTEXT_TERMINATED
        quit(d->dev.pulse.pMainLoop, 0); // otherwise miniaudio's thread waits for ever
        sign(d, SIGN_STOPPED);           // miniaudio reports nothing when a stop fails, as it does here
    }
}
#endif

static void sys_find(ae_device *d) {
    memset(&d->sys, 0, sizeof d->sys);
#ifdef MA_HAS_ALSA
    if (d->context.backend == ma_backend_alsa) d->sys.delay = find(d->context.alsa.asoundSO, "snd_pcm_delay");
#endif
#ifdef MA_HAS_PULSEAUDIO
    if (d->context.backend == ma_backend_pulseaudio) {
        void *lib = d->context.pulse.pulseSO;
        d->sys.delay = find(lib, "pa_stream_get_latency");
        d->sys.aux = find(lib, "pa_stream_get_timing_info");
        d->sys.update = find(lib, "pa_stream_update_timing_info");
        d->sys.attr = find(lib, "pa_stream_set_buffer_attr");
        if (!d->sys.aux || !d->sys.update) d->sys.delay = NULL;
        void (*tell)(void *, void (*)(void *, void *), void *) = (void (*)(void *, void (*)(void *, void *), void *))find(lib, "pa_context_set_state_callback");
        if (tell && d->dev.pulse.pPulseContext) tell(d->dev.pulse.pPulseContext, link_state, d);
    }
#endif
#ifdef MA_HAS_AAUDIO
    if (d->context.backend == ma_backend_aaudio) {
        d->sys.delay = find(d->context.aaudio.hAAudio, "AAudioStream_getTimestamp");
        d->sys.aux = find(d->context.aaudio.hAAudio, "AAudioStream_getFramesWritten");
        if (!d->sys.aux) d->sys.delay = NULL;
    }
#endif
}

// Seconds from now until the last of these frames, given just now, is heard. On the rendering thread.
static double sys_delay(ae_device *d, ma_device *m, uint32_t frames) {
    (void)d; (void)frames; // not every system uses them
    double rate = m->sampleRate, buffer = (double)m->playback.internalPeriodSizeInFrames * m->playback.internalPeriods; // full, now
#ifdef MA_HAS_PULSEAUDIO
    if (d->context.backend == ma_backend_pulseaudio) {
        void (*done)(void *) = (void (*)(void *))d->context.pulse.pa_operation_unref;
        bool rest = atomic_load_explicit(&d->rest, memory_order_relaxed);
        // Longer or shorter buffers, without a gap in the music.
        // With its defaults, the server wakes us 48 times a second.
        if ((rest != d->sys.rests || !d->sys.set) && d->sys.attr) {
            uint32_t all = (uint32_t)((rest ? REST_LATENCY : d->latency) * rate)
                * ma_get_bytes_per_frame(m->playback.internalFormat, m->playback.internalChannels);
            pa_attr a = {UINT32_MAX, all, UINT32_MAX, all / 2, UINT32_MAX};
            void *o = ((void *(*)(void *, const pa_attr *, void *, void *))d->sys.attr)(m->pulse.pStreamPlayback, &a, NULL, NULL);
            if (o) done(o);
            d->sys.rests = rest;
            d->sys.set = true;
            d->sys.asked = 0;
        }
        if (d->sys.rests) buffer = REST_LATENCY * rate;
        if (d->sys.delay) {
            uint32_t n = d->sys.asked++;
            if (n < 4 || n % 64 == 0) { // the answer is there at the next call
                void *o = ((void *(*)(void *, void *, void *))d->sys.update)(m->pulse.pStreamPlayback, NULL, NULL);
                if (o) done(o);
            }
            uint64_t us = 0;
            int negative = 0;
            // The first member of the timing information is the time it was taken.
            const struct timeval *then = ((const struct timeval *(*)(void *))d->sys.aux)(m->pulse.pStreamPlayback);
            struct timespec now;
            clock_gettime(CLOCK_REALTIME, &now);
            if (then && ((int (*)(void *, uint64_t *, int *))d->sys.delay)(m->pulse.pStreamPlayback, &us, &negative) == 0 && !negative) {
                double age = (double)(now.tv_sec - then->tv_sec) + (double)now.tv_nsec * 1e-9 - (double)then->tv_usec * 1e-6,
                    s = (double)us * 1e-6 - age + frames / rate;
                if (age >= 0 && s >= 0 && s < 10) return s;
            }
        }
    }
#endif
#ifdef MA_HAS_ALSA
    long queued;
    if (d->context.backend == ma_backend_alsa && d->sys.delay && ((int (*)(void *, long *))d->sys.delay)(m->alsa.pPCMPlayback, &queued) == 0 && queued >= 0)
        return ((double)queued + frames) / rate;
#endif
#ifdef MA_HAS_AAUDIO
    int64_t at, ns;
    if (d->context.backend == ma_backend_aaudio && d->sys.delay
        && ((int32_t (*)(void *, int, int64_t *, int64_t *))d->sys.delay)(m->aaudio.pStreamPlayback, CLOCK_MONOTONIC, &at, &ns) == 0) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        double s = (double)(((int64_t (*)(void *))d->sys.aux)(m->aaudio.pStreamPlayback) + frames - at) / rate
            + (double)(ns - (now.tv_sec * (int64_t)1000000000 + now.tv_nsec)) * 1e-9;
        if (s >= 0 && s < 10) return s;
    }
#endif
    return buffer / rate;
}

// The speaker of each channel, in the order of FLAC and FFmpeg. miniaudio would take the third and fourth of four
// channels for the centre and the back. It also uses this map to reorder the channels for ALSA, which has the back
// before the centre. The other systems use the order of Windows, which is this one, so nothing is converted there.
static const ma_channel *speakers(uint32_t channels) {
    enum {
        L = MA_CHANNEL_FRONT_LEFT,
        R = MA_CHANNEL_FRONT_RIGHT,
        C = MA_CHANNEL_FRONT_CENTER,
        B = MA_CHANNEL_LFE,
        BL = MA_CHANNEL_BACK_LEFT,
        BR = MA_CHANNEL_BACK_RIGHT,
        BC = MA_CHANNEL_BACK_CENTER,
        SL = MA_CHANNEL_SIDE_LEFT,
        SR = MA_CHANNEL_SIDE_RIGHT
    };
    static const ma_channel all[AE_MAX_CHANNELS][AE_MAX_CHANNELS] = { { MA_CHANNEL_MONO }, { L, R }, { L, R, C }, { L, R, BL, BR }, { L, R, C, BL, BR },
        { L, R, C, B, BL, BR }, { L, R, C, B, BC, SL, SR }, { L, R, C, B, BL, BR, SL, SR } };
    return all[channels - 1];
}
#ifdef MA_HAS_PULSEAUDIO
// Used instead of pa_channel_map_init_extend, whose default is the order of AIFF. There, the second of six channels is
// "left of the centre": the right channel would be heard on the left, and 7.1 would have no centre.
// miniaudio's name for pa_channel_map: with another name, a checker of function types would reject pulse_speakers.
typedef struct { uint8_t channels; int map[32]; } ma_pa_channel_map;
static ma_pa_channel_map *pulse_speakers(ma_pa_channel_map *m, unsigned channels, int def) {
    (void)def;
    memset(m, 0, sizeof *m);
    m->channels = (uint8_t)channels;
    // The numbers are those of pa_channel_position.
    for (unsigned c = 0; c < channels && c < 32; c++) switch (channels <= AE_MAX_CHANNELS ? speakers(channels)[c] : MA_CHANNEL_NONE) {
        case MA_CHANNEL_MONO: m->map[c] = 0; break;
        case MA_CHANNEL_FRONT_LEFT: m->map[c] = 1; break;
        case MA_CHANNEL_FRONT_RIGHT: m->map[c] = 2; break;
        case MA_CHANNEL_FRONT_CENTER: m->map[c] = 3; break;
        case MA_CHANNEL_BACK_CENTER: m->map[c] = 4; break;
        case MA_CHANNEL_BACK_LEFT: m->map[c] = 5; break;
        case MA_CHANNEL_BACK_RIGHT: m->map[c] = 6; break;
        case MA_CHANNEL_LFE: m->map[c] = 7; break;
        case MA_CHANNEL_SIDE_LEFT: m->map[c] = 10; break;
        case MA_CHANNEL_SIDE_RIGHT: m->map[c] = 11; break;
        default: m->map[c] = 12 + (int)c; // AUX0 and up
    }
    return m;
}
#endif
static void on_data(ma_device *m, void *out, const void *in, ma_uint32 frames) {
    (void)in;
    ae_device *d = m->pUserData;
#ifdef AE_TEST
    if (atomic_load(&ae_device_test_stalled)) { memset(out, 0, frames * ma_get_bytes_per_frame(m->playback.format, m->playback.channels)); return; }
#endif
    size_t got = ae_player_render(d->p, out, frames);
    double delay = sys_delay(d, m, frames);
    atomic_store_explicit(&d->dry_at, now_ns() + (uint64_t)((delay + 0.1) * 1e9), memory_order_relaxed); // a tenth of a second to spare, for a late card
    if (got == frames || ae_player_rang(d->p)) ae_player_set_latency(d->p, delay);
    else if (got) ae_player_set_latency(d->p, delay - (double)(frames - got) / m->sampleRate);
#ifdef AE_TEST
    if (ae_device_test_tap) ae_device_test_tap(out, frames, m->sampleRate, m->playback.channels);
#endif
}

static void noticed(ae_device *d, ma_device_notification_type type) { // on any thread, at any time
    switch (type) {
        case ma_device_notification_type_stopped: if (!atomic_load(&d->expected)) sign(d, SIGN_STOPPED); break;
        case ma_device_notification_type_rerouted: sign(d, SIGN_REROUTED); break;
        case ma_device_notification_type_interruption_began: sign(d, SIGN_INTERRUPTED); break;
        // Reported from here, because the card's thread may sleep until something plays.
        case ma_device_notification_type_interruption_ended: report(d, AE_DEVICE_AVAILABLE); break;
        default: break;
    }
}
static void on_notification(const ma_device_notification *n) { noticed(n->pDevice->pUserData, n->type); }

static ma_result context_new(ae_backend which, const char *app, ma_context *out) {
    static const ma_backend null[] = {ma_backend_null}, alsa[] = {ma_backend_alsa},
        all[] = {ma_backend_wasapi, ma_backend_coreaudio, ma_backend_pulseaudio, ma_backend_alsa, ma_backend_aaudio, ma_backend_opensl, ma_backend_webaudio};
    ma_context_config c = ma_context_config_init();
    c.coreaudio.sessionCategory = ma_ios_session_category_playback;
    c.pulse.pApplicationName = app ? app : "Sotto";
    return ma_context_init(which == AE_BACKEND_NULL ? null : which == AE_BACKEND_ALSA ? alsa : all,
        which == AE_BACKEND_SYSTEM ? sizeof all / sizeof *all : 1, &c, out);
}

#ifdef MA_HAS_ALSA
struct ma_snd_pcm_t; // miniaudio's name for snd_pcm_t
// miniaudio opens a card in such a way that ALSA waits while another program has it, for ever if need be. This function
// fails at once instead, and says that the card is busy.
static int open_now(struct ma_snd_pcm_t **pcm, const char *name, int stream, int mode) {
    void *lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_NOLOAD);
    int (*go)(struct ma_snd_pcm_t **, const char *, int, int) = (int (*)(struct ma_snd_pcm_t **, const char *, int, int))find(lib, "snd_pcm_open");
    int (*nonblock)(struct ma_snd_pcm_t *, int) = (int (*)(struct ma_snd_pcm_t *, int))find(lib, "snd_pcm_nonblock");
    int r = go && nonblock ? go(pcm, name, stream, mode | 1) : -ENODEV;
    if (r >= 0) nonblock(*pcm, 0);
    if (lib) dlclose(lib);
    return r;
}
#endif

#ifdef MA_HAS_AAUDIO
static void save_power(void *builder, int32_t mode);
#endif
static ma_result context_open(ae_device *d) {
    ma_result m = context_new(d->backend, d->app, &d->context);
    d->have_context = m == MA_SUCCESS;
#ifdef MA_HAS_AAUDIO
    if (m == MA_SUCCESS && d->context.backend == ma_backend_aaudio) d->context.aaudio.AAudioStreamBuilder_setPerformanceMode = (ma_proc)save_power;
#endif
#ifdef MA_HAS_ALSA
    if (m == MA_SUCCESS && d->context.backend == ma_backend_alsa) d->context.alsa.snd_pcm_open = (ma_proc)open_now;
#endif
#ifdef MA_HAS_PULSEAUDIO
    if (m == MA_SUCCESS && d->context.backend == ma_backend_pulseaudio) d->context.pulse.pa_channel_map_init_extend = (ma_proc)pulse_speakers;
#endif
    return m;
}
// After the sound server was restarted, nothing works on the old connection: opens a new one. False if the server is
// not there yet.
static bool context_again(ae_device *d) {
    if (!d->have_context || d->context.backend != ma_backend_pulseaudio) return false;
    ma_context_uninit(&d->context);
    d->have_context = false;
    if (context_open(d) != MA_SUCCESS) return false;
    if (d->context.backend == ma_backend_pulseaudio) return true;
    ma_context_uninit(&d->context); // the server is not there yet: do not play through something else
    d->have_context = false;
    return false;
}

static ae_result result_of(ma_result r) { return r == MA_SUCCESS ? AE_OK : r == MA_OUT_OF_MEMORY ? AE_ERR_MEMORY : AE_ERR_DEVICE; }

static void card_close(ae_device *d) {
    ae_dop_close(d->dop);
    d->dop = NULL;
    d->running &= d->open;
    if (!d->open) return;
    atomic_store(&d->expected, 1);
    ma_device_uninit(&d->dev);
    d->open = d->running = false;
}

static ae_result card_start(ae_device *d) {
    atomic_store(&d->dry_at, 0);
    atomic_store(&d->expected, 0); // before it starts: the card may be gone before this returns
    if (d->dop) return (d->running = ae_dop_start(d->dop)) ? AE_OK : AE_ERR_DEVICE;
    ma_result r = ma_device_start(&d->dev);
    if (r != MA_SUCCESS) return result_of(r);
    d->running = true;
    return AE_OK;
}

// ALSA throws away what has not been heard yet, so this must wait until everything has been.
static void card_stop(ae_device *d) {
    if (!d->running) return;
    atomic_store(&d->expected, 1);
    if (d->dop) ae_dop_stop(d->dop);
    else ma_device_stop(&d->dev);
    d->running = false;
}

// The card is gone, or it has played all it was given and asks for no more: there is nothing left to wait for.
static bool takes_no_more(ae_device *d) {
    uint64_t dry = atomic_load(&d->dry_at);
    return (atomic_load(&d->signs) & SIGN_STOPPED) || (dry && now_ns() >= dry);
}

// Lets the sound fade out and stops the card. If the application plays or pauses meanwhile, that takes effect
// afterwards; with `pause`, the player is paused in the end whatever it asked for. If the card no longer asks for
// samples, the fade is not heard, and the next start fades in.
static void hush(ae_device *d, bool pause) {
    ae_player_hold(d->p, true);
    for (int i = 0; i < 400 && d->running && ae_player_card_need(d->p) != AE_CARD_STOP && !takes_no_more(d); i++) nap(0.002);
    if (!ae_player_silent(d->p)) ae_player_cold(d->p);
    card_stop(d);
    if (pause) ae_player_pause(d->p);
    ae_player_hold(d->p, false);
}

static ae_format format_of(ma_format f) {
    return f == ma_format_s16 ? AE_S16 : f == ma_format_s24 ? AE_S24 : f == ma_format_s32 ? AE_S32 : f == ma_format_f32 ? AE_F32 : AE_FORMAT_NONE;
}

// The system's own name for an output, which does not change from day to day.
static void id_text(const ma_context *c, const ma_device_info *i, char out[256]) {
    switch (c->backend) {
#ifdef MA_HAS_PULSEAUDIO
        case ma_backend_pulseaudio: snprintf(out, 256, "%s", i->id.pulse); break;
#endif
#ifdef MA_HAS_ALSA
        case ma_backend_alsa: snprintf(out, 256, "%s", i->id.alsa); break;
#endif
#ifdef MA_HAS_COREAUDIO
        case ma_backend_coreaudio: snprintf(out, 256, "%s", i->id.coreaudio); break;
#endif
#ifdef MA_HAS_WASAPI
        case ma_backend_wasapi: if (!WideCharToMultiByte(CP_UTF8, 0, i->id.wasapi, -1, out, 256, NULL, NULL)) out[0] = 0; break;
#endif
#ifdef MA_HAS_AAUDIO
        case ma_backend_aaudio: snprintf(out, 256, "%d", (int)i->id.aaudio); break;
#endif
        default: snprintf(out, 256, "%s", i->name);
    }
}

#ifdef MA_HAS_AAUDIO
// miniaudio asks for performance mode NONE (10), which wakes the processor about every 20 ms. POWER_SAVING (11) goes
// through the deep buffer.
static void save_power(void *builder, int32_t mode) {
    void *lib = dlopen("libaaudio.so", RTLD_NOW | RTLD_NOLOAD);
    void (*set)(void *, int32_t) = lib ? (void (*)(void *, int32_t))dlsym(lib, "AAudioStreamBuilder_setPerformanceMode") : NULL;
    if (set) set(builder, mode == 10 ? 11 : mode);
    if (lib) dlclose(lib);
}
#endif

// Whether there really is no mixer in between.
static bool alone(const ae_device *d) {
    if (!d->direct) return false;
#ifdef MA_HAS_AAUDIO
    if (d->context.backend == ma_backend_aaudio) {
        int32_t (*mode)(void *) = (int32_t (*)(void *))find(d->context.aaudio.hAAudio, "AAudioStream_getSharingMode");
        return mode && mode(d->dev.aaudio.pStreamPlayback) == 0;
    }
#endif
    return d->context.backend == ma_backend_alsa || d->context.backend == ma_backend_wasapi || d->backend == AE_BACKEND_NULL; // the null device: only in tests
}

static void dop_lost(void *d) { sign(d, SIGN_STOPPED); }
static void *alsa_of(const ma_context *c) {
#ifdef MA_HAS_ALSA
    if (c->backend == ma_backend_alsa) return c->alsa.asoundSO;
#endif
    (void)c;
    return NULL;
}
// Opens the card for DoP, if it takes exactly this format. If not, the player converts the DSD from now on. No other
// function opens a card for DoP: whatever the player asks for, dop_can and the card itself decide.
static bool dop_open(ae_device *d, uint32_t rate, uint32_t channels) {
    if (d->dop && d->rate == rate && d->channels == channels) return true;
    card_close(d);
    void *lib = alsa_of(&d->context);
    bool may = d->dop_can && rate % 2 == 0; // even if the player still holds DSD that was meant for the previous card
#ifdef AE_TEST
    may = may && !ae_device_test_rate;
#endif
    if (may) d->dop = ae_dop_open(lib, d->name, rate / 2, channels, d->latency, d->p, dop_lost, d);
    if (d->dop && lib) { // the card was closed before, and another one may have the name now
        char now[256];
        ae_alsa_card(lib, d->name, true, now);
        if (!*now || strcmp(now, d->card)) {
            card_close(d);
            d->dop_can = false;
        }
    }
    if (!d->dop) {
        if (d->dop_can) ae_player_dop_refused(d->p, rate, channels);
        else ae_player_dop(d->p, d->dop_allowed ? AE_DOP_CANNOT : AE_DOP_OFF);
        return false;
    }
    d->rate = rate;
    d->channels = channels;
    ae_player_device_flags(d->p, 0);
    ae_player_device_runs(d->p, rate / 2, channels, ae_dop_format(d->dop), true);
    sys_find(d);
    opened(rate / 2, channels, ae_dop_format(d->dop), 1);
    return true;
}

// Opens the card, asking for this rate and these channels, and sets both to what it really runs at.
static ae_result card_open(ae_device *d, uint32_t *rate, uint32_t *channels) {
    ma_device_id id, *which = NULL;
    memset(&id, 0, sizeof id);
    if (d->backend == AE_BACKEND_ALSA) {
        const char *n = d->name ? d->name : "default";
        if (strlen(n) >= sizeof id.alsa) return AE_ERR_DEVICE;
        memcpy(id.alsa, n, strlen(n));
        which = &id;
    } else if (d->backend == AE_BACKEND_SYSTEM && d->name) {
        ma_device_info *list;
        ma_uint32 n;
        if (ma_context_get_devices(&d->context, &list, &n, NULL, NULL) != MA_SUCCESS) return AE_ERR_DEVICE;
        for (int by_name = 0; by_name < 2; by_name++) for (ma_uint32 i = 0; i < n && !which; i++) {
            char text[256];
            id_text(&d->context, &list[i], text);
            if (!strcmp(by_name ? list[i].name : text, d->name)) { id = list[i].id; which = &id; }
        }
        if (!which) return AE_ERR_DEVICE;
    }
    ma_device_config c = ma_device_config_init(ma_device_type_playback);
    c.playback.pDeviceID = which;
    c.playback.channels = *channels;
    c.playback.shareMode = d->direct ? ma_share_mode_exclusive : ma_share_mode_shared;
    c.sampleRate = *rate;
    // No system takes more than this. Asked for more, PulseAudio and AAudio refuse instead of naming what they can do,
    // and DSD256 would have no sound.
    if (d->backend != AE_BACKEND_NULL) while (c.sampleRate > 768000) c.sampleRate /= 2;
    c.periods = 2;
    c.periodSizeInMilliseconds = (ma_uint32)((atomic_load(&d->rest) ? REST_LATENCY : d->latency) * 500 + 0.5);
    // The low-latency profile is the only way past the mixer of AAudio.
    c.performanceProfile = d->direct ? ma_performance_profile_low_latency : ma_performance_profile_conservative;
    c.aaudio.allowSetBufferCapacity = MA_TRUE; // otherwise the length of a period is ignored
    c.noPreSilencedOutputBuffer = MA_TRUE;
    c.noClip = MA_TRUE;
    c.noFixedSizedCallback = MA_TRUE;
    c.dataCallback = on_data;
    c.notificationCallback = on_notification;
    c.pUserData = d;
    c.wasapi.noAutoConvertSRC = MA_TRUE; // otherwise the system's own conversion would be hidden from us
    c.alsa.noAutoFormat = c.alsa.noAutoChannels = c.alsa.noAutoResample = d->direct ? MA_TRUE : MA_FALSE;
    c.coreaudio.allowNominalSampleRateChange = MA_TRUE; // the card follows the rate of the track where it can
    c.aaudio.usage = ma_aaudio_usage_media;
    c.aaudio.contentType = ma_aaudio_content_type_music;
    ae_format own = ae_player_out_format(d->p);
    if (d->backend == AE_BACKEND_NULL)
        c.playback.format = own == AE_S16 ? ma_format_s16 : own == AE_S24 ? ma_format_s24 : own == AE_S32 ? ma_format_s32 : ma_format_f32;
    // Of the formats that an ALSA card supports, miniaudio would try 16 bits first.
    if (d->context.backend == ma_backend_alsa) c.playback.format = ma_format_s32;
#ifdef AE_TEST
    if (ae_device_test_rate) c.sampleRate = ae_device_test_rate;
#endif
    for (int k = 0; k < 6 && !d->open; k++) {
        bool named = (d->context.backend == ma_backend_pulseaudio || d->context.backend == ma_backend_alsa) && c.playback.channels > 2 &&
            c.playback.channels <= AE_MAX_CHANNELS;
        c.playback.pChannelMap = named ? (ma_channel *)(uintptr_t)speakers(c.playback.channels) : NULL;
        ma_result r = ma_device_init(&d->context, &c, &d->dev);
        if (r != MA_SUCCESS) return result_of(r);
        d->open = true;
        atomic_store(&d->expected, 1);
        ma_format f = d->dev.playback.internalFormat;
        uint32_t ir = d->dev.playback.internalSampleRate, ic = d->dev.playback.internalChannels;
        if (d->dev.playback.format == f && d->dev.sampleRate == ir && d->dev.playback.channels == ic && format_of(f)) break;
        // miniaudio would have to convert: try again with the device's own format.
        card_close(d);
        if (ic > AE_MAX_CHANNELS) return AE_ERR_DEVICE;
        c.sampleRate = ir;
        c.playback.channels = ic;
        if (c.playback.format != f)
            c.playback.format = c.playback.format == ma_format_s32 && d->context.backend == ma_backend_alsa ? ma_format_s24 : format_of(f) ? f : ma_format_s16;
    }
    if (!d->open) return AE_ERR_DEVICE;
    *rate = d->dev.sampleRate;
    *channels = d->dev.playback.channels;
    ae_player_set_format(d->p, format_of(d->dev.playback.format));
    if (d->backend != AE_BACKEND_NULL || d->direct) {
        uint32_t real = *rate;
#ifdef MA_HAS_AAUDIO
        // AAudio accepts every rate and converts by itself. From Android 14 on, it tells the real one.
        if (d->context.backend == ma_backend_aaudio) {
            int32_t (*hardware)(void *) = (int32_t (*)(void *))find(d->context.aaudio.hAAudio, "AAudioStream_getHardwareSampleRate");
            int32_t told = hardware ? hardware(d->dev.aaudio.pStreamPlayback) : 0;
            if (told > 0) real = (uint32_t)told;
        }
#endif
        ae_player_device_flags(d->p, (alone(d) || d->exact_mixer) && real == *rate ? 0 : AE_WHY_SHARED_DEVICE);
        ae_player_device_runs(d->p, real, *channels, ae_player_out_format(d->p), alone(d));
    }
    sys_find(d);
    opened(*rate, *channels, format_of(d->dev.playback.format), 0);
    return AE_OK;
}

// Brings the card to the format of the next track, or of the first one.
static ae_result card_follow(ae_device *d) {
    uint32_t rate, channels;
    if (!ae_player_format_changed(d->p, &rate, &channels)) return AE_OK;
    card_stop(d);
    ae_result r;
    uint32_t for_rate = rate, for_channels = channels;
    if (ae_player_wants_dop(d->p, true, &rate, &channels) && dop_open(d, rate, channels)) {
        r = ae_player_accept_as(d->p, rate, channels, rate, channels, true);
        return r == AE_ERR_BUSY ? AE_OK : r;
    }
    if (!d->open || d->dev.sampleRate != rate || d->dev.playback.channels != channels) {
        card_close(d);
        r = card_open(d, &rate, &channels);
        if (r != AE_OK) return r;
    }
    r = ae_player_accept_as(d->p, for_rate, for_channels, rate, channels, false);
    return r == AE_ERR_BUSY ? AE_OK : r; // another track came in the meantime: its format is dealt with next
}

// Something plays, but the card is not running. It may not even be open: it was unplugged, or the sound goes to another
// output now.
static ae_result card_wake_once(ae_device *d) {
    uint32_t rate, channels, for_rate = 0, for_channels = 0;
    if (ae_player_wants_dop(d->p, false, &rate, &channels)) return dop_open(d, rate, channels) ? card_start(d) : AE_OK;
    ae_output o;
    ae_player_get_output(d->p, &o);
    // The card was opened for a track that has been skipped in the meantime, not for this one.
    if (d->dop || (d->open && (o.rate != d->dev.sampleRate || o.channels != d->dev.playback.channels))) card_close(d);
    if (!d->open) { // never another device than the one asked for: its volume may be very different
        ae_player_asks(d->p, &rate, &channels);
        for_rate = rate;
        for_channels = channels;
        ae_result r = card_open(d, &rate, &channels);
        if (r != AE_OK) return r;
    }
    ae_player_get_output(d->p, &o);
    if (o.rate == d->dev.sampleRate && o.channels == d->dev.playback.channels) return card_start(d);
    return ae_player_change_device(d->p, for_rate, for_channels, d->dev.sampleRate, d->dev.playback.channels)
        ? AE_OK : AE_ERR_DEVICE; // the new format comes back through card_follow
}

static ae_result card_wake(ae_device *d) {
    ae_result r = card_wake_once(d);
    if (r == AE_OK || d->dop) return r;
    card_close(d);
    if (!context_again(d)) return r;
    atomic_fetch_and(&d->signs, ~(uint32_t)SIGN_STOPPED); // that sign came from the card just closed
    return card_wake_once(d);
}

static void *card_thread(void *u) {
    ae_device *d = u;
    ae_result r = AE_OK;
    bool gone = false;
    while (r == AE_OK) {
        // Sleeps while there is nothing to do.
        ae_card_need need = ae_player_wait_card(d->p, !d->running ? AE_CARD_OFF : d->dop ? AE_CARD_DOP : AE_CARD_ON, &d->signs);
        uint32_t s = atomic_exchange(&d->signs, 0);
        if (atomic_load(&d->quit)) { gone = s & SIGN_STOPPED; break; }
        if (s & (SIGN_STOPPED | SIGN_INTERRUPTED)) { // take nothing more from the player, so that it keeps its place
            if (s & SIGN_STOPPED) d->running = false;
            hush(d, true);
            if (s & SIGN_STOPPED) {
                // Give miniaudio's thread time to end: see link_state.
                for (int i = 0; i < 500 && d->open && d->context.backend == ma_backend_pulseaudio && ma_device_get_state(&d->dev) == ma_device_state_started;
                    i++)
                    nap(0.002);
                card_close(d);
                ae_player_lost(d->p);
                d->dop_can = false;
                if (d->dop_allowed) ae_player_dop(d->p, AE_DOP_CANNOT); // what comes back under this name may be another card
            }
            report(d, s & SIGN_STOPPED && !(s & SIGN_INTERRUPTED) ? AE_DEVICE_LOST : AE_DEVICE_INTERRUPTED);
        } else if ((s & SIGN_REROUTED) && d->open) { // miniaudio goes on by itself, but converts: open the card again, so that nothing is converted
            hush(d, false);
            card_close(d);
            report(d, AE_DEVICE_CHANGED);
        } else if (need == AE_CARD_STOP) { if (d->dop) card_close(d); else card_stop(d); }
        else if (need == AE_CARD_FORMAT) r = card_follow(d);
        else if (need == AE_CARD_START) r = card_wake(d);
    }
    if (r != AE_OK) { ae_player_pause(d->p); stop(d, r); ae_player_poke(d->p, true); }
    if (atomic_load(&d->quit) && d->running) { // closed while it plays: fade out first
        d->running = !gone;
        hush(d, false);
    }
    card_close(d);
    return NULL;
}

// ------------------------------------------------------------------------------------------------ files

static void *file_thread(void *u) {
    ae_device *d = u;
    const size_t period = 8192;
    for (;;) {
        ae_card_need need = ae_player_wait_card(d->p, AE_CARD_FILE, &d->signs);
        if (atomic_load(&d->quit)) break;
        if (need == AE_CARD_STOP) { stop(d, AE_OK); break; }
        if (need == AE_CARD_FORMAT) {
            ae_result r = ae_player_accept_format(d->p, &d->rate, &d->channels);
            if (r == AE_ERR_BUSY) continue;
            free(d->buf);
            d->buf = r == AE_OK ? malloc(period * d->channels * 8) : NULL;
            if (!d->buf) { stop(d, r == AE_OK ? AE_ERR_MEMORY : r); break; }
            continue;
        }
        uint64_t have = ae_player_buffered(d->p); // never ask for more than there is: a file must not have gaps
        size_t n = ae_player_render(d->p, d->buf, have < period ? (size_t)have : period);
        size_t bytes = n * d->channels * ae_format_size(ae_player_out_format(d->p)), at = 0;
        while (at < bytes) {
            ssize_t k = write(d->fd, (uint8_t *)d->buf + at, bytes - at);
            if (k < 0 && errno == EINTR) continue;
            if (k <= 0) { stop(d, AE_ERR_IO); return NULL; }
            at += (size_t)k;
        }
    }
    return NULL;
}

// ------------------------------------------------------------------------------------------------ opening and closing

static void dispose(ae_device *d) {
    if (d->have_context) ma_context_uninit(&d->context);
    if (d->fd >= 0) close(d->fd);
    pthread_mutex_destroy(&d->lock);
    free(d->buf);
    free(d->name);
    free(d->app);
    free(d);
}

ae_result ae_device_open(ae_player *p, const ae_device_config *c, ae_device **out) {
    if (!p || !c || !out || !(c->latency >= 0 && c->latency <= 5)) return AE_ERR_ARGUMENT;
    *out = NULL;
    if (c->backend < AE_BACKEND_NULL || c->backend > AE_BACKEND_SYSTEM || (c->backend == AE_BACKEND_FILE && !c->name)) return AE_ERR_ARGUMENT;
    bool pretends = false; // in tests, the null device stands in for a card
#ifdef AE_TEST
    pretends = c->backend == AE_BACKEND_NULL;
#endif
    if (c->direct && !pretends && (c->backend < AE_BACKEND_ALSA || (c->backend == AE_BACKEND_ALSA && (!c->name || strncmp(c->name, "hw:", 3) != 0))))
        return AE_ERR_ARGUMENT;
    ae_device *d = calloc(1, sizeof *d);
    if (!d) return AE_ERR_MEMORY;
    d->p = p;
    d->backend = c->backend;
    d->direct = c->direct;
    d->exact_mixer = c->exact_mixer;
    d->latency = c->latency > 0 ? c->latency < 0.01 ? 0.01 : c->latency : DEFAULT_LATENCY;
    d->fd = -1;
    pthread_mutex_init(&d->lock, NULL);
    ae_result r = AE_OK;
    if (c->name && !(d->name = strdup(c->name))) r = AE_ERR_MEMORY;
    if (c->app_name && !(d->app = strdup(c->app_name))) r = AE_ERR_MEMORY;
    d->dop_allowed = c->dop;
    ae_output o;
    ae_player_get_output(p, &o);
    d->rate = o.rate;
    d->channels = o.channels;
    if (r == AE_OK && c->backend == AE_BACKEND_FILE) {
        d->fd = open(c->name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (d->fd < 0) r = AE_ERR_IO;
        else if (d->rate && !(d->buf = malloc(8192 * d->channels * 8))) r = AE_ERR_MEMORY;
        ae_player_device_flags(p, 0);
    } else if (r == AE_OK) {
        ma_result m = context_open(d);
        r = m == MA_NO_BACKEND ? AE_ERR_UNSUPPORTED : result_of(m);
        d->dop_can = d->dop_allowed && d->direct && r == AE_OK && ((c->backend == AE_BACKEND_ALSA && alsa_of(&d->context)) || pretends);
        if (d->dop_can && c->dop_card) snprintf(d->card, sizeof d->card, "%s", c->dop_card);
        else if (d->dop_can && !pretends) ae_alsa_card(alsa_of(&d->context), d->name, true, d->card);
        if (!pretends && !*d->card) d->dop_can = false; // nobody can say which card it is
        if (r == AE_OK) ae_player_dop(p, d->dop_can ? AE_DOP_ON : d->dop_allowed ? AE_DOP_CANNOT : AE_DOP_OFF);
        uint32_t rate, channels;
        ae_player_asks(p, &rate, &channels);
        if (r == AE_OK && rate) r = card_open(d, &rate, &channels); // so that a wrong name is reported at once
    }
    if (r == AE_OK) {
        if (pthread_create(&d->thread, NULL, c->backend == AE_BACKEND_FILE ? file_thread : card_thread, d) != 0) r = AE_ERR_MEMORY;
        else { *out = d; return AE_OK; }
    }
    card_close(d);
    if (d->dop_allowed) ae_player_dop(p, AE_DOP_OFF);
    ae_player_device_flags(p, AE_WHY_NO_DEVICE);
    dispose(d);
    return r;
}

void ae_device_close(ae_device *d) {
    if (!d) return;
    atomic_store(&d->quit, 1);
    sign(d, SIGN_WAKE);
    pthread_join(d->thread, NULL);
    if (d->dop_allowed) ae_player_dop(d->p, AE_DOP_OFF);
    ae_player_device_flags(d->p, AE_WHY_NO_DEVICE);
    dispose(d);
}

void ae_device_rest(ae_device *d, int on) { atomic_store(&d->rest, on != 0); }
int ae_device_finished(ae_device *d) { return atomic_load(&d->finished); }
ae_result ae_device_error(ae_device *d) { return (ae_result)atomic_load(&d->error); }
ae_device_event ae_device_poll_event(ae_device *d) {
    ae_device_event e = AE_DEVICE_NOTHING;
    pthread_mutex_lock(&d->lock);
    if (d->event_n) { e = d->events[d->event_a]; d->event_a = (d->event_a + 1) % 16; d->event_n--; }
    pthread_mutex_unlock(&d->lock);
    return e;
}

// ------------------------------------------------------------------------------------------------ the list of outputs

#ifdef MA_HAS_ALSA
// Lists the sound cards themselves, from the list of the kernel, which has lines like "01-00: USB Audio : USB Audio :
// playback 1". They are identified by the name of the card, because its number may belong to another one tomorrow.
// miniaudio's list has only the numbers, and misses some cards.
static void cards_list(void *lib, ae_output_info *list, uint32_t room, uint32_t *count) {
    char path[256], line[256], card[64], words[256];
    snprintf(path, sizeof path, "%s/pcm", AE_CARDS);
    FILE *f = fopen(path, "re");
    unsigned c, dev;
    while (f && fgets(line, sizeof line, f)) {
        if (!strstr(line, ": playback") || sscanf(line, "%u-%u:", &c, &dev) != 2) continue;
        snprintf(path, sizeof path, "%s/card%u/id", AE_CARDS, c);
        FILE *g = fopen(path, "re");
        bool named = g && fscanf(g, "%63s", card) == 1;
        if (g) fclose(g);
        if (!named) continue;
        if (*count < room) {
            ae_output_info x = {.backend = AE_BACKEND_ALSA, .can_direct = 1};
            char *name = strstr(line, ": "), *end = name ? strstr(name + 2, " : ") : NULL;
            if (end) *end = 0;
            snprintf(x.id, sizeof x.id, "hw:CARD=%s,DEV=%u", card, dev);
            ae_alsa_card(lib, x.id, false, words);
            snprintf(x.name, sizeof x.name, "%.120s, %.120s", words[0] ? words : card, end ? name + 2 : "");
            ae_alsa_card(lib, x.id, true, x.about);
            ae_alsa_ask(lib, x.id, &x.rate, &x.bits);
            list[*count] = x;
        }
        ++*count;
    }
    if (f) fclose(f);
}
#endif

struct ae_outputs {
    ma_context context, cards; // what the system plays through; ALSA, for direct output
    bool have_context, have_cards, watching;
    pthread_mutex_t lock;      // miniaudio's lists belong to the context: one caller at a time
    void (*changed)(void *);
    void *user;
#ifdef MA_HAS_PULSEAUDIO
    pthread_t thread;
    void *so, *loop, *link;    // only for the watching thread, once it runs
    pthread_mutex_t nap_lock;
    pthread_cond_t nap;
    bool closing;              // under nap_lock
    _Atomic bool ends, dead, old; // dead: the link is lost; old: `context` was opened before that
#endif
};

#ifdef MA_HAS_PULSEAUDIO
// PulseAudio and PipeWire report changes. The thread sleeps in poll until then.
#define PA(o, name) find((o)->so, "pa_" name)
enum { PA_READY = 4, PA_FAILED = 5, PA_TERMINATED = 6, PA_SINKS = 1, PA_SERVER = 0x80, PA_KIND = 0xF, PA_WHAT = 0x30, PA_CHANGE = 0x10 };
static void outputs_event(void *link, int type, uint32_t index, void *u) {
    (void)link; (void)index;
    ae_outputs *o = u;
    // A sink also reports a change of its volume, which is ignored. The server reports a change of the default sink.
    if ((type & PA_KIND) == 0 ? (type & PA_WHAT) != PA_CHANGE : (type & PA_KIND) == 7) o->changed(o->user);
}
static void outputs_state(void *link, void *u) {
    ae_outputs *o = u;
    int state = ((int (*)(void *))PA(o, "context_get_state"))(link);
    if (state == PA_FAILED || state == PA_TERMINATED) atomic_store(&o->dead, true);
    if (state != PA_READY) return;
    ((void (*)(void *, void (*)(void *, int, uint32_t, void *), void *))PA(o, "context_set_subscribe_callback"))(link, outputs_event, o);
    void *op = ((void *(*)(void *, int, void *, void *))PA(o, "context_subscribe"))(link, PA_SINKS | PA_SERVER, NULL, NULL);
    if (op) ((void (*)(void *))PA(o, "operation_unref"))(op);
    if (atomic_load(&o->old)) o->changed(o->user); // the server is back
}
static bool outputs_link(ae_outputs *o) {
    o->link = ((void *(*)(void *, const char *))PA(o, "context_new"))(((void *(*)(void *))PA(o, "mainloop_get_api"))(o->loop), "Sotto");
    if (!o->link) return false;
    ((void (*)(void *, void (*)(void *, void *), void *))PA(o, "context_set_state_callback"))(o->link, outputs_state, o);
    return ((int (*)(void *, const char *, int, const void *))PA(o, "context_connect"))(o->link, NULL, 0, NULL) >= 0;
}
static void outputs_unlink(ae_outputs *o) {
    if (!o->link) return;
    ((void (*)(void *, void (*)(void *, void *), void *))PA(o, "context_set_state_callback"))(o->link, NULL, NULL);
    ((void (*)(void *))PA(o, "context_disconnect"))(o->link);
    ((void (*)(void *))PA(o, "context_unref"))(o->link);
    o->link = NULL;
}
static void *outputs_thread(void *u) {
    ae_outputs *o = u;
    while (!atomic_load(&o->ends)) {
        if (!atomic_load(&o->dead)) { if (((int (*)(void *, int, int *))PA(o, "mainloop_iterate"))(o->loop, 1, NULL) < 0) break; continue; }
        // The sound server is gone. Try to reach it once a second, only until it is back.
        atomic_store(&o->old, true);
        outputs_unlink(o);
        struct timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_sec++;
        pthread_mutex_lock(&o->nap_lock);
        if (!o->closing) pthread_cond_timedwait(&o->nap, &o->nap_lock, &t);
        bool closing = o->closing;
        pthread_mutex_unlock(&o->nap_lock);
        if (closing) break;
        atomic_store(&o->dead, false);
        if (!outputs_link(o)) atomic_store(&o->dead, true);
    }
    return NULL;
}
static void outputs_quiet(ae_outputs *o) {
    outputs_unlink(o);
    if (o->loop) ((void (*)(void *))PA(o, "mainloop_free"))(o->loop);
    if (o->so) dlclose(o->so);
}
static void outputs_watch(ae_outputs *o) {
    // The library is held by a reference of our own, because the context is closed and reopened while it runs.
    Dl_info from;
    void *any = find(o->context.pulse.pulseSO, "pa_context_new");
    o->so = any && dladdr(any, &from) ? dlopen(from.dli_fname, RTLD_NOW | RTLD_NOLOAD) : NULL;
    static const char *const needed[] = {"pa_mainloop_new", "pa_mainloop_get_api", "pa_context_new", "pa_context_set_state_callback", "pa_context_connect",
        "pa_context_get_state", "pa_context_set_subscribe_callback", "pa_context_subscribe", "pa_operation_unref", "pa_mainloop_iterate",
        "pa_mainloop_wakeup", "pa_context_disconnect", "pa_context_unref", "pa_mainloop_free"};
    for (size_t i = 0; i < sizeof needed / sizeof *needed; i++) if (!find(o->so, needed[i])) { if (o->so) dlclose(o->so); return; }
    o->loop = ((void *(*)(void))PA(o, "mainloop_new"))();
    pthread_mutex_init(&o->nap_lock, NULL);
    pthread_cond_init(&o->nap, NULL);
    o->watching = o->loop && outputs_link(o) && pthread_create(&o->thread, NULL, outputs_thread, o) == 0;
    if (!o->watching) outputs_quiet(o);
}
#endif

ae_result ae_outputs_open(void (*changed)(void *user), void *user, ae_outputs **out) {
    if (!out) return AE_ERR_ARGUMENT;
    *out = NULL;
    ae_outputs *o = calloc(1, sizeof *o);
    if (!o) return AE_ERR_MEMORY;
    o->changed = changed;
    o->user = user;
    ma_result m = context_new(AE_BACKEND_SYSTEM, NULL, &o->context);
    if (m != MA_SUCCESS) { free(o); return m == MA_NO_BACKEND ? AE_ERR_UNSUPPORTED : result_of(m); }
    o->have_context = true;
#ifdef MA_HAS_ALSA
    o->have_cards = o->context.backend != ma_backend_alsa && context_new(AE_BACKEND_ALSA, NULL, &o->cards) == MA_SUCCESS;
#endif
    pthread_mutex_init(&o->lock, NULL);
#ifdef MA_HAS_PULSEAUDIO
    if (changed && o->context.backend == ma_backend_pulseaudio) outputs_watch(o);
#endif
    *out = o;
    return AE_OK;
}

void ae_outputs_close(ae_outputs *o) {
    if (!o) return;
#ifdef MA_HAS_PULSEAUDIO
    if (o->watching) {
        atomic_store(&o->ends, true);
        pthread_mutex_lock(&o->nap_lock);
        o->closing = true;
        pthread_cond_signal(&o->nap);
        pthread_mutex_unlock(&o->nap_lock);
        ((void (*)(void *))PA(o, "mainloop_wakeup"))(o->loop);
        pthread_join(o->thread, NULL);
        pthread_cond_destroy(&o->nap);
        pthread_mutex_destroy(&o->nap_lock);
        outputs_quiet(o);
    }
#endif
    if (o->have_cards) ma_context_uninit(&o->cards);
    if (o->have_context) ma_context_uninit(&o->context);
    pthread_mutex_destroy(&o->lock);
    free(o);
}

ae_result ae_outputs_list(ae_outputs *o, ae_output_info *list, uint32_t room, uint32_t *count) {
    if (!o || !count || (room && !list)) return AE_ERR_ARGUMENT;
    ae_result r = AE_OK;
    *count = 0;
    pthread_mutex_lock(&o->lock);
    ma_context *c = &o->context;
#ifdef MA_HAS_PULSEAUDIO
    if (atomic_load(&o->old)) { // the sound server was restarted: this connection is dead
        if (o->have_context) ma_context_uninit(c);
        o->have_context = context_new(AE_BACKEND_SYSTEM, NULL, c) == MA_SUCCESS;
        if (o->have_context && c->backend != ma_backend_pulseaudio) { ma_context_uninit(c); o->have_context = false; } // gone once more
        if (!o->have_context) { pthread_mutex_unlock(&o->lock); return AE_ERR_DEVICE; }
        atomic_store(&o->old, false);
    }
#endif
    ma_device_info *found;
    ma_uint32 n;
    r = result_of(ma_context_get_devices(c, &found, &n, NULL, NULL));
    for (ma_uint32 i = 0; i < n && r == AE_OK; i++) {
        ae_output_info x = {.is_default = found[i].isDefault, .backend = AE_BACKEND_SYSTEM, .can_direct = c->backend == ma_backend_wasapi};
        id_text(c, &found[i], x.id);
        snprintf(x.name, sizeof x.name, "%s", found[i].name);
        ma_device_info more;
        if (*count < room && ma_context_get_device_info(c, ma_device_type_playback, &found[i].id, &more) == MA_SUCCESS)
            for (ma_uint32 j = 0; j < more.nativeDataFormatCount; j++) {
                ma_format f = more.nativeDataFormats[j].format;
                uint32_t bits = f == ma_format_unknown ? 0 : ma_get_bytes_per_sample(f) * 8;
                if (more.nativeDataFormats[j].sampleRate > x.rate) x.rate = more.nativeDataFormats[j].sampleRate;
                if (bits > x.bits) x.bits = bits;
            }
        if (*count < room) list[*count] = x;
        ++*count;
    }
#ifdef MA_HAS_ALSA
    void *lib = alsa_of(o->have_cards ? &o->cards : c);
    if (r == AE_OK && lib) cards_list(lib, list, room, count);
#endif
    pthread_mutex_unlock(&o->lock);
    return r;
}

#ifdef AE_TEST
void ae_device_test_notify(ae_device *d, int type) { noticed(d, (ma_device_notification_type)type); }
#endif
#endif
