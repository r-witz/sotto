// Tests the player in manual mode, which is exact and repeatable, and with its own thread and devices.
// usage: test_player CORPUS_DIR TMP_DIR
#include "../src/audio.h"
#include "audio_dsd.h"
#include <pthread.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

static int failures, checks;
static const char *corpus, *tmpdir;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ae_source *open_file(const char *name) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", corpus, name);
    ae_source *s = NULL;
    ae_result r = ae_source_open_path(path, &s);
    if (r != AE_OK) { printf("cannot open %s: %s\n", path, ae_result_text(r)); exit(2); }
    return s;
}
typedef struct { uint8_t *p; size_t frames; uint32_t channels, rate; } pcm;
static pcm read_all(const char *name, ae_format f) {
    ae_source *s = open_file(name);
    ae_info i;
    ae_source_info(s, &i);
    size_t size = ae_format_size(f) * i.channels, cap = 65536, got;
    pcm o = {malloc(cap * size), 0, i.channels, i.rate};
    while (ae_source_read(s, o.p + o.frames * size, 4096, f, &got) == AE_OK) {
        o.frames += got;
        if (o.frames + 4096 > cap) o.p = realloc(o.p, (cap *= 2) * size);
    }
    ae_source_close(s);
    return o;
}
static ae_player *player(ae_format f, uint32_t rate, uint32_t channels, int manual) {
    ae_player *p = NULL;
    ae_result r = ae_player_create(&(ae_player_config){.format = f, .rate = rate, .channels = channels, .manual = manual, .buffer_seconds = manual ? 0.3 : 0},
        &p);
    CHECK(r == AE_OK, "create: %s", ae_result_text(r));
    return p;
}
// Renders until the end of the queue, in blocks of changing size.
static pcm render_all(ae_player *p, ae_format f) {
    pcm o = {0};
    unsigned seed = 5;
    size_t cap = 0, size = 0;
    for (int idle = 0; idle < 4;) {
        while (ae_player_pump(p)) {}
        if (ae_player_format_changed(p, NULL, NULL)) {
            ae_result r = ae_player_accept_format(p, &o.rate, &o.channels);
            CHECK(r == AE_OK, "accept: %s", ae_result_text(r));
            continue;
        }
        ae_output out;
        ae_player_get_output(p, &out);
        o.rate = out.rate; o.channels = out.channels;
        size = ae_format_size(f) * o.channels;
        size_t n = 1 + (size_t)rand_r(&seed) % 3000;
        if (o.frames + n > cap) o.p = realloc(o.p, (cap = (o.frames + n) * 2) * size);
        size_t got = ae_player_render(p, o.p + o.frames * size, n);
        o.frames += got;
        idle = got ? 0 : idle + 1;
    }
    return o;
}
static double wall(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

static void gapless_exact(const char *a, const char *b, const char *all) {
    pcm want = read_all(all, AE_S16);
    ae_player *p = player(AE_S16, 0, 0, 1);
    ae_player_play(p);
    ae_player_set_current(p, open_file(a), &(ae_track){.id = 1});
    ae_player_set_next(p, open_file(b), &(ae_track){.id = 2});
    pcm got = render_all(p, AE_S16);
    CHECK(got.frames == want.frames && !memcmp(got.p, want.p, want.frames * 4), "%s + %s is not %s (%zu frames, wanted %zu)", a, b, all, got.frames,
        want.frames);
    ae_event e;
    int order[8], n = 0;
    while (n < 8 && ae_player_poll_event(p, &e)) order[n++] = (int)e.type * 10 + (int)e.track;
    CHECK(n == 3 && order[0] == 11 && order[1] == 12 && order[2] == 22, "events: %d, first %d", n, n ? order[0] : 0);
    ae_player_destroy(p);
    free(want.p); free(got.p);
}

static void untouched_formats(void) {
    static const struct { const char *file; ae_format f;
        } t[] = {{"c_44100_16_2.wav", 0}, {"b.wav", AE_S16}, {"b.wav", AE_S24}, {"b.wav", AE_S32}, {"b.wav", AE_F32},
        {"s_noise_24.flac", AE_S24}, {"s_noise_24.flac", AE_S32}, {"s_noise_24.flac", AE_F32}, {"s_noise_32.flac", AE_S32}, {"s_noise_32.flac",
            AE_F64}, {"w_f32.wav", AE_F32}, {"w_f64.wav", AE_F64}};
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        if (!t[i].f) continue;
        pcm want = read_all(t[i].file, t[i].f);
        ae_player *p = player(t[i].f, 0, 0, 1);
        ae_player_play(p);
        ae_player_set_current(p, open_file(t[i].file), NULL);
        for (int k = 0; k < 3; k++) { while (ae_player_pump(p)) {} ae_player_accept_format(p, NULL, NULL); }
        ae_output o;
        ae_player_get_output(p, &o);
        CHECK(o.untouched && o.why == AE_WHY_NO_DEVICE, "%s to format %d: why is %x", t[i].file, t[i].f, o.why);
        pcm got = render_all(p, t[i].f);
        CHECK(got.frames == want.frames && !memcmp(got.p, want.p, want.frames * want.channels * ae_format_size(t[i].f)), "%s to format %d is not exact",
            t[i].file, t[i].f);
        ae_player_destroy(p);
        free(want.p); free(got.p);
    }
}

static void reasons(void) {
    ae_player *p = player(AE_S16, 48000, 2, 1);
    ae_output o;
    ae_player_get_output(p, &o);
    CHECK(!o.bit_perfect && (o.why & AE_WHY_NOTHING_PLAYING), "nothing playing: %x", o.why);
    ae_player_play(p);
    ae_player_set_current(p, open_file("c_11025_24_2.flac"), NULL);
    ae_player_pump(p);
    ae_player_get_output(p, &o);
    CHECK((o.why & (AE_WHY_RESAMPLED | AE_WHY_NARROW_FORMAT)) == (AE_WHY_RESAMPLED | AE_WHY_NARROW_FORMAT) && !o.untouched, "resampled: %x", o.why);
    ae_player_set_current(p, open_file("s_noise_16.wav"), &(ae_track){.gain_db = -3});
    ae_player_pump(p);
    ae_player_get_output(p, &o);
    CHECK((o.why & ~AE_WHY_NO_DEVICE) == AE_WHY_TRACK_GAIN, "gain: %x", o.why);
    ae_player_set_current(p, open_file("s_noise_16.wav"), NULL);
    ae_player_pump(p);
    ae_player_set_volume(p, 0.5);
    ae_player_get_output(p, &o);
    CHECK((o.why & ~AE_WHY_NO_DEVICE) == AE_WHY_VOLUME, "volume: %x", o.why);
    ae_player_set_volume(p, 1);
    ae_player_set_equaliser(p, (double[AE_EQ_BANDS]){3});
    ae_player_get_output(p, &o);
    CHECK((o.why & ~AE_WHY_NO_DEVICE) == AE_WHY_EQUALISER, "equaliser: %x", o.why);
    ae_player_set_equaliser(p, NULL);
    ae_player_get_output(p, &o);
    CHECK(o.untouched, "all off: %x", o.why);
    ae_player_destroy(p);
}

