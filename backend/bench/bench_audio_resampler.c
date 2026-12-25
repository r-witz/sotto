// Quality and speed of the resampler, compared with libsoxr (at its best setting) and libswresample.
// usage: resampler [quality|speed|all]
#include "../src/audio.h"
#include "audio_util.h"
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <math.h>
#include <soxr.h>

enum { AE, SOXR, SWR, SWR_BEST, ENGINES };
static const char *const names[] = {"ae", "soxr VHQ", "swresample default", "swresample long"};

// in and out: interleaved doubles. Returns the number of frames made.
static size_t run(int engine, uint32_t from, uint32_t to, uint32_t ch, const double *in, size_t n, double *out, size_t cap) {
    if (engine == AE) {
        ae_resampler *r;
        if (ae_resampler_create(from, to, ch, &r) != AE_OK) return 0;
        size_t used = 0, made = 0;
        while (used < n) {
            size_t i = n - used < 2048 ? n - used : 2048, o = cap - made;
            ae_resampler_process(r, in + used * ch, &i, out + made * ch, &o);
            used += i; made += o;
        }
        for (;;) { size_t o = cap - made; ae_resampler_process(r, NULL, NULL, out + made * ch, &o); if (!o) break; made += o; }
        ae_resampler_destroy(r);
        return made;
    }
    if (engine == SOXR) {
        soxr_io_spec_t io = soxr_io_spec(SOXR_FLOAT64_I, SOXR_FLOAT64_I);
        soxr_quality_spec_t q = soxr_quality_spec(SOXR_VHQ, 0);
        soxr_runtime_spec_t rt = soxr_runtime_spec(1);
        soxr_error_t e;
        soxr_t s = soxr_create(from, to, ch, &e, &io, &q, &rt);
        size_t used = 0, made = 0, o;
        while (used < n) {
            size_t i, w = n - used < 2048 ? n - used : 2048;
            soxr_process(s, in + used * ch, w, &i, out + made * ch, cap - made, &o);
            used += i; made += o;
        }
        do { soxr_process(s, NULL, 0, NULL, out + made * ch, cap - made, &o); made += o; } while (o);
        soxr_delete(s);
        return made;
    }
    SwrContext *s = NULL;
    AVChannelLayout l;
    av_channel_layout_default(&l, (int)ch);
    swr_alloc_set_opts2(&s, &l, AV_SAMPLE_FMT_DBL, (int)to, &l, AV_SAMPLE_FMT_DBL, (int)from, 0, NULL);
    av_opt_set_sample_fmt(s, "internal_sample_fmt", AV_SAMPLE_FMT_DBLP, 0);
    if (engine == SWR_BEST) {
        av_opt_set_int(s, "filter_size", 256, 0);
        av_opt_set_int(s, "phase_shift", 12, 0);
        av_opt_set_double(s, "cutoff", 0.957, 0);
        av_opt_set_int(s, "filter_type", SWR_FILTER_TYPE_KAISER, 0);
        av_opt_set_int(s, "kaiser_beta", 16, 0);
    }
    if (swr_init(s) < 0) { swr_free(&s); return 0; }
    size_t made = 0;
    for (size_t used = 0; used < n; used += 2048) {
        const uint8_t *i = (const uint8_t *)(in + used * ch);
        uint8_t *o = (uint8_t *)(out + made * ch);
        int k = swr_convert(s, &o, (int)(cap - made), &i, (int)(n - used < 2048 ? n - used : 2048));
        if (k > 0) made += (size_t)k;
    }
    for (int k;;) { uint8_t *o = (uint8_t *)(out + made * ch); k = swr_convert(s, &o, (int)(cap - made), NULL, 0); if (k <= 0) break; made += (size_t)k; }
    swr_free(&s);
    return made;
}

// Fits a sine of a known frequency. Returns its amplitude and the level of everything else.
static void fit(const double *y, size_t n, double w, double *amp, double *rest) {
    double a[3][4] = {{0}};
    for (size_t i = 0; i < n; i++) {
        double b[4] = {cos(w * (double)i), sin(w * (double)i), 1, y[i]};
        for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) a[r][c] += b[r] * b[c];
    }
    for (int p = 0; p < 3; p++) for (int r = 0; r < 3; r++) if (r != p) { double f = a[r][p] / a[p][p]; for (int c = p; c < 4; c++) a[r][c] -= f * a[p][c]; }
    double x[3] = {a[0][3] / a[0][0], a[1][3] / a[1][1], a[2][3] / a[2][2]}, e = 0;
    for (size_t i = 0; i < n; i++) { double d = y[i] - x[0] * cos(w * (double)i) - x[1] * sin(w * (double)i) - x[2]; e += d * d; }
    *amp = hypot(x[0], x[1]);
    *rest = sqrt(2 * e / (double)n);
}
static double db(double x) { return x > 1e-20 ? 20 * log10(x) : -400; }

