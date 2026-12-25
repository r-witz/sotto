// Scales pictures with spline36, a filter that is very close to Lanczos 3 and needs no sine. It keeps text sharp and causes no moire.
#include "image_in.h"

static float spline36(float x) {
    if (x < 1) return ((13.0f / 11 * x - 453.0f / 209) * x - 3.0f / 209) * x + 1;
    if (x < 2) { x -= 1; return ((-6.0f / 11 * x + 270.0f / 209) * x - 156.0f / 209) * x; }
    if (x < 3) { x -= 2; return ((1.0f / 11 * x - 45.0f / 209) * x + 26.0f / 209) * x; }
    return 0;
}

static void axis_close(so_axis *a) { so_free(a->span); so_free(a->weight); *a = (so_axis){ 0 }; }

// Computes the weights for one side: the source samples from start to start + length become `to` output samples. When
// nothing has to be scaled, span and weight stay NULL.
static bool axis_open(so_axis *a, double start, double length, u32 to) {
    double step = length / to, wide = SO_MAX(step, 1.0), narrow = 1 / wide;
    u32 end = (u32)(start + length + 0.999);
    *a = (so_axis){ .from = (u32)(start + 0.001), .to = to };
    a->count = SO_MAX(end, a->from + 1) - a->from;
    if (a->count == to && start == a->from && length == to) return true;
    a->most = (u32)SO_MIN(6 * wide + 2, (double)a->count);
    a->span = so_alloc(to, sizeof *a->span);
    a->weight = so_alloc(to, a->most * sizeof *a->weight);
    if (!a->span || !a->weight) return false;
    for (u32 i = 0; i < to; i++) {
        double centre = start - a->from + (i + 0.5) * step - 0.5;     // in samples: 0 is the middle of the first one
        i64 first = (i64)(centre - 3 * wide + 1), last = (i64)(centre + 3 * wide);
        first = SO_MIN(SO_MAX(first, 0), (i64)a->count - 1);
        last = SO_MAX(SO_MIN(SO_MIN(last, first + a->most - 1), (i64)a->count - 1), first);
        float *w = a->weight + (size_t)i * a->most, sum = 0;
        u32 n = (u32)(last - first) + 1;
        for (u32 k = 0; k < n; k++) { double d = ((double)(first + k) - centre) * narrow; w[k] = spline36((float)(d < 0 ? -d : d)); sum += w[k]; }
        for (u32 k = 0; k < n; k++) w[k] /= sum;
        // No span starts or ends before the previous one does, so output rows are completed in order.
        a->span[i] = (so_span){ (u32)first, n };
    }
    return true;
}

bool so_scaler_open(so_scaler *s, u32 lanes, double x0, double wide, double y0, double high, u32 to_wide, u32 to_high, u8 *out) {
    *s = (so_scaler){ .lanes = lanes, .out = out, .pitch = (size_t)to_wide * 4 };
    if (!axis_open(&s->x, x0, wide, to_wide) || !axis_open(&s->y, y0, high, to_high)) { so_scaler_close(s); return false; }
    s->width = (s->x.count * lanes + 3) & ~3u;
    // Output rows wait in the ring until they are complete and there are four of them.
    s->ring = 1;
    for (u32 i = 0, open = 0; s->y.span && i < to_high; i++) {
        while (s->y.span[open].first + s->y.span[open].count <= s->y.span[i].first) open++;
        s->ring = SO_MAX(s->ring, i - open + 1);
    }
    s->ring += 4;
    s->rows = so_alloc(s->ring, s->width * sizeof(float));
    s->columns = so_alloc((size_t)s->width + 4, sizeof(f32x4));
    if (!s->rows || !s->columns) { so_scaler_close(s); return false; }
    return true;
}

void so_scaler_close(so_scaler *s) {
    axis_close(&s->x);
    axis_close(&s->y);
    so_free(s->rows);
    so_free(s->columns);
    *s = (so_scaler){ 0 };
}