static void resampled_gapless(void) {
    pcm out[2];
    for (int k = 0; k < 2; k++) {
        ae_player *p = player(AE_F64, 48000, 2, 1);
        ae_player_play(p);
        ae_player_set_current(p, open_file(k ? "g_a.flac" : "g_all.flac"), &(ae_track){.id = 1});
        if (k) ae_player_set_next(p, open_file("g_b.flac"), &(ae_track){.id = 2});
        out[k] = render_all(p, AE_F64);
        ae_player_destroy(p);
    }
    double worst = 0;
    for (size_t i = 0; i < out[0].frames * 2 && out[0].frames == out[1].frames; i++)
        worst = fmax(worst, fabs(((double *)out[0].p)[i] - ((double *)out[1].p)[i]));
    CHECK(out[0].frames == 144000 && out[1].frames == 144000, "resampled lengths %zu and %zu", out[0].frames, out[1].frames);
    CHECK(worst == 0, "resampled join differs by %g", worst);
    free(out[0].p); free(out[1].p);
}

static void volume_and_dither(void) {
    pcm want = read_all("b.wav", AE_F64);
    ae_player *p = player(AE_S16, 0, 0, 1);
    ae_player_set_volume(p, 0.25);
    ae_player_play(p);
    ae_player_set_current(p, open_file("b.wav"), NULL);
    pcm got = render_all(p, AE_S16);
    double sum = 0, sq = 0;
    size_t n = want.frames * 2;
    CHECK(got.frames == want.frames, "length");
    for (size_t i = 0; i < n; i++) { double e = ((int16_t *)got.p)[i] - ((double *)want.p)[i] * 0.25 * 32768; sum += e; sq += e * e; }
    // TPDF dither: no bias, and noise with a variance of 1/4 LSB squared for any music.
    CHECK(fabs(sum / (double)n) < 0.01, "dither bias %g", sum / (double)n);
    CHECK(fabs(sq / (double)n - 0.25) < 0.01, "dither power %g, wanted 0.25", sq / (double)n);
    ae_player_destroy(p);
    free(want.p); free(got.p);
}

static void pause_seek_state(void) {
    ae_player *p = player(AE_F64, 0, 0, 1);
    pcm want = read_all("b.wav", AE_F64);
    double buf[2 * 2000];
    ae_player_set_current(p, open_file("b.wav"), &(ae_track){.id = 9});
    for (int k = 0; k < 3; k++) { while (ae_player_pump(p)) {} ae_player_accept_format(p, NULL, NULL); }
    CHECK(ae_player_render(p, buf, 100) == 0, "rendered while paused");
    ae_player_play(p);
    CHECK(ae_player_render(p, buf, 2000) == 2000 && !memcmp(buf, want.p, sizeof buf), "first block");
    ae_player_pause(p);
    size_t a = ae_player_render(p, buf, 2000);
    CHECK(a > 0 && a < 2000 && fabs(buf[2 * a - 2]) < 0.01, "pause: %zu frames", a);
    ae_player_state st;
    ae_player_get_state(p, &st);
    CHECK(st.position == 2000 + a && st.track == 9 && !st.playing, "position %llu", (unsigned long long)st.position);
    ae_player_play(p);
    ae_player_render(p, buf, 2000);
    CHECK(!memcmp(buf + 2 * 1000, (double *)want.p + 2 * (3000 + a), 1000 * 16), "after the fade, not exact");
    ae_player_seek(p, 50000);
    ae_player_get_state(p, &st);
    CHECK(st.position == 50000, "position right after a seek: %llu", (unsigned long long)st.position);
    while (ae_player_pump(p)) {}
    ae_player_render(p, buf, 2000);
    CHECK(!memcmp(buf + 2 * 1000, (double *)want.p + 2 * 51000, 1000 * 16), "after a seek, not exact");
    ae_player_get_state(p, &st);
    CHECK(st.position == 52000, "position after a seek: %llu", (unsigned long long)st.position);
    // Seek while paused, then play: only the new position may be heard.
    ae_player_pause(p);
    ae_player_render(p, buf, 2000);
    ae_player_seek(p, 1000);
    while (ae_player_pump(p)) {}
    ae_player_play(p);
    ae_player_render(p, buf, 2000);
    CHECK(!memcmp(buf + 2 * 1000, (double *)want.p + 2 * 2000, 1000 * 16), "seek while paused, not exact");
    ae_player_seek(p, 88200);
    while (ae_player_pump(p)) {}
    CHECK(ae_player_render(p, buf, 100) == 0, "music after the end");
    ae_player_get_state(p, &st);
    CHECK(st.ended, "not ended");
    // A track that arrives late starts by itself.
    ae_player_set_next(p, open_file("b.wav"), &(ae_track){.id = 10});
    while (ae_player_pump(p)) {}
    CHECK(ae_player_render(p, buf, 100) == 100, "late next track");
    ae_player_get_state(p, &st);
    CHECK(st.track == 10 && !st.ended, "late next track: state");
    ae_player_destroy(p);
    free(want.p);
}