static const uint32_t pairs[][2] = {{44100, 48000}, {48000, 44100}, {96000, 44100}, {44100, 96000}, {192000, 48000}, {44100, 192000}, {48000, 47999}};

static void quality(void) {
    enum { N = 60000 };
    double *in = malloc(sizeof(double) * N), *out = malloc(sizeof(double) * N * 6);
    printf("%-14s %-20s %12s %12s %12s %14s\n", "rates", "", "ripple dB", "THD+N dB", "alias dB", "-0.1 dB at Hz");
    for (size_t p = 0; p < sizeof pairs / sizeof *pairs; p++) for (int e = 0; e < ENGINES; e++) {
        uint32_t from = pairs[p][0], to = pairs[p][1];
        double low = from < to ? from : to, lo = 9, hi = -9, thd = -400, alias = -400, edge = 0;
        size_t cap = N * 6;
        for (int k = 0; k < 40; k++) { // 20 Hz to 20 kHz
            double f = 20 * pow(1000, k / 39.0), a, r;
            for (int i = 0; i < N; i++) in[i] = 0.5 * sin(2 * M_PI * f / from * i);
            size_t n = run(e, from, to, 1, in, N, out, cap), cut = n / 5;
            if (n < 1000) { printf("%s failed\n", names[e]); break; }
            fit(out + cut, n - 2 * cut, 2 * M_PI * f / to, &a, &r);
            lo = fmin(lo, db(a * 2)); hi = fmax(hi, db(a * 2)); thd = fmax(thd, db(r * 2));
        }
        for (double f = 19000; f < low / 2; f += 25) { // where the treble starts to fall
            double a, r;
            for (int i = 0; i < 20000; i++) in[i] = 0.5 * sin(2 * M_PI * f / from * i);
            size_t n = run(e, from, to, 1, in, 20000, out, cap), cut = n / 5;
            fit(out + cut, n - 2 * cut, 2 * M_PI * f / to, &a, &r);
            if (db(a * 2) < -0.1) break;
            edge = f;
        }
        if (from > to) for (int k = 0; k <= 30; k++) { // tones that must vanish: from the new Nyquist frequency up
            double f = to / 2.0 * 1.001 + (from / 2.0 * 0.999 - to / 2.0 * 1.001) * k / 30, s = 0;
            for (int i = 0; i < N; i++) in[i] = 0.5 * sin(2 * M_PI * f / from * i);
            size_t n = run(e, from, to, 1, in, N, out, cap), cut = n / 5;
            for (size_t i = cut; i < n - cut; i++) s += out[i] * out[i];
            alias = fmax(alias, db(2 * sqrt(2 * s / (double)(n - 2 * cut))));
        }
        printf("%6u>%-7u %-20s %12.2e %12.1f ", from, to, names[e], hi - lo, thd);
        if (from > to) printf("%12.1f", alias); else printf("%12s", "-");
        printf(" %14.0f\n", edge);
        fflush(stdout);
    }
    free(in); free(out);
}

static void speed(void) {
    enum { RUNS = 15 };
    printf("%-14s %-20s %14s   (seconds of stereo music per second, median and 10-90 %% range of %d runs)\n", "rates", "", "speed", RUNS);
    for (size_t p = 0; p < sizeof pairs / sizeof *pairs; p++) {
        uint32_t from = pairs[p][0], to = pairs[p][1];
        size_t n = from * 10, cap = (size_t)to * 10 + 10000;
        double *in = malloc(16 * n), *out = malloc(16 * cap), t[ENGINES][RUNS], first[ENGINES][RUNS];
        for (size_t i = 0; i < 2 * n; i++) in[i] = 0.3 * sin((double)i * 0.05) + 0.1 * sin((double)i * 0.71);
        memset(out, 0, 16 * cap);
        int engines = getenv("ONLY_AE") ? 1 : ENGINES;
        for (int k = 0; k < RUNS; k++) for (int e = 0; e < engines; e++) {
            double t0 = now_s();
            run(e, from, to, 2, in, n, out, cap);
            t[e][k] = 10 / (now_s() - t0);
            t0 = now_s();
            run(e, from, to, 2, in, 1, out, cap); // one frame: the cost of starting
            first[e][k] = (now_s() - t0) * 1e3;
        }
        for (int e = 0; e < engines; e++) {
            stats s = summarise(t[e], RUNS), f = summarise(first[e], RUNS);
            printf("%6u>%-7u %-20s %8.0f   %.0f-%.0f   start %.2f ms\n", from, to, names[e], s.median, s.low, s.high, f.median);
        }
        fflush(stdout);
        free(in); free(out);
    }
}

int main(int argc, char **argv) {
    const char *w = argc > 1 ? argv[1] : "all";
    if (strcmp(w, "speed")) quality();
    if (strcmp(w, "quality")) speed();
    return 0;
}
