// Measures programme loudness as ITU-R BS.1770-4 defines it: K-weighting, a 400 ms block every 100 ms, two gates. The
// peak is that of the samples, not the true peak between them.
#include "audio_in.h"
#include <math.h>
#include <stdlib.h>

typedef double v2 __attribute__((vector_size(16))); // two channels at once
typedef int64_t i2 __attribute__((vector_size(16)));
typedef struct { v2 s1, s2; } memory;
struct ae_loudness {
    uint32_t channels, step, in_step;
    ae_biquad shelf, high;
    memory m[(AE_MAX_CHANNELS + 1) / 2][2];
    double weight[AE_MAX_CHANNELS + 1];
    double sum[4];     // energy of the last four 100 ms steps
    unsigned steps;
    double *blocks;    // mean energy of each 400 ms block
    size_t n, cap;
    double peak;
};

ae_loudness *ae_loudness_new(uint32_t rate, uint32_t channels) {
    ae_loudness *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->channels = channels;
    l->step = (rate + 5) / 10;
    // The two K-weighting filters. The standard gives them for 48 kHz only; here they are computed for any rate.
    double k = tan(M_PI * 1681.974450955533 / rate), q = 0.7071752369554196, vh = pow(10, 3.999843853973347 / 20), vb = pow(vh, 0.4996667741545416);
    double a = 1 + k / q + k * k;
    l->shelf = (ae_biquad){(vh + vb * k / q + k * k) / a, 2 * (k * k - vh) / a, (vh - vb * k / q + k * k) / a, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
    k = tan(M_PI * 38.13547087602444 / rate);
    q = 0.5003270373238773;
    a = 1 + k / q + k * k;
    l->high = (ae_biquad){1, -2, 1, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
    // Channels are L R C LFE Ls Rs, or L R Ls Rs when there are four. The LFE does not count, and the surrounds weigh
    // more.
    for (uint32_t c = 0; c < channels; c++) l->weight[c] = channels >= 6 && c == 3 ? 0 : channels >= 4 && c >= channels - (channels >= 7 ? 4u : 2u) ? 1.41 : 1;
    return l;
}

static inline v2 run(const ae_biquad *q, memory *m, v2 x) {
    v2 y = q->b0 * x + m->s1;
    m->s1 = q->b1 * x - q->a1 * y + m->s2;
    m->s2 = q->b2 * x - q->a2 * y;
    return y;
}

// In silence the filters approach 0 without reaching it, and calculating with denormal numbers takes up to 60 times as long.
static v2 settled(v2 x) { return (v2)((i2)x & (((v2)((i2)x & INT64_MAX)) > 1e-30)); }

// Weighted energy of channels c and c + 1 over n frames. Also raises the peak.
static double energy(ae_loudness *l, const double *x, size_t n, uint32_t c) {
    memory a = l->m[c / 2][0], b = l->m[c / 2][1];
    ae_biquad shelf = l->shelf, high = l->high;
    bool two = c + 1 < l->channels;
    v2 sum = {0}, peak = {l->peak, l->peak};
    for (size_t i = 0; i < n; i++) {
        v2 v = {x[i * l->channels + c], two ? x[i * l->channels + c + 1] : 0}, m = (v2)((i2)v & INT64_MAX);
        i2 fine = m < 1e6; // NaN and absurdly large samples count as 0
        m = (v2)((i2)m & fine);
        i2 more = m > peak;
        peak = (v2)(((i2)m & more) | ((i2)peak & ~more));
        v2 y = run(&high, &b, run(&shelf, &a, (v2)((i2)v & fine)));
        sum += y * y;
    }
    l->m[c / 2][0] = (memory){settled(a.s1), settled(a.s2)};
    l->m[c / 2][1] = (memory){settled(b.s1), settled(b.s2)};
    l->peak = fmax(peak[0], peak[1]);
    return sum[0] * l->weight[c] + sum[1] * l->weight[c + 1];
}

bool ae_loudness_add(ae_loudness *l, const double *x, size_t frames) {
    for (size_t n; frames; x += n * l->channels, frames -= n) {
        n = l->step - l->in_step < frames ? l->step - l->in_step : frames;
        for (uint32_t c = 0; c < l->channels; c += 2) l->sum[l->steps & 3] += energy(l, x, n, c);
        if ((l->in_step += (uint32_t)n) < l->step) continue;
        l->in_step = 0;
        l->steps++;
        if (l->steps >= 4) {
            if (l->n == l->cap) {
                size_t cap = l->cap ? l->cap * 2 : 1024;
                double *p = realloc(l->blocks, cap * sizeof *p);
                if (!p) return false;
                l->blocks = p;
                l->cap = cap;
            }
            l->blocks[l->n++] = (l->sum[0] + l->sum[1] + l->sum[2] + l->sum[3]) / (4.0 * l->step);
        }
        l->sum[l->steps & 3] = 0;
    }
    return true;
}

double ae_loudness_result(ae_loudness *l, double *peak) {
    *peak = l->peak;
    double gate = pow(10, (-70 + 0.691) / 10);
    for (int pass = 0; pass < 2; pass++) {
        double sum = 0;
        size_t n = 0;
        for (size_t i = 0; i < l->n; i++) if (l->blocks[i] > gate) { sum += l->blocks[i]; n++; }
        if (!n) return -HUGE_VAL;
        if (pass == 1) return -0.691 + 10 * log10(sum / (double)n);
        double relative = sum / (double)n * 0.1;
        if (relative > gate) gate = relative;
    }
    return -HUGE_VAL;
}

void ae_loudness_free(ae_loudness *l) {
    if (!l) return;
    free(l->blocks);
    free(l);
}
