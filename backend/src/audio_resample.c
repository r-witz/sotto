// Converts sample rates with a windowed-sinc filter, in 64-bit arithmetic. It does not change the sample format or the
// number of channels.
//
// The ratio is kept as the exact fraction up/down, so there is no drift. There is one filter design and two ways to
// apply it:
// - Between ordinary rates, whole blocks go through a Fourier transform, are multiplied by the response of the filter,
//   and come back through a transform of another length. The ratio of the two lengths is the ratio of the rates.
// - Between all other rates, the filter is applied sample by sample, interpolated from a fine table.
#include "audio_in.h"
#include "audio_fft.h"
#include <math.h>
#include <stdlib.h>

// FINE: filters in the table per input sample. Blocks above GOOD_BLOCK are not faster and take more memory, so longer
// ones, up to MAX_BLOCK, are used only when no shorter one fits. plan_blocks raises both limits for very long filters.
enum { FINE = 1024, GOOD_BLOCK = 8192, MAX_BLOCK = 32768 };
#define ATTENUATION 185.0  // dB, stopband
#define PASSBAND 0.9132    // of the lower Nyquist frequency: 20.1 kHz at 44.1 kHz

struct ae_resampler {
    uint32_t up, down, channels;
    uint32_t taps;       // length of the filter in input samples, even
    double *hist;        // per channel: cap samples
    size_t cap, n;       // samples held per channel
    uint64_t in_total, out_total;
    bool ending;
    // For conversion by blocks
    ae_fft *fin, *fout;
    uint32_t n_in, n_out;    // lengths of the transforms
    uint32_t step_in, step_out, skip_out;
    double *response;        // of the filter, from frequency 0 to the lower Nyquist frequency
    double *re, *im, *work;
    double *made;            // per channel: step_out samples, ready to be handed out
    uint32_t made_n, made_at;
    // For conversion sample by sample
    double *table;           // FINE + 3 filters
    double *row;             // the filter interpolated for one output sample
    size_t at;               // first sample under the filter
    uint32_t phase;          // 0 .. up - 1
};

static double bessel0(double x) {
    double s = 1, t = 1;
    for (int k = 1; k < 200; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; if (t < s * 1e-19) break; }
    return s;
}
static uint32_t gcd(uint32_t a, uint32_t b) { while (b) { uint32_t t = a % b; a = b; b = t; } return a; }

typedef struct { double cutoff, beta, i0, half; } design;
static double filter_at(const design *d, double t) { // t in input samples from the centre
    double u = t / d->half, x = M_PI * d->cutoff * t;
    if (fabs(u) >= 1) return 0;
    return d->cutoff * (fabs(x) < 1e-9 ? 1 : sin(x) / x) * bessel0(d->beta * sqrt(1 - u * u)) / d->i0;
}

// Picks the block lengths that cost least per sample. False if no lengths suit these rates.
static bool plan_blocks(ae_resampler *r) {
    uint32_t margin = (r->taps / 2 + r->down - 1) / r->down; // one unit is `down` input samples, or `up` output samples
    // From DSD to 48 kHz the filter is longer than GOOD_BLOCK, and most of each block would be overlap, computed twice.
    // Blocks of four times the filter length are long enough.
    uint32_t wide = r->taps * 4, good = wide > GOOD_BLOCK ? wide : GOOD_BLOCK, max = wide > MAX_BLOCK ? wide : MAX_BLOCK;
    double best = 0;
    for (uint32_t k = 4; ; k += 4) {
        uint64_t a = (uint64_t)k * r->down, b = (uint64_t)k * r->up;
        if (a > max || b > max || (best > 0 && (a > good || b > good))) break;
        if (k <= 2 * margin || !ae_fft_length_ok((uint32_t)a) || !ae_fft_length_ok((uint32_t)b)) continue;
        double cost = ((double)a * log2((double)a) + (double)b * log2((double)b)) / (k - 2 * margin);
        if (best > 0 && cost >= best) continue;
        best = cost;
        r->n_in = (uint32_t)a;
        r->n_out = (uint32_t)b;
        r->step_in = (k - 2 * margin) * r->down;
        r->step_out = (k - 2 * margin) * r->up;
        r->skip_out = margin * r->up;
    }
    return best > 0;
}

