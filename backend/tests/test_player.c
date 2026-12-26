// Tests the player: its rules and its sound with a simulated clock, threads and outputs with simulated cards, random
// steps, and inputs that once failed.
// This file includes player.c, so that its outputs can be replaced. Do not link player.c as well.
// usage: test_player [SECONDS_OF_STRESS] [NAME OF ONE TEST, as in main]
#include "test.h"
#include "../src/player.h"
#include <time.h>

typedef struct card card;
static ae_result card_open(ae_player *p, const ae_device_config *c, ae_device **out);
static void card_close(ae_device *d);
static ae_device_event card_event(ae_device *d);
static int card_finished(ae_device *d);
static void card_rest(ae_device *d, int on);
static ae_result cards_open(void (*news)(void *user), void *user, ae_outputs **out);
static void cards_close(ae_outputs *o);
static ae_result cards_list(ae_outputs *o, ae_output_info *list, uint32_t room, uint32_t *count);
static bool counted_wait(so_cond *c, so_mutex *m, i64 ms);
#define ae_device_open card_open
#define ae_device_close card_close
#define ae_device_poll_event card_event
#define ae_device_finished card_finished
#define ae_device_rest card_rest
#define ae_outputs_open cards_open
#define ae_outputs_close cards_close
#define ae_outputs_list cards_list
static _Atomic double last_crossfade;
#define ae_player_set_crossfade(p, seconds) do { last_crossfade = (seconds); ae_player_set_crossfade(p, last_crossfade); } while (0)
#define so_cond_wait counted_wait
#include "../src/player.c"
#undef so_cond_wait

#define SO_LONG_TRACKS
#include "../fuzz/fuzz_player.c"
#include <dirent.h>

static void rest_ms(u32 ms) { nanosleep(&(struct timespec){ ms / 1000, ms % 1000 * 1000000l }, NULL); }
// Waits up to 2 s. The condition is evaluated once per round, because an output may be reopened right after it was
// true.
#define SOON(ok) do { bool good = ok; for (int soon = 0; soon < 400 && !good; soon++) { rest_ms(5); good = ok; } CHECK(good, "%s", #ok); } while (0)
static u32 rnd(u32 n) { static u64 s = 0x1234567; s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (u32)((s >> 32) * n >> 32); }

// ================================================================================ rules and sound, with a simulated
// clock

static world w;
static sotto_player get(void) { sotto_player s; so_player_get(w.p, &s); return s; }
static void play(const sotto_id *tracks, u32 count) { so_player_play(w.p, tracks, count, 0, false, SOTTO_ALBUM, 9); }
#define PLAY(...) play((const sotto_id[]){ __VA_ARGS__ }, SO_LEN(((const sotto_id[]){ __VA_ARGS__ })))
static void no_world(void) { if (w.p) so_player_free(w.p); w.p = NULL; }
static void fresh(void) { no_world(); world_new(&w); }
static u32 ms_of(u32 track) { return frames_of(track) / 48; }

static void test_joins(void)
{
    fresh();
    PLAY(4, 5, 6, 7);
    listen(&w, 5000, true);
    u32 all = frames_of(4) + frames_of(5) + frames_of(6) + frames_of(7);
    CHECK(w.exact == all && !w.faded && w.joins == 3, "%llu of %u frames, %llu not exact, %llu joins",
        (unsigned long long)w.exact, all, (unsigned long long)w.faded,
        (unsigned long long)w.joins);
    for (u32 t = 4; t < 8; t++) CHECK(w.plays[t] == 1);
    sotto_player s = get();
    CHECK(!s.playing && s.track == 7 && s.position == ms_of(7) && !s.waiting);
    CHECK(!w.tapes && s.length == ms_of(7), "%u open", w.tapes); // nothing is kept open, and the display does not change
    so_player_set_playing(w.p, true); // the last track once more
    listen(&w, 100, false);
    CHECK(get().track == 7 && fabs(get().position - 100) < 1, "%f", get().position);
    listen(&w, 1000, false);
    CHECK(w.plays[7] == 2 && !get().playing);
    so_player_add(w.p, (const sotto_id[]){ 9 }, 1, false);
    so_player_set_playing(w.p, true); // plays what was added since
    listen(&w, 50, false);
    CHECK(get().track == 9 && get().playing);

    // After the end, the user seeks: in the same track, and in the same track after a restart. It stays silent and
    // waits at that position.
    for (u32 i = 0; i < 2; i++) {
        fresh();
        PLAY(7);
        listen(&w, 1000, false);
        CHECK(!get().playing && !w.tapes);
        if (i) { u8 *b; size_t n; CHECK(so_player_save(w.p, &b, &n) == SOTTO_OK && so_player_load(w.p, b, n) == SOTTO_OK); so_free(b); }
        so_player_seek(w.p, 200);
        touched(&w);
        listen(&w, 300, false);
        CHECK(!get().playing && get().track == 7 && get().position == 200 && w.tapes == 1, "at %f, %u open", get().position, w.tapes);
    }

    fresh(); // over the end of the queue, and back into the same track, both without a gap
    so_player_set_repeat(w.p, SOTTO_REPEAT_ALL);
    PLAY(15, 30);
    listen(&w, 950, true);
    CHECK(w.joins == 9 && w.exact == 45600 && w.plays[15] == 5 && w.plays[30] == 4, "%llu", (unsigned long long)w.joins);
    fresh();
    so_player_set_repeat(w.p, SOTTO_REPEAT_ONE);
    PLAY(15, 30);
    listen(&w, 950, true);
    CHECK(w.joins == 9 && w.exact == 45600 && w.plays[15] == 9 && !w.plays[30]);

    fresh(); // a track in the middle cannot be played: found out ahead, no gap, reported when its turn comes
    w.how[5] = REFUSED;
    PLAY(4, 5, 6);
    listen(&w, 1000, true);
    CHECK(!w.told[5]);
    listen(&w, 2500, true);
    CHECK(w.told[5] == 1 && w.joins == 1 && w.exact == frames_of(4) + frames_of(6));
}

static void test_presses(void)
{
    fresh();
    sotto_id t[40];
    for (u32 i = 0; i < 40; i++) t[i] = i + 1;
    play(t, 40);
    listen(&w, 50, false);
    u32 before = w.opens;
    for (u32 i = 0; i < 20; i++) { so_player_next(w.p); touched(&w); listen(&w, 50, false); CHECK(get().track == i + 2); }
    listen(&w, 500, false);
    // the track that was ready, the one after it, the last one, and the one after that
    CHECK(w.opens - before <= 4, "%u opened for 20 presses", w.opens - before);
    CHECK(w.track == 21 && get().track == 21);

    fresh();
    PLAY(4, LONG, 5);
    so_player_next(w.p); // while the first is not open yet
    so_player_seek(w.p, 3000);
    CHECK(get().waiting && get().position == 3000);
    listen(&w, 1500, false);
    CHECK(get().track == LONG && fabs(get().position - w.frame / 48.0) < 0.1 && w.frame > 48 * 3000 + 40000 && w.frame < 48 * 4600, "%u", w.frame);
    so_player_previous(w.p); // after 4 s: back to the start of the track
    CHECK(get().track == LONG && get().position == 0);
    so_player_previous(w.p);
    CHECK(get().track == 4);
    touched(&w);
    listen(&w, 500, false);
    CHECK(w.track == 4);
    so_player_seek(w.p, 1000000); // past the end: the next track
    touched(&w);
    listen(&w, 200, false);
    CHECK(w.track == LONG);
    for (int i = 0; i < 3; i++) so_player_next(w.p);
    CHECK(!get().playing && get().track == 5 && !get().can_next);

    // Next, and a seek before the prepared track is heard, playing and paused.
    for (u32 paused = 0; paused < 2; paused++) {
        fresh();
        PLAY(4, LONG);
        listen(&w, 500, false);
        if (paused) so_player_set_playing(w.p, false);
        so_player_next(w.p);
        so_player_seek(w.p, 5000);
        touched(&w);
        listen(&w, 200, false);
        CHECK(get().track == LONG && (paused ? get().position == 5000 : w.frame > 48 * 5100 && w.frame <= 48 * 5200), "%f", get().position);
        so_player_set_playing(w.p, true);
        touched(&w);
        u64 first = w.heard[LONG];
        if (paused) listen(&w, 200, false);
        CHECK(!paused || (w.frame > 48 * 5100 && w.frame <= 48 * 5200 && w.heard[LONG] - first <= 48 * 200), "%u", w.frame);
    }

    // Paused, with the slider at the very end: the engine goes on to the next track. Then back, or play, or next.
    for (u32 k = 0; k < 3; k++) {
        fresh();
        PLAY(7, 8, 9);
        listen(&w, 100, false);
        so_player_set_playing(w.p, false);
        so_player_seek(w.p, ms_of(7));
        touched(&w);
        listen(&w, 100, false);
        CHECK(get().track == 7 && get().position == ms_of(7), "shown %u at %f", get().track, get().position);
        if (k == 0) so_player_seek(w.p, 50);
        if (k == 2) so_player_next(w.p);
        so_player_set_playing(w.p, true);
        touched(&w);
        listen(&w, 200, false);
        u32 track = k ? 8 : 7, ms = k ? 200 : 250;
        CHECK(get().track == track && w.track == track && fabs(get().position - ms) <= 10 && fabs(w.frame / 48.0 - ms) <= 10,
            "%u: shown %u at %f, heard %u at %u", k, get().track, get().position, w.track, w.frame);
        w.cuts = false;
        listen(&w, k ? 900 : 200, true);
        CHECK(get().track == track && w.track == track, "%u: shown %u, heard %u", k, get().track, w.track);
    }

    // Seeks to random positions. The first exact frame is the requested one, after a short fade.
    fresh();
    PLAY(LONG);
    listen(&w, 100, false);
    for (u32 i = 0; i < 200; i++) {
        u32 ms = rnd(19000);
        so_player_seek(w.p, ms);
        CHECK(get().position == ms);
        touched(&w);
        listen(&w, 100, false);
        CHECK(w.frame >= ms * 48 + 4000 && w.frame <= ms * 48 + 4800, "asked for %u, after 100 ms at %f", ms, w.frame / 48.0);
    }
    // Pause: playback continues where it was, and nothing is lost.
    so_player_seek(w.p, 1000);
    touched(&w);
    listen(&w, 100, false);
    for (u32 i = 0; i < 50; i++) {
        so_player_set_playing(w.p, false);
        touched(&w);
        listen(&w, 300, false);
        u32 at = w.frame;
        double shown = get().position;
        CHECK(shown * 48 >= at && shown * 48 <= at + 3000, "round %u: shown at frame %f, heard exactly up to %u", i, shown * 48, at);
        u64 silent = w.silent;
        listen(&w, 100, false);
        CHECK(w.silent == silent + 4800);
        so_player_set_playing(w.p, true);
        touched(&w);
        listen(&w, 100, false);
        CHECK(fabs(w.frame / 48.0 - shown - 100) < 11, "paused at %f, 100 ms after play at %f", shown, w.frame / 48.0);
    }
}