// Adds count (1 to 4) rows, multiplied by their weights, to the row `to`. start: the row is set instead of added to.
static inline void add_some(float *restrict to, bool start, const float *restrict r, size_t stride, const float *w, u32 count, u32 width) {
    f32x4 wa = f4(w[0]), wb = f4(count > 1 ? w[1] : 0), wc = f4(count > 2 ? w[2] : 0), wd = f4(count > 3 ? w[3] : 0);
    for (u32 i = 0; i < width; i += 4) {
        f32x4 v = f4_load(r + i) * wa;
        if (count > 1) v += f4_load(r + stride + i) * wb;
        if (count > 2) v += f4_load(r + 2 * stride + i) * wc;
        if (count > 3) v += f4_load(r + 3 * stride + i) * wd;
        f4_store(to + i, start ? v : v + f4_load(to + i));
    }
}
static void add_rows(float *to, bool start, const float *r, size_t stride, const float *w, u32 count, u32 width) {
    for (; count >= 4; count -= 4, r += 4 * stride, w += 4, start = false) add_some(to, start, r, stride, w, 4, width);
    if (count == 3) add_some(to, start, r, stride, w, 3, width);
    else if (count == 2) add_some(to, start, r, stride, w, 2, width);
    else if (count == 1) add_some(to, start, r, stride, w, 1, width);
}

// Lays four rows on their side: one vector for each column.
static void turn_rows(f32x4 *restrict to, const float *const r[4], u32 width) {
    for (u32 i = 0; i < width; i += 4) {
        f32x4 a = f4_load(r[0] + i), b = f4_load(r[1] + i), c = f4_load(r[2] + i), d = f4_load(r[3] + i);
        f32x4 ab = __builtin_shufflevector(a, b, 0, 4, 1, 5), cd = __builtin_shufflevector(c, d, 0, 4, 1, 5);
        f32x4 ef = __builtin_shufflevector(a, b, 2, 6, 3, 7), gh = __builtin_shufflevector(c, d, 2, 6, 3, 7);
        to[i] = __builtin_shufflevector(ab, cd, 0, 1, 4, 5);
        to[i + 1] = __builtin_shufflevector(ab, cd, 2, 3, 6, 7);
        to[i + 2] = __builtin_shufflevector(ef, gh, 0, 1, 4, 5);
        to[i + 3] = __builtin_shufflevector(ef, gh, 2, 3, 6, 7);
    }
}

// Output sample i of a row, or of four rows at once, from its source samples
static inline f32x4 across(const so_axis *a, const f32x4 *from, u32 i) {
    if (!a->weight) return from[i];
    const f32x4 *at = from + a->span[i].first;
    const float *w = a->weight + (size_t)i * a->most;
    f32x4 v = at[0] * f4(w[0]);
    for (u32 k = 1, n = a->span[i].count; k < n; k++) v += at[k] * f4(w[k]);
    return v;
}

static float *ring_row(so_scaler *s, u32 i) { return s->rows + (size_t)(i % s->ring) * s->width; }

// Writes the first n (1 to 16) bytes of v and touches nothing after them.
static inline void put_bytes(u8 *to, u8x16 v, u32 n) { if (n >= 16) u16_store(to, v); else { u8 b[16]; u16_store(b, v); memcpy(to, b, n); } }

// Writes the next finished row of RGBA.
static void write_pixels(so_scaler *s) {
    u8 *out = s->out + s->written * s->pitch;
    const so_axis x = s->x;
    const f32x4 *from = s->columns;
    const u8x16 opaque = { 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255 };
    memcpy(s->columns, ring_row(s, s->written), s->width * sizeof(float));
    for (u32 i = 0; i < x.to; i += 4) {
        u32 left = SO_MIN(x.to - i, 4u);
        f32x4 v[4];
        for (u32 k = 0; k < 4; k++) v[k] = across(&x, from, i + SO_MIN(k, left - 1));
        put_bytes(out + (size_t)i * 4, f16_bytes(v[0], v[1], v[2], v[3]) | opaque, left * 4);
    }
    s->written++;
}

// Writes the next finished rows of one component, up to four at once.
static void write_plane(so_scaler *s, u32 count) {
    u8 *out = s->out + s->written * s->pitch;
    const so_axis x = s->x;
    const float *r[4];
    for (u32 i = 0; i < 4; i++) r[i] = ring_row(s, s->written + SO_MIN(i, count - 1));
    turn_rows(s->columns, r, s->width);
    for (u32 i = 0; i < x.to; i += 4) {
        u32 left = SO_MIN(x.to - i, 4u);
        f32x4 v[4];
        for (u32 k = 0; k < 4; k++) v[k] = across(&x, s->columns, i + SO_MIN(k, left - 1));
        u8x16 b = f16_bytes(v[0], v[1], v[2], v[3]);
        b = __builtin_shufflevector(b, b, 0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15);
        u8 bytes[16];
        u16_store(bytes, b);
        for (u32 k = 0; k < count; k++) memcpy(out + k * s->pitch + i, bytes + (size_t)k * 4, left);
    }
    s->written += count;
}

