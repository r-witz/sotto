// The player: decodes ahead into a ring buffer on one side, and renders from it on a real-time thread on the other.
// It does not open sound cards (see audio_device.c), and it reaches files only through ae_source.
//
// Only the feeding side touches files, memory allocation and locks. The two sides share the ring buffer and a few
// atomic numbers. The ring holds 64-bit floats, which carry every sample of every format exactly: integers of 8 to 32
// bits and both kinds of float.
//
// Why the ring needs no lock. Positions are not wrapped: the frame at position x is stored at x % cap.
// 1. Feeding writes only frames in [w, r + cap), then stores w (release). Rendering loads w (acquire), reads only
//    frames in [r, w), then stores r (release), which feeding loads (acquire). So a frame is written before it is read,
//    and read before it is overwritten.
// 2. A seek makes [r, w) stale. Feeding sets skip_to = w, and may overwrite the stale frames once no rendering that has
//    not seen skip_to is under way. Rendering stores rendering = 1 and then loads skip_to; feeding stores skip_to and
//    then loads rendering. All four are sequentially consistent, so at least one side sees the other: either rendering
//    starts at skip_to, or feeding waits for it to end. rendering = 0 is a release that feeding's load acquires, so the
//    reads of that rendering are over as well.
// 3. Taking frames back works the same way, with barrier in the place of skip_to: rendering stops at it. barrier is
//    lifted after w was lowered, and rendering loads barrier before w, so whoever sees it lifted sees the lower w.
// 4. The ring itself is replaced only while `yours` is set, under the lock: feeding waits then, and the rendering side
//    is the one that replaces it.
#include "audio_in.h"
#include "audio_conceal.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>
#ifndef AE_NO_THREADS
#include <pthread.h>
typedef pthread_mutex_t lock_t;
#define LOCK(m) pthread_mutex_lock(m)
#define UNLOCK(m) pthread_mutex_unlock(m)
#else
typedef int lock_t;
#define LOCK(m) (void)(m)
#define UNLOCK(m) (void)(m)
#endif

enum { CHUNK = 2048, SEGMENTS = 64, EVENTS = 64, COMMANDS = 32, PARAMS = 3 + AE_EQ_BANDS * 5 };
#define AHEAD_SECONDS 0.5 // the most a device asks for at once, which it does while resting (see ae_device_rest)
#define LEAVE_SECONDS 0.06 // extra wait before a card is stopped: PipeWire holds up to one of its periods more than it reports
#define FADE_SECONDS 0.008 // for pause, seek and recovery: long enough not to click
enum { CUT_PAST = 256, CUT_TAIL = 512 }; // frames that cut() predicts from, and the most it adds

// The part of the ring that belongs to one track. It ends where the next segment begins.
typedef struct {
    uint64_t from;     // ring position of its first frame
    uint64_t track;
    uint64_t start;    // position in the track at `from`, in the track's own frames
    uint64_t to;       // the same position in ring frames, counted from the start of the track
    uint32_t rate;     // of the ring
    ae_info info;
    double gain;
    bool resampled, mapped, announced, damaged, has_dsd;
    bool waits;        // for the ring to change format: it is not heard yet, whatever the position says
    bool tell;         // report AE_EVENT_TRACK_STARTED when it is heard
    uint64_t behind;   // ring frames until the track itself is heard: the end of the previous one was still in the resampler
    uint64_t late;     // the underrun count when it began to be heard
    uint64_t fade;     // ring frames at the start that are mixed with the previous track
} segment;

// One track on the feeding side: its source, its resampler and how far it has been decoded.
typedef struct {
    ae_source *src;
    ae_info info;
    bool has_dsd;
    uint64_t id;
    double gain;
    ae_resampler *rs;  // may outlive a source: consecutive tracks share it, which makes the join seamless
    uint32_t rs_rate, rs_channels; // the ring format it was made for
    uint64_t began;    // ring position where its frames start
    double *in;        // CHUNK frames waiting for the resampler
    size_t in_n, in_at;
    bool over;         // the source has ended or failed
    bool joined;       // the resampler goes on from the previous track
    bool placed;       // the source stands where aim() wants it: at frame `at`, or, with a resampler, at the input for ring frame `to`
    uint64_t at, to;
    uint64_t drop;     // ring frames to throw away first: they only fill the resampler's filter
    bool flushed;      // the resampler was told that no more input comes
    uint64_t damaged;
    uint64_t left;     // ring frames still to come; AE_UNKNOWN if not known
    // Ring position of the track's first frame, even if decoding began later in the track. A fraction, because tracks
    // that share a resampler need not begin on a ring frame.
    double zero;
    bool tell;         // report AE_EVENT_TRACK_STARTED when it is heard
    bool guessed;      // its length was not known before its end, so a seek may miss the exact frame
} deck;

typedef enum { CMD_NONE, CMD_CURRENT, CMD_NEXT, CMD_SEEK, CMD_CROSSFADE, CMD_GAIN } cmd_type;
typedef struct { cmd_type type; ae_source *src; ae_track track; uint64_t frame; double value; } command;

typedef enum { FEED_WORKED, FEED_FULL, FEED_IDLE } feed;

struct ae_player {
    ae_player_config cfg;
    _Atomic int format;

    // Rendering side, and what it shares. Positions count frames since the player was created. r never goes back; w
    // does so only in take_back.
    double *ring;
    size_t cap;                  // frames
    uint32_t rate, channels;     // of the ring
    bool dsd;                    // the ring holds the bytes of a DSD file, one per channel in each frame, for a card that is open for DoP
    _Atomic uint64_t w, r;       // written up to, read up to
    _Atomic uint64_t skip_to;    // everything before this is stale: a seek or a new track
    _Atomic int skip_soft;       // 1 when what follows starts in the middle of the music and must fade in
    _Atomic uint64_t barrier;    // rendering stops here: for a change of format, or see hold(). AE_UNKNOWN: no barrier
    _Atomic uint64_t eos;        // the music ends here. AE_UNKNOWN: not known yet
    _Atomic int rendering;
    _Atomic int cold;            // the device stopped in the middle of the music: what comes next fades in
    _Atomic int playing;
    _Atomic int hushed;          // silenced by the device for now, even while playing: see ae_player_hold
    _Atomic uint64_t underrun;   // frames of silence given because the ring was empty
    _Atomic uint32_t param_seq;  // odd while the parameters are being changed
    _Atomic uint64_t param[PARAMS]; // volume, equaliser on, headroom, filters: doubles, stored as bits
    _Atomic int silent;
    _Atomic int tail;            // of a sound that was cut. 1: the last rendering gave the end of it, 2: there is more
    _Atomic uint32_t clock_seq;  // guards the three below, like param_seq. 0: the latency was never set
    _Atomic uint64_t clock_r, clock_at, clock_delay; // the last rendering ended at frame clock_r, at time clock_at; it is heard clock_delay later (ns)
    struct {                     // used by the rendering side only
        uint32_t seq;
        double volume, headroom;
        bool eq;
        ae_biquad band[AE_EQ_BANDS];
        double z[AE_MAX_CHANNELS][AE_EQ_BANDS][2];
        double gain;             // the current gain, on its way to the target
        bool started, dry;       // dry: there was a gap, and there is not enough yet to go on
        bool quiet;              // the last frame given was silence
        bool anew;               // the ring was replaced: the new one starts at full gain, without a fade
        double past[CUT_PAST * AE_MAX_CHANNELS]; // the last frames given
        uint32_t past_n;
        double tail[CUT_TAIL * AE_MAX_CHANNELS]; // how they would have gone on, fading out: heard when the sound is cut
        uint32_t tail_n, tail_at;
        uint32_t rng[AE_MAX_CHANNELS];
    } o;

    // Shared between the feeding side and the application, under lock.
    lock_t lock;
    segment seg[SEGMENTS];
    unsigned seg_a, seg_n;
    ae_event ev[EVENTS];
    unsigned ev_a, ev_n;
    command cmd[COMMANDS];
    unsigned cmd_a, cmd_n;
    bool pending_seek, ended_sent, have_track;
    uint64_t seek_to;
    uint32_t next_rate, next_channels;
    bool next_dsd;
    ae_dop dop;                  // what the device says about DoP
    uint32_t not_rate, not_channels; // of the last DSD that the card did not open for
    // look: the volume, equaliser, crossfade or card changed, so DSD may have to go to the card in another way.
    // looking: the feeding side is dealing with that.
    bool look, looking;
    uint32_t for_rate, for_channels, as_rate, as_channels; // as_*: what the device really runs at when for_* is asked of it
    bool yours;                  // feeding has stopped at the barrier, and waits for the rendering side to replace the ring
    bool news;                   // something changed, and cfg.changed has not been called for it yet
    bool hurry;                  // a seek or a new current track is waiting or being done: what is being read, or is in the ring, is useless
    ae_source *reading;          // the source that the feeding side is reading right now
    uint64_t was_heard;          // the last answer of heard(); never goes back
    uint32_t why_device, device_rate, device_channels;
    ae_format device_format;
    bool exclusive;
    double user_volume;
    bool user_eq;
    double user_gains[AE_EQ_BANDS];
    bool quit;

    // Feeding side only.
    // Decoding runs ahead of what is heard. `old` keeps the previous track until the first frame of a (or of the fade
    // into b) is heard, at ring position `edge`. Until then, a seek or a new next track still concerns `old`.
    deck old, a, b, c;           // the previous track, the one being decoded, the next one, and the one after that while b is fading in
    uint64_t edge;
    double crossfade;
    uint64_t fade_len, fade_at;  // the crossfade, in ring frames: its length, and how much of it is written
    // fading: a crossfade is being written. faded: `edge` is where a crossfade began.
    // format_wait: a needs a ring of another format. done: a is over, or there is no track, and nothing follows.
    bool fading, faded, format_wait, done;
    bool stopped;                // a read was given up because of a command
    bool held;                   // see hold()
    uint64_t heal_to;            // up to here the ring still holds what was there before, which fades into what is written over it
    uint32_t heal_len;           // the length of that fade
    ae_track gain_later;         // a gain that was set during a crossfade: applied after it
    bool gain_waits;
    bool again, again_tell;      // make_again is at work; the start of its track has still to be reported
    double *mix;                 // scratch memory: three blocks of CHUNK frames
    feed last;                   // manual mode: the result of the last step
#ifndef AE_NO_THREADS
    pthread_t thread;
    pthread_cond_t wake, active; // for the feeding thread; for the thread that looks after the sound card
    bool card_waits;
    bool threaded;
#endif
};