static void test_failing(void)
{
    static const how kinds[] = { REFUSED, OFFLINE, GARBAGE };
    for (u32 k = 0; k < SO_LEN(kinds); k++) for (u32 repeat = 0; repeat < 2; repeat++) {
        fresh();
        for (u32 i = 1; i <= TRACKS; i++) w.how[i] = kinds[k];
        so_player_set_repeat(w.p, repeat);
        PLAY(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
        listen(&w, 1000, false);
        for (u32 i = 1; i <= 10; i++) CHECK(w.told[i] == (kinds[k] != OFFLINE || i == 1), "kind %u track %u told %u times", k, i, w.told[i]);
        CHECK(!get().playing && get().track == 1 && w.opens <= 20, "track %u, %u opened", get().track, w.opens);
        u32 opens = w.opens;
        listen(&w, 5000, false);
        CHECK(w.opens == opens);
        for (u32 i = 1; i <= TRACKS; i++) w.how[i] = FINE;
        so_player_set_playing(w.p, true); // tries again
        listen(&w, 90, false);
        CHECK(get().playing && w.track == 1);
    }
    fresh(); // reading fails in the middle: reported once, and the next track plays
    w.how[4] = CUT;
    PLAY(4, 5);
    listen(&w, 1000, false);
    CHECK(w.told[4] == 1 && get().track == 5 && w.track == 5, "told %u, at %u", w.told[4], get().track);
    fresh(); // half a download: reported, and what nobody heard does not count as played
    w.how[LONG] = QUARTER;
    PLAY(LONG, 5);
    listen(&w, ms_of(LONG) / 4 + 50, false);
    CHECK(w.told[LONG] == 1 && !w.plays[LONG] && get().track == 5 && w.track == 5, "told %u, played %u, at %u", w.told[LONG], w.plays[LONG], get().track);
    CHECK(w.opens == 2 + (get().track != 5), "%u opened", w.opens);
    fresh(); // a track is removed and its id is reused: the failure of the old track must not count against the new one
    w.how[4] = GARBAGE;
    PLAY(4, 5);
    listen(&w, 200, false);
    CHECK(w.told[4] == 1 && get().track == 5, "told %u, at %u", w.told[4], get().track);
    so_player_forget(w.p, (const sotto_id[]){ 4 }, 1);
    w.how[4] = FINE;
    so_player_add(w.p, (const sotto_id[]){ 4 }, 1, false);
    listen(&w, ms_of(5), false);
    CHECK(get().playing && get().track == 4 && w.track == 4, "at %u", get().track);
}

static void test_connection(void) // lost when the next track is opened, back before its turn: no gap, nothing reported
{
    fresh();
    w.how[5] = OFFLINE;
    PLAY(LONG, 5);
    listen(&w, 14000, true);
    CHECK(w.opens == 2 && !w.told[5]);
    w.how[5] = FINE;
    w.cuts = false;
    listen(&w, 6300, true);
    CHECK(w.track == 5 && w.joins == 1 && w.opens == 3 && !w.told[5], "%u opens", w.opens);
}

static void test_not_yet(void) // the source answers "not yet": it is asked again every 50 ms, and nothing is reported
{
    fresh();
    w.how[4] = SLOW;
    w.not_yet = 1;
    PLAY(4, 5);
    for (u32 i = 1; i <= 3; i++) {
        listen(&w, 40, false);
        CHECK(w.opens == i && get().waiting && !get().position && !w.exact, "%u opens", w.opens);
        listen(&w, 10, false);
    }
    listen(&w, 300, false);
    CHECK(w.track == 4 && !get().waiting && !w.told[4]);
    w.not_yet = 1;
    PLAY(4, 5);
    touched(&w);
    listen(&w, 20, false);
    u32 opens = w.opens;
    so_player_next(w.p); // no longer wanted, so not asked again
    touched(&w);
    listen(&w, 300, false);
    CHECK(w.track == 5 && w.opens == opens + 1, "%u opens", w.opens - opens);
}

static void test_played(void)
{
    fresh(); // skipping half of the track: not played; hearing half of it in two parts: played
    PLAY(LONG, LONG2, 5);
    listen(&w, 4000, false);
    so_player_seek(w.p, 15000);
    touched(&w);
    listen(&w, 5100, false);
    CHECK(get().track == LONG2 && !w.plays[LONG]);
    for (int i = 0; i < 3; i++) { listen(&w, 4000, false); so_player_seek(w.p, 0); touched(&w); }
    so_player_next(w.p);
    CHECK(w.plays[LONG2] == 1);
    fresh(); // a pause does not count; 4 minutes of 10 do
    PLAY(QUIET, 5);
    w.plain = false;
    listen(&w, 239000, false);
    so_player_set_playing(w.p, false);
    listen(&w, 20000, false);
    so_player_set_playing(w.p, true);
    so_player_next(w.p);
    CHECK(!w.plays[QUIET]);
    PLAY(QUIET, 5);
    listen(&w, 241000, false);
    so_player_next(w.p);
    CHECK(w.plays[QUIET] == 1);

    fresh(); // a restart in the middle continues there, and what was heard before counts
    PLAY(5, LONG, 6);
    so_player_next(w.p);
    listen(&w, 7000, false);
    u8 *bytes;
    size_t size;
    double at = get().position;
    so_player_set_volume(w.p, 0.25f);
    CHECK(so_player_save(w.p, &bytes, &size) == SOTTO_OK);
    fresh();
    CHECK(so_player_load(w.p, bytes, size) == SOTTO_OK);
    so_free(bytes);
    CHECK(get().volume == 0.25f && get().from_kind == SOTTO_ALBUM && get().from == 9);
    so_player_set_volume(w.p, 1);
    CHECK(get().track == LONG && !get().playing && get().position == floor(at), "%f, was %f", get().position, at);
    listen(&w, 1000, false);
    CHECK(!w.exact && get().length == 20000);
    so_player_set_playing(w.p, true);
    listen(&w, 100, false);
    CHECK(fabs(w.frame / 48.0 - at - 100) < 12);
    w.plain = false;
    listen(&w, 4000, false);
    so_player_next(w.p);
    CHECK(w.plays[LONG] == 1);
}

// loudest: the largest sample. gain_now returns the level compared with the file of the current track, at the last
// frame.
static float loudest;
static double gain_now(u32 ms)
{
    float x[960];
    double l = 0;
    loudest = 0;
    for (u32 t = 0; t < ms; t += 10) {
        so_player_pump(w.p);
        so_player_render(w.p, x, 480);
        w.clock += 10;
        for (u32 i = 0; i < 960; i++) loudest = fmaxf(loudest, fabsf(x[i]));
        l = x[958];
    }
    return 20 * log10(l * 1024 / get().track);
}

static void test_volume(void)
{
    fresh();
    w.plain = false;
    so_player_set_sound(w.p, &(sotto_sound){ .same_volume = 1 });
    PLAY(4, 5, 20, 25); // 4 and 5 are of one album: +2 and +4 dB of album gain; 20 and 25 have -6 dB of their own
    double a = gain_now(500), b = 0, c = 0;
    while (get().track == 4) gain_now(10);
    b = gain_now(100);
    while (get().track == 5) gain_now(10);
    c = gain_now(100);
    CHECK(fabs(a - 0.5) < 0.01 && fabs(b - 0.5) < 0.01 && fabs(c + 6) < 0.01, "%f %f %f dB", a, b, c); // the peak is at -0.5 dB, so at most +0.5 dB is possible
    so_player_set_sound(w.p, &(sotto_sound){ 0 }); // changed while it plays
    CHECK(fabs(gain_now(200)) < 0.01);
    so_player_set_volume(w.p, 0.5f);
    double half = gain_now(200);
    CHECK(fabs(half - 60 * log10(0.5)) < 0.01, "%f dB", half);
    so_player_set_muted(w.p, true);
    CHECK(get().muted && get().volume == 0.5f);
    gain_now(200);
    gain_now(50);
    CHECK(loudest == 0);
    so_player_set_volume(w.p, NAN);
    CHECK(get().volume == 0);

    const float wanted[SOTTO_EQ_BANDS] = { 3, 13, -13, NAN, -12, 12, 0.5f }, right[SOTTO_EQ_BANDS] = { 3, 12, -12, 0, -12, 12, 0.5f };
    float set[SOTTO_EQ_BANDS];
    so_player_set_equaliser(w.p, wanted);
    so_player_equaliser(w.p, set);
    for (u32 i = 0; i < SOTTO_EQ_BANDS; i++) CHECK(set[i] == right[i], "band %u: %f", i, set[i]);

    // Full-scale noise with only two values is the worst case for an equaliser.
    static const float curves[][SOTTO_EQ_BANDS] = {
        { 12, 12, 12, 12, 12, 12, 12, 12, 12, 12 }, { 12, -12, 12, -12, 12, -12, 12, -12, 12, -12 }, { 12 }, { 0, 0, 0, 0, 0, 12 },
        { 6, 4, 2, 0, 0, 0, 0, 2, 4, 6 }, { -12, -12, -12, -12, -12, -12, -12, -12, -12, -12 } };
    double worst = 0;
    for (u32 i = 0; i < SO_LEN(curves); i++) {
        fresh();
        w.plain = false;
        so_player_set_equaliser(w.p, curves[i]);
        PLAY(LOUD);
        gain_now(4000);
        worst = fmax(worst, 20 * log10(loudest));
        printf("player: equaliser %u: largest sample %+.2f dB of full scale\n", i, 20 * log10(loudest));
    }
    CHECK(worst < 3, "%f dB above full scale", worst); // the engine leaves headroom for tones, not for noise like this
}

static void test_crossfade(void)
{
    fresh();
    so_player_set_sound(w.p, &(sotto_sound){ .crossfade = 200 });
    w.fade = 9600;
    PLAY(5, 6, 7, 8);
    listen(&w, ms_of(5) + ms_of(6) + 100, true); // 5, 6 and 7 are one album: no fade
    CHECK(w.joins == 2 && !w.faded, "%llu joins, %llu", (unsigned long long)w.joins, (unsigned long long)w.faded);
    w.rough = 48000;
    listen(&w, ms_of(7) + 300, false);
    CHECK(w.faded > 9000 && w.faded < 9700 && w.track == 8, "%llu frames of fade", (unsigned long long)w.faded);

    // The slider moves into the time of the fade and back, playing and paused, slowly and fast. Playback stays in its
    // track.
    for (u32 k = 0; k < 4; k++) {
        fresh();
        so_player_set_sound(w.p, &(sotto_sound){ .crossfade = 200 });
        w.fade = 9600;
        PLAY(7, 8);
        listen(&w, 100, false);
        if (k & 1) so_player_set_playing(w.p, false);
        so_player_seek(w.p, 420);
        touched(&w);
        if (k & 2) listen(&w, 50, false);
        so_player_seek(w.p, 50);
        so_player_set_playing(w.p, true);
        touched(&w);
        listen(&w, 200, false);
        CHECK(get().track == 7 && w.track == 7 && fabs(get().position - 250) < 1 && w.frame == 48 * 250, "%u: shown %u at %f, heard %u at %u", k,
            get().track, get().position, w.track, w.frame);
        u64 before = w.faded;
        w.rough = 48000;
        listen(&w, 500, false);
        CHECK(w.track == 8 && w.faded - before > 9000 && w.faded - before < 9700, "%u: track %u, %llu frames of fade", k, w.track,
            (unsigned long long)(w.faded - before));
    }

    // Paused near the end, and crossfade is turned on only then: the rest of the track is still heard.
    fresh();
    PLAY(7, 8);
    w.plain = false; // the gain of the track changes the samples
    listen(&w, ms_of(7) - 80, false);
    so_player_set_playing(w.p, false);
    listen(&w, 100, false);
    double at = get().position;
    so_player_set_sound(w.p, &(sotto_sound){ .crossfade = 200, .same_volume = true });
    listen(&w, 100, false);
    CHECK(get().track == 7 && get().position == at && at > 400, "%f, then %f", at, get().position);
    so_player_set_playing(w.p, true);
    listen(&w, 40, false);
    CHECK(get().track == 7 && fabs(get().position - at - 40) < 1, "%f", get().position);
}

// The sound is heard 200 ms after it was taken. This runs in real time, because the engine reads the clock itself.
static void test_render_at(void)
{
    fresh();
    PLAY(4);
    w.plain = false;
    float x[960];
    double from = so_now(), taken = 0, worst = 0;
    size_t n = 0, last = 0;
    u32 length = ms_of(4);
    for (u32 i = 1; i < 400 && (n || !taken); i++) {
        so_player_pump(w.p);
        n = so_player_render_at(w.p, x, 480, 0.2, 48000);
        w.clock += 10;
        if (n) { taken += n / 48.0; last = n; }
        so_player_pump(w.p);
        double shown = get().position, heard = SO_MAX(0, taken + (480 - (double)last) / 48 - 200); // the last frame taken is heard in 200 ms
        if (n == 480 && taken > 250) worst = SO_MAX(worst, fabs(shown - heard));
        double wait = from + i * 10 - so_now();
        if (wait > 0) rest_ms((u32)ceil(wait));
    }
    CHECK(fabs(taken - length) < 1 && worst < 30, "%f of %u ms, at most %f ms away", taken, length, worst); // 30 ms: the machine may be busy
    CHECK(get().playing && get().position < length - 100, "%f", get().position); // everything was taken, but not everything was heard
    for (u32 i = 0; i < 40; i++) { so_player_pump(w.p); so_player_render_at(w.p, x, 480, 0.2, 48000); w.clock += 10; rest_ms(10); } // silence
    so_player_pump(w.p);
    CHECK(!get().playing && get().position == length && w.plays[4] == 1, "%f", get().position);
}

static void test_elsewhere(void) // some tracks are played by something else, between tracks of our own
{
    fresh();
    w.there[5] = w.there[6] = true;
    PLAY(4, 5, 6, 7);
    listen(&w, 100, false);
    CHECK(!other_on(&w) && w.others && w.others->track == 5 && w.track == 4); // ready, and silent
    listen(&w, ms_of(4), false);
    CHECK(get().track == 5 && other_on(&w) && !w.track && !w.waits && get().position > 20 && get().length == ms_of(5));
    so_player_set_volume(w.p, 0.25f);
    CHECK(other_on(&w)->volume == 0.25);
    so_player_set_muted(w.p, true);
    CHECK(other_on(&w)->volume == 0);
    so_player_set_muted(w.p, false);
    so_player_set_volume(w.p, 1);
    sotto_path path;
    so_player_path(w.p, &path);
    CHECK(!path.exact && path.steps == SOTTO_PATH_NOT_KNOWN && !path.rate);
    so_player_set_playing(w.p, false);
    double at = get().position;
    listen(&w, 200, false);
    CHECK(!other_on(&w) && get().position == at && !get().playing && w.others);
    so_player_seek(w.p, 50);
    CHECK(get().position == 50);
    so_player_set_playing(w.p, true);
    CHECK(get().waiting);
    listen(&w, 100, false);
    CHECK(!get().waiting && get().position == 120, "%f", get().position); // 30 ms until it is heard
    listen(&w, 3500, false);
    CHECK(w.plays[4] == 1 && w.plays[5] == 1 && w.plays[6] == 1 && w.plays[7] == 1 && !w.tapes && !get().playing && w.exact == frames_of(4) + frames_of(7),
        "%u %u %u %u, %u open, %llu", w.plays[4], w.plays[5], w.plays[6], w.plays[7], w.tapes, (unsigned long long)w.exact);

    fresh(); // the last track: at its end, moved back with the slider, played once more
    w.there[7] = true;
    PLAY(7);
    listen(&w, 1000, false);
    CHECK(!get().playing && get().position == ms_of(7) && !w.tapes && w.plays[7] == 1);
    so_player_seek(w.p, 100);
    listen(&w, 100, false);
    CHECK(get().position == 100 && w.tapes == 1 && !other_on(&w));
    so_player_set_playing(w.p, true);
    listen(&w, 1000, false);
    CHECK(!get().playing && !w.tapes && w.plays[7] == 2);
    so_player_set_repeat(w.p, SOTTO_REPEAT_ONE);
    so_player_set_playing(w.p, true);
    listen(&w, 3 * (ms_of(7) + 60), false);
    CHECK(w.plays[7] == 5 && get().playing, "%u", w.plays[7]);

    fresh(); // somebody pauses it on their phone; then it fails; what is skipped there does not count as heard
    w.there[4] = w.there[5] = w.there[6] = true;
    w.how[5] = CUT;
    PLAY(4, 5, 6);
    listen(&w, 100, false);
    deck *e = other_on(&w);
    e->at = other_at(e);
    e->taken = true;
    e->on = false;
    so_player_news(w.p);
    so_player_pump(w.p);
    CHECK(!w.seen.playing && !get().playing && get().track == 4 && get().position == e->at);
    listen(&w, 500, false);
    CHECK(!get().playing);
    so_player_set_playing(w.p, true);
    listen(&w, 60, false);
    CHECK(get().playing && other_on(&w) == e && !e->taken);
    e->at = ms_of(4) - 50;
    e->since = clock_of(&w);
    listen(&w, 200, false);
    CHECK(get().track == 5 && !w.plays[4], "track %u", get().track);
    listen(&w, ms_of(5) / 2 + 100, false);
    CHECK(get().track == 6 && w.told[5] == 1 && get().playing);
    so_player_play(w.p, NULL, 0, 0, false, SOTTO_NOTHING, 0);
    CHECK(!w.others);
}

// Checks what so_player_path reports for every combination of what the engine can report.
static void test_path(void)
{
    u32 exact = 0, unknown = 0, wrong = 0;
    for (u32 all = 0; all < 1u << 16; all++) for (u32 k = 0; k < 2 * 2 * 2 * 2 * 4; k++) {
        static const u32 takes[] = { 0, 16, 24, 32 };
        bool converted = k & 1, alone = k & 2, rate = k & 4, format = k & 8;
        u32 bits = takes[k >> 4];
        ae_output d = { .why = all, .exclusive = alone, .device_rate = rate ? 176400 : 0, .device_format = format ? AE_S24 : AE_FORMAT_NONE,
            .source = { .bits = 1, .codec = AE_CODEC_DSD }, .dop = 1 };
        u32 s = steps_of(&d, converted, bits); // DoP: alone only when it is proven
        wrong += !(s & SOTTO_PATH_DOP) || (s == SOTTO_PATH_DOP) != (!all && !converted && alone && rate && format && bits >= 24);
        ae_output o = { .why = all, .bit_perfect = !all, .exclusive = alone, .device_rate = rate ? 48000 : 0, .device_format = format ? AE_S24 : AE_FORMAT_NONE,
            .source.bits = 24 };
        u32 steps = steps_of(&o, converted, bits);
        bool proven = !all && !converted && alone && rate && format && bits >= 24;
        u32 named = all & ~(u32)(AE_WHY_NOTHING_PLAYING | AE_WHY_NO_DEVICE);
        exact += !steps;
        unknown += steps == SOTTO_PATH_NOT_KNOWN;
        wrong += proven != !steps; // exact exactly when it is proven
        wrong += (steps == SOTTO_PATH_NOT_KNOWN) != (!proven && !named && !converted); // "not known" only when nothing else explains it
        wrong += (steps & SOTTO_PATH_NOT_KNOWN) && steps != SOTTO_PATH_NOT_KNOWN;
        wrong += !(steps & SOTTO_PATH_CONVERTED) != !converted || !(steps & SOTTO_PATH_MIXER) != !(all & AE_WHY_SHARED_DEVICE);
        // the conversion of DSD does not count as a lossy source
        wrong += !(steps & SOTTO_PATH_LOSSY) != ((all & (AE_WHY_LOSSY_SOURCE | AE_WHY_DSD_CONVERTED)) != AE_WHY_LOSSY_SOURCE);
        wrong += !(steps & SOTTO_PATH_FROM_DSD) != !(all & AE_WHY_DSD_CONVERTED) || (steps & SOTTO_PATH_DOP);
        wrong += !(steps & SOTTO_PATH_DSD_REFUSED) != !(all & (AE_WHY_DSD_REFUSED | AE_WHY_DSD_FILE));
    }
    CHECK(!wrong && exact == 2 && unknown == 4 * 32 - 2, "%u wrong, %u exact, %u not known", wrong, exact, unknown);
    sotto_path path;
    fresh();
    so_player_path(w.p, &path);
    CHECK(!path.exact && path.steps == SOTTO_PATH_NOT_KNOWN); // nothing plays
    PLAY(4, 5);
    listen(&w, 100, true);
    so_player_path(w.p, &path);
    CHECK(!path.exact && path.steps == SOTTO_PATH_NOT_KNOWN && path.rate == 48000, "%x", path.steps); // the app takes the samples itself
    so_player_set_volume(w.p, 0.5f);
    so_player_path(w.p, &path);
    CHECK(!path.exact && path.steps == SOTTO_PATH_VOLUME, "%x", path.steps);
}

// ================================================================================ threads, with simulated cards

struct card { ae_player *player; so_thread thread; u32 which; bool quit, finished; ae_device_event news; };
static struct {
    so_mutex lock;
    so_player *p;
    ae_output_info list[4];
    u32 count;
    bool refuse_direct, refuse, held, last_direct, last_dop, any_rest;
    card *open;
    void (*changed)(void *user);
    void *user;
    bool listening; // hear() gets all samples
} cards;

static void card_plays(void *arg)
{
    card *c = arg;
    double next = so_now();
    while (!__atomic_load_n(&c->quit, __ATOMIC_ACQUIRE)) {
        float x[960];
        u32 rate, channels;
        if (ae_player_format_changed(c->player, &rate, &channels)) ae_player_accept_format(c->player, &rate, &channels);
        ae_player_render(c->player, x, 480);
        so_lock(&cards.lock);
        if (cards.listening) for (u32 i = 0; i < 480; i++) hear(&w, x[i * 2], x[i * 2 + 1], false);
        so_unlock(&cards.lock);
        next += 10;
        double wait = next - so_now();
        if (wait > 0) nanosleep(&(struct timespec){ 0, (long)(wait * 1e6) }, NULL);
    }
}
static ae_result card_open(ae_player *p, const ae_device_config *config, ae_device **out)
{
    so_lock(&cards.lock);
    u32 which = 0;
    for (u32 i = 0; config->name && i < cards.count; i++) if (!strcmp(cards.list[i].id, config->name)) which = i;
    // Unplugged a moment ago: the engine finds no card of this name, or another one, and opens nothing.
    bool gone = config->name && strcmp(cards.list[which].id, config->name);
    bool no = gone || cards.refuse || (config->direct && cards.refuse_direct) || (cards.held && config->name && !strcmp(config->name, "dac"));
    MUST(!config->dop || (config->direct && config->name && !strcmp(config->name, "dac")), "DoP to %s", config->name ? config->name : "any");
    MUST(!config->dop || gone || (config->dop_card && !strcmp(config->dop_card, cards.list[which].about)), "DoP for another card");
    so_unlock(&cards.lock);
    rest_ms(5);
    if (no) return AE_ERR_DEVICE;
    card *c = malloc(sizeof *c);
    *c = (card){ .player = p, .which = which };
    if (!so_thread_start(&c->thread, card_plays, c, "card", SO_PRIORITY_NORMAL)) { free(c); return AE_ERR_MEMORY; }
    so_lock(&cards.lock);
    MUST(!cards.open, "two at once");
    cards.open = c;
    cards.last_direct = config->direct; // set together with the card, not before: the tests ask for one after the other
    cards.last_dop = config->dop;
    so_unlock(&cards.lock);
    *out = (ae_device *)c;
    return AE_OK;
}
static void card_close(ae_device *d)
{
    card *c = (card *)d;
    __atomic_store_n(&c->quit, true, __ATOMIC_RELEASE);
    so_thread_join(&c->thread);
    so_lock(&cards.lock);
    cards.open = NULL;
    so_unlock(&cards.lock);
    free(c);
}
static ae_device_event card_event(ae_device *d)
{
    so_lock(&cards.lock);
    ae_device_event e = ((card *)d)->news;
    ((card *)d)->news = AE_DEVICE_NOTHING;
    so_unlock(&cards.lock);
    return e;
}
static int card_finished(ae_device *d) { return __atomic_load_n(&((card *)d)->finished, __ATOMIC_ACQUIRE); }
static void card_rest(ae_device *d, int on) { (void)d; __atomic_store_n(&cards.any_rest, on, __ATOMIC_RELAXED); }
static ae_result cards_open(void (*news)(void *user), void *user, ae_outputs **out)
{
    cards.changed = news;
    cards.user = user;
    *out = (ae_outputs *)&cards;
    return AE_OK;
}
static void cards_close(ae_outputs *o) { (void)o; }
static ae_result cards_list(ae_outputs *o, ae_output_info *list, uint32_t room, uint32_t *count)
{
    (void)o;
    so_lock(&cards.lock);
    memcpy(list, cards.list, SO_MIN(room, cards.count) * sizeof *list);
    *count = cards.count;
    so_unlock(&cards.lock);
    return AE_OK;
}
static void add_card(const char *id, bool is_default, bool direct)
{
    ae_output_info *o = &cards.list[cards.count++];
    *o = (ae_output_info){ .is_default = is_default, .can_direct = direct, .rate = 48000, .bits = 24 };
    snprintf(o->id, sizeof o->id, "%s", id);
    snprintf(o->name, sizeof o->name, "The %s", id);
    if (direct) snprintf(o->about, sizeof o->about, "Maker %s at port 1", id);
}
// A notification from the card or the system. The engine pauses by itself when the card is lost or interrupted.
static void card_says(ae_device_event e)
{
    so_lock(&cards.lock);
    if (cards.open) {
        if (e == AE_DEVICE_LOST || e == AE_DEVICE_INTERRUPTED) ae_player_pause(cards.open->player);
        cards.open->news = e;
    }
    so_unlock(&cards.lock);
    engine_changed(cards.p);
}

static u32 waits_over; // how often a thread of the player woke up
static bool counted_wait(so_cond *c, so_mutex *m, i64 ms)
{
    bool r = so_cond_wait(c, m, ms);
    __atomic_add_fetch(&waits_over, 1, __ATOMIC_RELAXED);
    return r;
}

typedef struct app { u32 tapes, events, queues, no_output, played, saves; double ahead; } app; // ahead: ms by which the clock was moved forward
static app theirs;
static double app_now(void *user) { (void)user; double a; __atomic_load(&theirs.ahead, &a, __ATOMIC_RELAXED); return so_now() + a; }
static void app_event(void *user, u32 type, sotto_id id, i32 problem)
{
    (void)user; (void)id;
    theirs.events++;
    if (type == SOTTO_EVENT_QUEUE) __atomic_add_fetch(&theirs.queues, 1, __ATOMIC_RELAXED);
    if (type == SOTTO_EVENT_PROBLEM && problem == SOTTO_NO_OUTPUT) __atomic_add_fetch(&theirs.no_output, 1, __ATOMIC_RELAXED);
}
static void app_played(void *user, sotto_id t, u32 heard, u32 kind, sotto_id from)
{
    (void)user; (void)t; (void)heard; (void)kind; (void)from;
    __atomic_add_fetch(&theirs.played, 1, __ATOMIC_RELAXED);
}
static void app_save(void *user) { (void)user; __atomic_add_fetch(&theirs.saves, 1, __ATOMIC_RELAXED); }
static i32 app_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out)
{
    (void)user; (void)stop;
    return open_tape(track, FINE, &theirs.tapes, &out->source);
}