// Used when nothing has to be scaled: only converts to bytes.
static void copy_plane(so_scaler *s, const float *rows, size_t stride, u32 count) {
    for (u8 *out = s->out + s->written * s->pitch; count--; out += s->pitch, rows += stride, s->written++) {
        u32 i = 0, n = s->x.to;
        for (; i + 16 <= n; i += 16) u16_store(out + i, f16_bytes(f4_load(rows + i), f4_load(rows + i + 4), f4_load(rows + i + 8), f4_load(rows + i + 12)));
        for (; i < n; i += 4) put_bytes(out + i, f16_bytes(f4_load(rows + i), f4(0), f4(0), f4(0)), SO_MIN(n - i, 4u));
    }
}

void so_scaler_rows(so_scaler *s, u32 y, const float *rows, size_t stride, u32 count) {
    u32 from = s->y.from + s->seen;
    if (y + count <= from || s->seen == s->y.count) return;
    rows += (from - y) * stride;
    u32 y0 = s->seen, y1 = SO_MIN(y0 + (y + count - from), s->y.count);
    s->seen = y1;
    if (s->lanes == 1 && !s->x.weight && !s->y.weight) { copy_plane(s, rows, stride, y1 - y0); return; }
    for (u32 i = s->done; i < s->y.to; i++) {
        so_span span = s->y.span ? s->y.span[i] : (so_span){ i, 1 };
        if (span.first >= y1) break;
        u32 end = span.first + span.count, low = SO_MAX(span.first, y0), high = SO_MIN(end, y1);
        const float one = 1, *w = s->y.weight ? s->y.weight + (size_t)i * s->y.most : &one;
        if (high > low) add_rows(ring_row(s, i), low == span.first, rows + (low - y0) * stride, stride, w + (low - span.first), high - low, s->width);
        if (high == end) {
            s->done = i + 1;
            u32 ready = s->done - s->written;
            if (s->lanes == 4) write_pixels(s);
            else if (ready == 4 || s->done == s->y.to) write_plane(s, ready);
        }
    }
}

// ---- Rows of bytes ----
bool so_shrinker_open(so_shrinker *s, u32 left, u32 top, u32 wide, u32 high, u32 to_wide, u32 to_high, u8 *out) {
    u32 block = SO_MIN(wide / to_wide, high / to_high) / 2;
    *s = (so_shrinker){ .left = left, .wide = wide, .top = top, .high = high, .block = SO_MIN(SO_MAX(block, 1u), 256u) };
    double b = s->block;
    if (!so_scaler_open(&s->s, 4, 0, wide / b, 0, high / b, to_wide, to_high, out)) return false;
    s->row = so_alloc((size_t)s->s.width + 4, sizeof(float));
    if (s->block > 1) s->sum = so_alloc((size_t)wide * 4 + 16, sizeof *s->sum);
    if (s->row && (s->sum || s->block == 1)) return true;
    so_shrinker_close(s);
    return false;
}

void so_shrinker_close(so_shrinker *s) {
    so_scaler_close(&s->s);
    so_free(s->sum);
    so_free(s->row);
    *s = (so_shrinker){ 0 };
}

static inline f32x4 bytes_f4(const u8 *p) { return (f32x4){ p[0], p[1], p[2], p[3] }; }

void so_shrinker_row(so_shrinker *s, const u8 *rgba) {
    u32 b = s->block, n = s->wide;
    if (s->seen == s->high) return;
    s->seen++;
    if (b == 1) {
        for (u32 i = 0; i < n; i++) f4_store(s->row + (size_t)i * 4, bytes_f4(rgba + (size_t)i * 4));
        so_scaler_rows(&s->s, s->seen - 1, s->row, s->s.width, 1);
        return;
    }
    u16 *sum = s->sum;
    if (s->added) for (size_t i = 0; i < (size_t)n * 4; i++) sum[i] = (u16)(sum[i] + rgba[i]);
    else for (size_t i = 0; i < (size_t)n * 4; i++) sum[i] = rgba[i];
    if (++s->added < b && s->seen < s->high) return;
    float *row = s->row;
    for (u32 x = 0; x < n; x += b, row += 4, sum += (size_t)b * 4) {
        u32 m = SO_MIN(b, n - x);
        u32 v[4] = { 0 };
        for (u32 k = 0; k < m; k++) for (u32 c = 0; c < 4; c++) v[c] += sum[k * 4 + c];
        f4_store(row, (f32x4){ (float)v[0], (float)v[1], (float)v[2], (float)v[3] } * f4(1.0f / (float)(m * s->added)));
    }
    s->added = 0;
    so_scaler_rows(&s->s, (s->seen - 1) / b, s->row, s->s.width, 1);
}
