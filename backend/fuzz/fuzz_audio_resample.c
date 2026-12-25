// The arithmetic of the audio engine: compares the fast code with the same calculation written plainly, and checks that
// results do not depend on how the samples are cut into pieces. The first bytes choose what to do; the rest are samples
// and lengths.
#include "../src/audio_conceal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static const uint8_t *in;
static size_t left;
static uint32_t byte(void) { return left ? left--, *in++ : 0; }
#define MUST(c, ...) do { if (!(c)) { \
    fprintf(stderr, "broken promise, line %d: %s: ", __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); abort(); } } while (0)

static const uint32_t rates[] = {8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 47999, 44056, 1000, 768000,
    37800, 705600, 1411200, 1536000, 2822400, 6144000};

static double noise(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (int32_t)*s / 2147483648.0; }

static size_t convert(ae_resampler *r, const double *x, size_t n, uint32_t ch, double *y, size_t cap, bool pieces) {
    size_t used = 0, made = 0;
    for (int still = 0; used < n;) {
        size_t i = pieces ? 1 + byte() * 13u : n, o = pieces ? 1 + byte() * 17u : cap;
        if (i > n - used) i = n - used;
        if (o > cap - made) o = cap - made;
        MUST(ae_resampler_process(r, x + used * ch, &i, y + made * ch, &o) == AE_OK, "process");
        used += i; made += o;
        still = i || o ? 0 : still + 1;
        MUST(still < 3, "stuck at %zu of %zu", used, n);
        if (made == cap) break;
    }
    for (;;) {
        size_t o = pieces ? 1 + byte() * 17u : cap;
        if (o > cap - made) o = cap - made;
        if (!o) break;
        MUST(ae_resampler_process(r, NULL, NULL, y + made * ch, &o) == AE_OK, "end");
        if (!o) break;
        made += o;
    }
    return made;
}

static void resampler(void) {
    uint32_t a = rates[byte() % (sizeof rates / sizeof *rates)], b = rates[byte() % (sizeof rates / sizeof *rates)], ch = 1 + byte() % 3, seed = byte() + 1;
    size_t n = byte() * 64u + byte(), cap = (size_t)((double)n * b / a) + 16;
    if (cap > 400000 || a == b) return;
    ae_resampler *r;
    MUST(ae_resampler_create(a, b, ch, &r) == AE_OK, "%u to %u", a, b);
    double *x = malloc((n + 1) * ch * 8), *y = malloc(cap * ch * 8), *z = malloc(cap * ch * 8);
    if (!x || !y || !z) abort();
    for (size_t i = 0; i < n * ch; i++) x[i] = noise(&seed);
    size_t whole = convert(r, x, n, ch, y, cap, false);
    MUST(whole == ((uint64_t)n * b + a - 1) / a, "%zu frames of %u Hz made %zu of %u Hz", n, a, whole, b);
    for (size_t i = 0; i < whole * ch; i++) MUST(fabs(y[i]) < 20, "sample %g", y[i]);
    ae_resampler_reset(r);
    size_t again = convert(r, x, n, ch, z, cap, true);
    MUST(again == whole && !memcmp(y, z, whole * ch * 8), "in pieces: %zu frames, not %zu, or others", again, whole);
    if (whole) { // from the middle on
        uint64_t to = (uint64_t)byte() * whole / 256, from, drop;
        ae_resampler_place(r, to, &from, &drop);
        MUST(from <= n, "starts at %d of %zu", (int)from, n);
        size_t part = convert(r, x + from * ch, n - (size_t)from, ch, z, cap, true);
        MUST(part == whole - to + drop, "from %d on: %zu frames, not %d", (int)to, part, (int)(whole - to + drop));
        for (size_t i = 0; i < (whole - to) * ch; i++)
            MUST(fabs(z[i + drop * ch] - y[i + to * ch]) < 1e-9, "from %d on: sample %zu differs by %g", (int)to, i, z[i + drop * ch] - y[i + to * ch]);
    }
    ae_resampler_destroy(r);
    free(x); free(y); free(z);
}