static struct { bool hangs, stop; } line; // a source whose reads hang from the middle on until they are told to stop
static i64 line_read(void *user, u64 at, void *out, size_t size)
{
    if (at > 1000000) while (!__atomic_load_n(&line.stop, __ATOMIC_ACQUIRE)) { __atomic_store_n(&line.hangs, true, __ATOMIC_RELEASE); rest_ms(1); }
    return __atomic_load_n(&line.stop, __ATOMIC_ACQUIRE) ? -1 : tape_read(user, at, out, size);
}
static void line_stop(void *user, int on) { (void)user; __atomic_store_n(&line.stop, on, __ATOMIC_RELEASE); }
static i32 line_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out)
{
    (void)user;
    if (track != LONG) { // opening hangs until it is told to stop
        __atomic_store_n(&line.hangs, true, __ATOMIC_RELEASE);
        while (!__atomic_load_n(stop, __ATOMIC_ACQUIRE)) rest_ms(1);
        return SOTTO_NO_CONNECTION;
    }
    tape *f = malloc(sizeof *f);
    *f = (tape){ track, false, &theirs.tapes };
    __atomic_add_fetch(&theirs.tapes, 1, __ATOMIC_RELAXED);
    ae_io io = { .user = f, .read = line_read, .size = HEAD + (u64)frames_of(track) * 8, .close = tape_close, .interrupt = line_stop };
    return ae_source_open_io(&io, &out->source) == AE_OK ? SOTTO_OK : SOTTO_BAD_FILE;
}
static bool open_now(so_player *p) // a source is open, or an open is still running
{
    so_lock(&p->lock);
    bool open = p->opening || p->holds;
    so_unlock(&p->lock);
    return open || __atomic_load_n(&theirs.tapes, __ATOMIC_ACQUIRE);
}
static void test_closing(void)
{
    make_wavs();
    memset(&theirs, 0, sizeof theirs);
    so_player *p;
    so_player_env env = { &theirs, line_open, env_length, env_album, app_event, app_played, app_save, env_groups, NULL };
    MUST(so_player_new(&env, false, true, &p) == SOTTO_OK);
    for (u32 i = 0; i < 6; i++) {
        memset(&line, 0, sizeof line);
        so_player_play(p, (const sotto_id[]){ i & 1 ? 5 : LONG }, 1, 0, false, SOTTO_NOTHING, 0);
        for (u32 k = 0; k < 2000 && !__atomic_load_n(&line.hangs, __ATOMIC_ACQUIRE); k++) rest_ms(1);
        CHECK(__atomic_load_n(&line.hangs, __ATOMIC_ACQUIRE));
        rest_ms(20);
        CHECK(open_now(p)); // still wanted
        double from = so_now();
        so_player_play(p, NULL, 0, 0, false, SOTTO_NOTHING, 0);
        SOON(!open_now(p));
        CHECK(so_now() - from < 500, "%f ms", so_now() - from);
    }
    so_player_free(p);
}

