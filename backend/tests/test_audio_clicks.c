// Listens to the player for clicks in every format: play, pause, seek, next, joins, crossfade, volume, equaliser, a
// change of format, an underrun, the end. The music is a pure low tone, whose fourth difference is almost zero; a step
// makes it jump. The test also adds clicks on purpose and must find them.
// usage: test_clicks TONES_DIR (made by tests/audio_tones.sh)
#include "../src/audio.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;
static double worst_ever;
static const char *name;
#define LIMIT 0.01 // the tone has an amplitude of 0.4; a step of 0.01 already gives 0.03
typedef struct { ae_player *p; double h[2][4]; int have; double worst; long at, worst_at; double plant; float peak; } ear;

static void hear(ear *e, const float *x, size_t n) {
    for (size_t i = 0; i < n; i++, e->at++) {
        for (int c = 0; c < 2; c++) {
            double v = x[i * 2 + (size_t)c], *h = e->h[c];
            if (e->plant != 0) v += e->plant; // shifts the sound from here on: a step
            double d = v - 4 * h[0] + 6 * h[1] - 4 * h[2] + h[3];
            if (e->have >= 4 && fabs(d) > e->worst) { e->worst = fabs(d); e->worst_at = e->at; }
            h[3] = h[2]; h[2] = h[1]; h[1] = h[0]; h[0] = v;
            e->peak = fmaxf(e->peak, fabsf(x[i * 2 + (size_t)c]));
        }
        if (e->have < 4) e->have++;
    }
}
static void run(ear *e, int blocks, bool feed) {
    float b[441 * 2];
    for (int k = 0; k < blocks; k++) {
        if (feed) while (ae_player_pump(e->p)) {}
        if (ae_player_format_changed(e->p, NULL, NULL)) { ae_player_accept_format(e->p, NULL, NULL); while (ae_player_pump(e->p)) {} }
        ae_player_render(e->p, b, 441);
        hear(e, b, 441);
    }
}
static double own; // the loudest step in the files themselves, or where one follows the other
static void judge(ear *e, const char *what) {
    checks++;
    worst_ever = fmax(worst_ever, e->worst - own);
    if (!(e->worst < fmax(LIMIT, own * 1.0001))) { failures++; printf("FAIL %s: a click of %.4f at %s (sample %ld)\n", name, e->worst, what, e->worst_at); }
    e->worst = 0;
}
static ae_source *file(const char *dir, const char *kind, const char *ext) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s.%s", dir, kind, ext);
    ae_source *s = NULL;
    ae_result r = ae_source_open_path(path, &s);
    checks++;
    if (r != AE_OK) { failures++; printf("FAIL %s: %s\n", path, ae_result_text(r)); }
    return s;
}