// The plain calculation, one sample at a time, in exact or 64-bit arithmetic.
static double value(const ae_block *b, uint32_t c, size_t i, int64_t *whole) {
    size_t at = i * b->stride;
    if (b->kind == AE_KIND_S16) *whole = (int64_t)((const int16_t *)b->ch[c])[at] * 65536;
    else if (b->kind == AE_KIND_S32) *whole = (int32_t)((uint32_t)((const int32_t *)b->ch[c])[at] << b->shift);
    else return b->kind == AE_KIND_F32 ? ((const float *)b->ch[c])[at] : ((const double *)b->ch[c])[at];
    return (double)*whole / 2147483648.0;
}
static int64_t narrow(double v, int64_t whole, bool is_float, int bits) {
    int64_t top = ((int64_t)1 << (bits - 1)) - 1;
    if (!is_float) { int64_t half = bits < 32 ? (int64_t)1 << (31 - bits) : 0, o = (whole + half) >> (32 - bits); return o > top ? top : o; }
    if (v != v) return 0;
    v *= (double)(top + 1);
    return v >= (double)top ? top : v <= -(double)top - 1 ? -top - 1 : (int64_t)rint(v);
}
static void conversion(void) {
    static union { int16_t s[4096]; int32_t i[4096]; float f[4096]; double d[4096]; } x;
    static uint8_t out[4096 * 8 + 8];
    ae_block b = {.kind = (ae_kind)(byte() % 4)};
    ae_format f = (ae_format)(1 + byte() % 5);
    uint32_t ch = 1 + byte() % AE_MAX_CHANNELS, odd = byte();
    bool planar = byte() & 1, is_float = b.kind == AE_KIND_F32 || b.kind == AE_KIND_F64;
    size_t size = ae_kind_size(b.kind), skip = byte() % 9, n = (byte() * 256u + byte()) % (4096 / ch - skip), all = (n + skip) * ch;
    b.frames = n + skip;
    b.stride = planar ? 1 : ch;
    b.shift = b.kind == AE_KIND_S32 ? (int)(odd % 25) : 0;
    uint32_t seed = byte();
    for (size_t i = 0; i < all; i++) {
        double v = noise(&seed);
        if (left >= 8 && (i & 7) == 0) { // any bit pattern
            uint8_t raw[8];
            for (int k = 0; k < 8; k++) raw[k] = (uint8_t)byte();
            memcpy((uint8_t *)&x + i * size, raw, size);
        } else if (b.kind == AE_KIND_S16) x.s[i] = (int16_t)(v * 32768);
        else if (b.kind == AE_KIND_S32) x.i[i] = (int32_t)(v * 2147483648.0) >> b.shift;
        else if (b.kind == AE_KIND_F32) x.f[i] = (float)(v * 1.2);
        else x.d[i] = v * 1.2;
    }
    if (b.kind == AE_KIND_S32) for (size_t i = 0; i < all; i++) x.i[i] = (int32_t)((uint32_t)x.i[i] << b.shift) >> b.shift; // as decoders deliver them
    for (uint32_t c = 0; c < ch; c++) b.ch[c] = (const uint8_t *)&x + (planar ? c * (n + skip) : c) * size;
    size_t wide = ae_format_size(f);
    memset(out, 0x55, sizeof out);
    ae_convert(&b, skip, n, ch, f, out);
    for (size_t i = 0; i < 8; i++) MUST(out[n * ch * wide + i] == 0x55, "written behind the end");
    for (size_t i = 0; i < n * ch; i++) {
        const uint8_t *o = out + i * wide;
        int64_t whole = 0;
        double v = value(&b, (uint32_t)(i % ch), i / ch + skip, &whole);
        if (f == AE_F32) { float g, w = (float)v; memcpy(&g, o, 4); MUST(g == w || (g != g && w != w), "float %g, not %g", g, w); continue; }
        if (f == AE_F64) { double g; memcpy(&g, o, 8); MUST(g == v || (g != g && v != v), "double %g, not %g", g, v); continue; }
        int bits = (int)wide * 8;
        int64_t want = narrow(v, whole, is_float, bits), got = bits == 16 ? (int16_t)rd_le16(o) : bits == 24
            ? (int32_t)((o[0] | (uint32_t)o[1] << 8 | (uint32_t)o[2] << 16) << 8) >> 8 : (int32_t)rd_le32(o);
        MUST(got == want, "%d bits from kind %d: %d, not %d (%.17g)", bits, (int)b.kind, (int)got, (int)want, v);
    }
    double peak = 0;
    bool strange = false;
    for (size_t i = 0; i < b.frames; i++) for (uint32_t c = 0; c < ch; c++) {
        int64_t w = 0;
        double v = fabs(value(&b, c, i, &w));
        strange |= v != v;
        peak = fmax(peak, v);
    }
    if (!strange) MUST(ae_conceal_peak(&b, ch) == peak, "peak %.17g, not %.17g", ae_conceal_peak(&b, ch), peak);
}