static so_player *with_cards(void)
{
    make_wavs();
    memset(&theirs, 0, sizeof theirs);
    memset(&cards, 0, sizeof cards);
    memset(&w, 0, sizeof w);
    w.plain = true;
    so_mutex_init(&cards.lock);
    add_card("speaker", true, false);
    add_card("dac", false, true);
    so_player_env env = { &theirs, app_open, env_length, env_album, app_event, app_played, app_save, env_groups, app_now };
    MUST(so_player_new(&env, false, false, &cards.p) == SOTTO_OK);
    return cards.p;
}
static sotto_player see(void) { sotto_player s; so_player_get(cards.p, &s); return s; }
static void later(double ms) { double a = theirs.ahead + ms; __atomic_store(&theirs.ahead, &a, __ATOMIC_RELAXED); }
static void plug(bool in) // plugs the dac in or pulls it out
{
    so_lock(&cards.lock);
    cards.count = in ? 2 : 1;
    so_unlock(&cards.lock);
    cards.changed(cards.user);
}
static void refuse(bool all, bool direct) { so_lock(&cards.lock); cards.refuse = all; cards.refuse_direct = direct; so_unlock(&cards.lock); }
static bool past_mixer(void) { so_lock(&cards.lock); bool r = cards.last_direct; so_unlock(&cards.lock); return r; }
static bool as_dop(void) { so_lock(&cards.lock); bool r = cards.last_dop; so_unlock(&cards.lock); return r; }
static u32 open_card(void) { so_lock(&cards.lock); u32 r = cards.open ? cards.open->which + 1 : 0; so_unlock(&cards.lock); return r; } // 0: none

