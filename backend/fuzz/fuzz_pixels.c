// Compares every fast loop of the picture code with a slow, plain one written from its definition. The first byte
// chooses the loop; the rest is its input.
#include "../src/image_jpeg.c"
#define decoder png_decoder
#define size_of png_size_of
#include "../src/image_png.c"
#undef decoder
#undef size_of
#include "../src/image_scale.c"
#define eight write_eight
#define size_of write_size_of
#include "../src/image_write.c"
#undef eight
#undef size_of
#include <stdio.h>
#include <stdlib.h>
#define MUST(ok, ...)                                                                                                                                          \
    do {                                                                                                                                                       \
        if (!(ok)) {                                                                                                                                           \
            fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok);                                                                                            \
            fprintf(stderr, __VA_ARGS__);                                                                                                                      \
            fputc('\n', stderr);                                                                                                                               \
            abort();                                                                                                                                           \
        }                                                                                                                                                      \
    } while (0)

static const u8 *in, *in_end;
static u32 next(void) { return in < in_end ? *in++ : 0; }
static double wave_of(u32 k, u32 x, u32 n) { return cos((2 * x + 1) * k * 3.14159265358979323846 / (2 * n)) * (k ? 0.5 : sqrt(0.125)); }

// Blocks of coefficients to samples, at n/8 of the size.
static void test_idct(void) {
    static decoder d;
    static component c;
    static float out[8 * 16];
    c = (component){ .n = 1 + next() % 8, .stride = 16 };
    u32 mode = next(), used = 1;
    i16 block[64] = { 0 };
    double sum = 0;
    for (u32 k = 0; k < 64; k++) d.quant[0][k] = (u16)(1 + next() * (mode & 1 ? 1 : 256));
    scales_make(&d, &c);
    c.flat = d.quant[0][0] / 8.0f;
    for (u32 k = 0; k < 64 && in < in_end; k++) {
        u32 p = so_jpeg_place[k];
        block[p] = (i16)(mode & 2 ? (i8)next() : (i16)(next() << 8 | next()));
        if (!block[p]) continue;
        used = SO_MAX(used, SO_MAX(p / 8, p % 8) + 1);
        sum += fabs((double)block[p] * d.quant[0][k]);
    }
    if (c.n == 1) used = 1; // the decoder never reads more than the first coefficient of these
    for (u32 i = 0; i < SO_LEN(out); i++) out[i] = 0;
    block_out(&c, block, used, out);
    for (u32 y = 0; y < c.n; y++) for (u32 x = 0; x < c.n; x++) {
        double v = 128;
        for (u32 k = 0; k < 64; k++) {
            u32 a = so_jpeg_place[k] / 8, b = so_jpeg_place[k] % 8;
            if (a < c.n && b < c.n) v += (double)block[a * 8 + b] * d.quant[0][k] * wave_of(a, x, c.n) * wave_of(b, y, c.n);
        }
        MUST(fabs(v - (double)out[y * 16 + x]) <= 0.005 + 4e-6 * sum, "n %u at %u,%u: %f, not %f", c.n, x, y, (double)out[y * 16 + x], v);
    }
}

// Samples to coefficients.
static void test_dct(void) {
    float s[64], divide[64];
    u32 q[64];
    i16 out[64];
    static const float aan[8] = { 1, 1.387039845f, 1.306562965f, 1.175875602f, 1, 0.785694958f, 0.541196100f, 0.275899379f };
    for (u32 k = 0; k < 64; k++) { u32 p = so_jpeg_place[k]; q[k] = 1 + next() % 255; divide[p] = 1 / ((float)q[k] * aan[p / 8] * aan[p % 8] * 8); }
    for (u32 i = 0; i < 64; i++) s[i] = (float)next() - 128;
    u64 there = block_in(s, 8, divide, out);
    for (u32 k = 0; k < 64; k++) {
        double v = 0;
        for (u32 y = 0; y < 8; y++)
            for (u32 x = 0; x < 8; x++) v += (double)s[y * 8 + x] * wave_of(so_jpeg_place[k] / 8, x, 8) * wave_of(so_jpeg_place[k] % 8, y, 8);
        MUST(fabs(v / q[k] - out[k]) < 0.501 && (there >> k & 1) == (out[k] != 0), "coefficient %u: %d, not %f", k, out[k], v / q[k]);
    }
}