// BS.1770 as the standard describes it, one channel after the other.
static void loudness(void) {
    uint32_t rate = rates[byte() % 12], ch = 1 + byte() % AE_MAX_CHANNELS, seed = byte() + 1, step = (rate + 5) / 10;
    size_t n = step * (byte() % 24u) + byte();
    double scale = exp2(-(double)(byte() % 16)), *x = malloc((n + 1) * ch * 8), *e = calloc(n / step + 1, 8), top = 0;
    if (!x || !e) abort();
    for (size_t i = 0; i < n * ch; i++) x[i] = noise(&seed) * scale;
    if (n && (seed & 1)) x[seed % (n * ch)] = NAN;
    double k = tan(M_PI * 1681.974450955533 / rate), q = 0.7071752369554196, vh = pow(10, 3.999843853973347 / 20), vb = pow(vh, 0.4996667741545416),
        a = 1 + k / q + k * k;
    double f1[5] = {(vh + vb * k / q + k * k) / a, 2 * (k * k - vh) / a, (vh - vb * k / q + k * k) / a, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
    k = tan(M_PI * 38.13547087602444 / rate); q = 0.5003270373238773; a = 1 + k / q + k * k;
    double f2[5] = {1, -2, 1, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
    for (uint32_t c = 0; c < ch; c++) {
        double w = ch >= 6 && c == 3 ? 0 : ch >= 5 && c >= ch - (ch >= 7 ? 4u : 2u) ? 1.41 : 1, x1 = 0, x2 = 0, y1 = 0, y2 = 0, z1 = 0, z2 = 0;
        for (size_t i = 0; i < n; i++) {
            double v = x[i * ch + c];
            if (v != v) v = 0;
            top = fmax(top, fabs(v));
            double y = f1[0] * v + f1[1] * x1 + f1[2] * x2 - f1[3] * y1 - f1[4] * y2, z = f2[0] * y + f2[1] * y1 + f2[2] * y2 - f2[3] * z1 - f2[4] * z2;
            x2 = x1; x1 = v; y2 = y1; y1 = y; z2 = z1; z1 = z;
            e[i / step] += w * z * z;
        }
    }
    double gate = pow(10, (-70 + 0.691) / 10), want = -HUGE_VAL;
    for (int pass = 0; pass < 2; pass++) {
        double sum = 0;
        size_t many = 0;
        for (size_t i = 3; i < n / step; i++) { double m = (e[i] + e[i - 1] + e[i - 2] + e[i - 3]) / (4.0 * step); if (m > gate) { sum += m; many++; } }
        if (!many) { want = -HUGE_VAL; break; }
        want = -0.691 + 10 * log10(sum / (double)many);
        gate = fmax(gate, sum / (double)many * 0.1);
    }
    ae_loudness *l = ae_loudness_new(rate, ch);
    for (size_t at = 0; at < n;) { size_t m = 1 + byte() * 21u; if (m > n - at) m = n - at; MUST(ae_loudness_add(l, x + at * ch, m), "memory"); at += m; }
    double peak, got = ae_loudness_result(l, &peak);
    MUST(peak == top, "peak %.17g, not %.17g", peak, top);
    MUST(got == want || fabs(got - want) < 1e-6, "%.12g LUFS, not %.12g", got, want);
    ae_loudness_free(l);
    free(x); free(e);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    in = data; left = size;
    switch (byte() % 4) { case 0: case 1: resampler(); break; case 2: conversion(); break; default: loudness(); }
    return 0;
}