static void test_output_types(void)
{
    static const struct { const char *id, *name; u32 type; } of[] = { { "alsa_output.usb-Topping_E30-00.analog-stereo", "E30 Analog Stereo", SOTTO_OUTPUT_USB },
        { "alsa_output.pci-0000_00_1f.3.analog-stereo", "Built-in Audio Analog Stereo", SOTTO_OUTPUT_BUILT_IN },
        { "alsa_output.pci-0000_01_00.1.hdmi-stereo-extra1", "Navi 21 Digital Stereo (HDMI 2)", SOTTO_OUTPUT_SCREEN },
        { "alsa_output.pci-0000_00_1f.3-platform-skl.HiFi__HDMI1__sink", "Controller HDMI / DisplayPort 1 Output", SOTTO_OUTPUT_SCREEN },
        { "bluez_output.AC_80_0A_11_22_33.1", "Headphones", SOTTO_OUTPUT_BLUETOOTH }, { "bluez_sink.AC_80_0A_11_22_33.a2dp_sink", "USB", SOTTO_OUTPUT_BLUETOOTH },
        { "hw:CARD=E30,DEV=0", "E30, USB Audio", SOTTO_OUTPUT_USB }, { "hw:CARD=PCH,DEV=0", "HDA Intel PCH, ALC295 Analog", SOTTO_OUTPUT_BUILT_IN },
        { "hw:CARD=PCH,DEV=3", "HDA Intel PCH, HDMI 0", SOTTO_OUTPUT_SCREEN }, { "tunnel.living-room", "Living room", SOTTO_OUTPUT_OTHER } };
    for (u32 i = 0; i < SO_LEN(of); i++) CHECK(output_type(of[i].id, of[i].name) == of[i].type, "%s: %u", of[i].id, output_type(of[i].id, of[i].name));
}
static void test_outputs(void)
{
    so_player *p = with_cards();
    SOON(so_player_output_count(p) == 3);
    CHECK(so_player_use_output(p, "nothing") == SOTTO_NOT_FOUND);
    so_player_set_volume(p, 0.7f); // the volume of the speaker
    CHECK(so_player_use_output(p, "dac") == SOTTO_OK);
    CHECK(see().volume == 1);
    so_player_play(p, (const sotto_id[]){ LONG, LONG2 }, 2, 0, false, SOTTO_ALBUM, 1);
    SOON(open_card() == 2 && see().position > 50);
    CHECK(!past_mixer());
    sotto_output o;
    CHECK(so_player_output(p, SOTTO_ANY, &o) == SOTTO_OK && !strcmp(o.id, "dac") && o.in_use && o.present);
    so_player_set_volume(p, 0.4f);

    // Unplugged: silence, and the speaker does not take over. Plugged in again: used when play is pressed, with its own
    // volume.
    double at = see().position;
    plug(false);
    SOON(!see().playing);
    card_says(AE_DEVICE_LOST);
    rest_ms(50);
    CHECK(!see().playing && see().position >= at && see().position < at + 1000);
    CHECK(see().volume == 0.7f, "%f", see().volume);
    CHECK(so_player_output(p, SOTTO_ANY, &o) == SOTTO_OK && !*o.id && o.in_use); // the choice of the system
    CHECK(so_player_output_count(p) == 3 && so_player_output(p, 2, &o) == SOTTO_OK && !strcmp(o.id, "dac") && !strcmp(o.name, "The dac") && !o.present);
    plug(true);
    SOON(see().volume == 0.4f);
    CHECK(!see().playing);
    at = see().position;
    so_player_set_playing(p, true);
    SOON(open_card() == 2 && see().position > at + 50);
    // When play is pressed without the dac, the speaker is used.
    plug(false);
    SOON(!see().playing);
    so_player_set_playing(p, true);
    SOON(open_card() == 1 && see().playing);
    plug(true);
    SOON(open_card() == 2 && see().playing);

    // A phone call. Pressing pause during the call means that the music does not resume afterwards.
    so_player_set_volume(p, 1);
    card_says(AE_DEVICE_INTERRUPTED);
    SOON(!see().playing);
    card_says(AE_DEVICE_AVAILABLE);
    SOON(see().playing);
    card_says(AE_DEVICE_INTERRUPTED);
    SOON(!see().playing);
    so_player_set_playing(p, false);
    card_says(AE_DEVICE_AVAILABLE);
    rest_ms(50);
    CHECK(!see().playing);

    // Paused: the output is closed after 8 s, and not earlier. Play continues at the same position.
    so_player_set_playing(p, true);
    SOON(see().playing && open_card());
    rest_ms(50);
    so_player_set_playing(p, false);
    rest_ms(100);
    at = see().position;
    later(7000);
    so_player_set_muted(p, false);
    rest_ms(50);
    CHECK(open_card());
    later(1500);
    so_player_set_muted(p, false);
    SOON(!open_card());
    __atomic_store_n(&waits_over, 0, __ATOMIC_RELAXED);
    later(4000);
    so_player_set_muted(p, false);
    rest_ms(100);
    __atomic_store_n(&waits_over, 0, __ATOMIC_RELAXED);
    rest_ms(1000);
    u32 woken = __atomic_load_n(&waits_over, __ATOMIC_RELAXED);
    CHECK(woken == 0, "%u wake-ups in a second of pause", woken);
    double t = so_now();
    so_player_set_playing(p, true);
    SOON(see().position > at + 1);
    double took = so_now() - t;
    CHECK(see().position < at + took + 20);

    // Direct mode bypasses the mixer, unless another program uses the output.
    so_player_set_sound(p, &(sotto_sound){ .direct = 1 });
    SOON(open_card() == 2 && past_mixer() && see().playing);
    so_player_set_sound(p, &(sotto_sound){ 0 });
    SOON(open_card() == 2 && !past_mixer());
    refuse(false, true);
    so_player_set_sound(p, &(sotto_sound){ .direct = 1 });
    rest_ms(100);
    SOON(open_card() == 2 && !past_mixer());
    CHECK(see().playing);
    so_player_rest(p);
    SOON(__atomic_load_n(&cards.any_rest, __ATOMIC_RELAXED));
    so_player_set_volume(p, 0.9f);
    SOON(!__atomic_load_n(&cards.any_rest, __ATOMIC_RELAXED));

    // The chosen output cannot be opened, but the speaker could. Nothing plays, because the speaker has another volume.
    SOON(open_card() == 2);
    so_player_use_output(p, "");
    SOON(open_card() == 1 && see().playing);
    so_lock(&cards.lock);
    cards.held = true;
    so_unlock(&cards.lock);
    so_player_use_output(p, "dac");
    SOON(!see().playing && __atomic_load_n(&theirs.no_output, __ATOMIC_RELAXED) == 1);
    so_player_set_playing(p, true);
    SOON(!see().playing && __atomic_load_n(&theirs.no_output, __ATOMIC_RELAXED) == 2);
    CHECK(open_card() == 0);
    so_lock(&cards.lock);
    cards.held = false;
    so_unlock(&cards.lock);
    so_player_set_playing(p, true);
    SOON(see().playing && open_card() == 2);

    // No output at all: reported, paused, and it works again when an output is back.
    refuse(true, false);
    CHECK(so_player_use_output(p, "") == SOTTO_OK);
    SOON(!see().playing && __atomic_load_n(&theirs.no_output, __ATOMIC_RELAXED) == 3);
    refuse(false, false);
    so_player_set_playing(p, true);
    SOON(see().playing && open_card() == 1);
    so_player_free(p);
    CHECK(!cards.open && cards.count == 2);
}

static u8 *dsf; // 20 s of DSD64, two channels, silence
static size_t dsf_size;
static void make_dsf(void)
{
    if (dsf) return;
    u32 blocks = 20 * 352800 / 4096;
    u64 data = (u64)blocks * 2 * 4096;
    dsf_size = 92 + data;
    dsf = malloc(dsf_size);
    struct __attribute__((packed)) {
        u32 a; u64 a_size, all, tags;
        u32 b; u64 b_size; u32 version, id, type, channels, rate, bits; u64 samples; u32 block, zero;
        u32 c; u64 c_size;
    } h = { so_l32("DSD "), 28, dsf_size, 0, so_l32("fmt "), 52, 1, 0, 2, 2, 2822400, 1, (u64)blocks * 4096 * 8, 4096, 0, so_l32("data"), 12 + data };
    _Static_assert(sizeof h == 92, "the head of a DSF");
    memcpy(dsf, &h, sizeof h);
    memset(dsf + sizeof h, 0x69, data);
}
static i32 dsd_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out) // LONG2 is DSD
{
    if (track != LONG2) return app_open(user, track, stop, out);
    return ae_source_open_memory(dsf, dsf_size, &out->source) == AE_OK ? SOTTO_OK : SOTTO_BAD_FILE;
}