static double bits_double(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
static uint64_t double_bits(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
static uint64_t max64(uint64_t a, uint64_t b) { return a > b ? a : b; }
static uint64_t min64(uint64_t a, uint64_t b) { return a < b ? a : b; }
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }

// Ring frames that must be ready before the sound starts, or starts again after a gap. With fewer, slow storage would
// make it stutter.
static uint64_t ahead(const ae_player *p) { return min64(p->cap / 2, (uint64_t)(AHEAD_SECONDS * p->rate)); }

static void event(ae_player *p, ae_event_type t, uint64_t track, ae_result r) {
    if (p->ev_n == EVENTS) { p->ev_a = (p->ev_a + 1) % EVENTS; p->ev_n--; } // nobody reads them: keep the newest
    p->ev[(p->ev_a + p->ev_n++) % EVENTS] = (ae_event){t, track, r};
    p->news = true;
}

// ------------------------------------------------------------------------------------------------ parameters

static void write_params(ae_player *p) {
    double v[PARAMS] = {p->user_volume, p->user_eq, 1};
    if (p->user_eq) ae_eq_design(p->user_gains, p->rate ? p->rate : 44100, (ae_biquad *)(v + 3), &v[2]);
    atomic_fetch_add_explicit(&p->param_seq, 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (int i = 0; i < PARAMS; i++) atomic_store_explicit(&p->param[i], double_bits(v[i]), memory_order_relaxed);
    atomic_fetch_add_explicit(&p->param_seq, 1, memory_order_release);
}

// ------------------------------------------------------------------------------------------------ rendering

static inline double noise(uint32_t *s) { // uniform, -0.5 to 0.5
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return (double)(int32_t)x * 0x1p-32;
}

#define QUANT(HALF, LO, HI, STORE) do { \
        for (size_t i = 0; i < n; i++) for (uint32_t c = 0; c < ch; c++) { \
            double v = x[i * ch + c] * (HALF); \
            if (dither) v += noise(&p->o.rng[c]) + noise(&p->o.rng[c]); \
            v = v != v ? 0 : v < (LO) ? (LO) : v > (HI) ? (HI) : v; \
            int32_t q = (int32_t)__builtin_rint(v); \
            STORE; \
        } } while (0)

// Whether all samples fit the output format as they are. They are then the file's own, or silence, and must not be dithered.
static bool exact(const double *x, size_t n, double half) {
    double off = 0;
    for (size_t i = 0; i < n; i++) { double v = x[i] * half; off += fabs(v - __builtin_rint(v)); }
    return off == 0;
}

static void store(ae_player *p, const double *x, void *out, size_t n, ae_format f) {
    uint32_t ch = p->channels;
    bool dither = (f == AE_S16 || f == AE_S24) && !exact(x, n * ch, f == AE_S16 ? 32768.0 : 8388608.0);
    switch (f) {
        case AE_S16: { int16_t *o = out; QUANT(32768.0, -32768.0, 32767.0, o[i * ch + c] = (int16_t)q); break; }
        case AE_S24: { uint8_t *o = out; QUANT(8388608.0, -8388608.0, 8388607.0,
                       uint8_t *b = o + (i * ch + c) * 3; b[0] = (uint8_t)q; b[1] = (uint8_t)((uint32_t)q >> 8); b[2] = (uint8_t)((uint32_t)q >> 16)); break; }
        case AE_S32: { int32_t *o = out; QUANT(2147483648.0, -2147483648.0, 2147483647.0, o[i * ch + c] = q); break; }
        case AE_F32: { float *o = out; for (size_t i = 0; i < n * ch; i++) o[i] = (float)x[i]; break; }
        case AE_F64: memcpy(out, x, n * ch * sizeof(double)); break;
        default: break;
    }
}

// Keeps the last frames given, for cut().
static void remember(ae_player *p, const double *x, size_t n) {
    uint32_t ch = p->channels, old = p->o.past_n;
    if (n >= CUT_PAST) { x += (n - CUT_PAST) * ch; n = CUT_PAST; }
    if (old + n > CUT_PAST) {
        uint32_t drop = old + (uint32_t)n - CUT_PAST;
        old -= drop;
        if (old) memmove(p->o.past, p->o.past + drop * ch, old * ch * sizeof(double));
    }
    memcpy(p->o.past + old * ch, x, n * ch * sizeof(double));
    p->o.past_n = old + (uint32_t)n;
}

// Called when the sound is about to stop or to jump. Predicts how it would have gone on and lets that fade out for up
// to FADE_SECONDS. Whatever comes instead fades in, unless the caller restores the gain. Takes about 20 us.
static void cut(ae_player *p) {
    uint32_t ch = p->channels, n = (uint32_t)(FADE_SECONDS * p->rate), have = p->o.past_n;
    if (n > CUT_TAIL) n = CUT_TAIL;
    p->o.tail_n = p->o.tail_at = 0;
    p->o.gain = 0;
    if (have < 8 || !n) return;
    double x[CUT_PAST], y[CUT_TAIL];
    for (uint32_t c = 0; c < ch; c++) {
        for (uint32_t i = 0; i < have; i++) x[i] = p->o.past[i * ch + c];
        ae_foretell(x, have, y, n);
        for (uint32_t i = 0; i < n; i++) { double f = cos(M_PI / 2 * (i + 0.5) / n); p->o.tail[i * ch + c] = y[i] * f * f; }
    }
    p->o.tail_n = n;
}

// Applies the equaliser, the volume and the fades, in place. With nothing to do, the samples are left untouched.
static void process(ae_player *p, double *x, size_t n, double target, double slope) {
    uint32_t ch = p->channels;
    if (p->o.eq) {
        // Two channels at once, and two bands in one pass: each value has to wait for the one before it, which leaves
        // time for both.
        typedef double pair __attribute__((vector_size(16)));
        const ae_biquad *used[AE_EQ_BANDS + 1];
        int id[AE_EQ_BANDS + 1], m = 0;
        static const ae_biquad flat = {1, 0, 0, 0, 0};
        for (int b = 0; b < AE_EQ_BANDS; b++) {
            const ae_biquad *q = &p->o.band[b];
            if (q->b0 != 1 || q->a1 != 0 || q->b1 != 0) { used[m] = q; id[m++] = b; }
        }
        if (m & 1) { used[m] = &flat; id[m] = -1; }
        for (uint32_t c = 0; c < ch; c += 2) for (int k = 0; k < m; k += 2) {
            const ae_biquad q = *used[k], u = *used[k + 1];
            bool two = c + 1 < ch;
            double none[2] = {0, 0}, *z0 = p->o.z[c][id[k]], *z1 = two ? p->o.z[c + 1][id[k]] : none;
            double *y0 = id[k + 1] < 0 ? none : p->o.z[c][id[k + 1]], *y1 = id[k + 1] < 0 || !two ? none : p->o.z[c + 1][id[k + 1]];
            pair s1 = {z0[0], z1[0]}, s2 = {z0[1], z1[1]}, t1 = {y0[0], y1[0]}, t2 = {y0[1], y1[1]};
            for (size_t i = 0; i < n; i++) {
                double *at = x + i * ch + c;
                pair v = {at[0], two ? at[1] : 0}, y = q.b0 * v + s1;
                s1 = q.b1 * v - q.a1 * y + s2;
                s2 = q.b2 * v - q.a2 * y;
                pair o = u.b0 * y + t1;
                t1 = u.b1 * y - u.a1 * o + t2;
                t2 = u.b2 * y - u.a2 * o;
                at[0] = o[0];
                if (two) at[1] = o[1];
            }
            // Denormal numbers are slow to compute with, and inaudible.
            #define KEEP(d, s) d = fabs(s) < 1e-30 ? 0 : (s)
            KEEP(z0[0], s1[0]); KEEP(z1[0], s1[1]); KEEP(z0[1], s2[0]); KEEP(z1[1], s2[1]);
            KEEP(y0[0], t1[0]); KEEP(y1[0], t1[1]); KEEP(y0[1], t2[0]); KEEP(y1[1], t2[1]);
            #undef KEEP
        }
        target *= p->o.headroom;
    }
    if (p->o.gain != 1 || target != 1) {
        double g = p->o.gain;
        for (size_t i = 0; i < n; i++) {
            if (g < target) { g += slope; if (g > target) g = target; }
            else if (g > target) { g -= slope; if (g < target) g = target; }
            for (uint32_t c = 0; c < ch; c++) x[i * ch + c] *= g;
        }
        p->o.gain = g;
    }
    for (size_t i = 0; i < n && p->o.tail_at < p->o.tail_n; i++, p->o.tail_at++) for (uint32_t c = 0; c < ch; c++)
        x[i * ch + c] += p->o.tail[p->o.tail_at * ch + c];
}

static bool sounds(ae_player *p) { return atomic_load_explicit(&p->playing, memory_order_relaxed) && !atomic_load_explicit(&p->hushed, memory_order_relaxed); }

static void read_params(ae_player *p) {
    uint32_t s = atomic_load_explicit(&p->param_seq, memory_order_acquire);
    if (s == p->o.seq || (s & 1)) return; // unchanged, or being written: take them next time
    double v[PARAMS];
    for (int i = 0; i < PARAMS; i++) v[i] = bits_double(atomic_load_explicit(&p->param[i], memory_order_relaxed));
    atomic_thread_fence(memory_order_acquire);
    if (atomic_load_explicit(&p->param_seq, memory_order_relaxed) != s) return;
    p->o.seq = s;
    p->o.volume = v[0];
    if ((v[1] != 0) != p->o.eq && p->o.started && p->o.gain > 0 && !p->o.quiet) cut(p); // the filters start and stop at once, which would click
    if (v[1] != 0 && !p->o.eq) memset(p->o.z, 0, sizeof p->o.z);
    p->o.eq = v[1] != 0;
    p->o.headroom = v[2];
    memcpy(p->o.band, v + 3, sizeof p->o.band);
}

size_t ae_player_render(ae_player *p, void *out, size_t frames) {
    ae_format f = (ae_format)atomic_load_explicit(&p->format, memory_order_relaxed);
    size_t size = ae_format_size(f), done = 0;
    uint32_t ch = p->channels;
    if (!ch || p->dsd) { memset(out, 0, frames * (ch ? ch : p->cfg.channels ? p->cfg.channels : 2) * size); return 0; }
    // Until `rendering` is cleared, this call may read frames that a seek has just made stale. drop_stale waits for it
    // before they are reused.
    atomic_store(&p->rendering, 1);
    read_params(p);
    bool playing = sounds(p);
    uint64_t r = atomic_load_explicit(&p->r, memory_order_relaxed);
    // barrier must be loaded before w: see point 3 at the top.
    uint64_t skip = atomic_load(&p->skip_to), barrier = atomic_load(&p->barrier), w = atomic_load_explicit(&p->w, memory_order_acquire);
    uint64_t eos = atomic_load_explicit(&p->eos, memory_order_acquire);
    double slope = 1 / (FADE_SECONDS * p->rate);
    if (atomic_load_explicit(&p->cold, memory_order_relaxed) && atomic_exchange(&p->cold, 0)) {
        p->o.past_n = p->o.tail_n = p->o.tail_at = 0;
        if (p->o.started) p->o.gain = 0;
    }
    if (skip > r) {
        r = skip;
        if (p->o.started && p->o.gain > 0) { // the old sound fades out under the new one
            double gain = p->o.gain;
            cut(p);
            if (playing && !atomic_load_explicit(&p->skip_soft, memory_order_relaxed)) p->o.gain = gain;
        }
    }
    if (w > barrier && r <= barrier) w = barrier; // if r is already past the barrier, take_back came too late and will say so
    if (p->o.dry && w - r < ahead(p) && eos == AE_UNKNOWN && barrier == AE_UNKNOWN) w = r;
    else p->o.dry = false;
    double target = playing ? p->o.volume : 0;
    // The first frame after a seek, of a new current track, or of a new ring.
    if (playing && (r == skip || p->o.anew) && r < w) {
        if (r == skip && atomic_load_explicit(&p->skip_soft, memory_order_relaxed)) p->o.gain = 0; // in the middle of the music: fade in
        else if (p->o.gain == 0) p->o.gain = p->o.eq ? target * p->o.headroom : target; // no fade
        p->o.anew = false;
    }
    // After silence, a gain left over from a louder volume no longer matters.
    if (playing && p->o.quiet && r < w) {
        double full = p->o.eq ? target * p->o.headroom : target;
        if (p->o.gain > full) p->o.gain = full;
    }
    if (r < w) p->o.quiet = false;
    double x[256 * AE_MAX_CHANNELS];
    bool active = playing || (p->o.started && p->o.gain > 0), rang = false;
    while (done < frames && active && r < w) {
        size_t n = frames - done, at = (size_t)(r % p->cap);
        if (n > 256) n = 256;
        if (n > w - r) n = (size_t)(w - r);
        if (n > p->cap - at) n = p->cap - at;
        memcpy(x, p->ring + at * ch, n * ch * sizeof(double));
        if (playing) p->o.started = true;
        process(p, x, n, target, slope);
        remember(p, x, n);
        store(p, x, (uint8_t *)out + done * ch * size, n, f);
        r += n;
        done += n;
        if (!playing && p->o.gain == 0) active = false;
    }
    if (done < frames) {
        size_t n = frames - done;
        uint8_t *o = (uint8_t *)out + done * ch * size;
        memset(o, 0, n * ch * size);
        bool early = active && p->o.started && r < eos && r < barrier, starved = playing && early;
        if (starved) atomic_fetch_add_explicit(&p->underrun, n, memory_order_relaxed);
        // The ring ran out in the middle of the music: let the sound fade out instead of dropping it.
        if (early && p->o.gain > 0) cut(p);
        if (!playing) { p->o.gain = 0; active = false; } // paused, with nothing left to fade out: the pause is complete
        p->o.quiet = true;
        p->o.dry |= starved;
        rang = p->o.tail_at < p->o.tail_n;
        for (size_t k = 0; k < n && p->o.tail_at < p->o.tail_n; k += 256) {
            size_t m = n - k < 256 ? n - k : 256;
            memset(x, 0, m * ch * sizeof(double));
            for (size_t i = 0; i < m && p->o.tail_at < p->o.tail_n; i++, p->o.tail_at++) for (uint32_t c = 0; c < ch; c++)
                x[i * ch + c] = p->o.tail[p->o.tail_at * ch + c];
            store(p, x, o + k * ch * size, m, f);
        }
        p->o.past_n = 0;
    }
    atomic_store_explicit(&p->silent, !(playing && r < eos) && !active && p->o.tail_at >= p->o.tail_n, memory_order_relaxed);
    atomic_store_explicit(&p->tail, p->o.tail_at < p->o.tail_n ? 2 : rang, memory_order_relaxed);
    atomic_store_explicit(&p->r, r, memory_order_release);
    atomic_store(&p->rendering, 0);
    return done;
}

// ae_player_render for a card that is open for DoP: gives the bytes of DSD unchanged, or DSD silence. channels: the
// card's. A ring that does not hold DSD, or whose DSD must be converted from now on, gives silence.
size_t ae_player_render_dsd(ae_player *p, uint8_t *out, size_t frames, uint32_t channels) {
    size_t done = 0;
    memset(out, AE_DSD_SILENCE, frames * channels);
    atomic_store(&p->rendering, 1);
    if (!p->dsd || p->channels != channels) { atomic_store(&p->rendering, 0); return 0; }
    read_params(p);
    bool playing = sounds(p) && p->o.volume == 1 && !p->o.eq;
    uint64_t r = atomic_load_explicit(&p->r, memory_order_relaxed);
    uint64_t skip = atomic_load(&p->skip_to), barrier = atomic_load(&p->barrier), w = atomic_load_explicit(&p->w, memory_order_acquire);
    uint64_t eos = atomic_load_explicit(&p->eos, memory_order_acquire);
    r = max64(r, skip);
    if (r <= barrier) w = min64(w, barrier);
    if (p->o.dry && w - r < ahead(p) && eos == AE_UNKNOWN && barrier == AE_UNKNOWN) w = r;
    else p->o.dry = false;
    for (; playing && done < frames && r < w; done++, r++) {
        const double *x = p->ring + (r % p->cap) * channels;
        for (uint32_t c = 0; c < channels; c++) out[done * channels + c] = (uint8_t)x[c];
    }
    p->o.started |= done > 0;
    if (done < frames && playing && p->o.started && r < eos && r < barrier) {
        atomic_fetch_add_explicit(&p->underrun, frames - done, memory_order_relaxed);
        p->o.dry = true;
    }
    atomic_store_explicit(&p->silent, !(playing && r < eos), memory_order_relaxed);
    atomic_store_explicit(&p->tail, 0, memory_order_relaxed);
    atomic_store_explicit(&p->r, r, memory_order_release);
    atomic_store(&p->rendering, 0);
    return done;
}

void ae_player_set_latency(ae_player *p, double seconds) {
    if (!(seconds >= 0 && seconds < 60)) seconds = 0;
    uint32_t s = atomic_load_explicit(&p->clock_seq, memory_order_relaxed);
    atomic_store_explicit(&p->clock_seq, s + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&p->clock_r, atomic_load_explicit(&p->r, memory_order_relaxed), memory_order_relaxed);
    atomic_store_explicit(&p->clock_at, now_ns(), memory_order_relaxed); // reads shared memory on every system here, without a system call
    atomic_store_explicit(&p->clock_delay, (uint64_t)(seconds * 1e9), memory_order_relaxed);
    atomic_store_explicit(&p->clock_seq, s + 2 ? s + 2 : 2, memory_order_release);
}

// ------------------------------------------------------------------------------------------------ feeding

// The ring frame that is leaving the speaker now. Under lock.
static uint64_t heard(ae_player *p) {
    uint64_t skip = atomic_load(&p->skip_to), r = max64(atomic_load(&p->r), skip), at, last, h = r;
    uint32_t s = atomic_load_explicit(&p->clock_seq, memory_order_acquire);
    if (!s) return p->was_heard = r;
    at = atomic_load_explicit(&p->clock_at, memory_order_relaxed) + atomic_load_explicit(&p->clock_delay, memory_order_relaxed);
    last = atomic_load_explicit(&p->clock_r, memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    uint64_t now = now_ns();
    if ((s & 1) || atomic_load_explicit(&p->clock_seq, memory_order_relaxed) != s) h = p->was_heard; // being written: the last answer will do
    else if (at > now) { uint64_t behind = (uint64_t)((double)(at - now) * 1e-9 * p->rate); h = last > behind ? last - behind : 0; }
    return p->was_heard = min64(r, max64(max64(h, skip), p->was_heard));
}
// The place in the segment's track, in its own frames, that belongs to ring frame `at`.
static uint64_t place_in(const segment *s, uint64_t at) {
    uint64_t in = at > s->from + s->behind ? at - s->from - s->behind : 0, frame = s->start + in;
    if (s->resampled && !s->waits && s->to != AE_UNKNOWN) in += s->to, frame = in / s->rate * s->info.rate + in % s->rate * s->info.rate / s->rate;
    return min64(frame, s->info.frames);
}
static segment *current_segment(ae_player *p);

static void wait_render(ae_player *p) {
    while (atomic_load(&p->rendering)) {
#ifndef AE_NO_THREADS
        nanosleep(&(struct timespec){0, 50000}, NULL);
#endif
    }
}

// Makes rendering stop at the write position, without counting it as an underrun, until let_go().
static void hold(ae_player *p) {
    atomic_store(&p->barrier, atomic_load_explicit(&p->w, memory_order_relaxed));
    p->held = true;
}

// Discards everything in the ring. Once this returns, rendering starts at the write position or later, so the memory
// before it may be reused. Only this side waits, never the real-time one, and for no longer than one rendering.
// Rendering is also held at the write position until there is something new (see hold).
static void drop_stale(ae_player *p, int soft) {
    uint64_t w = atomic_load_explicit(&p->w, memory_order_relaxed), r;
    hold(p);
    LOCK(&p->lock);
    // The tracks that were to follow go in the same step, so that nobody takes one of them for the track being heard,
    // or thinks that the music is over.
    current_segment(p);
    r = max64(atomic_load(&p->r), atomic_load(&p->skip_to));
    p->again_tell = false;
    for (unsigned i = 0; i < p->seg_n; i++) {
        const segment *s = &p->seg[(p->seg_a + i) % SEGMENTS];
        if (s->from <= r) p->again_tell = s->tell && !s->announced;
    }
    if (p->seg_n > 1) p->seg_n = 1;
    atomic_store(&p->eos, AE_UNKNOWN);
    atomic_store_explicit(&p->skip_soft, soft, memory_order_relaxed);
    atomic_store(&p->skip_to, w);
    UNLOCK(&p->lock);
    wait_render(p);
}

// Ends hold(), once enough is written to start with or nothing more will come.
static void let_go(ae_player *p) {
    if (!p->held || p->format_wait) return;
    if (!p->done && atomic_load_explicit(&p->w, memory_order_relaxed) - max64(atomic_load(&p->r), atomic_load(&p->skip_to)) < ahead(p)) return;
    p->held = false;
    atomic_store(&p->barrier, AE_UNKNOWN);
}

// Takes back what was written from `edge` on. eos is the new end of the music (AE_UNKNOWN: not known yet). False if
// rendering has already reached the edge.
static bool take_back(ae_player *p, uint64_t edge, uint64_t eos) {
    if (max64(atomic_load(&p->r), atomic_load(&p->skip_to)) >= edge) return false;
    uint64_t was = atomic_load(&p->barrier);
    atomic_store(&p->barrier, edge);
    wait_render(p); // from now on, rendering stops at the edge
    LOCK(&p->lock);
    bool ok = atomic_load_explicit(&p->r, memory_order_acquire) < edge;
    if (ok) {
        p->yours = p->format_wait = p->held = false;
        atomic_store_explicit(&p->w, edge, memory_order_release);
        atomic_store_explicit(&p->eos, eos, memory_order_release);
        while (p->seg_n && p->seg[(p->seg_a + p->seg_n - 1) % SEGMENTS].from >= edge) p->seg_n--;
    }
    UNLOCK(&p->lock);
    atomic_store(&p->barrier, ok ? AE_UNKNOWN : was);
    return ok;
}

static void deck_free(deck *k) {
    ae_source_close(k->src);
    ae_resampler_destroy(k->rs);
    free(k->in);
    memset(k, 0, sizeof *k);
}

// Converts a number of the track's frames to ring frames. Rounds up, so that every instant before the end gets a frame.
static uint64_t to_ring(const ae_player *p, const deck *k, uint64_t frames) {
    uint64_t from = k->info.rate, to = p->rate, whole;
    if (frames == AE_UNKNOWN || !from || __builtin_mul_overflow(frames / from, to, &whole)) return AE_UNKNOWN;
    return from == to ? frames : whole + (frames % from * to + from - 1) / from;
}

static void fail(ae_player *p, const deck *k, ae_result r) {
    LOCK(&p->lock);
    event(p, AE_EVENT_ERROR, k->id, r);
    UNLOCK(&p->lock);
}

// Before a source is read: from now on, a command that makes the read pointless can interrupt it. False if there
// already is one.
static bool begin_read(ae_player *p, ae_source *s) {
    LOCK(&p->lock);
    p->stopped = p->hurry || p->quit;
    p->reading = p->stopped ? NULL : s;
    UNLOCK(&p->lock);
    return !p->stopped;
}
static void end_read(ae_player *p) {
    LOCK(&p->lock);
    p->reading = NULL;
    UNLOCK(&p->lock);
}

// Sets where the deck goes on: at this frame of its track, or, if it is resampled, at ring frame `to` (AE_UNKNOWN: the
// one that belongs to the frame). Nothing is read yet.
static void aim(deck *k, uint64_t frame, uint64_t to) {
    k->at = k->info.frames_exact && frame > k->info.frames ? k->info.frames : frame;
    k->to = to;
    k->placed = k->joined = false;
    k->tell = frame == 0;
}

// Moves the deck to where aim() put it, ready to give frames in the ring's format. False: it failed or was interrupted.
static bool place(ae_player *p, deck *k) {
    if (k->placed) return !k->over;
    bool convert = k->info.rate != p->rate;
    uint64_t from = k->at, to = k->to != AE_UNKNOWN ? k->to : to_ring(p, k, k->at);
    ae_result r = AE_OK;
    if (!k->in && !(k->in = malloc(sizeof(double) * CHUNK * AE_MAX_CHANNELS))) r = AE_ERR_MEMORY;
    if (k->rs && (!convert || k->rs_rate != p->rate || k->rs_channels != p->channels)) { ae_resampler_destroy(k->rs); k->rs = NULL; k->joined = false; }
    if (convert && !k->rs && r == AE_OK) r = ae_resampler_create(k->info.rate, k->rs_rate = p->rate, k->rs_channels = p->channels, &k->rs);
    k->in_n = k->in_at = 0;
    if (!k->joined) k->drop = 0; // a joined deck keeps what the previous track still had to drop
    if (convert && k->rs && !k->joined) { ae_resampler_place(k->rs, to, &from, &k->drop); k->flushed = false; }
    ae_source_interrupt(k->src, 0);
    if (r == AE_OK && from != ae_source_position(k->src)) {
        if (!begin_read(p, k->src)) return false;
        r = ae_source_seek(k->src, from);
        end_read(p);
        if (r == AE_ERR_STOPPED) { p->stopped = true; return false; }
    }
    k->placed = true;
    k->over = r != AE_OK;
    k->left = k->info.frames_exact ? to_ring(p, k, k->info.frames) : AE_UNKNOWN;
    if (k->left != AE_UNKNOWN) k->left -= min64(to, k->left);
    if (k->over) fail(p, k, r);
    return !k->over;
}

// Changes the number of channels, in place. Mixing down to stereo uses the usual -3 dB for centre and surrounds.
static void map_channels(double *x, size_t n, uint32_t from, uint32_t to) {
    if (from == to) return;
    const double h = 0.70710678118654752;
    if (to > from) for (size_t i = n; i-- > 0;) {
        double f[AE_MAX_CHANNELS] = {0};
        for (uint32_t c = 0; c < from; c++) f[c] = x[i * from + c];
        if (from == 1) f[1] = f[0];
        for (uint32_t c = 0; c < to; c++) x[i * to + c] = f[c];
    } else for (size_t i = 0; i < n; i++) {
        double f[AE_MAX_CHANNELS] = {0}, l, r;
        for (uint32_t c = 0; c < from; c++) f[c] = x[i * from + c];
        if (to > 2) { for (uint32_t c = 0; c < to; c++) x[i * to + c] = f[c]; continue; }
        if (from == 2) { l = f[0]; r = f[1]; }
        else {
            double norm = 1 / (1 + h + (from > 4 ? h : 0));
            uint32_t s = from == 4 ? 2 : from == 3 ? 8 : from >= 6 ? 4 : 3; // the first surround channel; 8: there is none
            double centre = from == 4 ? 0 : f[2] * h;
            l = f[0] + centre + (s < from ? f[s] * h : 0);
            r = f[1] + centre + (s + 1 < from ? f[s + 1] * h : 0);
            // 6.1: one channel behind, two at the sides.
            if (from == 7) { l = f[0] + centre + f[5] * h + f[4] * 0.5; r = f[1] + centre + f[6] * h + f[4] * 0.5; norm = 1 / (1.5 + 2 * h); }
            if (from == 8) { l += f[6] * h; r += f[7] * h; norm = 1 / (1 + 3 * h); }
            l *= norm; r *= norm;
        }
        if (to == 1) x[i] = 0.5 * (l + r);
        else { x[i * 2] = l; x[i * 2 + 1] = r; }
    }
}

static void check_damage(ae_player *p, deck *k) {
    uint64_t d = ae_source_damaged_frames(k->src);
    if (d == k->damaged) return;
    bool first = !k->damaged;
    k->damaged = d;
    LOCK(&p->lock);
    if (first) event(p, AE_EVENT_DAMAGED, k->id, AE_ERR_CORRUPT);
    for (unsigned i = 0; i < p->seg_n; i++) {
        segment *s = &p->seg[(p->seg_a + i) % SEGMENTS];
        if (s->track == k->id) s->damaged = true;
    }
    UNLOCK(&p->lock);
}

// Reads up to n frames of the deck's source, with the ring's channels and the track's gain. 0 at its end, after an
// error, or when the read was interrupted.
static size_t deck_read(ae_player *p, deck *k, double *out, size_t n) {
    if (k->over) return 0;
    size_t got = 0;
    bool direct = k->info.channels <= p->channels;
    if (!direct && n > CHUNK) n = CHUNK;
    // If the file has no more channels than the ring, samples are read into `out` and spread in place; if it has more,
    // they go through p->mix.
    double *to = direct ? out : p->mix;
    if (!begin_read(p, k->src)) return 0;
    ae_result r = p->dsd ? ae_source_read_dsd(k->src, (uint8_t *)p->mix, n < CHUNK ? n : CHUNK, &got) : ae_source_read(k->src, to, n, AE_F64, &got);
    end_read(p);
    if (r == AE_ERR_STOPPED) { p->stopped = true; return 0; }
    if (r != AE_OK) {
        k->over = true;
        check_damage(p, k);
        if (r != AE_END) fail(p, k, r);
        return 0;
    }
    if (p->dsd) {
        for (size_t i = 0; i < got * p->channels; i++) out[i] = ((const uint8_t *)p->mix)[i];
        return got;
    }
    check_damage(p, k);
    map_channels(to, got, k->info.channels, p->channels);
    if (!direct) memcpy(out, to, got * p->channels * sizeof(double));
    // A float file can contain NaN, infinities and absurd values: they become silence.
    if (k->info.is_float) for (size_t i = 0; i < got * p->channels; i++) if (!(fabs(out[i]) < 1e6)) out[i] = 0;
    if (k->gain != 1) for (size_t i = 0; i < got * p->channels; i++) out[i] *= k->gain;
    return got;
}

// Up to n frames in the ring's format, through the resampler if there is one. With flush, the resampler is emptied when
// the source is over.
static size_t pull(ae_player *p, deck *k, double *out, size_t n, bool flush) {
    if (!k->rs) return deck_read(p, k, out, n);
    size_t made = 0;
    while (made < n && !p->stopped) {
        if (k->in_at == k->in_n && !k->over) {
            k->in_at = 0;
            k->in_n = deck_read(p, k, k->in, CHUNK);
        }
        size_t in = k->in_n - k->in_at, o = n - made;
        if (!in && (!k->over || !(flush || k->flushed))) break;
        if (!in) k->flushed = true;
        if (ae_resampler_process(k->rs, in ? k->in + k->in_at * p->channels : NULL, &in, out + made * p->channels, &o) != AE_OK) break;
        k->in_at += in;
        made += o;
        if (!o && !in) break;
    }
    return made;
}

// Like pull, but first throws away the frames in `drop`, and keeps count of what is left. 0 means that the source is
// over (with flush, the resampler has been emptied too) or that reading was interrupted.
static size_t deck_pull(ae_player *p, deck *k, double *out, size_t n, bool flush) {
    while (k->drop) {
        size_t m = pull(p, k, out, (size_t)min64(k->drop, n), flush);
        if (!m) return 0;
        k->drop -= m;
    }
    size_t made = pull(p, k, out, n, flush);
    if (k->left != AE_UNKNOWN) k->left -= min64(made, k->left);
    return made;
}

// Why a track's DSD is converted to PCM, as AE_WHY_ bits; 0 if it is not. Under lock.
static uint32_t converted(const ae_player *p, const ae_info *i, bool has_dsd, double gain) {
    uint32_t why = p->dop == AE_DOP_CANNOT || p->cfg.rate || p->cfg.channels || (p->not_rate == i->rate && p->not_channels == i->channels)
        ? AE_WHY_DSD_REFUSED : 0;
    if (!has_dsd) why |= AE_WHY_DSD_FILE;
    if (p->dop == AE_DOP_OFF) why = 0; // DoP was not asked for, so nothing refused it
    if (p->user_volume != 1) why |= AE_WHY_VOLUME;
    if (p->user_eq) why |= AE_WHY_EQUALISER;
    if (p->crossfade > 0) why |= AE_WHY_CROSSFADE;
    if (gain != 1) why |= AE_WHY_TRACK_GAIN;
    return why || p->dop == AE_DOP_OFF ? why | AE_WHY_DSD_CONVERTED : 0;
}

// The ring format that this track needs. True if it goes to the card as DSD. Under lock.
static bool wanted(const ae_player *p, const deck *k, uint32_t *rate, uint32_t *channels) {
    const ae_info *i = &k->info;
    *rate = i->rate;
    *channels = i->channels;
    if (k->has_dsd && !converted(p, i, true, k->gain)) return true;
    *rate = p->cfg.rate ? p->cfg.rate : i->rate;
    *channels = p->cfg.channels ? p->cfg.channels : i->channels;
    if (p->as_rate && *rate == p->for_rate && *channels == p->for_channels) { *rate = p->as_rate; *channels = p->as_channels; }
    return false;
}

// Replaces the ring. Under lock, while nobody feeds or renders.
static ae_result ring_format(ae_player *p, uint32_t rate, uint32_t channels, bool dsd) {
    double s = p->cfg.buffer_seconds > 0 ? p->cfg.buffer_seconds : 10;
    size_t cap = (size_t)((s < 0.05 ? 0.05 : s > 30 ? 30 : s) * rate), most = ((size_t)16 << 20) / (channels * sizeof(double));
    if (!(p->cfg.buffer_seconds > 0) && cap > most) cap = most;
    if (cap < CHUNK * 2) cap = CHUNK * 2;
    double *ring = malloc(cap * channels * sizeof(double));
    if (!ring) return AE_ERR_MEMORY;
#ifdef AE_FUZZ
    memset(ring, 0x7E, cap * channels * sizeof(double)); // makes frames stand out that are read without having been written
#endif
    free(p->ring);
    p->heal_to = 0; // the new ring holds nothing to fade from
    p->ring = ring;
    p->cap = cap;
    p->rate = rate;
    p->channels = channels;
    p->dsd = dsd;
    write_params(p);
    return AE_OK;
}

// What is written from ring frame `from` on belongs to this deck. Under lock.
static void add_segment(ae_player *p, const deck *k, uint64_t from, uint64_t fade, bool waits) {
    while (p->seg_n && p->seg[(p->seg_a + p->seg_n - 1) % SEGMENTS].from >= from) p->seg_n--;
    if (p->seg_n == SEGMENTS) { p->seg_a = (p->seg_a + 1) % SEGMENTS; p->seg_n--; }
    p->seg[(p->seg_a + p->seg_n++) % SEGMENTS] = (segment){.from = from, .track = k->id, .start = k->at, .to = to_ring(p, k, k->at),
        .rate = p->rate, .info = k->info, .gain = k->gain, .resampled = k->info.rate != p->rate, .mapped = k->info.channels != p->channels,
        .damaged = k->damaged != 0, .has_dsd = k->has_dsd,
        .behind = k->joined && k->zero > (double)from ? (uint64_t)rint(k->zero - (double)from) : 0,
        .waits = waits, .tell = k->tell, .late = atomic_load(&p->underrun), .fade = fade};
}

// Goes on with deck a at the write position. If it needs another ring format, it waits until the rendering side has
// replaced the ring. fresh: nothing written before it counts any more.
static void start_track(ae_player *p, bool fresh) {
    uint32_t rate, channels;
    uint64_t w = atomic_load_explicit(&p->w, memory_order_relaxed);
    LOCK(&p->lock);
    if (fresh) p->seg_n = 0;
    bool dsd = wanted(p, &p->a, &rate, &channels);
    p->format_wait = rate != p->rate || channels != p->channels || dsd != p->dsd;
    if (p->format_wait) {
        p->next_dsd = dsd;
        p->next_rate = rate;
        p->next_channels = channels;
        hold(p);
    }
    p->yours = p->format_wait;
    add_segment(p, &p->a, w, 0, p->format_wait);
    p->a.began = w;
    if (!p->a.joined) p->a.zero = (double)w - (double)(p->a.to != AE_UNKNOWN ? p->a.to : to_ring(p, &p->a, p->a.at));
    atomic_store_explicit(&p->eos, AE_UNKNOWN, memory_order_release);
    UNLOCK(&p->lock);
}

static double gain_of(const ae_track *t) {
    if (t->gain_db == 0) return 1;
    double g = pow(10, t->gain_db / 20);
    return t->peak > 0 && g * t->peak > 1 ? 1 / t->peak : g;
}

static void take_source(deck *k, const command *c) {
    k->src = c->src;
    ae_source_info(c->src, &k->info);
    k->has_dsd = ae_source_has_dsd(c->src);
    k->id = c->track.id;
    k->gain = gain_of(&c->track);
    k->over = k->guessed = false;
    k->damaged = 0;
    aim(k, 0, AE_UNKNOWN);
}
// At its end, every source knows its length. True if the exact length was not known before.
static bool learn_length(deck *k) {
    if (k->info.frames_exact) return false;
    ae_source_info(k->src, &k->info);
    return k->guessed = k->info.frames_exact;
}

// Moves a deck to another place, and leaves `from` empty.
static void shift(deck *to, deck *from) {
    deck_free(to);
    *to = *from;
    memset(from, 0, sizeof *from);
}

// Whether deck a's resampler can simply go on with deck b.
static bool joins(ae_player *p) {
    if (!p->b.src || p->b.info.rate != p->a.info.rate) return false;
    uint32_t rate, channels;
    LOCK(&p->lock);
    bool dsd = wanted(p, &p->b, &rate, &channels) || p->dsd;
    UNLOCK(&p->lock);
    return !dsd && rate == p->rate && channels == p->channels;
}

// Goes on with deck b after deck a, whose last frame has been written.
static void advance(ae_player *p) {
    if (p->done) hold(p); // b came late: until it is decoded there is silence, not an underrun
    ae_resampler *rs = NULL;
    if (p->a.rs && !p->a.flushed && joins(p)) { rs = p->a.rs; p->a.rs = NULL; }
    shift(&p->old, &p->a);
    shift(&p->a, &p->b);
    aim(&p->a, 0, AE_UNKNOWN);
    if (rs) { ae_resampler_destroy(p->a.rs); p->a.rs = rs; p->a.rs_rate = p->rate; p->a.rs_channels = p->channels; p->a.joined = true;
        p->a.drop = p->old.drop;
        // The end of the previous track is still in the resampler.
        p->a.zero = p->old.zero + (double)ae_source_position(p->old.src) * p->rate / p->old.info.rate;
    }
    p->edge = atomic_load_explicit(&p->w, memory_order_relaxed);
    p->faded = p->done = false;
    start_track(p, false);
}

// The length of the crossfade from deck a to deck b, in ring frames; 0 if there is none.
static uint64_t fade_length(ae_player *p) {
    if (!(p->crossfade > 0) || !p->b.src || !p->a.info.frames_exact) return 0;
    uint32_t rate, channels;
    LOCK(&p->lock);
    bool dsd = wanted(p, &p->b, &rate, &channels) || p->dsd;
    UNLOCK(&p->lock);
    if (dsd || rate != p->rate || channels != p->channels) return 0;
    uint64_t len = min64((uint64_t)(p->crossfade * p->rate), to_ring(p, &p->a, p->a.info.frames) / 2);
    return p->b.info.frames == AE_UNKNOWN ? len : min64(len, to_ring(p, &p->b, p->b.info.frames) / 2);
}

// Makes deck a give its last `len` ring frames again, as far as they have been written: they were mixed with another
// track, or are to be mixed now. False if there is nothing to take back, or if it is too late.
// taken: they have already been taken back, up to `edge`. (p->faded does not tell: it stays set while a track that was
// faded in is heard.)
static bool redo_end(ae_player *p, uint64_t len, bool taken) {
    uint64_t w = atomic_load_explicit(&p->w, memory_order_relaxed), all = to_ring(p, &p->a, p->a.info.frames);
    uint64_t back = len - (p->done || p->a.over || p->a.left == AE_UNKNOWN ? 0 : min64(p->a.left, len)), edge = taken ? p->edge : w - back;
    if (!taken && (!back || back >= w - p->a.began || !take_back(p, edge, AE_UNKNOWN))) return false;
    aim(&p->a, p->a.info.frames - min64(len, p->a.info.frames), all - min64(len, all)); // without a resampler, a ring frame is a frame of the track
    // A resampler that went on from the previous track does not hit the same instants as a new one, and a source with a
    // guessed length may not seek to the exact frame. A short fade from what is still in the ring hides that.
    p->heal_len = p->a.info.rate == p->rate && !p->a.guessed ? 0 : (uint32_t)min64((uint64_t)(FADE_SECONDS * p->rate), len);
    p->heal_to = edge + p->heal_len;
    p->done = p->faded = false;
    return true;
}

// Deck a's resampler was emptied, because nothing followed that it could go on with. Now something does: write the end
// again, and join the two without a seam.
static bool seamless(ae_player *p) {
    return p->a.rs && p->a.flushed && p->a.info.frames_exact && joins(p) && redo_end(p, (uint64_t)(FADE_SECONDS * 2 * p->rate), false);
}

static void do_next(ae_player *p, const command *c) {
    uint64_t w = atomic_load_explicit(&p->w, memory_order_relaxed);
    // The end of the track being heard is still in the resampler, which has already gone on with the next one.
    bool inside = p->old.src && !p->fading && p->a.joined && p->old.info.frames_exact;
    if ((p->old.src || p->fading) && take_back(p, p->edge, p->faded || inside || c->src ? AE_UNKNOWN : p->edge)) {
        // The next track has been decoded, but not heard yet: the new one takes its place.
        if (!p->fading) shift(&p->a, &p->old);
        p->fading = false;
        p->done = true;
        if (!p->faded) hold(p);
        LOCK(&p->lock);
        if (p->a.began >= p->edge) add_segment(p, &p->a, p->edge, 0, false); // all of it was in the fade, so its segment is gone
        UNLOCK(&p->lock);
        if (p->faded) { // its end was mixed: decode it again
            redo_end(p, p->fade_len, true);
            p->heal_len = (uint32_t)min64(p->heal_len, w - p->edge);
            p->heal_to = p->edge + p->heal_len;
        } else if (inside) {
            uint64_t all = to_ring(p, &p->a, p->a.info.frames), to = (uint64_t)fmax(0, rint((double)p->edge - p->a.zero));
            if (to < all) {
                // What is still in the ring begins with the same sound: fade from it into the new samples.
                aim(&p->a, p->a.info.frames, to);
                p->heal_len = (uint32_t)min64((uint64_t)(FADE_SECONDS * p->rate), min64(all - to, w - p->edge));
                p->heal_to = p->edge + p->heal_len;
                p->done = false;
            } else if (!c->src) atomic_store_explicit(&p->eos, p->edge, memory_order_release);
        }
        if (!c->src || !p->done) let_go(p);
        deck_free(&p->b);
    }
    deck *to = p->fading ? &p->c : &p->b;
    deck_free(to);
    if (!c->src) return;
    take_source(to, c);
    if (p->fading) return;
    // Usually there is time. But part of the end that the fade needs may have been written without it.
    if (p->a.src && !p->done) {
        uint64_t len = p->a.placed && p->a.left != AE_UNKNOWN ? fade_length(p) : 0;
        if (p->a.left < len) redo_end(p, len, false);
        return;
    }
    LOCK(&p->lock);
    p->ended_sent = false;
    UNLOCK(&p->lock);
    // The next track came after the end was decoded, but maybe in time for a crossfade, or for one resampler to join
    // both without a seam.
    if (p->a.src) {
        uint64_t len = fade_length(p);
        if (len ? redo_end(p, len, false) : seamless(p)) return;
    }
    advance(p);
}

static void seek_done(ae_player *p) { // under lock. Another seek may already be waiting
    p->pending_seek = false;
    for (unsigned i = 0; i < p->cmd_n; i++) p->pending_seek |= p->cmd[(p->cmd_a + i) % COMMANDS].type == CMD_SEEK;
}
// Whether the previous track is still the one heard at this ring frame. Under lock.
static bool before_edge(const ae_player *p, uint64_t at) {
    // Nothing of the previous track was left to hear: the track that waits for its format is already the current one.
    bool told = p->seg_n && p->seg[p->seg_a].waits;
    return (p->old.src || p->fading) && (at < p->edge || (p->format_wait && !told));
}

// Seeks to `frame` in the track that is heard at ring frame `at`.
static void do_seek(ae_player *p, uint64_t frame, uint64_t at) {
    if (p->a.src) {
        LOCK(&p->lock);
        bool back = before_edge(p, at);
        UNLOCK(&p->lock);
        if (back) { // return to the track that is heard
            // The track given last stays the next one, even if it came too late to replace the one already decoded.
            if (!p->fading) { if (!p->b.src) shift(&p->b, &p->a); shift(&p->a, &p->old); }
            else if (p->c.src) shift(&p->b, &p->c);
            aim(&p->b, 0, AE_UNKNOWN);
        } else if (p->fading) {
            shift(&p->a, &p->b);
            shift(&p->b, &p->c);
        }
        deck_free(&p->old);
        deck_free(&p->c);
        p->fading = p->faded = p->done = false;
        p->heal_to = 0;
        drop_stale(p, frame != 0);
        aim(&p->a, frame, AE_UNKNOWN);
        if (p->again) p->a.tell = p->again_tell;
        start_track(p, true);
    }
    LOCK(&p->lock);
    if (p->a.src) p->ended_sent = false;
    seek_done(p);
    UNLOCK(&p->lock);
}

static void do_current(ae_player *p, const command *c) {
    drop_stale(p, 0);
    deck_free(&p->old);
    deck_free(&p->a);
    deck_free(&p->b);
    deck_free(&p->c);
    p->fading = p->faded = p->done = false;
    p->heal_to = 0;
    if (c->src) take_source(&p->a, c);
    LOCK(&p->lock);
    p->ended_sent = false;
    if (!c->src) { // nothing is loaded any more: reported only now that every source is closed
        p->seg_n = 0;
        p->format_wait = false;
        p->done = p->news = true;
        atomic_store_explicit(&p->eos, atomic_load_explicit(&p->w, memory_order_relaxed), memory_order_release);
    }
    UNLOCK(&p->lock);
    if (c->src) start_track(p, true);
    else let_go(p);
}

// Makes everything from ring frame r on again, with another gain or for another way to the card.
// This is a seek to the same place.
static void make_again(ae_player *p, uint64_t r) {
    uint64_t at = 0;
    LOCK(&p->lock);
    for (unsigned i = 0; i < p->seg_n; i++) {
        const segment *s = &p->seg[(p->seg_a + i) % SEGMENTS];
        if (s->from <= r) at = place_in(s, r);
    }
    if (p->pending_seek) at = p->seek_to; // a seek has not been done yet: go there instead
    p->pending_seek = true; // until the seek is done, seek_to is the position reported
    p->seek_to = at;
    UNLOCK(&p->lock);
    p->again = true;
    do_seek(p, at, r);
    p->again = false;
}

// Ring frames left of a crossfade that is being given; 0: none. Such a mix cannot be made again from its middle on,
// because the outgoing track would be cut off.
static uint64_t fade_left(ae_player *p) {
    uint64_t r = max64(atomic_load(&p->r), atomic_load(&p->skip_to));
    return p->faded && r >= p->edge && r < p->edge + p->fade_len ? p->edge + p->fade_len - r : 0;
}

static void do_gain(ae_player *p, const ae_track *t) {
    double g = gain_of(t);
    bool redo = false;
    deck *all[] = {&p->old, &p->a, &p->b, &p->c};
    if (fade_left(p) && (!p->gain_waits || p->gain_later.id == t->id)) {
        for (int i = 0; i < 4; i++) redo |= all[i]->src && all[i]->id == t->id;
        p->gain_later = *t;
        p->gain_waits = redo;
        return;
    }
    uint64_t r = max64(atomic_load(&p->r), atomic_load(&p->skip_to));
    for (int i = 0; i < 4; i++) if (all[i]->src && all[i]->id == t->id && all[i]->gain != g) {
        all[i]->gain = g;
        if (i == 1 && p->format_wait) { // nothing of it is written yet: only its format is decided again
            LOCK(&p->lock);
            p->yours = false;
            UNLOCK(&p->lock);
        } else redo |= i == 0 ? r < p->edge : i == 1 || (i == 2 && p->fading);
    }
    if (redo && !fade_left(p) && r < atomic_load(&p->eos)) make_again(p, r); // what was decoded ahead has the old gain
}

// Decides again whether DSD may go to the card unconverted. If the ring holds the wrong kind from the next frame on,
// that part is made again.
static void look_again(ae_player *p) {
    uint64_t r = max64(atomic_load(&p->r), atomic_load(&p->skip_to));
    bool redo = false;
    LOCK(&p->lock);
    p->look = false; // cleared first, so that a change from now on is noticed
    p->looking = true;
    for (unsigned i = 0; i < p->seg_n; i++) {
        const segment *s = &p->seg[(p->seg_a + i) % SEGMENTS], *next = i + 1 < p->seg_n ? &p->seg[(p->seg_a + i + 1) % SEGMENTS] : NULL;
        if (!s->waits && !(next && next->from <= r)) redo |= (s->has_dsd && !converted(p, &s->info, true, s->gain)) != p->dsd;
    }
    redo = redo && r < atomic_load(&p->eos);
    if (!redo && p->format_wait) p->yours = false; // decide on the next format again
    UNLOCK(&p->lock);
    if (redo) make_again(p, r);
    LOCK(&p->lock);
    p->looking = false;
    UNLOCK(&p->lock);
}

static void run_commands(ae_player *p) {
    for (;;) {
        LOCK(&p->lock);
        if (!p->cmd_n) { UNLOCK(&p->lock); return; }
        command c = p->cmd[p->cmd_a];
        p->cmd_a = (p->cmd_a + 1) % COMMANDS;
        p->cmd_n--;
        bool moves = c.type == CMD_CURRENT || c.type == CMD_SEEK;
        uint64_t at = heard(p);
        // The track that the seek was meant for has ended in the meantime: the seek is ignored, and the next track
        // plays from its start.
        const deck *gone = p->fading ? &p->a : &p->old, *here = p->fading ? &p->b : &p->a;
        if (c.type == CMD_SEEK && c.track.id && gone->src && c.track.id == gone->id && c.track.id != here->id && !before_edge(p, at)) {
            seek_done(p);
            c.type = CMD_NONE;
        } else if (moves) p->yours = false;
        // While this is being done, nobody may conclude that the music is over.
        if (c.type == CMD_CURRENT || (c.type == CMD_NEXT && c.src) || (c.type == CMD_SEEK && p->a.src)) {
            if (p->done) hold(p);
            atomic_store(&p->eos, AE_UNKNOWN);
        }
        UNLOCK(&p->lock);
        switch (c.type) {
            case CMD_NONE: break;
            case CMD_CURRENT: do_current(p, &c); break;
            case CMD_NEXT: do_next(p, &c); break;
            case CMD_SEEK: do_seek(p, c.frame, at); break;
            case CMD_CROSSFADE:
                LOCK(&p->lock);
                p->crossfade = c.value;
                p->look |= p->dop != AE_DOP_OFF; // |=, because it may be set already: DoP can have been turned off since this command was posted
                UNLOCK(&p->lock);
                break;
            case CMD_GAIN: do_gain(p, &c.track); break;
        }
        if (!moves) continue;
        LOCK(&p->lock);
        p->hurry = false; // unless another one is waiting
        for (unsigned i = 0; i < p->cmd_n; i++) { cmd_type t = p->cmd[(p->cmd_a + i) % COMMANDS].type; p->hurry |= t == CMD_CURRENT || t == CMD_SEEK; }
        UNLOCK(&p->lock);
    }
}

// Deck a's source is over. Goes on with the next track, or marks the end of the music.
static void next_track(ae_player *p) {
    bool news = learn_length(&p->a);
    if (p->b.src) {
        uint64_t len = news ? fade_length(p) : 0, r = max64(atomic_load(&p->r), atomic_load(&p->skip_to)),
                 w = atomic_load_explicit(&p->w, memory_order_relaxed);
        len = min64(len, w - r > p->rate / 10 ? w - r - p->rate / 10 : 0); // only what is still in the ring, with a tenth of a second to spare
        if (!(len && redo_end(p, len, false)) && !seamless(p)) advance(p);
        return;
    }
    p->done = true; // the source stays open, so that a seek can start it again
    atomic_store_explicit(&p->eos, atomic_load_explicit(&p->w, memory_order_relaxed), memory_order_release);
    let_go(p);
}

// One step of the feeding side: carries out the waiting commands, then writes up to CHUNK frames.
static feed feed_once(ae_player *p) {
    run_commands(p);
    p->stopped = false;
    if (p->gain_waits && !fade_left(p)) { p->gain_waits = false; do_gain(p, &p->gain_later); }
    LOCK(&p->lock);
    bool look = p->look;
    UNLOCK(&p->lock);
    if (look) look_again(p);
    LOCK(&p->lock);
    bool wait = p->yours;
    uint64_t now = heard(p);
    UNLOCK(&p->lock);
    if (wait) return FEED_IDLE;
    if (p->format_wait) start_track(p, false); // the ring was replaced
    if (p->format_wait) return FEED_IDLE;
    if (p->old.src && !p->fading && now >= p->edge) deck_free(&p->old);
    if (!p->a.src || p->done) return FEED_IDLE;
    uint64_t w = atomic_load_explicit(&p->w, memory_order_relaxed);
    uint64_t r = max64(atomic_load_explicit(&p->r, memory_order_acquire), atomic_load_explicit(&p->skip_to, memory_order_relaxed));
    size_t space = p->cap - (size_t)(w - r), at = (size_t)(w % p->cap);
    if (!space) return FEED_FULL;
    if (!place(p, &p->a) && p->stopped) return FEED_WORKED;
    size_t n = min64(min64(space, CHUNK), p->cap - at), made;
    double *out = p->ring + at * p->channels, *aside = p->mix + CHUNK * AE_MAX_CHANNELS, *was = aside + CHUNK * AE_MAX_CHANNELS;
    size_t heal = w < p->heal_to ? (size_t)(p->heal_to - w) : 0;
    if (heal) { n = min64(n, heal); memcpy(was, out, n * p->channels * sizeof(double)); }

    uint64_t len = p->fading || p->a.left == AE_UNKNOWN || p->a.over ? 0 : fade_length(p);
    if (len && p->a.left > len) n = (size_t)min64(n, p->a.left - len);
    else if (len && place(p, &p->b)) {
        p->fading = p->faded = true;
        p->fade_len = p->a.left ? p->a.left : 1;
        p->fade_at = 0;
        p->edge = p->b.began = w;
        p->b.zero = (double)w;
        LOCK(&p->lock);
        add_segment(p, &p->b, w, p->fade_len, false);
        UNLOCK(&p->lock);
    }
    if (p->fading) {
        n = (size_t)min64(n, p->fade_len - p->fade_at);
        memset(out, 0, n * p->channels * sizeof(double));
        memset(aside, 0, n * p->channels * sizeof(double));
        for (size_t k = 0, g; k < n && (g = deck_pull(p, &p->a, out + k * p->channels, n - k, true)); k += g) {}
        for (size_t k = 0, g; k < n && (g = deck_pull(p, &p->b, aside + k * p->channels, n - k, true)); k += g) {}
        for (size_t i = 0; i < n; i++) { // equal power: the loudness stays level
            double t = (double)(p->fade_at + i) / (double)p->fade_len * M_PI / 2, ga = cos(t), gb = sin(t);
            for (uint32_t c = 0; c < p->channels; c++) out[i * p->channels + c] = out[i * p->channels + c] * ga + aside[i * p->channels + c] * gb;
        }
        made = n;
    } else {
        // The resampler is emptied only when the next track cannot go on with it.
        made = deck_pull(p, &p->a, out, n, !joins(p));
    }
    for (size_t i = 0; i < made && i < heal; i++) {
        double g = (double)(heal - i) / (p->heal_len + 1.0);
        for (uint32_t c = 0; c < p->channels; c++) out[i * p->channels + c] += (was[i * p->channels + c] - out[i * p->channels + c]) * g;
    }
    if (p->stopped) return FEED_WORKED; // a seek or another track is coming: these frames are no longer wanted
    if (!made) { next_track(p); return FEED_WORKED; }
    atomic_store_explicit(&p->w, w + made, memory_order_release);
    let_go(p);
    if (p->fading && (p->fade_at += made) >= p->fade_len) {
        shift(&p->old, &p->a);
        shift(&p->a, &p->b);
        shift(&p->b, &p->c);
        p->fading = false;
    }
    return FEED_WORKED;
}

// Whether the feeding side has something to do at once. Under lock.
static bool ready(const ae_player *p) { return p->quit || p->news || p->cmd_n || p->look || (p->format_wait && !p->yours); }
// Seconds until the feeding side has something to do; below 0: not before the next call. Under lock.
static double idle(ae_player *p, feed f) {
    double s = -1;
    if (f == FEED_WORKED || ready(p)) return 0;
    if (!atomic_load(&p->playing) || !p->rate) return s;
    if (f == FEED_FULL) { // go on when a quarter is left
        double have = (double)(atomic_load(&p->w) - max64(atomic_load(&p->r), atomic_load(&p->skip_to)));
        s = fmax(0, have - (double)p->cap / 4) / p->rate;
    }
    if (p->gain_waits) { double t = (double)fade_left(p) / p->rate; s = s < 0 ? t : fmin(s, t); }
    // Wake up when the next track is heard or the last one ends, to report it.
    const segment *next = p->seg_n > 1 ? &p->seg[(p->seg_a + 1) % SEGMENTS] : NULL;
    uint64_t h = heard(p), end = atomic_load(&p->eos),
        to = next && !next->waits ? next->from : !next && p->seg_n && !p->ended_sent && p->have_track ? end : AE_UNKNOWN;
    if (to != AE_UNKNOWN) { double t = to > h ? (double)(to - h) / p->rate : 0; s = s < 0 ? t : fmin(s, t); }
    return s;
}

// After each step: wakes the thread of the sound card if needed, and calls cfg.changed if there is news. Called with
// the lock held, and releases it, because the application must be called without it.
static void tell_and_unlock(ae_player *p) {
    current_segment(p); // reports what is heard now, which may be news
#ifndef AE_NO_THREADS
    if (p->card_waits || p->yours || atomic_load(&p->eos) != AE_UNKNOWN) pthread_cond_broadcast(&p->active);
#endif
    bool news = p->news && p->cfg.changed;
    p->news = false;
    UNLOCK(&p->lock);
    if (news) p->cfg.changed(p->cfg.user);
}

#ifndef AE_NO_THREADS
// Waits for at most this many seconds; below 0: until it is woken. True if it was woken.
static bool wait_for(ae_player *p, pthread_cond_t *c, double seconds) {
    if (seconds < 0) return pthread_cond_wait(c, &p->lock) == 0;
#ifdef __APPLE__ // condition variables cannot use the monotonic clock there
    struct timespec t = {(time_t)seconds, (long)((seconds - (double)(time_t)seconds) * 1e9)};
    return pthread_cond_timedwait_relative_np(c, &p->lock, &t) == 0;
#else
    uint64_t end = now_ns() + (uint64_t)(seconds * 1e9);
    return pthread_cond_timedwait(c, &p->lock, &(struct timespec){(time_t)(end / 1000000000u), (long)(end % 1000000000u)}) == 0;
#endif
}
// How long to wait for a place in the music that should come in s seconds. If the music does not advance, because
// nobody renders, the waits double from 5 ms up to 1 s. A caller that is woken must set nap back to 0: otherwise ten
// presses of a button would make the next wait 1 s long.
static double patience(ae_player *p, uint64_t *seen, double *nap, double s) {
    uint64_t h = heard(p);
    *nap = h != *seen ? 0 : *nap > 0 ? fmin(*nap * 2, 1) : 0.005;
    *seen = h;
    return s < 0 ? s : fmax(s, *nap);
}

static void *feed_thread(void *u) {
    ae_player *p = u;
    uint64_t seen = AE_UNKNOWN;
    double nap = 0;
    for (;;) {
        feed f = feed_once(p);
        LOCK(&p->lock);
        if (p->quit) { UNLOCK(&p->lock); return NULL; }
        tell_and_unlock(p);
        if (f == FEED_WORKED) { seen = AE_UNKNOWN; continue; }
        LOCK(&p->lock);
        if (!ready(p) && wait_for(p, &p->wake, patience(p, &seen, &nap, idle(p, f)))) nap = 0;
        UNLOCK(&p->lock);
    }
}
#endif

static void wake(ae_player *p) {
#ifndef AE_NO_THREADS
    pthread_cond_signal(&p->wake);
    pthread_cond_broadcast(&p->active);
#else
    (void)p;
#endif
}

int ae_player_pump(ae_player *p) {
    if (!p->cfg.manual) return 0;
    p->last = feed_once(p);
    LOCK(&p->lock);
    tell_and_unlock(p);
    return p->last == FEED_WORKED;
}
double ae_player_idle(ae_player *p) {
    LOCK(&p->lock);
    double s = idle(p, p->last);
    UNLOCK(&p->lock);
    return s;
}

// ------------------------------------------------------------------------------------------------ application side

ae_result ae_player_create(const ae_player_config *cfg, ae_player **out) {
    if (!cfg || !out) return AE_ERR_ARGUMENT;
    *out = NULL;
    if (!ae_format_size(cfg->format) || cfg->channels > AE_MAX_CHANNELS || (cfg->rate && (cfg->rate < AE_MIN_RATE || cfg->rate > AE_MAX_RATE))
        || cfg->buffer_seconds != cfg->buffer_seconds) return AE_ERR_ARGUMENT;
#ifdef AE_NO_THREADS
    if (!cfg->manual) return AE_ERR_UNSUPPORTED;
#endif
    ae_player *p = calloc(1, sizeof *p);
    if (!p) return AE_ERR_MEMORY;
    p->cfg = *cfg;
    atomic_store(&p->format, (int)cfg->format);
    atomic_store(&p->barrier, AE_UNKNOWN);
    atomic_store(&p->eos, 0);
    p->last = FEED_IDLE;
    atomic_store(&p->silent, 1);
    p->user_volume = 1;
    p->why_device = AE_WHY_NO_DEVICE;
    for (uint32_t c = 0; c < AE_MAX_CHANNELS; c++) p->o.rng[c] = 0x9E3779B9u * (c + 1);
    p->mix = malloc(sizeof(double) * CHUNK * AE_MAX_CHANNELS * 3);
    if (!p->mix) { free(p); return AE_ERR_MEMORY; }
#ifndef AE_NO_THREADS
    pthread_mutex_init(&p->lock, NULL);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
#ifndef __APPLE__
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
#endif
    pthread_cond_init(&p->wake, &ca);
    pthread_cond_init(&p->active, &ca);
    pthread_condattr_destroy(&ca);
#endif
    ae_result r = cfg->rate && cfg->channels ? ring_format(p, cfg->rate, cfg->channels, false) : AE_OK;
    p->o.volume = 1;
    LOCK(&p->lock);
    write_params(p);
    UNLOCK(&p->lock);
#ifndef AE_NO_THREADS
    if (r == AE_OK && !cfg->manual) {
        p->threaded = pthread_create(&p->thread, NULL, feed_thread, p) == 0;
        if (!p->threaded) r = AE_ERR_MEMORY;
    }
#endif
    if (r != AE_OK) { ae_player_destroy(p); return r; }
    *out = p;
    return AE_OK;
}

void ae_player_empty(ae_player *p) {
#ifndef AE_NO_THREADS
    if (p->threaded) {
        LOCK(&p->lock);
        p->quit = true;
        if (p->reading) ae_source_interrupt(p->reading, 1); // it may be waiting for a network
        pthread_cond_signal(&p->wake);
        UNLOCK(&p->lock);
        pthread_join(p->thread, NULL);
        p->threaded = false;
    }
#endif
    ae_source *gone[COMMANDS];
    unsigned n = 0;
    LOCK(&p->lock); // an output may still be open
    for (; p->cmd_n; p->cmd_n--) gone[n++] = p->cmd[(p->cmd_a + p->cmd_n - 1) % COMMANDS].src;
    p->reading = NULL;
    UNLOCK(&p->lock);
    while (n) ae_source_close(gone[--n]);
    deck_free(&p->old);
    deck_free(&p->a);
    deck_free(&p->b);
    deck_free(&p->c);
}

void ae_player_destroy(ae_player *p) {
    if (!p) return;
    ae_player_empty(p);
#ifndef AE_NO_THREADS
    pthread_cond_destroy(&p->wake);
    pthread_cond_destroy(&p->active);
    pthread_mutex_destroy(&p->lock);
#endif
    free(p->ring);
    free(p->mix);
    free(p);
}

static ae_result post(ae_player *p, command c) {
    ae_source *gone[COMMANDS + 1];
    unsigned n = 0, kept = 0;
    ae_result r = AE_OK;
    LOCK(&p->lock);
    // A new request replaces the waiting ones that it makes pointless. CMD_CURRENT replaces all but a crossfade, so
    // there is always room for it.
    for (unsigned i = 0; i < p->cmd_n; i++) {
        command o = p->cmd[(p->cmd_a + i) % COMMANDS];
        bool same = o.type == c.type && (c.type != CMD_GAIN || o.track.id == c.track.id);
        if (same || (c.type == CMD_CURRENT && o.type != CMD_CROSSFADE)) gone[n++] = o.src;
        else p->cmd[(p->cmd_a + kept++) % COMMANDS] = o;
    }
    p->cmd_n = kept;
    if (p->cmd_n == COMMANDS) { gone[n++] = c.src; r = AE_ERR_BUSY; }
    else {
        p->cmd[(p->cmd_a + p->cmd_n++) % COMMANDS] = c;
        if (c.type == CMD_SEEK) { p->pending_seek = true; p->seek_to = c.frame; }
        if (c.type == CMD_CURRENT) { p->have_track = c.src != NULL; p->pending_seek = false; }
        if (c.type == CMD_NEXT && c.src) p->have_track = true;
        if (c.type == CMD_CURRENT || c.type == CMD_SEEK) {
            p->hurry = true;
            if (p->reading) ae_source_interrupt(p->reading, 1);
        }
        wake(p);
    }
    UNLOCK(&p->lock);
    while (n) ae_source_close(gone[--n]);
    return r;
}

static bool good_track(const ae_track *t) { return !t || (fabs(t->gain_db) <= 60 && t->peak >= 0 && t->peak < HUGE_VAL); }
ae_result ae_player_set_current(ae_player *p, ae_source *s, const ae_track *t) {
    if (!p || (s && !good_track(t))) { ae_source_close(s); return AE_ERR_ARGUMENT; }
    return post(p, (command){.type = CMD_CURRENT, .src = s, .track = t ? *t : (ae_track){0}});
}
ae_result ae_player_set_next(ae_player *p, ae_source *s, const ae_track *t) {
    if (!p || !good_track(t)) { ae_source_close(s); return AE_ERR_ARGUMENT; }
    return post(p, (command){.type = CMD_NEXT, .src = s, .track = t ? *t : (ae_track){0}});
}
ae_result ae_player_seek(ae_player *p, uint64_t frame) {
    if (!p) return AE_ERR_ARGUMENT;
    command c = {.type = CMD_SEEK, .frame = frame};
    LOCK(&p->lock);
    const segment *s = current_segment(p);
    if (s) c.track.id = s->track; // the track that the seek is meant for
    for (unsigned i = 0; i < p->cmd_n; i++) if (p->cmd[(p->cmd_a + i) % COMMANDS].type == CMD_CURRENT) c.track.id = 0;
    UNLOCK(&p->lock);
    return post(p, c);
}
ae_result ae_player_set_gain(ae_player *p, const ae_track *t) {
    return p && t && good_track(t) ? post(p, (command){.type = CMD_GAIN, .track = *t}) : AE_ERR_ARGUMENT;
}
ae_result ae_player_set_crossfade(ae_player *p, double s) {
    if (!p || !(s >= 0 && s <= 30)) return AE_ERR_ARGUMENT;
    return post(p, (command){.type = CMD_CROSSFADE, .value = s});
}

static void set_playing(ae_player *p, int on) {
    LOCK(&p->lock);
    atomic_store(&p->playing, on);
    if (on && !atomic_load(&p->hushed)) atomic_store(&p->silent, 0);
    wake(p);
    UNLOCK(&p->lock);
}
void ae_player_hold(ae_player *p, bool on) {
    LOCK(&p->lock);
    atomic_store(&p->hushed, on);
    if (!on && atomic_load(&p->playing)) atomic_store(&p->silent, 0);
    wake(p);
    UNLOCK(&p->lock);
}
void ae_player_play(ae_player *p) { set_playing(p, 1); }
void ae_player_pause(ae_player *p) { set_playing(p, 0); }

// After a change that may send DSD another way to the card. Under lock.
static void dsd_look(ae_player *p) {
    if (p->dop == AE_DOP_OFF) return;
    p->look = true;
    wake(p);
}
void ae_player_set_volume(ae_player *p, double g) {
    if (!(g >= 0)) g = 0;
    if (g > 1) g = 1;
    LOCK(&p->lock);
    p->user_volume = g;
    write_params(p);
    dsd_look(p);
    UNLOCK(&p->lock);
}
ae_result ae_player_set_equaliser(ae_player *p, const double *g) {
    if (!p) return AE_ERR_ARGUMENT;
    if (g) for (int i = 0; i < AE_EQ_BANDS; i++) if (!(fabs(g[i]) <= 24)) return AE_ERR_ARGUMENT;
    LOCK(&p->lock);
    p->user_eq = false;
    if (g) for (int i = 0; i < AE_EQ_BANDS; i++) { p->user_gains[i] = g[i]; if (g[i] != 0) p->user_eq = true; }
    write_params(p);
    dsd_look(p);
    UNLOCK(&p->lock);
    return AE_OK;
}

// Drops the segments that are over, and reports the track being heard and the end of the music. Under lock.
static segment *current_segment(ae_player *p) {
    uint64_t h = heard(p);
    while (p->seg_n > 1 && !p->seg[(p->seg_a + 1) % SEGMENTS].waits && p->seg[(p->seg_a + 1) % SEGMENTS].from <= h) {
        const segment *s = &p->seg[p->seg_a];
        if (!s->announced && s->tell) event(p, AE_EVENT_TRACK_STARTED, s->track, AE_OK);
        p->seg_a = (p->seg_a + 1) % SEGMENTS;
        p->seg_n--;
        p->seg[p->seg_a].late = atomic_load_explicit(&p->underrun, memory_order_relaxed);
    }
    if (!p->seg_n) return NULL;
    segment *s = &p->seg[p->seg_a];
    if (!s->announced && !s->waits && h >= s->from && atomic_load_explicit(&p->playing, memory_order_relaxed)) {
        s->announced = true;
        if (s->tell) event(p, AE_EVENT_TRACK_STARTED, s->track, AE_OK);
    }
    if (h >= atomic_load_explicit(&p->eos, memory_order_acquire) && !p->cmd_n && !p->ended_sent && p->have_track) {
        p->ended_sent = true;
        event(p, AE_EVENT_ENDED, s->track, AE_OK);
    }
    return s;
}

void ae_player_get_state(ae_player *p, ae_player_state *o) {
    memset(o, 0, sizeof *o);
    LOCK(&p->lock);
    segment *s = current_segment(p);
    o->playing = atomic_load(&p->playing);
    o->ended = p->ended_sent;
    o->underrun_frames = atomic_load(&p->underrun);
    o->latency = (double)atomic_load(&p->clock_delay) * 1e-9;
    if (s) {
        uint64_t r = max64(atomic_load(&p->r), atomic_load(&p->skip_to));
        o->waiting = o->playing && r >= atomic_load(&p->w) && r < atomic_load(&p->eos);
        o->ready = atomic_load(&p->eos) != AE_UNKNOWN || !p->rate ? -1 : (double)ae_player_buffered(p) / p->rate;
        o->track = s->track;
        o->frames = s->info.frames;
        o->rate = s->info.rate;
        o->position = p->pending_seek ? min64(p->seek_to, o->frames) : place_in(s, p->was_heard);
    }
    UNLOCK(&p->lock);
}

int ae_player_poll_event(ae_player *p, ae_event *out) {
    LOCK(&p->lock);
    current_segment(p);
    int any = p->ev_n > 0;
    if (any) { *out = p->ev[p->ev_a]; p->ev_a = (p->ev_a + 1) % EVENTS; p->ev_n--; }
    UNLOCK(&p->lock);
    return any;
}

// Whether this format holds every sample of the source exactly.
static bool holds(ae_format f, const ae_info *i) {
    if (i->is_float) return i->native == AE_F64 ? f == AE_F64 : f == AE_F32 || f == AE_F64;
    switch (f) {
        case AE_S16: return i->bits <= 16;
        case AE_S24: return i->bits <= 24;
        case AE_F32: return i->bits <= 25;
        default: return true;
    }
}

void ae_player_get_output(ae_player *p, ae_output *o) {
    memset(o, 0, sizeof *o);
    LOCK(&p->lock);
    segment *s = current_segment(p);
    o->format = (ae_format)atomic_load(&p->format);
    o->rate = p->rate;
    o->channels = p->channels;
    o->device_rate = p->device_rate;
    o->device_channels = p->device_channels;
    o->exclusive = p->device_rate && p->exclusive;
    o->device_format = p->device_rate ? p->device_format : AE_FORMAT_NONE;
    uint32_t why = p->why_device, inside = 0;
    if (!s || p->ended_sent) why |= AE_WHY_NOTHING_PLAYING;
    if (s) {
        o->source = s->info;
        uint32_t other = s->info.codec == AE_CODEC_DSD ? converted(p, &s->info, s->has_dsd, s->gain) : 0;
        o->dop = p->dsd && !s->waits && !other;
        if (o->dop) { o->rate /= 2; o->format = p->device_format; }
        else if (s->info.codec == AE_CODEC_DSD) why |= AE_WHY_DSD_CONVERTED | other;
        if (!s->info.lossless && !o->dop) why |= AE_WHY_LOSSY_SOURCE;
        if (s->resampled) inside |= AE_WHY_RESAMPLED;
        if (s->mapped) inside |= AE_WHY_CHANNELS;
        if (!holds(o->format, &s->info) && !o->dop) inside |= AE_WHY_NARROW_FORMAT;
        if (s->gain != 1) inside |= AE_WHY_TRACK_GAIN;
        if (s->fade && p->was_heard < s->from + s->fade) inside |= AE_WHY_CROSSFADE;
    }
    if (p->user_volume != 1) inside |= AE_WHY_VOLUME;
    if (p->user_eq) inside |= AE_WHY_EQUALISER;
    if (s && s->damaged) why |= AE_WHY_DAMAGED;
    if (s && atomic_load(&p->underrun) != s->late) inside |= AE_WHY_UNDERRUN;
    o->why = why | inside;
    o->untouched = !inside && s;
    o->bit_perfect = o->why == 0;
    UNLOCK(&p->lock);
}

// Whether everything before a change of format has been given, and the ring waits to be replaced. Under lock.
static bool at_change(ae_player *p) { return p->yours && max64(atomic_load(&p->r), atomic_load(&p->skip_to)) >= atomic_load(&p->barrier); }

int ae_player_format_changed(ae_player *p, uint32_t *rate, uint32_t *channels) {
    LOCK(&p->lock);
    int yes = at_change(p);
    if (rate) *rate = p->next_rate;
    if (channels) *channels = p->next_channels;
    UNLOCK(&p->lock);
    return yes;
}

// rate, channels: what the device really runs at when for_rate and for_channels are asked of it. dsd: the ring is to hold
// DSD, which is refused unless the next track asked for it.
ae_result ae_player_accept_as(ae_player *p, uint32_t for_rate, uint32_t for_channels, uint32_t rate, uint32_t channels, bool dsd) {
    LOCK(&p->lock);
    ae_result r = AE_ERR_BUSY; // the application has moved on to another track in the meantime
    bool was_dsd = p->dsd;
    if (at_change(p) && for_rate == p->next_rate && for_channels == p->next_channels && (!dsd || p->next_dsd)) {
        if (rate != p->next_rate || channels != p->next_channels) {
            p->for_rate = p->next_rate;
            p->for_channels = p->next_channels;
            p->as_rate = rate;
            p->as_channels = channels;
        }
        r = ring_format(p, rate, channels, dsd);
    }
    if (r == AE_OK) {
        p->o.past_n = p->o.tail_n = p->o.tail_at = 0;
        p->o.anew = was_dsd || p->o.gain > 0;
        p->o.gain = 0; // the volume may have changed since
        memset(p->o.z, 0, sizeof p->o.z);
        p->yours = false;
        wake(p);
    }
    UNLOCK(&p->lock);
    return r;
}

ae_result ae_player_accept_format(ae_player *p, uint32_t *rate, uint32_t *channels) {
    uint32_t want, many;
    ae_player_format_changed(p, &want, &many);
    ae_result r = ae_player_accept_as(p, want, many, want, many, false);
    if (r != AE_OK) return r;
    if (rate) *rate = p->rate; // only this thread changes them
    if (channels) *channels = p->channels;
    return AE_OK;
}

// ------------------------------------------------------------------------------------------------ for devices

void ae_player_dop(ae_player *p, ae_dop dop) {
    LOCK(&p->lock);
    p->dop = dop;
    p->not_rate = 0;
    p->look = true;
    wake(p);
    UNLOCK(&p->lock);
}
bool ae_player_wants_dop(ae_player *p, bool next, uint32_t *rate, uint32_t *channels) {
    LOCK(&p->lock);
    bool yes = next ? p->yours && p->next_dsd : p->dsd;
    if (yes) { *rate = next ? p->next_rate : p->rate; *channels = next ? p->next_channels : p->channels; }
    UNLOCK(&p->lock);
    return yes;
}
void ae_player_dop_refused(ae_player *p, uint32_t rate, uint32_t channels) {
    LOCK(&p->lock);
    p->not_rate = rate;
    p->not_channels = channels;
    p->look = true;
    wake(p);
    UNLOCK(&p->lock);
}
void ae_player_cold(ae_player *p) { atomic_store(&p->cold, 1); }
// The device is gone, with frames that nobody has heard: the track will go on from the last one that was heard.
void ae_player_lost(ae_player *p) {
    LOCK(&p->lock);
    const segment *s = current_segment(p);
    uint64_t at = s ? place_in(s, p->was_heard) : 0;
    bool seek = s && !p->pending_seek && !p->ended_sent && p->was_heard < atomic_load(&p->r);
    UNLOCK(&p->lock);
    if (seek) ae_player_seek(p, at);
    ae_player_cold(p);
}
// The device changed under a playing track: the track goes on from where it was, in the new format. False if the
// configuration fixes the format, or if the seek was refused.
bool ae_player_change_device(ae_player *p, uint32_t for_rate, uint32_t for_channels, uint32_t rate, uint32_t channels) {
    if (p->cfg.rate || p->cfg.channels) return false;
    LOCK(&p->lock);
    const segment *s = current_segment(p);
    bool seek = s && (p->rate != rate || p->channels != channels);
    uint64_t at = !s ? 0 : p->pending_seek ? p->seek_to : place_in(s, p->was_heard);
    if (seek && for_rate == s->info.rate && for_channels == s->info.channels) {
        p->for_rate = for_rate;
        p->for_channels = for_channels;
        p->as_rate = rate;
        p->as_channels = channels;
    }
    else if (!s) p->as_rate = 0;
    UNLOCK(&p->lock);
    return !seek || ae_player_seek(p, at) == AE_OK;
}

// The format that a card should run at for what is heard now; 0: nothing is known yet.
void ae_player_asks(ae_player *p, uint32_t *rate, uint32_t *channels) {
    LOCK(&p->lock);
    const segment *s = current_segment(p);
    *rate = p->cfg.rate ? p->cfg.rate : s ? s->info.rate : p->rate;
    *channels = p->cfg.channels ? p->cfg.channels : s ? s->info.channels : p->channels;
    if (!*rate || !*channels) *rate = *channels = 0;
    UNLOCK(&p->lock);
}
void ae_player_device_flags(ae_player *p, uint32_t why) {
    LOCK(&p->lock);
    p->why_device = why;
    if (why & AE_WHY_NO_DEVICE) p->device_rate = p->device_channels = p->as_rate = 0; // forget as_rate too: the next card may do better
    UNLOCK(&p->lock);
}
void ae_player_device_runs(ae_player *p, uint32_t rate, uint32_t channels, ae_format format, bool exclusive) {
    LOCK(&p->lock);
    p->device_format = format;
    p->device_rate = rate;
    p->device_channels = channels;
    p->exclusive = exclusive;
    UNLOCK(&p->lock);
}
ae_format ae_player_out_format(const ae_player *p) { return (ae_format)atomic_load(&((ae_player *)(uintptr_t)p)->format); }
ae_result ae_player_set_format(ae_player *p, ae_format f) {
    if (!ae_format_size(f)) return AE_ERR_ARGUMENT;
    atomic_store(&p->format, (int)f);
    return AE_OK;
}
bool ae_player_rang(ae_player *p) { return atomic_load(&p->tail) != 0; }
bool ae_player_silent(ae_player *p) { return atomic_load(&p->silent); }
uint64_t ae_player_buffered(ae_player *p) {
    uint64_t r = max64(atomic_load(&p->r), atomic_load(&p->skip_to)), w = atomic_load(&p->w);
    return w > r ? w - r : 0;
}
#ifndef AE_NO_THREADS
void ae_player_poke(ae_player *p, bool news) {
    LOCK(&p->lock);
    p->news |= news;
    wake(p);
    UNLOCK(&p->lock);
}
#endif

// What the sound card must do now. If that is nothing, left is the number of seconds until it may change; below 0:
// nobody knows. Under lock.
static ae_card_need card_need(ae_player *p, ae_card_state state, double *left) {
    uint64_t given = atomic_load(&p->r), r = max64(given, atomic_load(&p->skip_to)), w = atomic_load(&p->w), barrier = atomic_load(&p->barrier);
    bool on = sounds(p);
    *left = -1;
    if (state == AE_CARD_FILE && !at_change(p) && !p->cmd_n && p->have_track && given >= atomic_load(&p->eos)) return AE_CARD_STOP;
    bool changes = p->hurry || p->look || p->looking;
    if (state < AE_CARD_ON) return at_change(p) ? AE_CARD_FORMAT : on && !changes && r < min64(w, barrier) ? AE_CARD_START : AE_CARD_NOTHING;
    uint64_t to = !on ? r : p->yours ? barrier : p->cmd_n ? AE_UNKNOWN : atomic_load(&p->eos);
    if (to == AE_UNKNOWN) return AE_CARD_NOTHING;
    // Everything must have been given, including the end of a sound that was cut, and must have left the speaker.
    bool all = on ? given >= to && atomic_load(&p->tail) != 2 : atomic_load(&p->silent);
    uint64_t now = now_ns(), end = atomic_load(&p->clock_at) + atomic_load(&p->clock_delay), h = heard(p);
    // A converter that loses DoP may click when it comes back, so in a pause the card stays on for 10 s.
    if (end) end += (uint64_t)((state == AE_CARD_DOP && !(on && p->yours) ? 10 : LEAVE_SECONDS) * 1e9);
    if (all && now >= end) return on && p->yours ? AE_CARD_FORMAT : AE_CARD_STOP;
    *left = all ? (double)(end - now) * 1e-9 : to > h ? (double)(to - h) / p->rate : 0;
    return AE_CARD_NOTHING;
}
ae_card_need ae_player_ask_card(ae_player *p, ae_card_state state, double *left) {
    LOCK(&p->lock);
    ae_card_need need = card_need(p, state, left);
    UNLOCK(&p->lock);
    return need;
}
ae_card_need ae_player_card_need(ae_player *p) { double left; return ae_player_ask_card(p, AE_CARD_ON, &left); }

#ifndef AE_NO_THREADS
// Sleeps until the sound card has something to do, or signs is not 0.
ae_card_need ae_player_wait_card(ae_player *p, ae_card_state state, const _Atomic uint32_t *signs) {
    ae_card_need need;
    uint64_t seen = AE_UNKNOWN;
    double nap = 0, left;
    LOCK(&p->lock);
    p->card_waits = state < AE_CARD_ON; // once it runs, new samples are no reason to wake up
    while ((need = card_need(p, state, &left)) == AE_CARD_NOTHING && !atomic_load(signs))
        if (wait_for(p, &p->active, patience(p, &seen, &nap, left))) nap = 0;
    p->card_waits = false;
    UNLOCK(&p->lock);
    return need;
}
#endif