static double steps(const char *dir, const char *ext) {
    static const float silence[2 * 441];
    ear e = {0};
    double most = 0;
    for (int k = 0; k < 3; k++) { // silence, soft, silence; then the tone twice
        ae_source *s = file(dir, k ? "tone" : "soft", ext);
        float b[2 * 441];
        size_t got;
        if (!s) return 0;
        if (!k) hear(&e, silence, 441);
        while (ae_source_read(s, b, 441, AE_F32, &got) == AE_OK) { hear(&e, b, got); if (k == 1 && e.at < 441 * 220) e.worst = 0; }
        if (!k) hear(&e, silence, 441);
        most = fmax(most, e.worst);
        e.worst = 0;
        ae_source_close(s);
    }
    return most;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    static const char *formats[] = {"wav", "aiff", "caf", "flac", "wv", "tta", "mp3", "m4a", "aac", "ogg", "opus", "webm", "mka", "ac3", "eac3", "dts", "wma",
        "ts", "alac.m4a"};
    int n = sizeof formats / sizeof *formats, found = 0;
    for (int k = 0; k < n; k++) {
        name = formats[k];
        // Raw streams do not say how much padding the encoder added at the start and the end, so they cannot be joined
        // without a gap.
        bool joins = strcmp(name, "aac") && strcmp(name, "ts") && strcmp(name, "ac3") && strcmp(name, "eac3") && strcmp(name, "dts") && strcmp(name, "wma");
        own = steps(argv[1], name);
        ear e = {0};
        ae_player_create(&(ae_player_config){.format = AE_F32, .manual = 1, .buffer_seconds = 0.2}, &e.p);
        #define NEXT(kind) file(argv[1], kind, name)
        ae_source *s = NEXT("soft");
        if (!s) { ae_player_destroy(e.p); continue; }
        ae_player_set_current(e.p, s, &(ae_track){.id = 1});
        ae_player_play(e.p);
        run(&e, 40, true); judge(&e, "the start");
        ae_player_pause(e.p); run(&e, 20, true); judge(&e, "pause");
        ae_player_play(e.p); run(&e, 20, true); judge(&e, "going on");
        for (int i = 0; i < 6; i++) { ae_player_seek(e.p, (uint64_t)(4000 + i * 12345)); run(&e, 8, true); judge(&e, "a seek"); }
        for (int i = 0; i < 6; i++) { ae_player_set_volume(e.p, i % 2 ? 1 : 0.1); run(&e, 6, true); judge(&e, "a change of volume"); }
        double eq[AE_EQ_BANDS] = {6, 5, 3, -4, 2, 0, -6, 3, 4, 5};
        ae_player_seek(e.p, 20000); run(&e, 10, true); judge(&e, "a seek");
        ae_player_set_equaliser(e.p, eq); run(&e, 20, true); judge(&e, "the equaliser");
        eq[3] = 6; ae_player_set_equaliser(e.p, eq); run(&e, 20, true); judge(&e, "a change of the equaliser");
        ae_player_set_equaliser(e.p, NULL); run(&e, 20, true); judge(&e, "the equaliser going off");
        ae_player_seek(e.p, 10000); run(&e, 10, true);
        run(&e, 40, false); judge(&e, "an underrun");
        run(&e, 20, true); judge(&e, "the end of an underrun");
        for (int blocks = 19; blocks < 21; blocks++) { // all of the track, or all but a few samples
            ae_player_seek(e.p, 10000); run(&e, 20, true); run(&e, blocks, false);
            ae_player_pause(e.p); run(&e, 3, false); judge(&e, "a pause when nothing is left");
            run(&e, 3, true); ae_player_play(e.p); run(&e, 20, true); judge(&e, "going on after that");
        }
        ae_player_seek(e.p, 10000); run(&e, 20, true); e.worst = 0;
        ae_player_set_current(e.p, NULL, NULL); run(&e, 20, true); judge(&e, "letting go");
        checks++;
        if (e.h[0][0] != 0 || e.h[1][0] != 0) { failures++; printf("FAIL %s: heard after letting go\n", name); }
        ae_player_set_current(e.p, NEXT("soft"), &(ae_track){.id = 10}); run(&e, 40, true); judge(&e, "a track after nothing");
        ae_player_set_current(e.p, NEXT("soft"), &(ae_track){.id = 2}); run(&e, 20, true); judge(&e, "another track");
        ae_player_seek(e.p, 60000); run(&e, 120, true); judge(&e, "the end");
        ae_player_seek(e.p, 30000); run(&e, 20, true); judge(&e, "a seek after the end");
        ae_player_seek(e.p, 60000); run(&e, 120, true); judge(&e, "the end once more");
        if (joins) {
            ae_player_set_current(e.p, NEXT("tone"), &(ae_track){.id = 3});
            ae_player_set_next(e.p, NEXT("tone"), &(ae_track){.id = 4});
            ae_player_play(e.p);
            run(&e, 20, true); e.worst = 0; // a tone that starts at full level has a bend at its start
            run(&e, 230, true); judge(&e, "a gapless join");
        }
        ae_player_set_crossfade(e.p, 0.5);
        ae_player_set_current(e.p, NEXT("soft"), &(ae_track){.id = 5});
        ae_player_set_next(e.p, NEXT("soft"), &(ae_track){.id = 6});
        ae_player_play(e.p);
        run(&e, 350, true); judge(&e, "a crossfade");
        ae_player_set_crossfade(e.p, 0);
        ae_player_set_current(e.p, NEXT("soft"), &(ae_track){.id = 7});
        ae_player_set_next(e.p, file(argv[1], "soft", !strcmp(name, "opus") ? "wav" : "opus"), &(ae_track){.id = 8});
        run(&e, 450, true); judge(&e, "a change of format");
        checks++;
        if (e.peak < 0.35 || e.peak > 1.2) { failures++; printf("FAIL %s: the loudest sample was %g\n", name, e.peak); }
        // Small steps added on purpose.
        ae_player_set_current(e.p, NEXT("soft"), &(ae_track){.id = 9});
        ae_player_play(e.p); run(&e, 30, true); e.worst = 0;
        e.plant = 0.01; run(&e, 2, true);
        checks++;
        if (e.worst > LIMIT) found++; else { failures++; printf("FAIL %s: a step of 0.01 was not found\n", name); }
        ae_player_destroy(e.p);
    }
    printf("%d formats, %d checks, %d failures; loudest click %.5f where %.2f counts as one; %d of %d put in on purpose were found\n", n, checks, failures,
        worst_ever, LIMIT, found, n);
    return failures != 0;
}