// Decoding runs ahead of what is heard. Requests made near the end of a track must still apply to that track.
static void near_the_join(void) {
    pcm all = read_all("g_all.wav", AE_F64), other = read_all("b.wav", AE_F64);
    static double buf[2 * 80000];
    for (int fade = 0; fade < 2; fade++) for (int what = 0; what < 4; what++) {
        ae_player *p = player(AE_F64, 44100, 2, 1);
        ae_player_play(p);
        ae_player_set_crossfade(p, fade ? 0.05 : 0);
        ae_player_set_current(p, open_file("g_a.wav"), &(ae_track){.id = 1});
        ae_player_set_next(p, open_file("g_b.wav"), &(ae_track){.id = 2});
        size_t at = 0;
        while (at < 60000) { while (ae_player_pump(p)) {} at += ae_player_render(p, buf, 1000); }
        while (ae_player_pump(p)) {} // now 13230 frames ahead: the join at 66151 is in the ring
        ae_player_state st;
        ae_player_get_state(p, &st);
        CHECK(st.track == 1 && st.position == 60000, "before: track %d at %d", (int)st.track, (int)st.position);
        if (what == 0) { // seek
            uint64_t to = fade ? 62000 : 65000; // before the fade starts
            ae_player_seek(p, to);
            while (ae_player_pump(p)) {}
            ae_player_get_state(p, &st);
            CHECK(st.track == 1 && st.position == to, "seek near the join: track %d at %d", (int)st.track, (int)st.position);
            ae_player_render(p, buf, 5000);
            CHECK(!memcmp(buf + 2 * 1000, (double *)all.p + 2 * (to + 1000), (fade ? 900 : 4000) * 16), "seek near the join: wrong samples, fade %d", fade);
        } else if (what == 1) { // another next track
            ae_player_set_next(p, open_file("b.wav"), &(ae_track){.id = 3});
            while (ae_player_pump(p)) {}
            ae_player_render(p, buf, 10000);
            CHECK(!memcmp(buf, (double *)all.p + 2 * 60000, 3900 * 16), "changed next track: the end is wrong");
            size_t start = 66151 - 60000 - (fade ? 2205 : 0);
            CHECK(!memcmp(buf + 2 * (start + 2300), (double *)other.p + 2 * 2300, 1000 * 16), "changed next track: wrong samples, fade %d", fade);
            ae_player_get_state(p, &st);
            CHECK(st.track == 3, "changed next track: track %d", (int)st.track);
        } else if (what == 2) { // the next track is removed
            ae_player_set_next(p, NULL, NULL);
            size_t left = 0, n;
            do { while (ae_player_pump(p)) {} n = ae_player_render(p, buf + 2 * left, 1000); left += n; } while (n);
            CHECK(left == 6151 && !memcmp(buf, (double *)all.p + 2 * 60000, 6151 * 16), "removed next track: %zu frames, fade %d", left, fade);
            ae_player_get_state(p, &st);
            CHECK(st.ended && st.track == 1, "removed next track: not ended");
            ae_player_seek(p, 100); // back from the end
            while (ae_player_pump(p)) {}
            CHECK(ae_player_render(p, buf, 1000) == 1000, "seek after the end");
            ae_player_get_state(p, &st);
            CHECK(!st.ended && st.position == 1100, "seek after the end: at %d", (int)st.position);
        } else { // the next track plays; then the one after it is set, also in the middle of a fade
            ae_player_render(p, buf, 5000 + (size_t)(fade ? 0 : 2000));
            ae_player_get_state(p, &st);
            CHECK(st.track == 2, "track %d", (int)st.track);
            ae_player_set_next(p, open_file("b.wav"), &(ae_track){.id = 3});
            pcm rest = render_all(p, AE_F64);
            size_t want = (all.frames - 66151) + other.frames - (fade ? 2205 + (5000 - (66151 - 2205 - 60000)) : 7000 - 6151);
            CHECK(rest.frames == want, "three tracks: %zu frames, wanted %zu, fade %d", rest.frames, want, fade);
            CHECK(rest.frames >= 1000 && !memcmp((double *)rest.p + 2 * (rest.frames - 1000), (double *)other.p + 2 * (other.frames - 1000), 16000),
                "three tracks: the end");
            free(rest.p);
        }
        ae_event e;
        while (ae_player_poll_event(p, &e)) CHECK(e.type != AE_EVENT_ERROR && !(what == 1 && e.track == 2), "event %d of track %d", (int)e.type, (int)e.track);
        ae_player_destroy(p);
    }
    free(all.p); free(other.p);
}

static void crossfade(void) {
    ae_player *p = player(AE_F64, 0, 0, 1);
    ae_player_play(p);
    ae_player_set_crossfade(p, 0.5);
    ae_player_set_current(p, open_file("b.wav"), &(ae_track){.id = 1});
    ae_player_set_next(p, open_file("g_all.wav"), &(ae_track){.id = 2});
    pcm got = render_all(p, AE_F64), a = read_all("b.wav", AE_F64), b = read_all("g_all.wav", AE_F64);
    size_t fade = 22050, start = a.frames - fade;
    CHECK(got.frames == a.frames + b.frames - fade, "crossfade length %zu", got.frames);
    double worst = 0;
    for (size_t i = 0; i < got.frames * 2 && got.frames == a.frames + b.frames - fade; i++) {
        size_t f = i / 2;
        double t = (double)(f - start) / (double)fade * M_PI / 2;
        double want = f < start ? ((double *)a.p)[i] : f >= a.frames ? ((double *)b.p)[i - start * 2]
            : ((double *)a.p)[i] * cos(t) + ((double *)b.p)[i - start * 2] * sin(t);
        worst = fmax(worst, fabs(want - ((double *)got.p)[i]));
    }
    CHECK(worst < 1e-12, "crossfade differs by %g", worst);
    ae_player_destroy(p);
    free(got.p); free(a.p); free(b.p);
}

// The current track was faded in and is fully decoded before the next one is set. Its end must not be heard twice.
static void late_after_a_fade(void) {
    pcm a = read_all("g_a.wav", AE_F64), b = read_all("g_b.wav", AE_F64), c = read_all("b.wav", AE_F64);
    ae_player *p = player(AE_F64, 44100, 2, 1);
    ae_player_play(p);
    ae_player_set_crossfade(p, 0.05);
    ae_player_set_current(p, open_file("g_a.wav"), &(ae_track){.id = 1});
    ae_player_set_next(p, open_file("g_b.wav"), &(ae_track){.id = 2});
    static double buf[2 * 500];
    size_t fade = 2205, two = a.frames + b.frames - fade, at = 0; // the buffer holds 13230
    while (at < two - 6000) { while (ae_player_pump(p)) {} at += ae_player_render(p, buf, 500); }
    while (ae_player_pump(p)) {}
    ae_player_set_next(p, open_file("b.wav"), &(ae_track){.id = 3});
    pcm rest = render_all(p, AE_F64);
    CHECK(rest.frames == two - at + c.frames - fade, "given late: %zu frames, wanted %zu", rest.frames, two - at + c.frames - fade);
    size_t alone = two - fade - at;
    CHECK(alone < 6000 && !memcmp(rest.p, (double *)b.p + 2 * (b.frames - fade - alone), alone * 16), "given late: the end");
    CHECK(!memcmp((double *)rest.p + 2 * (rest.frames - 1000), (double *)c.p + 2 * (c.frames - 1000), 16000), "given late: the next one");
    ae_player_destroy(p);
    free(a.p); free(b.p); free(c.p); free(rest.p);
}

