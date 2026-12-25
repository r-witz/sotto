// libFuzzer: the input is a list of calls on a player in manual mode, where everything repeats exactly. Every sample of
// the files identifies its track and frame, so the output can be judged sample by sample: nothing invented, lost or
// repeated, except in the short fades that a call may cause. The position, the events and the reported state must agree
// with what was heard.
#include "../src/audio.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t *in_p, *in_end;
static bool talk;
#define SAY(...) do { if (talk) printf(__VA_ARGS__); } while (0)
#define MUST(c, ...) do { if (!(c)) { \
    fprintf(stderr, "broken promise, line %d: %s: ", __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); abort(); } } while (0)
static unsigned byte(void) { return in_p < in_end ? *in_p++ : 0; }

enum { SOFT = 1200, SHOWN = 4096 }; // frames that may be mixed after a call: fade out and fade in, at up to 96 kHz
static const uint32_t rates[] = {44100, 48000, 44100, 96000};

typedef struct { uint8_t *p; size_t n; uint64_t fail_at; int fails; } blob;
static int64_t blob_read(void *u, uint64_t at, void *out, size_t n) {
    blob *b = u;
    if (at >= b->n) return 0;
    if (n > b->n - at) n = b->n - (size_t)at;
    if (b->fail_at && at + n > b->fail_at) { if (at >= b->fail_at) { b->fails++; return -1; } n = (size_t)(b->fail_at - at); }
    memcpy(out, b->p + at, n);
    return (int64_t)n;
}
static int open_files;
static void blob_close(void *u) { blob *b = u; free(b->p); free(b); open_files--; }

typedef struct { uint32_t frames, rate, channels; bool breaks; } file;
static file files[256]; // by id
static unsigned made;