// DoP goes only to the output it was allowed for, and never through the mixer. card_open checks this each time.
static void test_dsd(void)
{
    make_dsf();
    so_player_free(with_cards());
    so_player_env env = { &theirs, dsd_open, env_length, env_album, app_event, app_played, app_save, env_groups, app_now };
    MUST(so_player_new(&env, false, false, &cards.p) == SOTTO_OK);
    so_player *p = cards.p;
    SOON(so_player_output_count(p) == 3);
    CHECK(so_player_set_dsd(p, "dac", 2) == SOTTO_BAD_ARGUMENT && so_player_set_dsd(p, "speaker", SOTTO_DSD_DOP) == SOTTO_NOT_SUPPORTED);
    CHECK(so_player_set_dsd(p, "", SOTTO_DSD_DOP) == SOTTO_NOT_SUPPORTED && so_player_set_dsd(p, "gone", SOTTO_DSD_DOP) == SOTTO_NOT_FOUND);
    CHECK(so_player_set_dsd(p, "gone", SOTTO_DSD_CONVERT) == SOTTO_OK && so_player_set_dsd(p, "speaker", SOTTO_DSD_CONVERT) == SOTTO_OK);
    CHECK(so_player_dsd(p, "dac") == SOTTO_DSD_CONVERT && so_player_dsd(p, "") == SOTTO_DSD_CONVERT && so_player_dsd(p, "gone") == SOTTO_DSD_CONVERT);

    // Allowed but not chosen; chosen but through the mixer; then all conditions met.
    sotto_sound sound = { .crossfade = 1000 };
    so_player_set_sound(p, &sound);
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_DOP) == SOTTO_OK && so_player_dsd(p, "dac") == SOTTO_DSD_DOP && so_player_dsd(p, "") == SOTTO_DSD_CONVERT);
    so_player_play(p, (const sotto_id[]){ LONG2, 5 }, 2, 0, false, SOTTO_NOTHING, 0);
    SOON(open_card() == 1 && !as_dop() && see().position > 20);
    so_player_use_output(p, "dac");
    SOON(open_card() == 2 && !as_dop() && last_crossfade == 1);
    sound.direct = 1;
    so_player_set_sound(p, &sound);
    SOON(open_card() == 2 && as_dop() && past_mixer() && last_crossfade == 0);

    // Changes during playback: the card is reopened each time, and the track goes on.
    for (u32 i = 0; i < 4; i++) {
        CHECK(so_player_set_dsd(p, "dac", i & 1) == SOTTO_OK);
        SOON(open_card() == 2 && as_dop() == (i & 1) && last_crossfade == !(i & 1));
        CHECK(see().playing && see().track == LONG2);
    }
    so_player_use_output(p, "");
    SOON(open_card() == 1 && !as_dop() && !past_mixer() && last_crossfade == 1);
    so_player_use_output(p, "dac");
    SOON(open_card() == 2 && as_dop() && last_crossfade == 0);

    // Another program uses the card, so the sound goes through the mixer and DoP is off.
    refuse(false, true);
    so_player_use_output(p, "");
    SOON(open_card() == 1);
    so_player_use_output(p, "dac");
    SOON(open_card() == 2 && !as_dop() && !past_mixer());
    refuse(false, false);
    so_player_use_output(p, ""); // tried again when the output is reopened
    SOON(open_card() == 1);
    so_player_use_output(p, "dac");
    SOON(open_card() == 2 && as_dop());

    // The setting is saved, but only for the same output. Another name or another port under the same id means another
    // converter.
    u8 *bytes;
    size_t size;
    CHECK(so_player_save(p, &bytes, &size) == SOTTO_OK);
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_CONVERT) == SOTTO_OK && so_player_load(p, bytes, size) == SOTTO_OK);
    CHECK(so_player_dsd(p, "dac") == SOTTO_DSD_DOP && !see().muted);
    so_free(bytes);
    so_player_set_muted(p, true);
    CHECK(so_player_save(p, &bytes, &size) == SOTTO_OK && so_player_load(p, bytes, size) == SOTTO_OK);
    CHECK(so_player_dsd(p, "dac") == SOTTO_DSD_DOP && see().muted);
    so_free(bytes);
    so_player_set_muted(p, false);
    for (u32 i = 0; i < 5; i++) {
        bool other = i & 1;
        so_lock(&cards.lock);
        snprintf(cards.list[1].name, sizeof cards.list[1].name, i == 1 ? "Another" : "The dac");
        snprintf(cards.list[1].about, sizeof cards.list[1].about, "Maker dac at port %d", i == 3 ? 2 : 1);
        so_unlock(&cards.lock);
        cards.changed(cards.user);
        SOON(so_player_dsd(p, "dac") == !other);
        so_player_set_playing(p, true);
        SOON(open_card() == 2 && as_dop() == !other && see().playing);
    }

    // Unplugged: DoP can still be turned off, but not on.
    plug(false);
    SOON(!see().playing);
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_DOP) == SOTTO_NOT_FOUND && so_player_dsd(p, "dac") == SOTTO_DSD_DOP);
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_CONVERT) == SOTTO_OK && so_player_dsd(p, "dac") == SOTTO_DSD_CONVERT);
    so_player_free(p);
    fresh();
    CHECK(so_player_set_dsd(w.p, "", SOTTO_DSD_DOP) == SOTTO_NOT_SUPPORTED && so_player_set_dsd(w.p, "", SOTTO_DSD_CONVERT) == SOTTO_OK); // manual mode
    no_world();
}

// Between two tracks no thread of the player wakes up, and across a change of track the samples are exactly those of
// the files.
static void test_wake_ups(void)
{
    so_player *p = with_cards();
    cards.listening = true;
    w.rough = 48000;
    so_player_play(p, (const sotto_id[]){ LONG, 5, 6 }, 3, 0, false, SOTTO_ALBUM, 1);
    SOON(see().position > 500);
    rest_ms(4000); // by then the state has been saved
    so_player_rest(p);
    rest_ms(300);
    __atomic_store_n(&waits_over, 0, __ATOMIC_RELAXED);
    rest_ms(10000);
    u32 woken = __atomic_load_n(&waits_over, __ATOMIC_RELAXED);
    CHECK(woken <= 2, "%u wake-ups in 10 s of a track", woken);
    so_lock(&cards.lock);
    CHECK(w.track == LONG && !w.rough && w.exact > 48 * 13000, "track %u, %llu exact", w.track, (unsigned long long)w.exact);
    so_unlock(&cards.lock);
    while (see().track == LONG && see().position < 19000) rest_ms(50);
    __atomic_store_n(&waits_over, 0, __ATOMIC_RELAXED);
    for (int i = 0; i < 100 && see().track != 6; i++) rest_ms(50);
    printf("player: %u wake-ups for two changes of track, %u in 10 s without one\n", __atomic_load_n(&waits_over, __ATOMIC_RELAXED), woken);
    so_lock(&cards.lock);
    CHECK(w.joins == 2, "%llu joins", (unsigned long long)w.joins);
    so_unlock(&cards.lock);
    so_player_free(p);
    cards.listening = false; // the tests after this one change the volume
}

// ---- Shuffle all: the first tracks are chosen at once and the rest later. An order that was shown is the order that
// is played ----

enum { MANY = 20000 };
static u32 order[MANY], ordered;
static u32 same_order(so_player *p) // checks the order shown so far, and returns how many entries are shown
{
    sotto_player s;
    so_player_get(p, &s);
    sotto_queue *q = so_player_queue(p);
    CHECK(q->count >= ordered && !memcmp(q->entries, order, ordered * sizeof(u32)), "%u shown, then %u", ordered, q->count);
    CHECK(q->entries[q->current] == s.entry);
    ordered = q->count;
    memcpy(order, q->entries, ordered * sizeof(u32));
    so_free(q);
    return ordered;
}
static bool all_once(void)
{
    static bool there[4 * MANY];
    memset(there, 0, sizeof there);
    for (u32 i = 0; i < ordered; i++) { if (there[order[i]]) return false; there[order[i]] = true; }
    return true;
}

static void test_shuffle(void)
{
    static sotto_id t[MANY];
    for (u32 i = 0; i < MANY; i++) t[i] = 1 + i % TRACKS;
    fresh();
    so_player_play(w.p, t, MANY, SO_ANY, true, SOTTO_NOTHING, 0);
    ordered = 0;
    CHECK(same_order(w.p) == 65 && !w.queues);
    for (u32 i = 1; i <= 100; i++) { so_player_next(w.p); CHECK(same_order(w.p) > i && get().entry == order[i]); } // no pump in between
    CHECK(!w.queues);
    u32 turns = 0;
    for (; same_order(w.p) < MANY && turns < 100; turns++) { CHECK(!w.queues); so_player_pump(w.p); }
    CHECK(turns >= 13 && turns < 20 && w.queues == 1 && all_once() && get().entry == order[100], "%u turns, %u events", turns, w.queues);

    so_player_set_repeat(w.p, SOTTO_REPEAT_ALL); // the next round is shuffled while the last track plays
    so_player_go(w.p, order[MANY - 1]);
    for (u32 i = 0; i < 30; i++) so_player_pump(w.p);
    CHECK(same_order(w.p) == MANY && w.queues == 1);
    so_player_next(w.p);
    ordered = 0;
    CHECK(same_order(w.p) == MANY && all_once() && get().entry == order[0] && w.queues == 2); // another order: the app is told

    so_player_set_shuffle(w.p, false); // what was heard stays; after it the original order comes back
    ordered = 0;
    same_order(w.p);
    for (u32 i = 1; i < MANY; i++) if (order[i] != order[i - 1] + 1) { CHECK(false, "at %u", i); break; }
    fresh(); // shuffle, then at once the last track of the original order: nothing is left to shuffle, and the app is told
    so_player_play(w.p, t, MANY, 0, false, SOTTO_NOTHING, 0);
    ordered = 0;
    same_order(w.p);
    so_player_set_shuffle(w.p, true);
    CHECK(w.queues == 1);
    so_player_go(w.p, order[MANY - 1]);
    ordered = 1;
    CHECK(w.queues == 2 && same_order(w.p) == MANY && all_once());

    fresh();
    so_player_play(w.p, t, MANY, 500, false, SOTTO_NOTHING, 0);
    so_player_set_shuffle(w.p, true);
    ordered = 0;
    CHECK(same_order(w.p) == 565);
    u32 gone = order[510]; // a change before the rest is shuffled
    memmove(order + 510, order + 511, (ordered - 511) * sizeof *order);
    ordered--;
    CHECK(so_player_remove(w.p, gone) && same_order(w.p) == MANY - 1 && all_once());
    so_player_play(w.p, t, MANY, SO_ANY, true, SOTTO_NOTHING, 0); // saved before the rest is shuffled
    ordered = 0;
    same_order(w.p);
    u8 *bytes; size_t size;
    CHECK(so_player_save(w.p, &bytes, &size) == SOTTO_OK && same_order(w.p) == MANY);
    static sotto_id tracks[MANY];
    sotto_queue *q = so_player_queue(w.p);
    memcpy(tracks, q->tracks, sizeof tracks);
    so_free(q);
    CHECK(so_player_load(w.p, bytes, size) == SOTTO_OK);
    so_free(bytes);
    q = so_player_queue(w.p);
    CHECK(q->count == MANY && !memcmp(tracks, q->tracks, sizeof tracks));
    so_free(q);

#ifdef SO_TEST
    for (int k = 1; k <= 60; k++) { // short of memory: the order may be a plain random one, but it is complete in the end, and the app is told
        fresh();
        PLAY(1, 2, 3);
        so_player_play(w.p, t, MANY, SO_ANY, true, SOTTO_NOTHING, 0);
        ordered = 0;
        same_order(w.p);
        so_fail_alloc(k);
        for (u32 i = 0; i < 70; i++) so_player_next(w.p);
        for (u32 i = 0; i < 30; i++) so_player_pump(w.p);
        so_fail_alloc(0);
        CHECK(same_order(w.p) == MANY && all_once() && w.queues == 2, "allocation %d: %u shown, told %u times", k, ordered, w.queues);
    }
#endif

    for (u32 round = 0; round < 20; round++) { // with threads
        memset(&theirs, 0, sizeof theirs);
        so_player *p;
        so_player_env env = { &theirs, app_open, env_length, env_album, app_event, app_played, app_save, env_groups, NULL };
        MUST(so_player_new(&env, false, true, &p) == SOTTO_OK);
        so_player_play(p, t, MANY, SO_ANY, true, SOTTO_NOTHING, 0);
        ordered = 0;
        CHECK(same_order(p) >= 65);
        if (round % 4 == 1) { so_player_free(p); continue; } // freed while the rest is being shuffled
        if (round % 4 == 2) { // saved while the rest is being shuffled: complete, and in the order that was shown
            CHECK(so_player_save(p, &bytes, &size) == SOTTO_OK && so_player_load(w.p, bytes, size) == SOTTO_OK);
            so_free(bytes);
            CHECK(same_order(p) == MANY && all_once());
            sotto_queue *a = so_player_queue(p), *b = so_player_queue(w.p);
            CHECK(a->count == MANY && b->count == MANY && a->current == b->current && !memcmp(a->tracks, b->tracks, sizeof tracks));
            so_free(a); so_free(b);
        }
        for (u32 i = 0; i < 20 * round; i++) { so_player_next(p); same_order(p); }
        for (u32 i = 0; i < 2000 && !__atomic_load_n(&theirs.queues, __ATOMIC_RELAXED); i++) { rest_ms(1); same_order(p); }
        u32 told = __atomic_load_n(&theirs.queues, __ATOMIC_RELAXED);
        CHECK(same_order(p) == MANY && all_once() && told == 1, "%u shown, %u events", ordered, told);
        so_player_free(p);
    }
    no_world();
}