static void render(ae_player *p, size_t frames) { // one frame at a time is slow, but tests every position
    static double x[2 * 64];
    for (size_t n; frames; frames -= n) { while (ae_player_pump(p)) {} n = ae_player_render(p, x, frames < 64 ? frames : 64); if (!n) break; }
}
static void given_in_the_middle_of_a_fade(void) { // part of the music that the fade needs is already decoded without it
    pcm a = read_all("b.wav", AE_F64), b = read_all("g_all.wav", AE_F64);
    const size_t fade = 4410, ahead = 13230;
    for (size_t left = 0; left <= 6000; left += 1000) {
        ae_player *p = player(AE_F64, 0, 0, 1);
        ae_player_play(p);
        ae_player_set_crossfade(p, 0.1);
        ae_player_set_current(p, open_file("b.wav"), &(ae_track){.id = 1});
        while (ae_player_pump(p)) {}
        ae_player_accept_format(p, NULL, NULL);
        size_t at = a.frames - ahead - left;
        render(p, at);
        while (ae_player_pump(p)) {}
        ae_player_set_next(p, open_file("g_all.wav"), &(ae_track){.id = 2});
        pcm rest = render_all(p, AE_F64);
        CHECK(
            rest.frames == a.frames - at + b.frames - fade, "%zu frames to decode: %zu heard, wanted %zu", left, rest.frames, a.frames - at + b.frames - fade);
        CHECK(!memcmp(rest.p, (double *)a.p + 2 * at, (ahead + left - fade) * 16), "%zu frames to decode: what is before the fade", left);
        ae_player_destroy(p);
        free(rest.p);
    }
    free(a.p); free(b.p);
    // A file that does not say how long it is.
    pcm c = read_all("m_notag.mp3", AE_F64), d = read_all("g_all.wav", AE_F64);
    ae_source *s = open_file("m_notag.mp3");
    ae_info i;
    ae_source_info(s, &i);
    CHECK(!i.frames_exact && c.rate == d.rate && c.channels == d.channels, "m_notag.mp3");
    ae_player *p = player(AE_F64, 0, 0, 1);
    ae_player_play(p);
    ae_player_set_crossfade(p, 0.1);
    ae_player_set_current(p, s, &(ae_track){.id = 1});
    ae_player_set_next(p, open_file("g_all.wav"), &(ae_track){.id = 2});
    pcm all = render_all(p, AE_F64);
    CHECK(all.frames == c.frames + d.frames - fade, "a fade from a file of unknown length: %zu, wanted %zu", all.frames, c.frames + d.frames - fade);
    ae_player_destroy(p);
    free(c.p); free(d.p); free(all.p);
}
static void place_after_a_join(void) { // the end of the previous track is still in the resampler when the new one starts
    pcm a = read_all("g_a.flac", AE_F64);
    ae_player *p = player(AE_F64, 48000, 2, 1);
    ae_player_play(p);
    ae_player_set_current(p, open_file("g_a.flac"), &(ae_track){.id = 1});
    ae_player_set_next(p, open_file("g_b.flac"), &(ae_track){.id = 2});
    double end = (double)a.frames * 48000 / 44100;
    render(p, (size_t)end + 9600);
    ae_player_state s;
    ae_player_get_state(p, &s);
    CHECK(s.track == 2 && fabs((double)s.position - ((size_t)end + 9600 - end) * 44100 / 48000) <= 1, "track %d at %d", (int)s.track, (int)s.position);
    ae_player_destroy(p);
    // A seek at the last moment, which is only handled when the next track is already heard.
    p = player(AE_F64, 0, 0, 1);
    ae_player_play(p);
    ae_player_set_current(p, open_file("g_a.wav"), &(ae_track){.id = 1});
    ae_player_set_next(p, open_file("g_b.wav"), &(ae_track){.id = 2});
    while (ae_player_pump(p)) {}
    ae_player_accept_format(p, NULL, NULL);
    render(p, a.frames - 10);
    while (ae_player_pump(p)) {}
    ae_player_seek(p, 5000);
    static double x[2 * 500];
    ae_player_render(p, x, 500);
    render(p, 100);
    ae_player_get_state(p, &s);
    CHECK(s.track == 2 && s.position == 590, "track %d at %d", (int)s.track, (int)s.position);
    ae_player_destroy(p);
    free(a.p);
}

// A tone cut into tracks. Other tracks are set as the next one and removed again at any time, but only the unbroken
// tone may be heard.
typedef struct { uint8_t *p; size_t n; ae_player *asked; } wave;
static int64_t wave_read(void *u, uint64_t at, void *to, size_t n) {
    wave *w = u;
    if (at >= w->n) return 0;
    n = n < w->n - at ? n : w->n - (size_t)at;
    memcpy(to, w->p + at, n);
    return (int64_t)n;
}
static bool told_end;
static void wave_close(void *u) {
    wave *w = u;
    static double out[2 * 4000];
    ae_event e;
    if (w->asked) { // the card keeps asking for music while a file is being closed
        ae_player_render(w->asked, out, 4000);
        while (ae_player_poll_event(w->asked, &e)) told_end |= e.type == AE_EVENT_ENDED;
    }
    free(w->p);
    free(w);
}
static ae_source *tone(uint32_t frames, uint32_t channels, double hz, double from, ae_player *asked) { // 44.1 kHz, 24 bits
    uint32_t bytes = frames * channels * 3, rate = 44100, sizes[] = {36 + bytes, rate, rate * channels * 3, bytes};
    wave *w = calloc(1, sizeof *w);
    *w = (wave){malloc(44 + bytes), 44 + bytes, asked};
    memcpy(w->p, "RIFF    WAVEfmt \x10\0\0\0\1\0", 22);
    memcpy(w->p + 4, &sizes[0], 4); memcpy(w->p + 24, &sizes[1], 8);
    w->p[22] = (uint8_t)channels; w->p[23] = 0; w->p[32] = (uint8_t)(channels * 3); w->p[33] = 0; w->p[34] = 24; w->p[35] = 0;
    memcpy(w->p + 36, "data", 4); memcpy(w->p + 40, &sizes[3], 4);
    for (uint32_t i = 0; i < frames * channels; i++) {
        int32_t v = (int32_t)lrint(0.5 * 8388607 * sin(2 * M_PI * hz * (from + i / channels) / rate));
        memcpy(w->p + 44 + i * 3, &v, 3);
    }
    ae_source *s = NULL;
    ae_result r = ae_source_open_io(&(ae_io){.user = w, .read = wave_read, .size = w->n, .close = wave_close}, &s);
    if (r != AE_OK) { printf("tone: %s\n", ae_result_text(r)); exit(2); }
    return s;
}
static void told(ae_player *p, unsigned *started, unsigned *ended, uint64_t *last) {
    ae_event e;
    while (ae_player_poll_event(p, &e)) {
        CHECK(e.type != AE_EVENT_ERROR, "an error in track %d", (int)e.track);
        *started += e.type == AE_EVENT_TRACK_STARTED;
        *ended += e.type == AE_EVENT_ENDED;
        if (e.type == AE_EVENT_TRACK_STARTED) *last = e.track;
    }
}
static void replaced_at_any_time(void) {
    static double out[2 * 500000];
    unsigned seed = 11;
    static const uint32_t rates[] = {44100, 48000, 96000, 32000};
    for (int round = 0; round < 60; round++) {
        uint32_t rate = rates[round % 4], tracks = 2 + (uint32_t)rand_r(&seed) % 5, id = 0, given = 0, starts[8], total = 0, late = 0;
        for (uint32_t i = 0; i < tracks; i++) { starts[i] = total; total += 9000 + (uint32_t)rand_r(&seed) % 25000; }
        starts[tracks] = total;
        ae_player *p = player(AE_F64, rate, 2, 1);
        ae_player_play(p);
        #define PART(i) tone(starts[(i) + 1] - starts[i], 2, 997, starts[i], NULL)
        uint32_t right = 0; // the id of the correct next track; 0: not set yet
        ae_player_set_current(p, PART(0), &(ae_track){.id = ++id});
        given = 1;
        uint64_t heard = id, want = (uint64_t)total * rate / 44100 + (total * (uint64_t)rate % 44100 != 0);
        size_t n = 0;
        unsigned started = 0, ended = 0;
        for (int still = 0; still < 6;) {
            if (rand_r(&seed) % 4) while (ae_player_pump(p)) {}
            ae_player_state st;
            ae_player_get_state(p, &st);
            told(p, &started, &ended, &heard);
            if (st.track == right && right) right = 0;
            if (given < tracks && !right && st.track == heard) {
                // sets wrong next tracks while there is time to replace them
                double left = (double)(st.frames - st.position) / 44100;
                if (left > 0.12 && rand_r(&seed) % 3) {
                    late++;
                    ae_player_set_next(p,
                        rand_r(&seed) % 4 ? tone(8000 + (uint32_t)rand_r(&seed) % 9000, 1 + (uint32_t)rand_r(&seed) % 2, 3000, 0, NULL) : NULL,
                        &(ae_track){ .id = 1000 + late });
                } else {
                    ae_player_set_next(p, PART(given), &(ae_track){ .id = ++id });
                    given++;
                    right = id;
                }
                if (rand_r(&seed) % 2) while (ae_player_pump(p)) {}
            }
            while (ae_player_pump(p)) {}
            size_t got = ae_player_render(p, out + 2 * n, 1 + (size_t)rand_r(&seed) % 900);
            n += got;
            still = got ? 0 : still + 1;
        }
        told(p, &started, &ended, &heard);
        // At another rate, a track that is set late begins on a whole frame: each can add or remove one frame.
        CHECK(rate == 44100 ? n == want : n + tracks >= want && n <= want + tracks, "round %d: %zu frames, wanted %d (%u tracks at %u Hz, %u wrong ones)",
            round, n, (int)want, tracks, rate, late);
        CHECK(started == tracks && ended == 1, "round %d: %u of %u tracks started, %u ends", round, started, tracks, ended);
        double worst = 0;
        size_t where = 0;
        for (size_t i = 200; i + 200 < n; i++) { // finds clicks: each sample of this tone follows from the two before it
            double e = fabs(out[2 * i] - 2 * cos(2 * M_PI * 997 / rate) * out[2 * i - 2] + out[2 * i - 4]);
            if (e > worst) worst = e, where = i;
        }
        CHECK(worst < 0.004, "round %d: a click of %g at %zu of %zu (%u Hz)", round, worst, where, n, rate);
        ae_player_destroy(p);
        #undef PART
    }
}