static bool make_response(ae_resampler *r, const design *d) {
    // The response is the Fourier transform of the filter, sampled four times as finely as the input. For large
    // reductions, as from DSD, the filter is so long that the input rate is fine enough, and four times as many points
    // would be too many.
    const uint32_t FINER = r->down / 8 >= r->up ? 1 : 4;
    uint32_t bins = (r->n_in < r->n_out ? r->n_in : r->n_out) / 2, circle = r->n_in * FINER, half = r->taps / 2 * FINER;
    double *h = calloc(circle * 4, sizeof(double));
    ae_fft *f = ae_fft_new(circle);
    r->response = malloc(sizeof(double) * bins);
    bool ok = h && f && r->response;
    if (ok) {
        h[0] = filter_at(d, 0) / circle;
        for (uint32_t i = 1; i < half; i++) h[i] = h[circle - i] = filter_at(d, (double)i / FINER) / circle;
        ae_fft_run(f, h, h + circle, h + 2 * (size_t)circle);
        memcpy(r->response, h, sizeof(double) * bins);
    }
    ae_fft_free(f);
    free(h);
    return ok;
}

ae_result ae_resampler_create(uint32_t in, uint32_t outr, uint32_t channels, ae_resampler **out) {
    if (!out) return AE_ERR_ARGUMENT;
    *out = NULL;
    if (in < AE_MIN_RATE || outr < AE_MIN_RATE || in > AE_MAX_RATE || outr > AE_MAX_RATE || !channels || channels > AE_MAX_CHANNELS) return AE_ERR_ARGUMENT;
    ae_resampler *r = calloc(1, sizeof *r);
    if (!r) return AE_ERR_MEMORY;
    uint32_t g = gcd(in, outr);
    r->up = outr / g;
    r->down = in / g;
    r->channels = channels;
    // Lengths are in input samples. When the rate goes down, the filter gets longer by the same ratio.
    double scale = in > outr ? (double)outr / in : 1.0;
    double width = (1 - PASSBAND) * scale;            // transition, as a fraction of the input Nyquist frequency
    r->taps = ((uint32_t)ceil((ATTENUATION - 7.95) / (2.285 * M_PI * width)) + 4) & ~3u;
    design d = {.cutoff = (1 + PASSBAND) / 2 * scale, .beta = 0.1102 * (ATTENUATION - 8.7), .half = r->taps / 2.0};
    d.i0 = bessel0(d.beta);
    bool ok;
    if (plan_blocks(r)) {
        uint32_t most = r->n_in > r->n_out ? r->n_in : r->n_out;
        r->cap = r->n_in;
        r->fin = ae_fft_new(r->n_in);
        r->fout = ae_fft_new(r->n_out);
        r->re = malloc(sizeof(double) * most * 4);
        r->made = malloc(sizeof(double) * r->step_out * channels);
        ok = r->fin && r->fout && r->re && r->made && make_response(r, &d);
        if (ok) { r->im = r->re + most; r->work = r->im + most; }
    } else {
        r->cap = r->taps + 4096;
        r->table = malloc(sizeof(double) * (FINE + 3) * r->taps);
        r->row = malloc(sizeof(double) * r->taps);
        ok = r->table && r->row;
        for (uint32_t p = 0; ok && p < FINE + 3; p++) for (uint32_t i = 0; i < r->taps; i++)
            r->table[(size_t)p * r->taps + i] = filter_at(&d, i + 1 - d.half - ((double)p - 1) / FINE);
    }
    r->hist = malloc(sizeof(double) * r->cap * channels);
    if (!ok || !r->hist) { ae_resampler_destroy(r); return AE_ERR_MEMORY; }
    ae_resampler_reset(r);
    *out = r;
    return AE_OK;
}

