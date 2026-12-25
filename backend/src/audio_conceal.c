// Continues music into a gap by linear prediction, and spots blocks that are too loud to be music. Finding the gaps is
// the job of audio_source.c.
#include "audio_conceal.h"
#include <math.h>
#include <string.h>

enum { ORDER = 24 }; // coefficients of the predictor

static double sample(const ae_block *b, uint32_t c, size_t i) {
    if (!b->stride) return 0;
    if (b->kind == AE_KIND_S16) return ((const int16_t *)b->ch[c])[i * b->stride] / 32768.0;
    if (b->kind == AE_KIND_S32) return (double)((int64_t)((const int32_t *)b->ch[c])[i * b->stride] * ((int64_t)1 << b->shift)) / 2147483648.0;
    return b->kind == AE_KIND_F32 ? ((const float *)b->ch[c])[i * b->stride] : ((const double *)b->ch[c])[i * b->stride];
}

void ae_conceal_keep(ae_conceal *c, const ae_block *b, uint32_t channels) {
    size_t size = ae_kind_size(b->kind), n = b->frames < AE_PAST ? b->frames : AE_PAST;
    if (!b->stride) { c->past = 0; return; }
    if (c->past && (c->kind != b->kind || c->shift != b->shift)) c->past = 0;
    size_t old = c->past + n > AE_PAST ? AE_PAST - n : c->past;
    for (uint32_t k = 0; k < channels; k++) {
        if (old) memmove(c->raw[k], c->raw[k] + (c->past - old) * size, old * size);
        const uint8_t *from = (const uint8_t *)b->ch[k] + (b->frames - n) * b->stride * size;
        uint8_t *to = c->raw[k] + old * size;
        if (b->stride == 1) memcpy(to, from, n * size);
        else if (size == 2) for (size_t i = 0; i < n; i++) memcpy(to + 2 * i, from + i * b->stride * 2, 2);
        else if (size == 4) for (size_t i = 0; i < n; i++) memcpy(to + 4 * i, from + i * b->stride * 4, 4);
        else for (size_t i = 0; i < n; i++) memcpy(to + 8 * i, from + i * b->stride * 8, 8);
    }
    c->past = old + n;
    c->kind = b->kind;
    c->shift = b->shift;
}

// Continues x by n samples with the linear predictor that fits it best. The autocorrelation method gives a stable
// filter, so the result never grows without limit.
void ae_foretell(const double *x, size_t have, double *y, size_t n) {
    double r[ORDER + 1] = {0}, a[ORDER + 1] = {1}, w[AE_PAST], peak = 0;
    size_t order = have / 4 < ORDER ? have / 4 : ORDER;
    for (size_t i = 0; i < have; i++) {
        double v = isfinite(x[i]) ? x[i] : 0;
        w[i] = v * (0.54 - 0.46 * cos(2 * M_PI * ((double)i + 0.5) / (double)have));
        peak = fmax(peak, fabs(v));
    }
    for (size_t k = 0; k <= order; k++) for (size_t i = k; i < have; i++) r[k] += w[i] * w[i - k];
    double e = r[0] * (1 + 1e-7);
    if (!(e > 0) || !isfinite(e)) { for (size_t i = 0; i < n; i++) y[i] = 0; return; }
    for (size_t m = 1; m <= order; m++) {
        double k = r[m];
        for (size_t i = 1; i < m; i++) k += a[i] * r[m - i];
        k = -k / e;
        double t[ORDER + 1];
        for (size_t i = 1; i < m; i++) t[i] = a[i] + k * a[m - i];
        for (size_t i = 1; i < m; i++) a[i] = t[i];
        a[m] = k;
        e *= 1 - k * k;
        if (!(e > 0)) { order = m; break; }
    }
    for (size_t i = 0; i < n; i++) {
        double v = 0;
        for (size_t k = 1; k <= order; k++) { double p = k <= i ? y[i - k] : x[have + i - k]; v -= a[k] * (isfinite(p) ? p : 0); }
        y[i] = v > peak ? peak : v < -peak ? -peak : v;
    }
}

void ae_conceal_begin(ae_conceal *c, uint32_t channels, uint32_t rate) {
    c->length = c->at = 0;
    c->open = true;
    c->in = 0;
    c->fade = rate / 100 < 16 ? 16 : rate / 100 > AE_FADE ? AE_FADE : rate / 100;
    c->out = c->past >= 8 ? c->fade : 0;
    if (!c->out) return;
    ae_block b = {.kind = c->kind, .frames = c->past, .stride = 1, .shift = c->shift};
    double x[AE_PAST];
    for (uint32_t k = 0; k < channels; k++) {
        b.ch[k] = c->raw[k];
        for (size_t i = 0; i < c->past; i++) x[i] = sample(&b, k, i);
        ae_foretell(x, c->past, c->tail[k], c->out);
    }
}

void ae_conceal_end(ae_conceal *c, const ae_block *next, uint32_t channels) {
    c->open = false;
    uint64_t left = c->length - c->at;
    c->in = 0;
    if (c->out && c->length < c->out && !c->at) c->out = (uint32_t)c->length; // a gap shorter than the fade: one side fades into the other
    if (!next || !next->stride || next->frames < 8) return;
    c->in = left < c->fade ? (uint32_t)left : c->fade;
    size_t have = next->frames < AE_PAST ? next->frames : AE_PAST;
    double x[AE_PAST];
    for (uint32_t k = 0; k < channels; k++) { // the same as at the start, but backwards in time
        for (size_t i = 0; i < have; i++) x[have - 1 - i] = sample(next, k, i);
        ae_foretell(x, have, c->lead[k], c->in);
    }
}