static void told_rightly(void) { // events and state: which track is heard, and when everything has ended
    static double out[2 * 50000];
    unsigned started = 0, ended = 0;
    uint64_t last = 0;
    ae_player_state st;
    // A seek while the output is reopened for the next track: the state still names the track that was heard.
    ae_player *p = player(AE_F64, 0, 0, 1);
    ae_player_play(p);
    ae_player_set_current(p, tone(20000, 2, 440, 0, NULL), &(ae_track){.id = 1});
    ae_player_set_next(p, tone(20000, 1, 440, 0, NULL), &(ae_track){.id = 2});
    while (ae_player_pump(p)) {}
    ae_player_accept_format(p, NULL, NULL);
    for (size_t n = 0; n < 20000;) { while (ae_player_pump(p)) {} n += ae_player_render(p, out, 1000); }
    CHECK(ae_player_format_changed(p, NULL, NULL), "no other format");
    ae_player_seek(p, 5000);
    while (ae_player_pump(p)) {}
    ae_player_accept_format(p, NULL, NULL);
    while (ae_player_pump(p)) {}
    ae_player_get_state(p, &st);
    CHECK(st.track == 1 && st.position == 5000, "sought into track %d, %d", (int)st.track, (int)st.position);
    ae_player_destroy(p);
    // Another gain before the first sample: the start is reported once.
    p = player(AE_F64, 44100, 2, 1);
    ae_player_play(p);
    ae_player_set_current(p, tone(20000, 2, 440, 0, NULL), &(ae_track){.id = 1});
    ae_player_set_next(p, tone(40000, 2, 440, 0, NULL), &(ae_track){.id = 2});
    while (ae_player_pump(p)) {}
    told(p, &started, &ended, &last);
    ae_player_set_gain(p, &(ae_track){.id = 1, .gain_db = -3});
    while (ae_player_pump(p)) {}
    told(p, &started, &ended, &last);
    CHECK(started == 1 && !ended, "told %u times", started);
    // Another gain for the next track after it was set and before it is heard: its start is still reported.
    for (size_t n = 0; n < 22000;) { while (ae_player_pump(p)) {} n += ae_player_render(p, out, 500); ae_player_set_latency(p, 0.2); }
    ae_player_set_gain(p, &(ae_track){.id = 2, .gain_db = -3});
    while (ae_player_pump(p)) {}
    ae_player_set_latency(p, 0);
    ae_player_render(p, out, 500);
    told(p, &started, &ended, &last);
    CHECK(started == 2 && last == 2 && !ended, "the next one: told %u times, %u ends", started, ended);
    ae_player_destroy(p);
    // The next track is replaced near the end, and the card keeps playing while its file is closed.
    p = player(AE_F64, 44100, 2, 1);
    ae_player_play(p);
    ae_player_set_current(p, tone(20000, 2, 440, 0, NULL), &(ae_track){.id = 1});
    ae_player_set_next(p, tone(20000, 2, 440, 0, p), &(ae_track){.id = 2});
    for (size_t n = 0; n < 18000;) { while (ae_player_pump(p)) {} n += ae_player_render(p, out, 500); }
    while (ae_player_pump(p)) {}
    told_end = false;
    ae_player_set_next(p, tone(20000, 2, 440, 0, NULL), &(ae_track){.id = 3});
    while (ae_player_pump(p)) {}
    CHECK(!told_end, "told that all is over while a track follows");
    ae_player_destroy(p);
    // A change of gain in the middle of a crossfade waits for the end of the fade.
    double level[2][2];
    for (int changed = 0; changed < 2; changed++) {
        p = player(AE_F64, 44100, 2, 1);
        ae_player_play(p);
        ae_player_set_crossfade(p, 0.5);
        ae_player_set_current(p, tone(88200, 2, 1000, 0, NULL), &(ae_track){.id = 1});
        ae_player_set_next(p, tone(88200, 2, 3000, 0, NULL), &(ae_track){.id = 2});
        for (size_t n = 0; n < 88200 - 15000;) { while (ae_player_pump(p)) {} n += ae_player_render(p, out, 500); }
        if (changed) ae_player_set_gain(p, &(ae_track){.id = 2, .gain_db = -6});
        for (int later = 0; later < 2; later++) {
            for (int i = 0; i < (later ? 60 : 4); i++) { while (ae_player_pump(p)) {} ae_player_render(p, out, 500); }
            double sum = 0;
            for (int i = 0; i < 1000; i++) sum += out[i] * out[i];
            level[changed][later] = sqrt(sum / 1000);
        }
        ae_player_destroy(p);
    }
    CHECK(fabs(level[0][0] - level[1][0]) < 1e-9, "a gain in a fade: %g, not %g", level[1][0], level[0][0]);
    CHECK(fabs(level[1][1] / level[0][1] - 0.5012) < 0.001, "behind the fade: %g of %g", level[1][1], level[0][1]);
}