void ae_resampler_destroy(ae_resampler *r) {
    if (!r) return;
    ae_fft_free(r->fin);
    ae_fft_free(r->fout);
    free(r->response);
    free(r->re);
    free(r->made);
    free(r->table);
    free(r->row);
    free(r->hist);
    free(r);
}

void ae_resampler_reset(ae_resampler *r) {
    // With these zeros before the first sample, output frame 0 falls exactly on input frame 0.
    r->n = r->fin ? (size_t)(r->skip_out / r->up) * r->down : r->taps / 2 - 1;
    for (uint32_t c = 0; c < r->channels; c++) memset(r->hist + c * r->cap, 0, sizeof(double) * r->n);
    r->in_total = r->out_total = 0;
    r->ending = false;
    r->made_n = r->made_at = 0;
    r->at = 0;
    r->phase = 0;
}

void ae_resampler_place(ae_resampler *r, uint64_t to, uint64_t *from, uint64_t *drop) {
    // Output frames fall on the same instants only if the input starts at a multiple of `down`.
    uint64_t group = to / r->up, back = r->taps / 2 / r->down + 1;
    group = group > back ? group - back : 0;
    *from = group * r->down;
    *drop = to - group * r->up;
    ae_resampler_reset(r);
}

// Converts one full block. Two channels share a transform, as its real and imaginary parts. The filter is symmetric, so
// its response is real and does not mix them.
static void do_block(ae_resampler *r) {
    uint32_t a = r->n_in, b = r->n_out, bins = (a < b ? a : b) / 2;
    for (uint32_t c = 0; c < r->channels; c += 2) {
        bool two = c + 1 < r->channels;
        double *re = r->re, *im = r->im;
        memcpy(re, r->hist + c * r->cap, sizeof(double) * a);
        if (two) memcpy(im, r->hist + (c + 1) * r->cap, sizeof(double) * a);
        else memset(im, 0, sizeof(double) * a);
        ae_fft_run(r->fin, re, im, r->work);
        const double *h = r->response;
        // The negative frequencies sit at the end of the array, so they move when its length changes.
        for (int part = 0; part < 2; part++) {
            double *x = part ? im : re;
            memmove(x + b - bins + 1, x + a - bins + 1, sizeof(double) * (bins - 1));
            memset(x + bins, 0, sizeof(double) * (b - 2 * bins + 1));
            for (uint32_t k = 0; k < bins; k++) x[k] *= h[k];
            for (uint32_t k = 1; k < bins; k++) x[b - k] *= h[k];
        }
        ae_fft_run(r->fout, im, re, r->work); // swapping re and im gives the inverse transform
        memcpy(r->made + c * r->step_out, re + r->skip_out, sizeof(double) * r->step_out);
        if (two) memcpy(r->made + (c + 1) * r->step_out, im + r->skip_out, sizeof(double) * r->step_out);
    }
    r->made_n = r->step_out;
    r->made_at = 0;
    r->n -= r->step_in;
    for (uint32_t c = 0; c < r->channels; c++) memmove(r->hist + c * r->cap, r->hist + c * r->cap + r->step_in, sizeof(double) * r->n);
}