// ---- so_player_settle: after it returns, ids may be reused for other tracks ----

typedef struct settling { so_player *p; u32 round, played, events; bool quit; } settling;
// A player outside the library that plays in real time, on a thread of its own, and reports to the player.
typedef struct outside { u32 track; bool on, waits, ended; double at, since; struct outside *next; } outside;
static struct { so_mutex lock; outside *open; bool quit; u32 plays; } others;
static double outside_at(const outside *e) { return SO_MIN(e->at + (e->on ? SO_MAX(0, so_now() - e->since - 20) : 0), (double)ms_of(e->track)); }
static void outside_state(void *user, so_elsewhere_state *out)
{
    outside *e = user;
    so_lock(&others.lock);
    double at = outside_at(e);
    *out = (so_elsewhere_state){ .position = at, .length = ms_of(e->track), .ended = at >= ms_of(e->track), .waiting = e->on && so_now() < e->since + 20 };
    so_unlock(&others.lock);
}
static void outside_play(void *user, bool on)
{
    outside *e = user;
    so_lock(&others.lock);
    e->at = outside_at(e);
    e->on = on;
    e->since = so_now();
    others.plays += on;
    so_unlock(&others.lock);
}
static void outside_seek(void *user, u32 ms) { outside *e = user; so_lock(&others.lock); e->at = ms; e->since = so_now(); so_unlock(&others.lock); }
static void outside_volume(void *user, float volume) { (void)user; (void)volume; }
static void outside_close(void *user)
{
    so_lock(&others.lock);
    outside **at = &others.open;
    while (*at != user) at = &(*at)->next;
    *at = (*at)->next;
    so_unlock(&others.lock);
    __atomic_sub_fetch(&theirs.tapes, 1, __ATOMIC_ACQ_REL);
    free(user);
}
static i32 outside_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out)
{
    if (track % 2) return app_open(user, track, stop, out);
    outside *e = calloc(1, sizeof *e);
    e->track = track;
    so_lock(&others.lock);
    e->next = others.open;
    others.open = e;
    so_unlock(&others.lock);
    __atomic_add_fetch(&theirs.tapes, 1, __ATOMIC_RELAXED);
    out->elsewhere = (so_elsewhere){ outside_play, outside_seek, outside_volume, outside_state, outside_close, e };
    return SOTTO_OK;
}
static void outside_runs(void *arg)
{
    (void)arg;
    for (bool quit = false; !quit; rest_ms(2)) {
        bool news = false;
        so_lock(&others.lock);
        quit = others.quit;
        for (outside *e = others.open; e; e = e->next) {
            bool waits_ = e->on && so_now() < e->since + 20, ended = outside_at(e) >= ms_of(e->track);
            news |= waits_ != e->waits || ended != e->ended;
            e->waits = waits_;
            e->ended = ended;
        }
        so_unlock(&others.lock);
        if (news) so_player_news(cards.p);
    }
}
static bool card_there(void) { so_lock(&cards.lock); bool open = cards.open; so_unlock(&cards.lock); return open; }
static void outside_presses(void *arg)
{
    u32 r = (u32)(uintptr_t)arg;
    for (u32 i = 0; i < 150; i++) {
        r = r * 1664525 + 1013904223;
        u32 a = r >> 16;
        switch (a % 8) {
        case 0: so_player_play(cards.p, (const sotto_id[]){ 1 + a % 9, 2 + a % 7, 3 + a % 5, 8 }, 4, a % 4, a & 64, SOTTO_NOTHING, 0); break;
        case 1: so_player_next(cards.p); break;
        case 2: so_player_previous(cards.p); break;
        case 3: so_player_seek(cards.p, a % 1500); break;
        case 4: so_player_set_playing(cards.p, a & 64); break;
        case 5: so_player_set_volume(cards.p, (float)(a % 10) / 10); break;
        case 6: see(); break;
        default: rest_ms(a % 40); break;
        }
    }
}
static void test_outside(void)
{
    with_cards();
    memset(&others, 0, sizeof others);
    so_mutex_init(&others.lock);
    so_player_env env = { &theirs, outside_open, env_length, env_album, app_event, app_played, app_save, env_groups, app_now };
    so_player_free(cards.p);
    MUST(so_player_new(&env, false, false, &cards.p) == SOTTO_OK);
    so_thread runs, press[3];
    MUST(so_thread_start(&runs, outside_runs, NULL, "outside", SO_PRIORITY_NORMAL));
    so_player_play(cards.p, (const sotto_id[]){ 15, 8, 7, 30 }, 4, 0, false, SOTTO_NOTHING, 0); // ours, theirs, ours, theirs
    SOON(see().track == 8 && see().position > 100 && !see().waiting);
    SOON(!card_there()); // the other player may need the output for itself
    SOON(see().track == 7 && see().position > 50 && card_there());
    SOON(see().track == 30 && !see().playing);
    SOON(!__atomic_load_n(&theirs.tapes, __ATOMIC_ACQUIRE) && __atomic_load_n(&theirs.played, __ATOMIC_RELAXED) == 4);
    for (u32 i = 0; i < 3; i++) MUST(so_thread_start(&press[i], outside_presses, (void *)(uintptr_t)(i * 77 + 5), "presses", SO_PRIORITY_NORMAL));
    for (u32 i = 0; i < 3; i++) so_thread_join(&press[i]);
    for (u32 track = 8; track > 6; track--) { // afterwards everything still works
        so_player_play(cards.p, &track, 1, 0, false, SOTTO_NOTHING, 0);
        SOON(see().playing && see().position > 100);
    }
    so_player_play(cards.p, NULL, 0, 0, false, SOTTO_NOTHING, 0);
    SOON(!__atomic_load_n(&theirs.tapes, __ATOMIC_ACQUIRE));
    so_lock(&others.lock);
    others.quit = true;
    so_unlock(&others.lock);
    so_thread_join(&runs);
    so_player_free(cards.p);
    so_mutex_free(&others.lock);
}

static void slow_event(void *user, u32 type, sotto_id id, i32 problem)
{
    settling *s = user;
    (void)type; (void)id; (void)problem;
    if (__atomic_add_fetch(&s->events, 1, __ATOMIC_RELAXED) % 7 == 0) so_player_settle(s->p);
    rest_ms(1);
}
static void slow_played(void *user, sotto_id track, u32 heard, u32 kind, sotto_id from)
{
    settling *s = user;
    (void)track; (void)heard; (void)kind;
    rest_ms(3);
    u32 round = __atomic_load_n(&s->round, __ATOMIC_RELAXED); // relaxed on purpose: only the player's own lock may order the two threads
    CHECK(from == round, "a play of round %u in round %u", from, round);
    __atomic_add_fetch(&s->played, 1, __ATOMIC_RELAXED);
}
static void busy(void *arg)
{
    settling *s = arg;
    while (!__atomic_load_n(&s->quit, __ATOMIC_RELAXED)) { so_player_settle(s->p); so_player_set_volume(s->p, 0.5f); rest_ms(1); }
}