static _Atomic int card_stops;
static void *card(void *u) { // takes the music in real time
    static float out[2 * 441];
    while (!card_stops) {
        ae_player_render(u, out, 441);
        ae_player_set_latency(u, 0.01);
        nanosleep(&(struct timespec){0, 9000000}, NULL);
    }
    return NULL;
}
static void told_meanwhile(void) { // the state is read again and again while a seek or a change of gain is carried out
    ae_player *p = player(AE_F32, 44100, 2, 0);
    pthread_t t;
    card_stops = 0;
    pthread_create(&t, NULL, card, p);
    ae_player_play(p);
    uint64_t id = 0;
    unsigned wrong = 0, false_events = 0;
    for (int round = 0; round < 6; round++) {
        uint64_t a = ++id;
        ae_event e;
        ae_player_set_current(p, tone(150000, 2, 440, 0, NULL), &(ae_track){.id = a});
        if (round & 1) ae_player_set_next(p, tone(150000, 2, 440, 0, NULL), &(ae_track){.id = ++id});
        nanosleep(&(struct timespec){0, 80000000}, NULL); // by then everything is decoded
        while (ae_player_poll_event(p, &e)) {}
        for (int k = 0; k < 15; k++) {
            uint64_t to = 20000 + (uint64_t)k * 1000;
            if (round & 1) ae_player_seek(p, to); else ae_player_set_gain(p, &(ae_track){.id = a, .gain_db = -1 - k * 0.1});
            for (double end = wall() + 0.004; wall() < end;) {
                ae_player_state st;
                ae_player_get_state(p, &st);
                wrong += st.track != a || st.ended || st.position > (round & 1 ? to + 1000 : 60000);
                while (ae_player_poll_event(p, &e)) false_events += e.type == AE_EVENT_ENDED || (e.type == AE_EVENT_TRACK_STARTED && e.track != a);
            }
        }
    }
    CHECK(!wrong && !false_events, "during a seek or a gain: %u wrong answers, %u false events", wrong, false_events);
    card_stops = 1;
    pthread_join(t, NULL);
    ae_player_destroy(p);
}

static void equaliser(void) { // a boost at 1 kHz, checked on the spectrum of an impulse
    ae_player *p = player(AE_F64, 48000, 1, 1);
    static float wav[48000 + 11];
    uint8_t *h = (uint8_t *)wav;
    uint32_t rate = 48000, bytes = 192000, br = 192000;
    memcpy(h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\3\0\1\0", 24);
    memcpy(h + 24, &rate, 4); memcpy(h + 28, &br, 4);
    memcpy(h + 32, "\4\0\x20\0data", 8); memcpy(h + 40, &bytes, 4);
    wav[11] = 1;
    ae_source *s = NULL;
    CHECK(ae_source_open_memory(wav, sizeof wav, &s) == AE_OK, "memory WAV");
    double g[AE_EQ_BANDS] = {0, 0, 0, 0, 0, 6};
    ae_player_set_equaliser(p, g);
    ae_player_play(p);
    ae_player_set_current(p, s, NULL);
    pcm o = render_all(p, AE_F64);
    double db[3];
    const double f[3] = {1000, 100, 10000};
    for (int k = 0; k < 3; k++) {
        double re = 0, im = 0;
        for (size_t i = 0; i < o.frames; i++) {
            double w = 2 * M_PI * f[k] * (double)i / 48000;
            re += ((double *)o.p)[i] * cos(w);
            im += ((double *)o.p)[i] * sin(w);
        }
        db[k] = 10 * log10(re * re + im * im);
    }
    CHECK(fabs(db[0]) < 0.01 && fabs(db[1] + 6) < 0.15 && fabs(db[2] + 6) < 0.15,
        "equaliser: %.3f dB at 1 kHz, %.3f at 100 Hz, %.3f at 10 kHz (6 dB boost, lowered by 6)", db[0], db[1], db[2]);
    ae_player_destroy(p);
    free(o.p);
}

static void given_while_paused(void) { // a track set after the end, or in the middle of a gap, must not be heard before play is called
    for (int how = 0; how < 3; how++) {
        ae_player *p = player(AE_F64, 48000, 2, 1);
        static double x[4800 * 2];
        ae_player_state st;
        ae_player_play(p);
        ae_player_set_current(p, open_file("b.wav"), &(ae_track){.id = 1});
        for (int i = 0; i < 400; i++) { if (how < 2) while (ae_player_pump(p)) {} else if (i < 1) ae_player_pump(p); ae_player_render(p, x, 4800); }
        ae_player_pause(p);
        ae_player_render(p, x, 4800);
        if (how == 1) ae_player_set_current(p, NULL, NULL);
        ae_player_set_current(p, open_file("s_noise_16.wav"), &(ae_track){.id = 2});
        while (ae_player_pump(p)) {}
        double loudest = 0;
        for (int i = 0; i < 3; i++) { ae_player_render(p, x, 4800); for (int k = 0; k < 9600; k++) loudest = fmax(loudest, fabs(x[k])); }
        ae_player_get_state(p, &st);
        CHECK(loudest == 0 && st.position == 0 && st.track == 2, "%d: paused, but %g is heard, track %d at %d", how, loudest, (int)st.track, (int)st.position);
        ae_player_play(p);
        CHECK(ae_player_render(p, x, 4800) == 4800, "%d: does not play afterwards", how);
        ae_player_destroy(p);
    }
}

static void chosen_while_paused(void) { // a track that starts from its beginning gives its own samples from the first one on
    pcm want = read_all("s_noise_16.wav", AE_F64);
    // Paused in the music; after its end; set as the first track and played only then; set right after the pause.
    for (int how = 0; how < 4; how++) {
        ae_player *p = player(AE_F64, 0, 0, 1);
        static double x[4800 * 2];
        ae_output o;
        #define STEP() do { while (ae_player_pump(p)) {} if (ae_player_format_changed(p, NULL, NULL)) { ae_player_accept_format(p, NULL, NULL); \
            while (ae_player_pump(p)) {} } } while (0)
        if (how != 2) {
            ae_player_play(p);
            ae_player_set_current(p, open_file("b.wav"), &(ae_track){.id = 1});
            for (int i = 0; i < (how == 1 ? 400 : 5); i++) { STEP(); ae_player_render(p, x, 4800); }
            ae_player_pause(p);
            if (how != 3) ae_player_render(p, x, 4800);
        }
        ae_player_set_current(p, open_file("s_noise_16.wav"), &(ae_track){.id = 2});
        for (int i = 0; i < 3; i++) { STEP(); ae_player_render(p, x, 4800); }
        ae_player_play(p);
        size_t got = ae_player_render(p, x, 4800), bad = 0;
        for (size_t i = 0; i < got * 2; i++) bad += x[i] != ((double *)want.p)[i];
        ae_player_get_output(p, &o);
        CHECK(got == 4800 && !bad && o.untouched, "%d: %zu frames, %zu samples are not the file's own, untouched %d", how, got, bad, o.untouched);
        ae_player_destroy(p);
    }
    free(want.p);
}