// 24 bits: 4 for the track, 20 for the frame, minus one half. The second channel is the negative of the first.
static int32_t code(unsigned id, uint32_t frame) { return (int32_t)((id & 15) << 19 | (frame & 0x7FFFF)) - (1 << 22); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
static ae_source *make(unsigned *id, const char *what) {
    unsigned shape = byte(), size = byte();
    *id = ++made & 255;
    file f = {.rate = rates[shape & 3], .channels = shape & 4 ? 1 : 2, .breaks = (shape & 0x70) == 0x70};
    f.frames = shape & 8 ? size : size * 97 + 1;
    uint32_t bytes = f.frames * f.channels * 3;
    blob *b = calloc(1, sizeof *b);
    b->n = 44 + bytes;
    b->p = malloc(b->n);
    memcpy(b->p, "RIFF    WAVEfmt \x10\0\0\0\1\0", 22);
    put32(b->p + 4, 36 + bytes);
    b->p[22] = (uint8_t)f.channels; b->p[23] = 0;
    put32(b->p + 24, f.rate);
    put32(b->p + 28, f.rate * f.channels * 3);
    b->p[32] = (uint8_t)(f.channels * 3); b->p[33] = 0; b->p[34] = 24; b->p[35] = 0;
    memcpy(b->p + 36, "data", 4);
    put32(b->p + 40, bytes);
    for (uint32_t i = 0; i < f.frames; i++) for (uint32_t c = 0; c < f.channels; c++) {
        uint32_t v = (uint32_t)(c ? -code(*id, i) : code(*id, i));
        uint8_t *o = b->p + 44 + (i * f.channels + c) * 3;
        o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); o[2] = (uint8_t)(v >> 16);
    }
    if (f.breaks) b->fail_at = 44 + (uint64_t)bytes * (byte() + 1) / 257 + 1;
    ae_source *s = NULL;
    open_files++;
    ae_result r = ae_source_open_io(&(ae_io){.user = b, .read = blob_read, .size = b->n, .close = blob_close}, &s);
    MUST(r == AE_OK || f.breaks || f.frames < 64, "open: %s", ae_result_text(r)); // FFmpeg does not accept a music file with too few bytes
    files[*id] = f;
    SAY("%s %u: %u frames, %u Hz, %u channels%s: %s\n", what, *id, f.frames, f.rate, f.channels, f.breaks ? ", breaks" : "", ae_result_text(r));
    return s;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((talk = getenv("TALK") != NULL)) setvbuf(stdout, NULL, _IONBF, 0);
    in_p = data; in_end = data + size;
    made = 0;
    open_files = 0;
    unsigned mode = byte();
    bool fixed = mode & 1, crossed = false, equal = false;
    double volume = 1;
    ae_player *p = NULL;
    ae_result r = ae_player_create(&(ae_player_config){.format = AE_F64, .rate = fixed ? 48000 : 0, .channels = fixed ? 2 : 0, .manual = 1,
        .buffer_seconds = mode & 2 ? 0.05 : 0.4}, &p);
    MUST(r == AE_OK, "%s", ae_result_text(r));
    static double out[(SHOWN + 1) * 8];
    unsigned track = 0;            // the last sample heard outside a fade
    uint32_t frame = 0, ch = fixed ? 2 : 0;
    bool any = false, playing = false, jumped = true;
    long soft = SOFT;              // frames that may still be mixed
    uint64_t want_seek = 0;        // the requested frame, until it is heard
    uint64_t sought_in = 0;        // the track that was heard then
    int sought_at = 0;             // and the frame
    bool sought = false, asked = false; // asked: a request that has not been seen yet, so the old music goes on
    bool gained = false, far = false; // gained: a gain was set; far: the speaker is not beside the listener
    unsigned started = 0;
    long still = 0;                // frames rendered since the pause
    // empty: nothing was rendered since the player was made, or since it was told to release the output. let_go: it was
    // told to.
    bool empty = true, let_go = false;
    for (int step = 0; step < 400 && in_p < in_end; step++) {
        unsigned op = byte(), id, had = made;
        ae_source *s;
        switch (op % 16) {
            case 0: if ((s = make(&id, "current"))) { MUST(ae_player_set_current(p, s, &(ae_track){.id = id}) == AE_OK, "set_current"); jumped = asked = true;
                sought = false; soft = SOFT; } break;
            case 1: case 2: if ((s = make(&id, "next"))) { MUST(ae_player_set_next(p, s, &(ae_track){.id = id}) == AE_OK, "set_next"); if (crossed) soft = SOFT;
                } break;
            case 3:
                if (op & 16) {
                    MUST(ae_player_set_current(p, NULL, NULL) == AE_OK, "let go"); SAY("let go\n");
                    empty = let_go = jumped = asked = true; sought = false; soft = SOFT; had = made;
                } else { ae_player_set_next(p, NULL, NULL); SAY("no next\n"); if (crossed) soft = SOFT; }
                break;
            case 4: want_seek = byte() * 97u; if (op & 16) want_seek = byte();
                {
                    ae_player_state st;
                    ae_player_get_state(p, &st);
                    sought_in = st.track;
                    sought_at = (int)st.position;
                }
                ae_player_seek(p, want_seek);
                SAY("seek %d in track %d at %d\n", (int)want_seek, (int)sought_in, sought_at);
                jumped = sought = asked = true; soft = SOFT; break;
            case 5: ae_player_play(p); playing = true; still = 0; soft = SOFT; SAY("play\n"); break;
            case 6: ae_player_pause(p); playing = false; soft = SOFT; SAY("pause\n"); break;
            case 7: volume = op & 16 ? 1 : byte() / 255.0; ae_player_set_volume(p, volume); soft = SOFT; SAY("volume %g\n", volume); break;
            case 8: { double c = op & 16 ? 0 : byte() / 512.0; if (c > 0) crossed = true; ae_player_set_crossfade(p, c); SAY("crossfade %g\n", c); break; }
            // Off, or three bands.
            case 9: { double g[AE_EQ_BANDS] = {0}; if (!(op & 16)) for (int i = 0; i < 3; i++) g[byte() % AE_EQ_BANDS] = byte() / 8.0 - 16;
                equal = false; for (int i = 0; i < AE_EQ_BANDS; i++) equal |= g[i] != 0;
                ae_player_set_equaliser(p, g); soft = SOFT; SAY("equaliser %d\n", equal); break; }
            case 10: { int n = 1 + (int)byte() % 8; while (n-- && ae_player_pump(p)) {} asked = false; SAY("pump\n"); break; }
            case 11: while (ae_player_pump(p)) {} asked = false; SAY("pump all\n"); break;
            case 12: { // the gain of a track, or the distance of the speaker
                double db = byte() / 8.0 - 16, peak = byte() / 128.0;
                if (op & 16) {
                    ae_player_set_gain(p, &(ae_track){.id = 1 + byte() % (made ? made & 255 : 1), .gain_db = db, .peak = peak});
                    gained = true;
                    jumped = true;
                    SAY("gain %g, peak %g\n", db, peak);
                }
                else if (ch) { ae_player_set_latency(p, op & 32 ? 0 : byte() / 256.0); far = true; SAY("latency\n"); }
                break; }
            // Whoever pumps only when told to must neither run dry nor be called in an endless loop.
            case 13: {
                while (ae_player_pump(p)) {}
                if (ae_player_idle(p) == 0) while (ae_player_pump(p)) {}
                double s = ae_player_idle(p);
                MUST(s != 0 || far, "work left, but nothing is done");
                asked = false; SAY("pump all, idle for %g\n", s);
                break; }
            default: { // render
                uint32_t a, b;
                if (op & 16) { while (ae_player_pump(p)) {} asked = false; }
                if (ae_player_format_changed(p, &a, &b) && (op & 32)) {
                    if (ae_player_accept_format(p, &a, &b) == AE_OK) { ch = b; soft = SOFT; SAY("accept %u Hz, %u channels\n", a, b); }
                    while (ae_player_pump(p)) {}
                    asked = false;
                }
                size_t n = op & 64 ? byte() * 16u + 1 : byte() % 32 + 1u;
                ae_player_state before, st;
                ae_player_get_state(p, &before);
                ae_output o0, o1;
                ae_player_get_output(p, &o0);
                for (size_t i = 0; i < (n + 1) * 8; i++) out[i] = 7;
                size_t got = ae_player_render(p, out, n);
                uint32_t w = ch ? ch : 2;
                ae_player_get_output(p, &o1);
                ae_player_get_state(p, &st);
                SAY("render %zu: %zu, track %d at %d, why %x\n", n, got, (int)st.track, (int)st.position, o1.why);
                MUST(got <= n, "too much");
                for (size_t i = 0; i < n * w; i++) MUST(fabs(out[i]) < 40, "sample %g", out[i]);
                if (!playing) { // whatever is added or changed meanwhile
                    for (size_t i = 0; i < n * w; i++) MUST(out[i] == 0 || still + (long)(i / w) < SOFT, "%g is heard while paused", out[i]);
                    still += (long)n;
                }
                for (size_t i = n * w; i < n * w + 8; i++) MUST(out[i] == 7, "written behind the end");
                if (!far && gained && (o0.why & o1.why & AE_WHY_TRACK_GAIN) == 0 && volume == 1 && !equal && !fixed && o1.untouched && o0.untouched
                    && soft <= 0)
                    for (size_t i = 0; i < got; i++) { double v = out[i * w] * 8388608.0; MUST(v == rint(v), "claims to be untouched: %.17g", out[i * w]); }
                if (gained && soft > 0) soft -= (long)n;
                MUST(st.position <= st.frames, "position %d of %d", (int)st.position, (int)st.frames);
                if (st.underrun_frames > before.underrun_frames) { soft = SOFT; SAY("  underrun\n"); }
                if (far) { MUST(!any || st.track != (uint64_t)track || st.position <= st.frames, "place"); }
                bool within = crossed && st.track != before.track; // a crossfade of a short track may begin and end within this block
                if (fixed || equal || gained || far || volume == 0 || within || ((o0.why | o1.why) & (AE_WHY_CROSSFADE | AE_WHY_EQUALISER))) {
                    any = false;
                    jumped = true;
                    if (soft < SOFT) soft = SOFT;
                    break;
                }
                for (size_t i = 0; i < n; i++) {
                    double v = out[i * w] / volume * 8388608.0, second = w > 1 ? out[i * w + 1] / volume * 8388608.0 : -v;
                    bool whole = i < got && fabs(v - rint(v)) < 1e-6 && fabs(v + second) < 1e-6 && v >= -(1 << 22) && v < 1 << 22;
                    int32_t c = whole ? (int32_t)rint(v) + (1 << 22) : 0;
                    unsigned t = (unsigned)c >> 19;
                    uint32_t f = (uint32_t)c & 0x7FFFF;
                    if (i == got && st.underrun_frames > before.underrun_frames) soft = SOFT;
                    if (i >= got) { MUST(soft > 0 || out[i * w] == 0, "%g in the silence", out[i * w]); if (out[i * w] != 0) soft--; continue; }
                    if (!whole) { MUST(soft > 0, "frame %zu: %.17g is of no track", i, out[i * w]); soft--; any = false; continue; }
                    // In a fade: is this only a valid number by chance?
                    if (soft > 0) { soft--; if (any && !(t == (track & 15) && f == frame + 1)) any = false; if (!any) {
                        bool like = t == (st.track & 15) && f < files[st.track & 255].frames; if (!like) continue; } }
                    if (any && !jumped) {
                        // 1, 17 and 33 look the same: 33 may have been reported already, and this was the end of 17
                        bool ends = false, other = false;
                        for (unsigned k = track & 15; k <= made; k += 16)
                            if (k && (frame + 1 == files[k].frames || files[k].breaks)) {
                                ends = true;
                                other |= k != st.track;
                            }
                        bool on = t == (track & 15) && f == frame + 1, next = f == 0 && (t != (track & 15) || st.track != track || other) && ends;
                        MUST(on || next || files[track & 255].breaks || soft > 0, "after frame %u of track %u (%u frames) comes %u of %u", frame, track,
                            files[track].frames, f, t);
                    }
                    unsigned full = (st.track & 15) == t && f < files[st.track & 255].frames ? (unsigned)st.track : 0;
                    for (unsigned k = made; k && made - k < 200; k--) if (!full && (k & 15) == t && f < files[k].frames) full = k; // 2 and 18 look the same
                    any = true; jumped = asked; track = full; frame = f;
                }
                if (asked) soft = SOFT;
                if (any && got && soft <= 0) {
                    MUST((st.track & 15) == (track & 15) && st.position == (uint64_t)frame + 1, "heard frame %u of track %u, told %d of %d", frame, track,
                        (int)st.position, (int)st.track);
                    MUST(!sought || frame + 1 >= want_seek || files[track].frames <= want_seek || st.track != sought_in, "sought %d, heard %u", (int)want_seek,
                        frame);
                    sought = false;
                }
                if (o0.untouched && o1.untouched) MUST(volume == 1 && !equal, "claims to be untouched");
                if (!playing && soft <= 0) MUST(!got, "music while paused");
                break;
            }
        }
        if (made != had) empty = false;
        if (empty && let_go && !asked) { // must be finished by now
            ae_player_state st;
            ae_player_get_state(p, &st);
            MUST(open_files == 0, "%d files are still open", open_files);
            MUST(!st.track && !st.position && !st.frames && !st.rate && !st.ended && !st.waiting, "something is loaded");
        }
        ae_event e;
        while (ae_player_poll_event(p, &e)) {
            SAY("  event %d, track %d\n", (int)e.type, (int)e.track);
            MUST(e.track <= made, "event of track %d", (int)e.track);
            MUST(!empty || e.type != AE_EVENT_ENDED, "the end of nothing");
            if (e.type == AE_EVENT_TRACK_STARTED) {
                MUST(e.track >= started || !e.track, "track %d started after %u", (int)e.track, started);
                started = (unsigned)e.track;
            }
            if (e.type == AE_EVENT_ERROR)
                MUST(files[e.track].breaks || files[e.track].frames < 64, "error %s in track %d", ae_result_text(e.result), (int)e.track);
        }
    }
    // Whatever was done before: when playback goes on to the end, it must end and report it.
    if (ch || made) {
        ae_player_play(p);
        bool ended = false;
        ae_player_state st = {0};
        for (int k = 0; k < 400 && !ended; k++) {
            uint32_t a, b;
            while (ae_player_pump(p)) {}
            if (ae_player_format_changed(p, &a, &b) && ae_player_accept_format(p, &a, &b) == AE_OK) { ch = b; continue; }
            ae_player_render(p, out, SHOWN);
            if (far && ch) ae_player_set_latency(p, 0);
            ae_player_get_state(p, &st);
            ended = st.ended;
        }
        ae_output o;
        ae_player_get_output(p, &o);
        MUST(ended || !st.track, "never ends: track %d at %d of %d", (int)st.track, (int)st.position, (int)st.frames);
    }
    ae_player_destroy(p);
    MUST(open_files == 0, "%d files are still open", open_files);
    return 0;
}