// The app handles its events slowly, and meanwhile the user presses next, previous, next. The last track it is told
// about must be the one that plays.
static _Atomic int slow, inside;
static _Atomic u32 last_told;
static so_player *late_player;
static void late_event(void *user, u32 type, sotto_id id, i32 problem) {
    (void)user;
    (void)problem;
    if (type != SOTTO_EVENT_TRACK) return;
    inside = 1;
    while (slow) rest_ms(1);
    last_told = id;
}
static void late_save(void *user) { (void)user; }
static void late_played(void *user, sotto_id t, u32 heard, u32 kind, sotto_id from) { (void)user; (void)t; (void)heard; (void)kind; (void)from; }
static u32 late_length(void *user, sotto_id t) { (void)user; (void)t; return 200000; }
static sotto_id late_album(void *user, sotto_id t) { (void)user; (void)t; return 0; }
// 1: not yet
static i32 late_open(void *user, sotto_id t, const volatile bool *stop, so_sound_in *out) { (void)user; (void)t; (void)stop; (void)out; return 1; }
static void late_play(void *user) { (void)user; so_player_play(late_player, (sotto_id[]){ 1, 2, 3 }, 3, 0, false, SOTTO_NOTHING, 0); }
static void test_late_app(void)
{
    so_player_env env = { .event = late_event, .open = late_open, .length = late_length, .album = late_album, .save = late_save, .played = late_played };
    for (u32 presses = 0; presses < 5; presses++) {
        slow = 1;
        inside = 0;
        so_thread t;
        if (so_player_new(&env, true, true, &late_player)) { CHECK(false); return; }
        CHECK(so_thread_start(&t, late_play, NULL, "late", 0));
        while (!inside) rest_ms(1);
        for (u32 i = 0; i < presses; i++) if (i & 1) so_player_previous(late_player); else so_player_next(late_player);
        slow = 0;
        so_thread_join(&t);
        so_player_settle(late_player);
        sotto_player is;
        so_player_get(late_player, &is);
        CHECK(is.track == 1 + (presses & 1) && last_told == is.track, "after %u presses track %u plays, and the app was told of %u last", presses, is.track,
            (u32)last_told);
        so_player_free(late_player);
    }
}
static void test_settle(u32 rounds)
{
    make_wavs();
    static settling s;
    so_player_env env = { &s, app_open, env_length, env_album, slow_event, slow_played, app_save, NULL, NULL };
    MUST(so_player_new(&env, false, true, &s.p) == SOTTO_OK);
    so_thread t[2];
    for (int i = 0; i < 2; i++) MUST(so_thread_start(&t[i], busy, &s, "busy", SO_PRIORITY_NORMAL));
    const sotto_id tracks[] = { 15, 30 }; // 0.1 s each
    for (u32 i = 0; i < rounds; i++) {
        so_player_play(s.p, tracks, 2, 0, false, SOTTO_ALBUM, s.round);
        rest_ms(100 + i * 37 % 200);
        if (i & 1) so_player_forget(s.p, tracks, 2);
        else so_player_play(s.p, NULL, 0, 0, false, 0, 0);
        so_player_settle(s.p);
        __atomic_store_n(&s.round, s.round + 1, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&s.quit, true, __ATOMIC_RELAXED);
    for (int i = 0; i < 2; i++) so_thread_join(&t[i]);
    so_player_free(s.p);
    CHECK(s.played > rounds / 4, "only %u plays", s.played);
    printf("player: %u changes of source, %u plays told, none too late\n", rounds, s.played);
}

// ---- Everything at once from 8 threads, with sources that are slow, fail, hang until they are stopped, or return
// garbage ----

static bool stress_over;
static u32 stress_calls, stress_opens;
static i32 bad_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out)
{
    u32 n = __atomic_add_fetch(&stress_opens, 1, __ATOMIC_RELAXED);
    if (__atomic_load_n(&stress_over, __ATOMIC_RELAXED)) return app_open(user, track, stop, out);
    switch (n * 2654435761u >> 28) {
    case 0: for (int i = 0; i < 1000 && !__atomic_load_n(stop, __ATOMIC_ACQUIRE); i++) rest_ms(1); return SOTTO_NO_CONNECTION; // hangs
    case 1: rest_ms(100); return SOTTO_NOT_FOUND;
    case 2: return SOTTO_BAD_FILE;
    case 3: rest_ms(50); break;
    case 4: return open_tape(track, CUT, &theirs.tapes, &out->source);
    }
    return app_open(user, track, stop, out);
}
static void stress(void *arg)
{
    u32 r = (u32)(size_t)arg * 7919 + 1;
    so_player *p = cards.p;
    while (!__atomic_load_n(&stress_over, __ATOMIC_RELAXED)) {
        r = r * 1664525 + 1013904223;
        u32 a = r >> 8 & 0xffff, entry = 1 + a % 200;
        sotto_id t[8];
        for (u32 i = 0; i < 8; i++) t[i] = 1 + (a + i * 3) % TRACKS;
        switch (r >> 27) {
        case 0: case 1: {
            sotto_id many[5000];
            for (u32 i = 0; i < SO_LEN(many); i++) many[i] = t[i % 8];
            so_player_play(p, many, a % 5 ? 1 + a % 8 : SO_LEN(many), a % 8, a & 16, SOTTO_ALBUM, 1);
            break;
        }
        case 2: so_player_undo(p, so_player_add(p, t, 1 + a % 8, a & 1)); break;
        case 3: so_player_add(p, t, 8, a & 1); break;
        case 4: so_player_set_playing(p, a & 3); break;
        case 5: case 6: so_player_next(p); break;
        case 7: so_player_previous(p); break;
        case 8: so_player_seek(p, a % 1500); break;
        case 9: so_player_set_repeat(p, a % 3); break;
        case 10: so_player_set_shuffle(p, a & 1); break;
        case 11: so_free(so_player_queue(p)); break;
        case 12: so_player_go(p, entry); break;
        case 13: so_player_remove(p, entry); break;
        case 14: so_player_move(p, entry, entry / 2); break;
        case 15: so_player_undo(p, so_player_clear(p)); break;
        case 16: so_player_set_volume(p, a / 65535.0f); break;
        case 17: so_player_set_muted(p, a & 1); break;
        case 18: { float db[SOTTO_EQ_BANDS]; so_player_equaliser(p, db); db[a % SOTTO_EQ_BANDS] = a % 24 - 12.0f; so_player_set_equaliser(p, db); break; }
        case 19: so_player_set_sound(p, &(sotto_sound){ .same_volume = a & 1, .crossfade = a & 2 ? a % 500 : 0, .direct = a >> 3 & 1 }); break;
        case 20: { sotto_path path; so_player_path(p, &path); break; }
        case 21: so_player_rest(p); break;
        case 22: so_player_use_output(p, a & 1 ? "dac" : ""); break;
        case 23: { sotto_output o; for (u32 i = 0; i < so_player_output_count(p); i++) so_player_output(p, i, &o); break; }
        case 24: { u8 *b; size_t n; if (so_player_save(p, &b, &n) == SOTTO_OK) { if (a & 1) so_player_load(p, b, n); so_free(b); } break; }
        case 25: so_player_forget(p, t, 1); break;
        case 26: so_player_settle(p); break;
        case 27: plug(a & 1); break;
        case 28: card_says((ae_device_event)(1 + a % 4)); break;
        case 29: refuse(false, a & 1); so_player_set_dsd(p, a & 2 ? "dac" : "", a >> 2 & 1); so_player_dsd(p, "dac"); break;
        default: { sotto_player s; so_player_get(p, &s); CHECK(s.position >= 0 && s.position <= 1501, "%f", s.position); break; }
        }
        __atomic_add_fetch(&stress_calls, 1, __ATOMIC_RELAXED);
        rest_ms(a % (r >> 30 ? 200 : 4)); // mostly in quick succession, sometimes with long pauses
    }
}
static void test_stress(u32 seconds)
{
    so_player_free(with_cards());
    so_player_env env = { &theirs, bad_open, env_length, env_album, app_event, app_played, app_save, env_groups, NULL };
    MUST(so_player_new(&env, false, false, &cards.p) == SOTTO_OK);
    rest_ms(50);
    so_thread t[8];
    for (size_t i = 0; i < 8; i++) MUST(so_thread_start(&t[i], stress, (void *)i, "stress", SO_PRIORITY_NORMAL));
    for (u32 i = 0; i < seconds * 10; i++) {
        rest_ms(100);
#ifdef SO_TEST
        if (i % 3 == 0) so_fail_alloc(1 + (int)rnd(40));
#endif
    }
#ifdef SO_TEST
    so_fail_alloc(0);
#endif
    __atomic_store_n(&stress_over, true, __ATOMIC_RELAXED);
    for (int i = 0; i < 8; i++) so_thread_join(&t[i]);
    // After all that, it still plays.
    u32 opens = __atomic_load_n(&stress_opens, __ATOMIC_RELAXED);
    refuse(false, false);
    so_player_set_repeat(cards.p, SOTTO_REPEAT_OFF);
    so_player_set_playing(cards.p, false);
    rest_ms(300);
    sotto_id all[TRACKS];
    for (u32 i = 0; i < TRACKS; i++) all[i] = i + 1;
    so_player_play(cards.p, all, TRACKS, 0, false, SOTTO_ALBUM, 1);
    SOON(see().playing && !see().waiting && see().position > 1);
    so_player_clear(cards.p); // three ways to stop: within 1 s nothing may be open any more
    for (u32 i = 0; i < 3; i++) {
        double from = so_now();
        if (i == 0) so_player_play(cards.p, NULL, 0, 0, false, 0, 0);
        if (i == 1) so_player_forget(cards.p, all, TRACKS);
        if (i == 2) so_player_next(cards.p); // the end of the queue
        SOON(!open_now(cards.p) && !see().playing);
        CHECK(so_now() - from < 1000, "%f ms", so_now() - from);
        so_player_play(cards.p, all, 1, 0, false, SOTTO_ALBUM, 1);
        SOON(see().playing && !see().waiting && see().position > 1);
    }
    so_player_free(cards.p);
    CHECK(!theirs.tapes);
    printf("player: %u calls from 8 threads in %u s, %u tracks opened, %u events\n", stress_calls, seconds, opens, theirs.events);
}

// ================================================================================ random steps

static void test_random(u32 inputs)
{
    for (u32 i = 0; i < inputs; i++) {
        u8 in[200];
        u32 n = 20 + rnd(180);
        for (u32 k = 0; k < n; k++) in[k] = (u8)rnd(256);
        in[0] &= 0x7f;
        for (u32 k = 3; i % 2 && k + 2 < n; k += 3) { // many tracks that are played elsewhere
            u32 what = rnd(8);
            if (!what) { in[k] = 215; in[k + 1] |= 8; } else if (what < 3) in[k] = 239;
        }
        LLVMFuzzerTestOneInput(in, n);
    }
    char path[1024], name[2048];
    snprintf(path, sizeof path, "%.*s/crashes/player", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__);
    DIR *d = opendir(path);
    CHECK(d, "%s", path);
    for (struct dirent *e; d && (e = readdir(d));) {
        static u8 in[4096];
        if (e->d_name[0] == '.') continue;
        snprintf(name, sizeof name, "%s/%s", path, e->d_name);
        FILE *f = fopen(name, "rb");
        CHECK(f);
        if (f) { LLVMFuzzerTestOneInput(in, fread(in, 1, sizeof in, f)); fclose(f); test_checks++; }
    }
    if (d) closedir(d);
    printf("player: %lu random steps, %lu opens, %llu exact frames, %lu joins without a gap\n", player_steps, player_opens, player_exact, player_joins);
}

int main(int argc, char **argv) // arguments: seconds of stress, and the name of a single test
{
    u32 seconds = argc > 1 ? (u32)atoi(argv[1]) : 10;
    const char *only = argc > 2 ? argv[2] : "";
    #define RUN(name, call) if (!*only || !strcmp(only, name)) call
    RUN("joins", test_joins());
    RUN("presses", test_presses());
    RUN("failures", test_failing());
    RUN("connection", test_connection());
    RUN("later", test_not_yet());
    RUN("played", test_played());
    RUN("volume", test_volume());
    RUN("crossfade", test_crossfade());
    RUN("delay", test_render_at());
    RUN("elsewhere", test_elsewhere());
    RUN("path", test_path());
    RUN("random", test_random(seconds * 5));
    no_world();
    RUN("output types", test_output_types());
    RUN("outputs", test_outputs());
    RUN("outside", test_outside());
    RUN("dsd", test_dsd());
    RUN("wake", test_wake_ups());
    RUN("closing", test_closing());
    RUN("shuffle", test_shuffle());
    RUN("late", test_late_app());
    RUN("settle", test_settle(seconds * 3));
    RUN("stress", test_stress(seconds));
    return test_end("player");
}