static void join_of_rates(void) { // the next track has another rate: its samples are exact from the first one on, at the current volume
    pcm want = read_all("c_96000_32_4.flac", AE_F64);
    // Nothing changed; volume lowered, and muted, while the format changes; then paused.
    for (int how = 0; how < 4; how++) {
        ae_player *p = player(AE_F64, 0, 0, 1);
        static double x[1000 * AE_MAX_CHANNELS];
        ae_player_set_current(p, open_file("b.wav"), &(ae_track){.id = 1});
        ae_player_set_next(p, open_file("c_96000_32_4.flac"), &(ae_track){.id = 2});
        ae_player_play(p);
        while (ae_player_pump(p)) {}
        CHECK(ae_player_accept_format(p, NULL, NULL) == AE_OK, "accept");
        int i = 0;
        for (; i < 2000 && !ae_player_format_changed(p, NULL, NULL); i++) { while (ae_player_pump(p)) {} ae_player_render(p, x, 1000); }
        double volume = how == 1 ? 0.25 : how == 2 ? 0 : 1;
        ae_player_set_volume(p, volume);
        if (how == 3) ae_player_pause(p);
        CHECK(ae_player_accept_format(p, NULL, NULL) == AE_OK, "accept");
        while (ae_player_pump(p)) {}
        if (how == 3) { CHECK(ae_player_render(p, x, 1000) == 0, "sound in a pause"); ae_player_play(p); }
        size_t got = ae_player_render(p, x, 1000), bad = 0;
        for (size_t k = 0; k < got * want.channels; k++) bad += x[k] != ((double *)want.p)[k] * volume;
        CHECK(got == 1000 && !bad, "%d: %zu frames, %zu samples are not the file's own", how, got, bad);
        ae_player_destroy(p);
    }
    free(want.p);
}

// The sound is made quieter during silence. After it, the output must be as if that setting had been there from the start: not one louder sample.
static void turned_in_silence(void) {
    static const char *const ways[] = {"end, set_current", "end, set_next", "stop", "end, another rate", "end, output opened anew", "end, seek",
        "pause", "pause, seek", "data late", "pause, data late"};
    enum { N = 24000, M = 4000 };
    static int16_t wav[22 + N];
    static double x[M], want[M];
    uint32_t h2[11];
    uint32_t h[11] = {0x46464952, 36 + N * 2, 0x45564157, 0x20746d66, 16, 1 | 1 << 16, 48000, 96000, 2 | 16 << 16, 0x61746164, N * 2};
    static int16_t wav2[22 + N];
    memcpy(h2, h, sizeof h); h2[6] = 96000; h2[7] = 192000;
    memcpy(wav, h, sizeof h); memcpy(wav2, h2, sizeof h2);
    for (int i = 0; i < N; i++) wav[22 + i] = wav2[22 + i] = 32767;
    const double boost[AE_EQ_BANDS] = {12, 12, 12};
    for (int way = 0; way < 10; way++) for (int change = 0; change < 4; change++) for (int early = 0; early < 2; early++) {
        // Here the filters run before the silence, which gives another sound, but not a louder one.
        if (way == 8 && change == 2 && early) continue;
        // Volume down, mute, equaliser with its headroom, volume up; at the start of the silence or at its end.
        ae_player *p[2];
        ae_source *s[2] = {0}, *again;
        for (int k = 0; k < 2; k++) { // player 1 has the setting from the start
            p[k] = player(AE_F64, 0, 0, 1);
            CHECK(ae_source_open_memory(k && way == 3 ? wav2 : wav, sizeof wav, &s[k]) == AE_OK, "memory WAV");
            ae_player_set_volume(p[k], change == 3 && !k ? 0.01 : 1);
        }
        #define TURN(q) (change == 2 ? (void)ae_player_set_equaliser(q, boost) : ae_player_set_volume(q, change == 0 ? 0.01 : change == 1 ? 0 : 1))
        #define PUMP(q) do { while (ae_player_pump(q)) {} } while (ae_player_format_changed(q, NULL, NULL) && ae_player_accept_format(q, NULL, NULL) == AE_OK)
        TURN(p[1]);
        for (int k = 0; k < 2; k++) { ae_player_set_current(p[k], s[k], &(ae_track){.id = 1}); ae_player_play(p[k]); PUMP(p[k]); }
        ae_player_render(p[1], want, M);
        bool late = way >= 8, end = way < 6 && way != 2;
        size_t got = 1;
        for (int i = 0; i < (end ? 100 : 2); i++) { ae_player_render(p[0], x, 1000); PUMP(p[0]); }
        if (way == 2) ae_player_set_current(p[0], NULL, NULL);
        if (way == 6 || way == 7 || way == 9) ae_player_pause(p[0]);
        if (early) TURN(p[0]);
        for (int i = 0; i < 100 && (got || i < 20); i++) { if (!late) PUMP(p[0]); got = ae_player_render(p[0], x, 1000); }
        CHECK(!got, "%s: no silence", ways[way]);
        if (!early) TURN(p[0]);
        if (way < 5) {
            CHECK(ae_source_open_memory(way == 3 ? wav2 : wav, sizeof wav, &again) == AE_OK, "memory WAV");
            if (way == 4) ae_player_accept_format(p[0], NULL, NULL);
            if (way == 1) ae_player_set_next(p[0], again, &(ae_track){.id = 2});
            else ae_player_set_current(p[0], again, &(ae_track){.id = 2});
        }
        if (way == 5 || way == 7) ae_player_seek(p[0], 5000);
        ae_player_play(p[0]);
        size_t n = 0, over = 0, other = 0;
        for (int i = 0; i < 1000 && n < M; i++) { PUMP(p[0]); n += ae_player_render(p[0], x + n, M - n < 480 ? M - n : 480); }
        for (size_t i = 0; i < n; i++) { over += x[i] > want[i] + 1e-12; other += x[i] != want[i]; }
        CHECK(n == M && !over, "%s, change %d.%d: %zu frames, %zu too loud, first %.4f for %.4f", ways[way], change, early, n, over, x[0], want[0]);
        CHECK(fabs(x[M - 1] - want[M - 1]) < 1e-9, "%s, change %d.%d: %.4f, not %.4f, at the end", ways[way], change, early, x[M - 1], want[M - 1]);
        if (way < 4 && change < 3) CHECK(!other, "%s, change %d.%d: %zu samples are not those of a new player", ways[way], change, early, other);
        for (int k = 0; k < 2; k++) ae_player_destroy(p[k]);
    }
}

static void file_device(void) { // thread, ring and device together, through a change of format
    char out[4096];
    snprintf(out, sizeof out, "%s/device.raw", tmpdir);
    for (int round = 0; round < 20; round++) {
        unlink(out);
        ae_player *p = player(AE_S16, 0, 0, 0);
        ae_device *d = NULL;
        ae_result r = ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_FILE, .name = out}, &d);
        CHECK(r == AE_OK, "file device: %s", ae_result_text(r));
        ae_player_set_current(p, open_file("g_a.flac"), &(ae_track){.id = 1});
        ae_player_set_next(p, open_file("g_b.flac"), &(ae_track){.id = 2});
        ae_player_play(p);
        double t = wall();
        while (!ae_device_finished(d) && wall() - t < 20) usleep(500);
        CHECK(ae_device_finished(d) && ae_device_error(d) == AE_OK, "file device did not finish");
        ae_device_close(d);
        ae_player_destroy(p);
        pcm want = read_all("g_all.wav", AE_S16);
        FILE *f = fopen(out, "rb");
        uint8_t *got = malloc(want.frames * 4 + 1);
        size_t n = fread(got, 1, want.frames * 4 + 1, f);
        fclose(f);
        CHECK(n == want.frames * 4 && !memcmp(got, want.p, n), "round %d: %zu bytes, wanted %zu, or other samples", round, n, want.frames * 4);
        free(got); free(want.p);
    }
    unlink(out);
}

