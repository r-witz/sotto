// Finds clicks: places where the high frequencies of a signal are far stronger than anywhere near the same place in the
// source.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

// The high band: a fourth difference, which removes everything slow (-49 dB at 1 kHz and 44.1 kHz, +24 dB at the top).
static double click_high(const double *x, size_t n, size_t ch, size_t c, size_t i) {
    #define CL_AT(k) ((k) < n ? x[(k) * ch + c] : 0)
    if (i < 2) return 0;
    return CL_AT(i - 2) - 4 * CL_AT(i - 1) + 6 * CL_AT(i) - 4 * CL_AT(i + 1) + CL_AT(i + 2);
    #undef CL_AT
}
// Compares got with src, both n frames long and aligned. Returns the worst ratio of the high band of got to the largest
// one that the source has within `around` frames, and the frame in *where. floor_: anything below this level is
// inaudible.
static double click_worst(const double *got, const double *src, size_t n, size_t ch, size_t around, double floor_, size_t *where) {
    double worst = 0;
    double *h = malloc(sizeof(double) * (n + 1)), *m = malloc(sizeof(double) * (n / around + 3));
    for (size_t c = 0; c < ch; c++) {
        size_t blocks = n / around + 1;
        for (size_t b = 0; b < blocks; b++) m[b] = 0;
        for (size_t i = 0; i < n; i++) { double v = fabs(click_high(src, n, ch, c, i)); if (v > m[i / around]) m[i / around] = v; }
        for (size_t i = 2; i + 2 < n; i++) {
            size_t b = i / around;
            double most = m[b];
            if (b && m[b - 1] > most) most = m[b - 1];
            if (b + 1 < blocks && m[b + 1] > most) most = m[b + 1];
            double r = fabs(click_high(got, n, ch, c, i)) / (most + floor_);
            if (r > worst) { worst = r; *where = i; }
        }
    }
    free(h); free(m);
    return worst;
}