static double share_of(double a, double b) { return floor(a * b / 255 + 0.5); }
static double limit(double v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void test_colours(void) {
    static decoder d;
    u8 c[4 * 24 + 32] = { 0 }, out[24 * 4 + 32];
    u32 kind = next() % 6, wide = 1 + next() % 24;
    d.colours = (__typeof__(d.colours))kind;
    for (u32 i = 0; i < 4 * wide; i++) c[i] = (u8)next();
    colour_row(&d, c, out, wide);
    for (u32 i = 0; i < wide; i++) {
        double a = c[i], b = c[wide + i], e = c[2 * wide + i], k = c[3 * wide + i], v[3] = { a, b, e }, slack = 0;
        if (kind == GREY) v[1] = v[2] = a;
        if (kind == YCC || kind == YCCK) {
            v[0] = limit(a + 1.402 * (e - 128));
            v[1] = limit(a - 0.344136286 * (b - 128) - 0.714136286 * (e - 128));
            v[2] = limit(a + 1.772 * (b - 128));
            slack = 1;
        }
        for (u32 j = 0; j < 3; j++) {
            if (kind == CMYK) v[j] = share_of(255 - v[j], 255 - k);
            if (kind == CMYK_TURNED) v[j] = share_of(v[j], k);
            if (kind == YCCK) { v[j] = share_of(255 - v[j], k); slack = 2; }
            MUST(fabs(v[j] - out[i * 4 + j]) <= slack, "colours %u, pixel %u, %u: %u, not %f", kind, i, j, out[i * 4 + j], v[j]);
        }
        MUST(out[i * 4 + 3] == 255, "alpha");
    }
}

static double spline(double x) {
    x = fabs(x);
    if (x < 1) return ((13.0 / 11 * x - 453.0 / 209) * x - 3.0 / 209) * x + 1;
    if (x < 2) { x -= 1; return ((-6.0 / 11 * x + 270.0 / 209) * x - 156.0 / 209) * x; }
    if (x < 3) { x -= 2; return ((1.0 / 11 * x - 45.0 / 209) * x + 26.0 / 209) * x; }
    return 0;
}
// Computes one output sample from from[count], which lies at places start to start + length of the picture.
static double sample(const double *from, u32 count, u32 step, double start, double length, u32 to, u32 i) {
    double wide = length / to, centre = start + (i + 0.5) * wide - 0.5, sum = 0, all = 0;
    wide = wide < 1 ? 1 : wide;
    for (u32 k = 0; k < count; k++) { double w = spline((k - centre) / wide); sum += w; all += w * from[(size_t)k * step]; }
    return all / sum;
}

#define SIDE 72u
static double plain_in[SIDE * SIDE * 4], half[SIDE * SIDE * 4];
// Checks a part of wide * high samples (pitch apart) that was scaled to to_wide * to_high.
static void compare(
    const u8 *out, size_t row, u32 step, u32 lane, u32 pitch, u32 wide, u32 high, double x0, double xn, double y0, double yn, u32 to_wide, u32 to_high) {
    for (u32 y = 0; y < high; y++)
        for (u32 i = 0; i < to_wide; i++) half[y * to_wide + i] = sample(plain_in + (size_t)y * pitch + lane, wide, step, x0, xn, to_wide, i);
    for (u32 i = 0; i < to_wide; i++) for (u32 k = 0; k < to_high; k++) {
        double v = limit(sample(half + i, high, to_wide, y0, yn, to_high, k));
        u32 got = out[k * row + i * step + lane];
        MUST(fabs(v - got) < 0.8, "%u,%u of %u,%u from %u,%u: %u, not %f", i, k, to_wide, to_high, wide, high, got, v);
    }
}

static void test_plane(void) { // a part of one component, whose edges do not always fall on whole samples
    u32 wide = 1 + next() % SIDE, high = 1 + next() % SIDE, to_wide = 1 + next() % 40, to_high = 1 + next() % 40, at_once = 1 + next() % 16;
    double x0 = wide > 2 ? (next() % 8) / 8.0 : 0, y0 = high > 2 ? (next() % 8) / 8.0 : 0, xn = wide - x0 - (wide > 2 ? (next() % 8) / 8.0 : 0),
           yn = high - y0 - (high > 2 ? (next() % 8) / 8.0 : 0);
    static float rows[SIDE][SIDE + 8];
    static u8 out[40 * 40 * 4 + 16];
    for (u32 y = 0; y < high; y++) for (u32 x = 0; x < wide; x++) { float v = (float)(next() * 2) - 128; rows[y][x] = v; plain_in[y * wide + x] = (double)v; }
    so_scaler s;
    MUST(so_scaler_open(&s, 1, x0, xn, y0, yn, to_wide, to_high, out), "memory");
    MUST(s.x.from == 0 && s.y.from == 0 && s.x.count <= wide && s.y.count <= high, "%u %u of %u %u", s.x.count, s.y.count, wide, high);
    for (u32 y = 0; y < high; y += at_once) so_scaler_rows(&s, y, rows[y], SIDE + 8, SO_MIN(at_once, high - y));
    compare(out, (size_t)to_wide * 4, 1, 0, wide, s.x.count, s.y.count, x0, xn, y0, yn, to_wide, to_high);
    so_scaler_close(&s);
}

static void test_shrink(void) { // of bytes: squares are averaged first
    u32 wide = 1 + next() % SIDE, high = 1 + next() % SIDE, side = 1 + next() % 40, least = SO_MIN(wide, high);
    static u8 rgba[SIDE * SIDE * 4];
    for (u32 i = 0; i < wide * high * 4; i++) rgba[i] = i % 4 == 3 ? 255 : (u8)next();
    so_image from = { wide, high, rgba }, to;
    MUST(!so_image_shrink(&from, side, &to), "memory");
    side = SO_MIN(side, least);
    u32 b = SO_MAX(least / side / 2, 1u), n = (least + b - 1) / b, left = (wide - least) / 2, top = (high - least) / 2;
    memset(plain_in, 0, sizeof plain_in);
    for (u32 y = 0; y < least; y++) for (u32 x = 0; x < least; x++) for (u32 c = 0; c < 4; c++) {
        u32 bw = SO_MIN(b, least - x / b * b), bh = SO_MIN(b, least - y / b * b);
        plain_in[(y / b * n + x / b) * 4 + c] += (double)rgba[((top + y) * wide + left + x) * 4 + c] / (bw * bh);
    }
    for (u32 c = 0; c < 4; c++) compare(to.rgba, (size_t)side * 4, 4, c, n * 4, n, n, 0, (double)least / b, 0, (double)least / b, side, side);
    so_free(to.rgba);
}

static void test_unfilter(void) {
    u8 row[200], above[200], plain[200];
    u32 filter = next() % 6, size = 1 + next() % 8, n = 1 + next() % 180;
    for (u32 i = 0; i < 200; i++) { row[i] = i < n ? (u8)next() : 0xee; above[i] = (u8)next(); }
    for (u32 i = 0; i < n; i++) {
        i32 a = i >= size ? plain[i - size] : 0, b = above[i], c = i >= size ? above[i - size] : 0, p = a + b - c, pa = abs(p - a), pb = abs(p - b),
            pc = abs(p - c);
        i32 guess = filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : filter == 4 ? pa <= pb && pa <= pc ? a : pb <= pc ? b : c : 0;
        plain[i] = (u8)(row[i] + guess);
    }
    unfilter(filter, row, above, n, size);
    MUST(!memcmp(row, plain, n), "filter %u, pixels of %u, %u bytes", filter, size, n);
    for (u32 i = n; i < 200; i++) MUST(row[i] == 0xee, "wrote past the end");
}

// Huffman codes, read one bit at a time.
static u8 loose[4096];
static size_t loose_bits, loose_at;
static u32 bit(void) { u32 v = loose_at < loose_bits ? loose[loose_at / 8] >> (7 - loose_at % 8) & 1 : 0; loose_at++; return v; }
static void test_codes(void) {
    static table t;
    static u8 counts[16], symbols[256];
    u32 total = 0, want = next() % 64;
    for (u32 i = 0; i < 16; i++) total += counts[i] = (u8)(next() % 32);
    if (total > 256) return;
    for (u32 i = 0; i < total; i++) symbols[i] = (u8)next();
    table_make(&t, counts, symbols, total);
    if (!t.there) return;
    bits b = { .at = in, .end = in_end };
    loose_at = loose_bits = 0;
    for (const u8 *p = in; p < in_end && loose_bits < sizeof loose * 8; p++) {
        if (*p == 0xff && (p + 1 == in_end || p[1])) break;
        loose[loose_bits / 8] = *p;
        loose_bits += 8;
        if (*p == 0xff) p++;
    }
    for (u32 round = 0; round < 20 && !overrun(&b); round++) {
        i16 fast[65] = { 0 }, slow[65] = { 0 };
        if (round % 3) read_rest(&b, &t, want, fast); else pass_rest(&b, &t, 1);
        for (u32 k = 1; k < 64;) {
            u32 code = 0, first = 0, index = 0, length = 1, symbol = 256;
            for (; length <= 16; length++) {
                code = code << 1 | bit();
                if (code - first < counts[length - 1]) { symbol = symbols[index + code - first]; break; }
                index += counts[length - 1];
                first = (first + counts[length - 1]) << 1;
            }
            if (symbol == 256) break; // no such code
            u32 size = symbol & 15, run = symbol >> 4, v = 0;
            if (!size) { if (run != 15) break; k += 16; continue; }
            for (u32 i = 0; i < size; i++) v = v << 1 | bit();
            k += run;
            if (round % 3 && k <= want) slow[so_jpeg_place[k]] = (i16)(v >> (size - 1) ? (i32)v : (i32)v - (1 << size) + 1);
            k++;
        }
        fill(&b);
        u32 ahead = 0, held = (u32)(b.held >> 40);
        size_t at = loose_at;
        for (u32 i = 0; i < 24; i++) ahead = ahead << 1 | bit();
        loose_at = at;
        MUST(ahead == held, "round %u: not at the same place", round);
        for (u32 k = 1; k <= want; k++)
            MUST(fast[so_jpeg_place[k]] == slow[so_jpeg_place[k]], "round %u, coefficient %u: %d, not %d", round, k, fast[so_jpeg_place[k]],
                slow[so_jpeg_place[k]]);
    }
}

// Codes for any counts: at most 16 bits long, none the start of another, and the code of all ones unused.
static void test_lengths(void) {
    static code c;
    static u32 seen[257];
    u32 mode = next(), used = 0, a = 1, b = 1;
    for (u32 i = 0; i < 256; i++) {
        u32 v = next();
        // Each count is the sum of the two before: this gives the longest codes possible.
        if (mode & 1) { seen[i] = v < 40 ? b : 0; if (v < 40 && b < 100000000) { u32 t = a + b; a = b; b = t; } }
        else seen[i] = v & 1 ? 1u << (v >> 4) : 0;
        used += seen[i] > 0;
    }
    if (!used) return;
    static u32 was[257];
    memcpy(was, seen, sizeof was);
    code_make(&c, seen);
    MUST(c.used == used, "%u codes, not %u", c.used, used);
    u32 taken = 0;
    for (u32 i = 0, last = 0; i < used; i++) { // in the order of the file, from the left
        u32 s = c.symbols[i], length = c.length[s];
        MUST(was[s] && length >= last && length && length <= 16, "symbol %u: %u bits", s, length);
        MUST((u32)c.bits[s] << (16 - length) == taken, "symbol %u: not where the last one ends", s);
        taken += 1u << (16 - length);
        last = length;
    }
    MUST(taken < 65536, "no room for ones only");
}

int LLVMFuzzerTestOneInput(const u8 *p, size_t n) {
    static void (*const tests[8])(void) = { test_idct, test_dct, test_colours, test_plane, test_shrink, test_unfilter, test_codes, test_lengths };
    if (!n) return 0;
    in = p + 1;
    in_end = p + n;
    tests[p[0] % 8]();
    return 0;
}
