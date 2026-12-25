// Designs the ten-band equaliser: one peaking filter per octave, and the headroom they need. The player applies the
// filters.
#include "audio_in.h"
#include <math.h>

void ae_eq_design(const double *gains_db, uint32_t rate, ae_biquad *out, double *headroom) {
    for (int i = 0; i < AE_EQ_BANDS; i++) {
        double f = 31.25 * (double)(1 << i), g = gains_db[i];
        if (g > 24) g = 24;
        if (!(g >= -24)) g = -24;
        if (f > rate * 0.45 || g == 0) { out[i] = (ae_biquad){1, 0, 0, 0, 0}; continue; }
        double w = 2 * M_PI * f / rate, a = pow(10, g / 40), al = sin(w) / (2 * 1.41421356237309505), n = 1 + al / a;
        out[i] = (ae_biquad){(1 + al * a) / n, -2 * cos(w) / n, (1 - al * a) / n, -2 * cos(w) / n, (1 - al / a) / n};
    }
    // headroom is the gain that undoes the highest boost, so that the equaliser alone never clips a sine. It is
    // searched at 256 frequencies.
    double top = 1;
    for (int k = 0; k < 256; k++) {
        double w = M_PI * pow(2, -11 + 11.0 * k / 255), c = cos(w), s = sin(w), c2 = cos(2 * w), s2 = sin(2 * w), m = 1;
        for (int i = 0; i < AE_EQ_BANDS; i++) {
            const ae_biquad *q = &out[i];
            double nr = q->b0 + q->b1 * c + q->b2 * c2, ni = q->b1 * s + q->b2 * s2, dr = 1 + q->a1 * c + q->a2 * c2, di = q->a1 * s + q->a2 * s2;
            m *= sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
        }
        if (m > top) top = m;
    }
    *headroom = 1 / top;
}