typedef double v4 __attribute__((vector_size(32), aligned(8)));
#define AT(p) (*(const v4 *)(p))
#ifdef __clang__
#pragma STDC FP_CONTRACT ON
#endif
static inline __attribute__((always_inline)) void one_sample(const ae_resampler *r, double *out) {
    // Cubic interpolation between four neighbouring filters of the table.
    double pos = (double)r->phase * FINE / r->up;
    uint32_t k = (uint32_t)pos, n = r->taps;
    double t = pos - k, w0 = -t * (t - 1) * (t - 2) / 6, w1 = (t + 1) * (t - 1) * (t - 2) / 2, w2 = -(t + 1) * t * (t - 2) / 2, w3 = (t + 1) * t * (t - 1) / 6;
    const double *a = r->table + (size_t)k * n, *b = a + n, *c = b + n, *d = c + n;
    double *h = r->row;
    for (uint32_t i = 0; i < n; i += 4) *(v4 *)(h + i) = AT(a + i) * w0 + AT(b + i) * w1 + AT(c + i) * w2 + AT(d + i) * w3;
    for (uint32_t q = 0; q < r->channels; q++) {
        const double *x = r->hist + q * r->cap + r->at;
        v4 s = {0}, u = s;
        uint32_t i = 0;
        for (; i + 8 <= n; i += 8) { s += AT(x + i) * AT(h + i); u += AT(x + i + 4) * AT(h + i + 4); }
        if (i < n) s += AT(x + i) * AT(h + i);
        s += u;
        out[q] = (s[0] + s[1]) + (s[2] + s[3]);
    }
}
static void one_plain(const ae_resampler *r, double *out) { one_sample(r, out); }
#if defined(__x86_64__)
__attribute__((target("avx2,fma"))) static void one_avx2(const ae_resampler *r, double *out) { one_sample(r, out); }
#endif

// Writes as much output as the input so far allows. True when more input is needed.
static bool give(ae_resampler *r, double *out, size_t room, size_t *made) {
    uint32_t ch = r->channels;
    // Every output instant before the end of the input gets a sample, and none after it.
    uint64_t most = UINT64_MAX;
    if (r->ending) {
        uint64_t total = r->in_total / r->down * r->up + (r->in_total % r->down * r->up + r->down - 1) / r->down;
        most = total > r->out_total ? total - r->out_total : 0;
    }
    if (room > most) room = (size_t)most;
    if (r->fin) {
        size_t k = r->made_n - r->made_at;
        if (k > room) k = room;
        for (uint32_t c = 0; c < ch; c++) { const double *x = r->made + c * r->step_out + r->made_at; for (size_t i = 0; i < k; i++) out[i * ch + c] = x[i]; }
        r->made_at += (uint32_t)k;
        *made = k;
        r->out_total += k;
        return k < room;
    }
    void (*one)(const ae_resampler *, double *) = one_plain;
#if defined(__x86_64__)
    if (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) one = one_avx2;
#endif
    size_t k = 0;
    for (; k < room && r->at + r->taps <= r->n; k++) {
        one(r, out + k * ch);
        r->at += r->down / r->up;
        r->phase += r->down % r->up;
        if (r->phase >= r->up) { r->phase -= r->up; r->at++; }
    }
    *made = k;
    r->out_total += k;
    if (k == room) return false;
    size_t drop = r->at < r->n ? r->at : r->n; // keep only what the filter still needs
    for (uint32_t c = 0; c < ch && drop; c++) memmove(r->hist + c * r->cap, r->hist + c * r->cap + drop, sizeof(double) * (r->n - drop));
    r->n -= drop;
    r->at -= drop;
    return true;
}

ae_result ae_resampler_process(ae_resampler *r, const double *in, size_t *in_frames, double *out, size_t *out_frames) {
    if (!r || !out_frames || !out || (in && !in_frames)) return AE_ERR_ARGUMENT;
    size_t room = *out_frames, made = 0, used = 0, avail = in ? *in_frames : 0;
    uint32_t ch = r->channels;
    if (!in) r->ending = true;
    while (made < room) {
        size_t k;
        bool hungry = give(r, out + made * ch, room - made, &k);
        made += k;
        if (!hungry) break;
        k = r->cap - r->n;
        if (!r->ending && k > avail - used) k = avail - used;
        for (uint32_t c = 0; c < ch; c++) {
            double *h = r->hist + c * r->cap + r->n;
            if (r->ending) memset(h, 0, sizeof(double) * k);
            else for (size_t i = 0; i < k; i++) h[i] = in[(used + i) * ch + c];
        }
        r->n += k;
        if (!r->ending) { used += k; r->in_total += k; }
        if (r->fin && r->n == r->cap) do_block(r);
        else if (!k) break;
        else if (r->fin) break;
    }
    if (in) *in_frames = used;
    *out_frames = made;
    return AE_OK;
}