void ae_conceal_read(ae_conceal *c, uint32_t channels, size_t n, double *const out[AE_MAX_CHANNELS]) {
    for (size_t i = 0; i < n; i++, c->at++) {
        uint64_t left = c->length - 1 - c->at;
        double o = 0, l = 0;
        if (c->at < c->out) { o = cos(M_PI / 2 * ((double)c->at + 0.5) / c->out); o *= o; }
        if (!c->open && left < c->in) { l = cos(M_PI / 2 * ((double)left + 0.5) / c->in); l *= l; }
        for (uint32_t k = 0; k < channels; k++) out[k][i] = (o > 0 ? o * c->tail[k][c->at] : 0) + (l > 0 ? l * c->lead[k][left] : 0);
    }
}

double ae_conceal_peak(const ae_block *b, uint32_t channels) {
    double peak = 0;
    if (!b->stride) return 0;
    for (uint32_t k = 0; k < channels; k++) {
        if (b->kind == AE_KIND_F32) {
            // Read as integers, the magnitudes of floats keep their order, and compilers can compare eight of those at
            // a time.
            if (b->stride > 1 && k) break; // interleaved: the first round has seen all channels
            const uint8_t *x = b->ch[k];
            size_t n = b->stride > 1 ? b->frames * channels : b->frames;
            int32_t top = 0;
            for (size_t i = 0; i < n; i++) { int32_t v; memcpy(&v, x + 4 * i, 4); v &= 0x7FFFFFFF; top = v > top ? v : top; }
            float p;
            memcpy(&p, &top, 4);
            peak = fmax(peak, p != p ? INFINITY : p);
        } else if (b->kind == AE_KIND_S32) {
            if (b->stride > 1 && k) break;
            const int32_t *x = b->ch[k];
            size_t n = b->stride > 1 ? b->frames * channels : b->frames;
            int32_t low = 0, high = 0;
            for (size_t i = 0; i < n; i++) { low = x[i] < low ? x[i] : low; high = x[i] > high ? x[i] : high; }
            peak = fmax(peak, fmax(high, -(double)low) * (double)((int64_t)1 << b->shift) / 2147483648.0);
        } else if (b->kind == AE_KIND_S16) {
            if (b->stride > 1 && k) break;
            const int16_t *x = b->ch[k];
            size_t n = b->stride > 1 ? b->frames * channels : b->frames;
            int16_t low = 0, high = 0;
            for (size_t i = 0; i < n; i++) { low = x[i] < low ? x[i] : low; high = x[i] > high ? x[i] : high; }
            peak = fmax(peak, fmax(high, -(double)low) / 32768.0);
        } else for (size_t i = 0; i < b->frames; i++) peak = fmax(peak, fabs(sample(b, k, i)));
    }
    return peak;
}

// Does the block end loud while the next one starts almost silent? The noise of a broken packet does that, because the
// next packet is decoded independently of it. Music does not.
bool ae_conceal_stops(const ae_block *b, const ae_block *next, uint32_t channels) {
    enum { EDGE = 64 };
    if (!b->stride || !next->stride || b->frames < EDGE || next->frames < EDGE) return false;
    ae_block end = *b, start = *next;
    end.frames = start.frames = EDGE;
    for (uint32_t k = 0; k < channels; k++) end.ch[k] = (const uint8_t *)b->ch[k] + (b->frames - EDGE) * b->stride * ae_kind_size(b->kind);
    double peak = ae_conceal_peak(&end, channels);
    return peak > 0.25 && peak > 8 * ae_conceal_peak(&start, channels);
}

int ae_conceal_loud(ae_conceal *c, const ae_block *b, uint32_t channels, uint32_t rate) {
    if (!b->stride) { c->wary = 2ull * rate; return 0; }
    double peak = ae_conceal_peak(b, channels);
    // No encoder produces twice full scale. Near damage, twice the level of the music so far is suspicious enough. What
    // came just before the damage may have been broken too, so the level from half a second to a second earlier counts
    // if it was lower.
    double calm = c->before[0] > 0 && c->before[0] < c->level ? c->before[0] : c->level;
    double most = c->wary ? fmax(2 * calm, 0.25) : c->before[0] > 0 ? fmax(2, 2 * calm) : 2;
    bool near = c->wary > 0;
    c->wary = c->wary > b->frames ? c->wary - b->frames : 0;
    // Silence it, but not for ever: the music may really have become louder. Near damage, that takes longer to believe.
    if (peak > most && c->muted < (near ? 2 * rate : rate / 5)) {
        c->muted += b->frames;
        c->wary = 2ull * rate;
        return 2;
    }
    // At the start no level is known yet. A peak above full scale is odd then, and so is one close to it in integers,
    // which cannot go above.
    bool sudden = peak > (c->level > 0 ? fmax(2 * c->level, 0.25) : b->kind == AE_KIND_S16 || b->kind == AE_KIND_S32 ? 0.9 : 1);
    if (peak > most) c->before[0] = c->before[1] = peak; // it was silenced for long enough: this is music after all
    c->muted = 0;
    if ((c->since += b->frames) >= rate / 2) { c->before[0] = c->before[1]; c->before[1] = c->level; c->since = 0; }
    c->was = c->level;
    c->level = fmax(peak, c->level * exp2(-(double)b->frames / (5.0 * rate)));
    return sudden;
}