static void stress(void) { // many requests at once while the null device plays
    ae_player *p = NULL;
    ae_player_create(&(ae_player_config){.format = AE_S32, .buffer_seconds = 0.2}, &p);
    ae_device *d = NULL;
    CHECK(ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_NULL, .latency = 0.01}, &d) == AE_OK, "null device");
    static const char *const files[] = {"b_l5.flac", "b_l8.flac", "c_96000_24_2.flac", "m_00.mp3", "m_07.mp3", "s_noise_24.flac", "t_100.flac", "t_0.flac",
        "a_s16.aiff"};
    unsigned seed = 1;
    double t = wall();
    int n = 0;
    while (wall() - t < 3) {
        int k = rand_r(&seed) % 12;
        const char *f = files[1 + rand_r(&seed) % 8];
        ae_track tr = {.id = (uint64_t)++n, .gain_db = k == 3 ? -2 : 0};
        if (k < 2) ae_player_set_current(p, open_file(f), &tr);
        else if (k < 5) ae_player_set_next(p, open_file(f), &tr);
        else if (k < 8) ae_player_seek(p, (uint64_t)rand_r(&seed) % 90000);
        else if (k == 8) ae_player_pause(p);
        else if (k == 9) ae_player_set_volume(p, (rand_r(&seed) % 11) / 10.0);
        else if (k == 10) ae_player_set_equaliser(p, rand_r(&seed) % 2 ? NULL : (double[AE_EQ_BANDS]){1, 2, 3, -4});
        else ae_player_set_crossfade(p, rand_r(&seed) % 2 * 0.1);
        ae_player_play(p);
        ae_player_state st;
        ae_output o;
        ae_event e;
        ae_player_get_state(p, &st);
        ae_player_get_output(p, &o);
        while (ae_player_poll_event(p, &e)) CHECK(e.type != AE_EVENT_ERROR, "error event: %s", ae_result_text(e.result));
        usleep((useconds_t)(rand_r(&seed) % 4000));
    }
    CHECK(!ae_device_finished(d), "the device stopped: %s", ae_result_text(ae_device_error(d)));
    ae_device_close(d);
    ae_player_destroy(p);
}

// Channels are filtered in pairs. Every channel must come out as it does alone, whatever their number.
static void equaliser_channels(void) {
    enum { N = 5000 };
    double *alone = NULL;
    for (uint32_t ch = 1; ch <= 8; ch++) {
        size_t size = 44 + N * ch * 4;
        uint8_t *h = calloc(1, size);
        uint32_t rate = 48000, bytes = N * ch * 4, br = rate * ch * 4;
        memcpy(h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\3\0", 22);
        h[22] = (uint8_t)ch;
        memcpy(h + 24, &rate, 4); memcpy(h + 28, &br, 4);
        h[32] = (uint8_t)(ch * 4); h[34] = 32;
        memcpy(h + 36, "data", 4); memcpy(h + 40, &bytes, 4);
        unsigned seed = 5;
        for (size_t i = 0; i < N; i++) {
            float v = (float)(rand_r(&seed) % 20001 - 10000) / 20000;
            for (uint32_t c = 0; c < ch; c++) memcpy(h + 44 + (i * ch + c) * 4, &v, 4);
        }
        ae_source *s = NULL;
        CHECK(ae_source_open_memory(h, size, &s) == AE_OK, "memory WAV with %u channels", ch);
        ae_player *p = player(AE_F64, 48000, ch, 1);
        ae_player_set_equaliser(p, (double[AE_EQ_BANDS]){3, 0, -4, 5, 0, 2, -1, 4, -3, 0}); // 7 bands in use: an odd number
        ae_player_play(p);
        ae_player_set_current(p, s, NULL);
        pcm o = render_all(p, AE_F64);
        size_t bad = 0;
        if (ch == 1) { alone = malloc(N * 8); memcpy(alone, o.p, N * 8); }
        for (size_t i = 0; i < N; i++) for (uint32_t c = 0; c < ch; c++) bad += ((double *)o.p)[i * ch + c] != alone[i];
        CHECK(o.frames == N && bad == 0, "%zu samples depend on the number of channels (%u)", bad, ch);
        ae_player_destroy(p);
        free(o.p);
        free(h);
    }
    free(alone);
}

// Converts DSD to the rate that most cards run at. The filter gets longer with the rate of the DSD, but the time for a
// second of music may only grow in proportion to that rate.
static void dsd_in_time(void) {
    static const uint32_t to[] = {44100, 48000};
    for (int t = 0; t < 2; t++) for (int family = 0; family < 2; family++) {
        double each[5]; // the time for a second of DSD64, DSD128 ... DSD1024
        for (int k = 0; k < 5; k++) {
            uint32_t rate = (family ? 48000u : 44100u) * (64u << k);
            size_t n;
            uint8_t *file = dsd_file(0, (unsigned)k, rate, 2, rate / 16, &n);
            ae_source *s = NULL;
            CHECK(ae_source_open_memory(file, n, &s) == AE_OK, "DSD%u is not opened", 64 << k);
            ae_player *p = player(AE_F32, to[t], 2, 1);
            ae_player_play(p);
            clock_t began = clock();
            ae_player_set_current(p, s, NULL);
            pcm o = render_all(p, AE_F32);
            each[k] = (double)(clock() - began) / CLOCKS_PER_SEC * 2;
            CHECK(o.frames == to[t] / 2, "DSD%u at %u Hz: %zu frames", 64 << k, to[t], o.frames);
            CHECK(each[k] < (each[0] + 0.01) * (6 << k), "a second of DSD%u at %u Hz takes %.3f s, of DSD64 %.3f", 64 << k, to[t], each[k], each[0]);
            ae_player_destroy(p);
            free(o.p); free(file);
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    corpus = argv[1];
    tmpdir = argv[2];
    gapless_exact("g_a.wav", "g_b.wav", "g_all.wav");
    gapless_exact("g_a.flac", "g_b.flac", "g_all.wav");
    gapless_exact("g_a.wav", "g_b.flac", "g_all.flac");
    untouched_formats();
    reasons();
    resampled_gapless();
    volume_and_dither();
    pause_seek_state();
    near_the_join();
    crossfade();
    late_after_a_fade();
    given_in_the_middle_of_a_fade();
    place_after_a_join();
    replaced_at_any_time();
    told_rightly();
    told_meanwhile();
    equaliser();
    equaliser_channels();
    dsd_in_time();
    given_while_paused();
    chosen_while_paused();
    join_of_rates();
    turned_in_silence();
    file_device();
    stress();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
