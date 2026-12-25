// Decodes JPEG, and is made for covers that are drawn much smaller than they are:
// - Each component is decoded at n/8 of its size (n from 1 to 8), the smallest that leaves the filter something to do.
//   Its samples go straight into the small picture and are never all in memory.
// - Of progressive files, only the coefficients that this needs are kept, and scans that make no visible difference at
//   this size are skipped.
// - A file that is damaged or cut off is shown as far as it goes, and the rest is black.
// It reads sequential and progressive files with Huffman codes, 8 bits, and 1, 3 or 4 components with any sampling. It
// does not read arithmetic codes, 12 bits or lossless files.
#include "image_in.h"
#include <math.h>

#define LOOK 10             // bits looked up at once
#define MOST_SCANS 256u
// A scan is not worth reading when the squared error without it is below this. The error compared with it is an upper
// bound: the true one is far smaller, and the smaller n is, the more of it the filter removes.
#define FINE_ENOUGH(n) ((n) < 8 ? 128.0f / (float)((n) * (n)) : 0)
// The most blocks visited in all scans of a progressive file. A real file of 100 million pixels has about 25 million.
#define MOST_VISITS 64000000u

const u8 so_jpeg_place[64 + 16] = {
    0, 8, 1, 2, 9, 16, 24, 17, 10, 3, 4, 11, 18, 25, 32, 40, 33, 26, 19, 12, 5, 6, 13, 20, 27, 34, 41, 48, 56, 49, 42, 35,
    28, 21, 14, 7, 15, 22, 29, 36, 43, 50, 57, 58, 51, 44, 37, 30, 23, 31, 38, 45, 52, 59, 60, 53, 46, 39, 47, 54, 61, 62, 55, 63,
    64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64 // where a damaged file may go: past the end of the block
};
// For each n: the last coefficient, in file order, that lies inside n * n.
static const u8 last_wanted[9] = { 0, 0, 4, 12, 24, 39, 51, 59, 63 };

// The Huffman codes of a file. look says what the next LOOK bits mean; 0: the code is longer, or there is no such code.
//   bits 0-4    length of the code and of the number after it
//   bits 5-8    length of that number
//   bits 9-15   how many places to go on in the block (64: to its end)
//   bits 16-31  the number if it lies within the LOOK bits, otherwise 0; for codes without a number, the run
// pass is for skipping coefficients that nobody needs, as many codes at a time as fit in LOOK bits. Bits 0-4 are the
// length of these codes, bits 8-15 how many places to go on. It is only for places before 32: all codes but the last go
// on by 32 places at most, so only the last one can reach the end of the block.
typedef struct table { u32 look[1 << LOOK]; u16 pass[1 << LOOK]; u32 limit[17]; i32 first[17]; u8 symbol[256]; bool there; } table;

typedef struct bits {
    u64 held;               // the next bit is the highest one
    u32 count;              // bits held
    u32 past;               // how many of them are zeros added after the end of the data
    const u8 *at, *end;
} bits;

typedef struct component {
    u8 id, h, v, quant;
    i32 before;             // DC of the previous block
    u32 wide, high;         // blocks that hold picture
    u32 n, want;            // output samples along a block; the last coefficient needed, in file order
    u64 inside;             // bit k: whether coefficient k is inside n * n
    float black;
    float flat;             // what a DC coefficient of 1 adds to every sample
    float scale[64];        // for each coefficient, laid out as in so_jpeg_place
    float wave[8][8];
    u32 left, top, right, bottom; // the blocks needed
    so_scaler to;
    float *strip;           // the samples of a few rows of blocks, passed to the scaler when it is full
    u32 room, filled;       // rows that fit in strip, and rows in it
    size_t stride;
    i16 *kept;              // progressive: n * n coefficients for each block needed
    u64 *seen;              // progressive: for each block, a bit for every coefficient that is not 0
    u8 slot[64];            // progressive: where a coefficient goes in kept
    bool finer, complete;   // finer: scans that refine coefficients are read; complete: all samples are made
} component;

// One scan: its components, the range of coefficients, and which bits of them it holds.
typedef struct scan { u8 count, index[4], table[4], from, to, high, low; bool skip; } scan;

typedef struct decoder {
    const u8 *at, *end;     // the data of the scan being read
    table dc[4], ac[4];
    u16 quant[4][64];       // in file order
    component c[4];
    u32 count, across, down, interval; // components, MCUs in a row, rows of MCUs, MCUs between restarts
    enum { GREY, RGB, YCC, CMYK, CMYK_TURNED, YCCK } colours;
    bool progressive, adobe, jfif, any;
    const bool *stop;
    bool given_up;          // stop was true
    u8 transform;           // the colour transform given by the Adobe marker
    scan scans[MOST_SCANS]; // progressive: all scans, listed before the first one is read
    u32 scans_there, scans_read, visits;
    // For coefficient k: how many rows and columns of a block the coefficients up to k take up.
    u8 used_for[64 + 16];
} decoder;

static u32 up(u32 a, u32 b) { return (a + b - 1) / b; }
static bool give_up(decoder *d) { return d->given_up = d->given_up || so_stopped(d->stop); }

// ---- Bits ----
// bits is passed by value, so that the compiler can keep it in registers.
static bits fill_slowly(bits b) {
    while (b.count <= 56) {
        u64 v = 0;
        if (b.at < b.end && *b.at != 0xff) v = *b.at++;
        else if (b.end - b.at > 1 && b.at[1] == 0) { v = 0xff; b.at += 2; }
        else b.past += 8; // a marker or the end
        b.held |= v << (56 - b.count);
        b.count += 8;
    }
    return b;
}
static inline void fill(bits *b) { // at least 56 bits are held after this
    if (b->end - b->at >= 8) {
        u64 v = so_b64(b->at);
        if (!((~v - 0x0101010101010101u) & v & 0x8080808080808080u)) { // no byte is 0xff
            b->held |= v >> b->count;
            b->at += (63 - b->count) >> 3;
            b->count |= 56;
            return;
        }
    }
    *b = fill_slowly(*b);
}
static inline void drop(bits *b, u32 n) { b->held <<= n; b->count -= n; }
static inline u32 take(bits *b, u32 n) { u32 v = (u32)(b->held >> 1 >> (63 - n)); drop(b, n); return v; } // n up to 32, may be 0
static inline i32 number(u32 v, u32 size) { return (i32)(v >> (size - 1) ? v : v - (1u << size) + 1); } // size 1 to 15

// The entry of table.look for a symbol whose code has this length, without the number
static u32 meaning(u32 symbol, u32 length) {
    u32 size = symbol & 15, run = symbol >> 4;
    return (length + size) | size << 5 | (size ? run + 1 : run == 15 ? 16 : 64) << 9 | (size ? 0 : run << 16);
}
static inline u32 length_of(u32 m) { return m & 31; }
static inline u32 size_of(u32 m) { return m >> 5 & 15; }
static inline u32 step_of(u32 m) { return m >> 9 & 127; }

static void table_make(table *t, const u8 *counts, const u8 *symbols, u32 total) {
    memset(t, 0, sizeof *t);
    memcpy(t->symbol, symbols, total);
    for (u32 length = 1, code = 0, k = 0; length <= 16; length++, code <<= 1) {
        t->first[length] = (i32)k - (i32)code;
        for (u32 i = 0; i < counts[length - 1]; i++, k++, code++) {
            if (code >> length) return; // more codes than fit in this length
            if (length > LOOK) continue;
            u32 m = meaning(symbols[k], length), size = size_of(m), spare = LOOK - length, at = code << spare;
            for (u32 j = 0; j < 1u << spare; j++) t->look[at + j] = size && size <= spare ? m | (u32)number(j >> (spare - size), size) << 16 : m;
        }
        t->limit[length] = code << (16 - length);
    }
    for (u32 i = 0; i < 1 << LOOK; i++) {
        u32 length = 0, step = 0;
        while (length < LOOK && step <= 32) {
            u32 m = t->look[i << length & ((1 << LOOK) - 1)], code = length_of(m) - size_of(m);
            if (!m || length + code > LOOK) break; // the number may lie partly outside, but not the code
            length += length_of(m);
            step += step_of(m);
        }
        t->pass[i] = (u16)(length | step << 8);
    }
    t->there = true;
}

// Finds a code of more than LOOK bits.
static u32 long_code(const table *t, u64 held) {
    u32 v = (u32)(held >> 48);
    for (u32 length = LOOK + 1; length <= 16; length++)
        if (v < t->limit[length]) return meaning(t->symbol[(u32)((i32)(v >> (16 - length)) + t->first[length]) & 255], length);
    return 16 | 64 << 9; // no such code: damaged
}
static inline u32 next_code(const table *t, const bits *b) {
    u32 m = t->look[b->held >> (64 - LOOK)];
    return __builtin_expect(m != 0, 1) ? m : long_code(t, b->held);
}

// ---- Blocks to samples ----
// Computes the scale of each coefficient, and the waves (cosines) for n samples as wave[frequency][sample]. For n = 8
// the fast method of Arai, Agui and Nakajima is used instead of the waves; its factors are part of the scales.
static void scales_make(const decoder *d, component *c) {
    static const float aan[8] = { 1, 1.387039845f, 1.306562965f, 1.175875602f, 1, 0.785694958f, 0.541196100f, 0.275899379f };
    for (u32 k = 0; k < 64; k++) {
        u32 a = so_jpeg_place[k] / 8, b = so_jpeg_place[k] % 8;
        float q = d->quant[c->quant][k];
        c->scale[so_jpeg_place[k]] = a >= c->n || b >= c->n ? 0 : c->n == 8 ? q * aan[a] * aan[b] / 8 : q;
    }
    for (u32 k = 0; k < 8; k++) for (u32 x = 0; x < 8; x++)
        c->wave[k][x] = k < c->n && x < c->n ? (float)(cos((2 * x + 1) * k * 3.14159265358979323846 / (2 * c->n)) * (k ? 0.5 : 0.35355339059327376220)) : 0;
}

static inline f32x4 scaled(const i16 *c, const float *scale) {
    i16x4 v;
    memcpy(&v, c, 8);
    return __builtin_convertvector(v, f32x4) * f4_load(scale);
}

// Computes n samples of four columns at once, from the `used` lowest frequencies.
static inline void waves(const float w[8][8], u32 n, u32 used, const f32x4 *in, f32x4 *out) {
    for (u32 y = 0; y < (n + 1) / 2; y++) { // even waves are symmetric, odd ones change sign
        f32x4 even = in[0] * f4(w[0][y]), odd = in[1] * f4(w[1][y]);
        for (u32 k = 2; k < used; k += 2) even += in[k] * f4(w[k][y]);
        for (u32 k = 3; k < used; k += 2) odd += in[k] * f4(w[k][y]);
        out[y] = even + odd;
        out[n - 1 - y] = even - odd;
    }
}

static void to_small(const component *c, u32 n, u32 used, const i16 *block, float *out) { // n up to 4
    f32x4 a[4] = { 0 }, b[4] = { 0 };
    for (u32 k = 0; k < used; k++) a[k] = scaled(block + (size_t)k * 8, c->scale + (size_t)k * 8);
    a[0][0] += 1024;
    waves(c->wave, n, used, a, b);
    turn4(b);
    waves(c->wave, n, used, b, a);
    for (u32 y = 0; y < n; y++, out += c->stride) f4_store(out, a[y]);
}

static void to_middle(const component *c, u32 n, u32 used, const i16 *block, float *out) { // n from 5 to 7
    f32x4 a[8], b[8] = { 0 }, e[8] = { 0 }, f[8];
    for (u32 k = 0; k < used; k++) {
        a[k] = scaled(block + (size_t)k * 8, c->scale + (size_t)k * 8);
        f[k] = scaled(block + (size_t)k * 8 + 4, c->scale + (size_t)k * 8 + 4);
    }
    a[0][0] += 1024;
    waves(c->wave, n, used, a, b);
    waves(c->wave, n, used, f, e);
    turn4(b); turn4(b + 4); turn4(e); turn4(e + 4);
    for (u32 k = 0; k < 4; k++) { f32x4 t = b[k + 4]; b[k + 4] = e[k]; e[k] = t; } // b: samples 0 to 3 of each column, e: 4 to 7
    waves(c->wave, n, used, b, a);
    memcpy(f, e, sizeof f);
    waves(c->wave, n, used, f, e);
    for (u32 y = 0; y < n; y++, out += c->stride) { f4_store(out, a[y]); f4_store(out + 4, e[y]); }
}

// The inverse transform of Arai, Agui and Nakajima, on four columns at once
static inline void eight(f32x4 v[8]) {
    f32x4 a = v[0] + v[4], b = v[0] - v[4], c = v[2] + v[6], d = (v[2] - v[6]) * f4(1.414213562f) - c;
    f32x4 e0 = a + c, e3 = a - c, e1 = b + d, e2 = b - d;
    f32x4 p = v[5] + v[3], q = v[5] - v[3], r = v[1] + v[7], s = v[1] - v[7], t = (q + s) * f4(1.847759065f);
    f32x4 o0 = r + p, o1 = t - q * f4(2.613125930f) - o0, o2 = (r - p) * f4(1.414213562f) - o1, o3 = t - s * f4(1.082392200f) - o2;
    v[0] = e0 + o0; v[7] = e0 - o0; v[1] = e1 + o1; v[6] = e1 - o1; v[2] = e2 + o2; v[5] = e2 - o2; v[3] = e3 + o3; v[4] = e3 - o3;
}

static void to_eight(const component *c, const i16 *block, float *out) {
    f32x4 a[8], b[8];
    for (u32 k = 0; k < 8; k++) {
        a[k] = scaled(block + (size_t)k * 8, c->scale + (size_t)k * 8);
        b[k] = scaled(block + (size_t)k * 8 + 4, c->scale + (size_t)k * 8 + 4);
    }
    a[0][0] += 128;
    eight(a);
    eight(b);
    turn4(a); turn4(a + 4); turn4(b); turn4(b + 4);
    for (u32 k = 0; k < 4; k++) { f32x4 t = a[k + 4]; a[k + 4] = b[k]; b[k] = t; }
    eight(a);
    eight(b);
    for (u32 y = 0; y < 8; y++, out += c->stride) { f4_store(out, a[y]); f4_store(out + 4, b[y]); }
}

// May write up to 3 samples too many on the right. They belong to the next block, or to the 8 spare samples at the end of a row.
static inline void block_fill(const component *c, float value, float *out) {
    if (c->n == 1) { *out = value; return; }
    for (u32 y = 0; y < c->n; y++, out += c->stride) for (u32 x = 0; x < c->n; x += 4) f4_store(out + x, f4(value));
}

// used: all coefficients that are not 0 lie in this many rows and columns.
static void block_out(const component *c, const i16 *block, u32 used, float *out) {
    u32 n = c->n;
    if (used == 1) block_fill(c, block[0] * c->flat + 128, out);
    else if (n == 8) to_eight(c, block, out);
    else if (n == 2) to_small(c, 2, 2, block, out);
    else if (n == 3) to_small(c, 3, SO_MIN(used, 3u), block, out);
    else if (n == 4) to_small(c, 4, SO_MIN(used, 4u), block, out);
    else to_middle(c, n, SO_MIN(used, n), block, out);
}

// ---- Sequential files ----
// Reads the DC coefficient of a block, as the difference from the previous block.
static inline i32 read_first_one(bits *b, const table *t) {
    fill(b);
    u32 m = next_code(t, b), size = size_of(m);
    drop(b, length_of(m) - size);
    return size ? number(take(b, size), size) : 0;
}

// Skips the coefficients of a block from place k on.
static inline void pass_rest(bits *b, const table *t, u32 k) {
    while (k < 64) {
        if (b->count < 32) fill(b);
        u32 m = k < 32 ? t->pass[b->held >> (64 - LOOK)] : 0;
        if (m) { k += m >> 8; drop(b, m & 31); continue; }
        m = next_code(t, b);
        k += step_of(m);
        drop(b, length_of(m));
    }
}

// Reads the coefficients up to `want`, perhaps a few more, and skips the rest. Returns the last one that is not 0.
static inline u32 read_rest(bits *b, const table *t, u32 want, i16 block[65]) {
    u32 k = 1, last = 0;
    while (k <= want) {
        if (b->count < 32) fill(b);
        u32 m = next_code(t, b), size = size_of(m), length = length_of(m);
        i32 v = (i32)m >> 16;
        k += step_of(m);
        if (size) {
            if (!v) v = number((u32)(b->held << (length - size) >> (64 - size)), size);
            block[so_jpeg_place[last = k - 1]] = (i16)v;
        }
        drop(b, length);
    }
    pass_rest(b, t, k);
    return last;
}

// ---- Progressive files ----
// The first DC scan holds the high bits of each coefficient, and every later one adds a bit.
static inline i16 read_dc(bits *b, component *c, const table *t, const scan *s, i16 before) {
    if (s->high) { fill(b); return (i16)(before | (i32)take(b, 1) << s->low); }
    c->before = (i16)(c->before + read_first_one(b, t));
    return (i16)(c->before * (1 << s->low));
}

// Reads the coefficients of a block for the first time. Returns how many of the next blocks have nothing in this scan.
static inline u32 read_first(bits *b, const component *c, const table *t, const scan *s, i16 *kept, u64 *seen) {
    for (u32 k = s->from; k <= s->to;) {
        fill(b);
        u32 m = next_code(t, b), size = size_of(m), run = m >> 16;
        drop(b, length_of(m) - size);
        if (size) {
            k += step_of(m) - 1;
            i32 v = number(take(b, size), size);
            if (k > s->to) return 0;
            if (c->inside >> k & 1) kept[c->slot[k]] = (i16)(v * (1 << s->low));
            *seen |= (u64)1 << k++;
        } else if (run == 15) k += 16;
        else return (1u << run) - 1 + take(b, run);
    }
    return 0;
}

// Reads one more bit for each coefficient from `from` up to but not including `to` that is not 0.
static inline void refine(bits *b, const component *c, u32 low, i16 *kept, u64 seen, u32 from, u32 to) {
    if (to < 64) seen &= ((u64)1 << to) - 1;
    seen = from < 64 ? seen >> from << from : 0;
    while (seen) {
        u32 n = SO_MIN((u32)__builtin_popcountll(seen), 32u);
        fill(b);
        for (u32 v = take(b, n); n--; seen &= seen - 1) {
            u32 k = (u32)__builtin_ctzll(seen);
            if (!(v >> n & 1) || !(c->inside >> k & 1)) continue;
            i16 *q = kept + c->slot[k];
            *q = (i16)(*q + (*q > 0 ? 1 << low : -(1 << low)));
        }
    }
}

// Refines the coefficients of a block, and reads those that become non-zero in this scan. run: the number of blocks,
// this one included, in which no new coefficients come. Returns the same number for the next block.
static u32 read_finer(bits *b, const component *c, const table *t, const scan *s, i16 *kept, u64 *seen, u32 run) {
    u32 k = s->from, end = s->to + 1u;
    while (!run && k < end) {
        fill(b);
        u32 m = next_code(t, b), size = size_of(m), skip = size ? step_of(m) - 1 : m >> 16;
        drop(b, length_of(m) - size);
        i32 v = 0;
        if (size) v = take(b, 1) ? 1 << s->low : -(1 << s->low);
        else if (skip < 15) { run = (1u << skip) + take(b, skip); break; }
        // The new coefficient goes to the place after `skip` empty ones. Those on the way that are not empty get their next bit.
        u64 empty = ~*seen >> k << k;
        while (skip-- && empty) empty &= empty - 1;
        u32 at = empty ? SO_MIN((u32)__builtin_ctzll(empty), end) : end;
        refine(b, c, s->low, kept, *seen, k, at);
        if (v && at < end) { if (c->inside >> at & 1) kept[c->slot[at]] = (i16)v; *seen |= (u64)1 << at; }
        k = at + 1;
    }
    if (!run) return 0;
    refine(b, c, s->low, kept, *seen, k, end);
    return run - 1;
}

// Marks the scans to skip at this size. A scan that refines coefficients is skipped when they are already fine enough.
// One that is not skipped needs to know which coefficients are not 0, even outside n * n, so the scans before it have
// to be read as well.
static void choose_scans(decoder *d) {
    for (u32 i = 0; i < d->count; i++) {
        component *c = &d->c[i];
        float sum = 0;
        for (u32 k = 1; k <= c->want; k++) if (c->inside >> k & 1) sum += (float)d->quant[c->quant][k] * d->quant[c->quant][k];
        u32 to = c->want;
        for (u32 pass = 0; pass < 2; pass++) for (u32 k = 0; k < d->scans_there; k++) {
            scan *s = &d->scans[k];
            if (!s->from || s->index[0] != i) continue;
            // The mean squared error in the picture when this scan and the finer ones are not read.
            bool fine = s->high && sum * (float)(1u << 2 * s->high) / (3 * 64) < FINE_ENOUGH(c->n);
            if (pass) s->skip = fine || s->from > to;
            else if (s->high && !fine && s->from <= c->want) { to = SO_MAX(to, s->to); c->finer = true; }
        }
    }
}

// ---- Scans ----
// Goes to the restart marker with this number. Returns false when it is not there. If one of the next three comes
// first, the data in between is lost, and decoding goes on from there.
static bool restart(decoder *d, bits *b, u32 number) {
    *b = (bits){ .at = b->at, .end = b->end };
    for (u32 i = 0; i < d->count; i++) d->c[i].before = 0;
    while (b->end - b->at > 1) {
        const u8 *p = memchr(b->at, 0xff, (size_t)(b->end - b->at - 1));
        if (!p) break;
        b->at = p;
        if (p[1] == 0 || p[1] == 0xff) { b->at += p[1] ? 1 : 2; continue; }
        if (p[1] < 0xd0 || p[1] > 0xd7) return false;
        u32 ahead = (p[1] - number) & 7;
        if (ahead && ahead < 4) return false;
        b->at += 2;
        if (!ahead) return true;
    }
    b->at = b->end;
    return false;
}
static inline bool overrun(const bits *b) { return b->count < b->past; } // zeros were used that are not in the file

// Reads an MCU of a sequential file, or makes it black when it is lost. Blocks that nobody needs are read too, because
// the next one starts where they end. alone: the scan has only one component.
static inline void read_mcu(decoder *d, bits *b, const scan *s, bool alone, u32 mx, u32 my, bool lost) {
    for (u32 i = 0; i < s->count; i++) {
        component *c = &d->c[s->index[i]];
        const table *dc = &d->dc[s->table[i] >> 4], *ac = &d->ac[s->table[i] & 15];
        u32 h = alone ? 1 : c->h, v = alone ? 1 : c->v;
        for (u32 row = 0; row < v; row++) for (u32 k = 0; k < h; k++) {
            u32 bx = mx * h + k, by = my * v + row;
            float *out = bx >= c->left && bx < c->right && by >= c->top && by < c->bottom
                ? c->strip + (c->filled + row * c->n) * c->stride + (size_t)(bx - c->left) * c->n
                : NULL;
            if (lost) { if (out) block_fill(c, c->black, out); continue; }
            c->before = (i16)(c->before + read_first_one(b, dc));
            if (out && c->want) {
                i16 block[65] = { 0 };
                block[0] = (i16)c->before;
                block_out(c, block, d->used_for[read_rest(b, ac, c->want, block)], out);
                continue;
            }
            pass_rest(b, ac, 1);
            if (out) block_fill(c, (float)c->before * c->flat + 128, out);
        }
    }
}

// Counts `rows` new rows in the strip, which end just before row y. Passes the strip to the scaler when there is no
// room for as many again, or after the last ones.
static void hand_on(component *c, u32 y, u32 rows, bool last) {
    c->filled += rows;
    if (c->filled + rows <= c->room && !last) return;
    so_scaler_rows(&c->to, y - c->filled, c->strip + (c->to.x.from - c->left * c->n), c->stride, c->filled);
    c->filled = 0;
}

static void read_sequential(decoder *d, const scan *s) {
    bool alone = s->count == 1, lost = false;
    const component *one = &d->c[s->index[0]];
    u32 across = alone ? one->wide : d->across, down = 0, left = d->interval ? d->interval : UINT32_MAX, marker = 0;
    bits b = { .at = d->at, .end = d->end };
    for (u32 i = 0; i < s->count; i++) { const component *c = &d->c[s->index[i]]; down = SO_MAX(down, alone ? c->bottom : up(c->bottom, c->v)); }
    for (u32 my = 0; my < down; my++) {
        if (give_up(d)) return;
        for (u32 mx = 0; mx < across; mx++) {
            if (!left--) { lost = !restart(d, &b, marker++); left = d->interval - 1; }
            read_mcu(d, &b, s, alone, mx, my, lost);
            if (lost) continue;
            if (overrun(&b)) { lost = true; read_mcu(d, &b, s, alone, mx, my, true); } // the data ended inside this MCU
            else d->any = true;
        }
        for (u32 i = 0; i < s->count; i++) {
            component *c = &d->c[s->index[i]];
            u32 rows = (alone ? 1 : c->v) * c->n;
            hand_on(c, (my + 1) * rows, rows, my + 1 == down);
        }
    }
    d->at = b.at;
    for (u32 i = 0; i < s->count; i++) d->c[s->index[i]].complete = true;
}

// Where the coefficients of a block are kept; spare when the block is not needed.
static inline i16 *kept_at(const component *c, u32 bx, u32 by, i16 *spare) {
    if (bx < c->left || bx >= c->right || by < c->top || by >= c->bottom) return spare;
    return c->kept + ((size_t)(by - c->top) * (c->right - c->left) + (bx - c->left)) * c->n * c->n;
}

static void read_dc_scan(decoder *d, const scan *s) {
    bool alone = s->count == 1, lost = false;
    const component *one = &d->c[s->index[0]];
    u32 across = alone ? one->wide : d->across, down = alone ? one->high : d->down, left = d->interval ? d->interval : UINT32_MAX, marker = 0;
    bits b = { .at = d->at, .end = d->end };
    i16 spare[64];
    for (u32 my = 0; my < down; my++) for (u32 mx = 0; mx < across; mx++) {
        if (!mx && give_up(d)) return;
        if (!left--) { lost = !restart(d, &b, marker++); left = d->interval - 1; }
        for (u32 i = 0; i < s->count; i++) {
            component *c = &d->c[s->index[i]];
            const table *t = &d->dc[s->table[i] >> 4];
            u32 h = alone ? 1 : c->h, v = alone ? 1 : c->v;
            for (u32 row = 0; row < v; row++) for (u32 k = 0; k < h; k++) {
                i16 *kept = kept_at(c, mx * h + k, my * v + row, spare);
                if (!lost) kept[0] = read_dc(&b, c, t, s, kept == spare ? 0 : kept[0]);
                if ((lost || overrun(&b)) && !s->high) kept[0] = (i16)((c->black - 128) / c->flat);
            }
        }
        if (overrun(&b)) lost = true;
        else d->any |= !lost;
    }
    d->at = b.at;
}

static void read_ac_scan(decoder *d, const scan *s) {
    const component *c = &d->c[s->index[0]];
    const table *t = &d->ac[s->table[0] & 15];
    u32 left = d->interval ? d->interval : UINT32_MAX, marker = 0, run = 0;
    bool lost = false;
    bits b = { .at = d->at, .end = d->end };
    i16 spare[64];
    for (u32 by = 0; by < c->high; by++) for (u32 bx = 0; bx < c->wide; bx++) {
        if (!bx && give_up(d)) return;
        if (!left--) { lost = !restart(d, &b, marker++); left = d->interval - 1; run = 0; }
        if (lost) { if (d->interval) continue; return; }
        if (run && !s->high) { run--; continue; }
        i16 *kept = kept_at(c, bx, by, spare);
        u64 none = 0, *seen = c->seen ? c->seen + (size_t)by * c->wide + bx : &none;
        run = s->high ? read_finer(&b, c, t, s, kept, seen, run) : read_first(&b, c, t, s, kept, seen);
        lost = overrun(&b);
    }
    d->at = b.at;
}

// ---- The file ----
typedef struct part { u8 code; const u8 *at; u32 size; } part;

// Finds the next marker and its contents, up to the end of the file at most. Bytes in between are skipped.
static bool next_part(const u8 **at, const u8 *end, part *out) {
    while (end - *at > 1) {
        const u8 *p = memchr(*at, 0xff, (size_t)(end - *at - 1));
        if (!p) break;
        *at = p + 1;
        if (p[1] == 0 || p[1] == 0xff || p[1] == 1 || (p[1] >= 0xd0 && p[1] <= 0xd8)) continue;
        *out = (part){ .code = p[1] };
        *at = p + 2;
        if (p[1] == 0xd9) return true;
        if (end - *at < 2) break;
        u32 size = so_b16(*at);
        if (size < 2) continue;
        out->at = *at + 2;
        out->size = (u32)SO_MIN((size_t)size - 2, (size_t)(end - out->at));
        *at = out->at + out->size;
        return true;
    }
    *at = end;
    return false;
}

static bool is_frame(u8 code) { return code >= 0xc0 && code <= 0xcf && code != 0xc4 && code != 0xc8 && code != 0xcc; }

i32 so_jpeg_head(const u8 *p, size_t size, so_head *out) {
    const u8 *at = p + 2, *end = p + size;
    *out = (so_head){ .turn = 1 };
    for (part s; next_part(&at, end, &s) && s.code != 0xd9 && s.code != 0xda;) {
        if (s.code == 0xe1 && s.size > 6 && !memcmp(s.at, "Exif\0", 6)) out->turn = so_exif_turn(s.at + 6, s.size - 6);
        if (!is_frame(s.code)) continue;
        if (s.code > 0xc2 || s.size < 6 || s.at[0] != 8) return SOTTO_BAD_FILE;
        out->height = so_b16(s.at + 1);
        out->width = so_b16(s.at + 3);
        return out->width && out->height ? SOTTO_OK : SOTTO_BAD_FILE;
    }
    return SOTTO_BAD_FILE;
}

static void read_quant(decoder *d, part s) {
    while (s.size) {
        u32 wide = s.at[0] >> 4 ? 2 : 1, id = s.at[0] & 15;
        if (id > 3 || s.size < 1 + 64 * wide) return;
        s.at++;
        for (u32 k = 0; k < 64; k++, s.at += wide) {
            u16 q = wide == 2 ? so_b16(s.at) : s.at[0];
            d->quant[id][k] = q ? q : 1;
        }
        s.size -= 1 + 64 * wide;
    }
}

static void read_tables(decoder *d, part s) {
    while (s.size >= 17) {
        u32 id = s.at[0] & 15, total = 0;
        for (u32 i = 1; i <= 16; i++) total += s.at[i];
        if (id > 3 || s.at[0] >> 4 > 1 || total > 256 || s.size < 17 + total) return;
        table_make(s.at[0] >> 4 ? &d->ac[id] : &d->dc[id], s.at + 1, s.at + 17, total);
        s.at += 17 + total;
        s.size -= 17 + total;
    }
}

static bool read_scan_head(const decoder *d, part s, scan *out) {
    *out = (scan){ .count = s.size ? s.at[0] : 0 };
    if (!out->count || out->count > d->count || s.size < 4 + 2u * out->count) return false;
    const u8 *p = s.at + 1;
    for (u32 i = 0; i < out->count; i++, p += 2) {
        u32 k = 0;
        while (k < d->count && d->c[k].id != p[0]) k++;
        if (k == d->count || p[1] >> 4 > 3 || (p[1] & 15) > 3) return false;
        for (u32 j = 0; j < i; j++) if (out->index[j] == k) return false;
        out->index[i] = (u8)k;
        out->table[i] = p[1];
    }
    *out = (scan){ out->count, { out->index[0], out->index[1], out->index[2], out->index[3] }, { out->table[0], out->table[1], out->table[2], out->table[3] },
        p[0], p[1], p[2] >> 4, p[2] & 15, false };
    if (!d->progressive) return true;
    return out->low < 14 && out->high < 14 && (out->from ? out->count == 1 && out->from <= out->to && out->to < 64 : !out->to);
}

static i32 open_frame(decoder *d, part s, const so_cut *cut) {
    u32 height = so_b16(s.at + 1), width = so_b16(s.at + 3), most_h = 1, most_v = 1;
    d->progressive = s.code == 0xc2;
    u32 count = s.at[5];
    if ((count != 1 && count != 3 && count != 4) || s.size < 6 + 3 * count) return SOTTO_BAD_FILE;
    d->count = count; // set only now, as so_jpeg_decode frees this many at the end
    for (u32 i = 0; i < d->count; i++) {
        component *c = &d->c[i];
        const u8 *p = s.at + 6 + (size_t)i * 3;
        *c = (component){ .id = p[0], .h = p[1] >> 4, .v = p[1] & 15, .quant = p[2] };
        if (!c->h || c->h > 4 || !c->v || c->v > 4 || c->quant > 3) return SOTTO_BAD_FILE;
        for (u32 k = 0; k < i; k++) if (d->c[k].id == c->id) return SOTTO_BAD_FILE;
        if (d->count == 1) c->h = c->v = 1;
        most_h = SO_MAX(most_h, c->h);
        most_v = SO_MAX(most_v, c->v);
    }
    d->across = up(width, 8 * most_h);
    d->down = up(height, 8 * most_v);
    for (u32 i = 0; i < d->count; i++) {
        component *c = &d->c[i];
        double sx = (double)c->h / most_h, sy = (double)c->v / most_v;
        // The smallest n that leaves the filter 1.4 times as many samples as it has to make. The result is 50 dB from
        // that of decoding everything. A picture that is not made smaller gets n = 8.
        c->n = 1;
        while (c->n < 8 && (cut->wide * sx * c->n < 11.2 * cut->to_wide || cut->high * sy * c->n < 11.2 * cut->to_high)) c->n++;
        c->want = last_wanted[c->n];
        for (u32 k = 0; k < 64; k++) if (so_jpeg_place[k] % 8 < c->n && so_jpeg_place[k] / 8 < c->n) {
            c->inside |= (u64)1 << k;
            c->slot[k] = (u8)(so_jpeg_place[k] / 8 * c->n + so_jpeg_place[k] % 8);
        }
        c->wide = up(up(width * c->h, most_h), 8);
        c->high = up(up(height * c->v, most_v), 8);
        sx *= c->n / 8.0;
        sy *= c->n / 8.0;
        if (!so_scaler_open(
                &c->to, 1, cut->left * sx, cut->wide * sx, cut->top * sy, cut->high * sy, cut->to_wide, cut->to_high, cut->out + (size_t)i * cut->to_wide))
            return SOTTO_NO_MEMORY;
        c->left = c->to.x.from / c->n;
        c->right = up(c->to.x.from + c->to.x.count, c->n);
        c->top = c->to.y.from / c->n;
        c->bottom = up(c->to.y.from + c->to.y.count, c->n);
        c->stride = ((size_t)(c->right - c->left) * c->n + 8 + 3) & ~(size_t)3;
        c->room = SO_MAX(c->n * c->v, 12u);
        c->strip = so_alloc(c->stride, c->room * sizeof(float));
        if (d->progressive) c->kept = so_alloc((size_t)(c->right - c->left) * (c->bottom - c->top), c->n * c->n * sizeof(i16));
        if (!c->strip || (d->progressive && !c->kept)) return SOTTO_NO_MEMORY;
    }
    // The colours are YCbCr unless the file says something else.
    bool ycc = d->count == 3 ? d->adobe ? d->transform != 0 : d->jfif || d->c[0].id != 'R' || d->c[1].id != 'G' || d->c[2].id != 'B'
                             : d->adobe && d->transform == 2;
    if (d->count > 1 && ycc) { d->colours = d->count == 3 ? YCC : YCCK; d->c[1].black = d->c[2].black = 128; }
    else d->colours = d->count == 1 ? GREY : d->count == 3 ? RGB : d->adobe ? CMYK_TURNED : CMYK;
    if (d->colours == CMYK) d->c[3].black = 255;
    return SOTTO_OK;
}

// Lists all scans of a progressive file, and chooses which of them to read.
static i32 open_scans(decoder *d, const u8 *at) {
    for (part s; d->scans_there < MOST_SCANS && next_part(&at, d->end, &s) && s.code != 0xd9;) {
        if (s.code != 0xda) continue;
        if (!read_scan_head(d, s, &d->scans[d->scans_there])) break;
        d->scans_there++;
    }
    choose_scans(d);
    for (u32 i = 0; i < d->count; i++) {
        component *c = &d->c[i];
        if (c->finer && !(c->seen = so_alloc((size_t)c->wide * c->high, sizeof(u64)))) return SOTTO_NO_MEMORY;
    }
    return SOTTO_OK;
}

// Reads the scan that starts here. Returns true when nothing more has to be read.
static bool take_scan(decoder *d, part s) {
    scan now;
    if (!d->count || !read_scan_head(d, s, &now)) return true;
    u32 blocks = 0;
    for (u32 i = 0; i < now.count; i++) {
        component *c = &d->c[now.index[i]];
        if (c->complete || ((!d->progressive || (!now.from && !now.high)) && !d->dc[now.table[i] >> 4].there)) return true;
        if ((!d->progressive || now.from) && !d->ac[now.table[i] & 15].there) return true;
        // The table never came: a 0 in the file would have been stored as 1.
        if (!d->quant[c->quant][0]) return true;
        c->before = 0;
        blocks += c->wide * c->high;
        scales_make(d, c);
        c->flat = d->quant[c->quant][0] / 8.0f;
    }
    if (d->progressive) {
        if (d->scans_read == d->scans_there) return true;
        if (d->scans[d->scans_read++].skip) return false;
        d->visits += blocks;
        if (d->visits > MOST_VISITS && d->scans_read > 1) return true;
    }
    if (!d->progressive) read_sequential(d, &now);
    else if (now.from) read_ac_scan(d, &now);
    else read_dc_scan(d, &now);
    for (u32 i = 0; i < d->count; i++) if (!d->c[i].complete) return false;
    return true;
}

// Makes the samples of a progressive file. For all files, what is still missing becomes black.
static void finish(decoder *d) {
    for (u32 i = 0; i < d->count; i++) {
        component *c = &d->c[i];
        u32 n = c->n;
        const i16 *kept = c->kept;
        for (u32 by = c->top; d->progressive && by < c->bottom; by++) {
            if (give_up(d)) return;
            float *out = c->strip + c->filled * c->stride;
            for (u32 bx = c->left; bx < c->right; bx++, kept += n * n, out += n) {
                i16 block[64] = { 0 };
                u32 last = n * n - 1, used = 1;
                while (last && !kept[last]) last--;
                if (last) used = n;
                for (u32 k = 0; k < used; k++) memcpy(block + (size_t)k * 8, kept + (size_t)k * n, n * sizeof(i16));
                block_out(c, block, used, out);
            }
            hand_on(c, (by + 1) * n, n, by + 1 == c->bottom);
        }
        if (c->to.seen == c->to.y.count) continue;
        for (size_t x = 0; x < c->stride; x++) c->strip[x] = c->black;
        while (c->to.seen < c->to.y.count && !give_up(d))
            so_scaler_rows(&c->to, c->to.y.from + c->to.seen, c->strip, 0, SO_MIN(c->to.y.count - c->to.seen, 32u));
    }
}

// ---- Colours ----
// Converts eight pixels to RGB with fixed-point factors, chosen so that everything fits in 16 bits. Each result is at
// most 1 from the exact value.
static inline void ycc_to_rgb(i16x8 y, i16x8 cb, i16x8 cr, i16x8 *r, i16x8 *g, i16x8 *b) {
    cb -= 128;
    cr -= 128;
    *r = y + cr + ((cr * 206 + 256) >> 9);
    *g = y - cr + ((cr * 73 - cb * 88 + 128) >> 8);
    *b = y + cb + cb - ((cb * 234 + 512) >> 10);
}
static inline i16x8 share(i16x8 a, i16x8 b) { // a * b / 255, rounded; both 0 to 255
    typedef u16 u16x8 __attribute__((vector_size(16)));
    u16x8 v = (u16x8)a * (u16x8)b + 128;
    return (i16x8)((v + (v >> 8)) >> 8);
}

// Turns a row whose components lie one after the other (c0) into RGBA (out). Alpha is 255.
static void colour_row(const decoder *d, const u8 *c0, u8 *out, u32 wide) {
    const u8 *c1 = c0 + wide, *c2 = c1 + wide, *c3 = c2 + wide;
    for (u32 i = 0; i < wide; i += 8, out += 32) {
        i16x8 r = widen(c0 + i), g = r, b = r;
        if (d->colours != GREY) { g = widen(c1 + i); b = widen(c2 + i); }
        if (d->colours == YCC || d->colours == YCCK) ycc_to_rgb(r, g, b, &r, &g, &b);
        if (d->colours >= CMYK) {
            i16x8 k = widen(c3 + i);
            if (d->colours == CMYK) k = 255 - k;
            // All components are stored inverted, but the conversion from YCC has turned three of them back.
            if (d->colours == YCCK) {
                u8x16 rg = i16_bytes(255 - r, 255 - g), bb = i16_bytes(255 - b, b);
                u8 t[32];
                u16_store(t, rg); u16_store(t + 16, bb);
                r = widen(t); g = widen(t + 8); b = widen(t + 16);
            } else if (d->colours == CMYK) { r = 255 - r; g = 255 - g; b = 255 - b; }
            r = share(r, k); g = share(g, k); b = share(b, k);
        }
        u8x16 rb = i16_bytes(r, b), ga = i16_bytes(g, (i16x8){ 255, 255, 255, 255, 255, 255, 255, 255 });
        u8x16 rg = __builtin_shufflevector(rb, ga, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
        u8x16 ba = __builtin_shufflevector(rb, ga, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
        u16_store(out, __builtin_shufflevector(rg, ba, 0, 1, 16, 17, 2, 3, 18, 19, 4, 5, 20, 21, 6, 7, 22, 23));
        u16_store(out + 16, __builtin_shufflevector(rg, ba, 8, 9, 24, 25, 10, 11, 26, 27, 12, 13, 28, 29, 14, 15, 30, 31));
    }
}

static bool colour(decoder *d, const so_cut *cut) {
    size_t row = (size_t)cut->to_wide * 4;
    u8 *t = so_alloc(2, row + 32); // 32 more bytes, as eight pixels at a time are written
    if (!t) return false;
    for (u32 y = 0; y < cut->to_high && !give_up(d); y++) {
        memcpy(t, cut->out + y * row, row);
        colour_row(d, t, t + row + 32, cut->to_wide);
        memcpy(cut->out + y * row, t + row + 32, row);
    }
    so_free(t);
    return true;
}

i32 so_jpeg_decode(const u8 *p, size_t size, const so_cut *cut) {
    decoder *d = so_alloc(1, sizeof *d);
    if (!d) return SOTTO_NO_MEMORY;
    d->end = p + size;
    d->stop = cut->stop;
    for (u32 k = 0, used = 1; k < SO_LEN(d->used_for); k++)
        d->used_for[k] = (u8)(used = k < 64 ? SO_MAX(used, SO_MAX(so_jpeg_place[k] / 8u, so_jpeg_place[k] % 8u) + 1) : 8);
    i32 r = SOTTO_OK;
    const u8 *at = p + 2;
    bool over = false;
    for (part s; !over && !r && !d->given_up && next_part(&at, d->end, &s) && s.code != 0xd9;) {
        if (s.code == 0xdb) read_quant(d, s);
        else if (s.code == 0xc4) read_tables(d, s);
        else if (s.code == 0xdd && s.size >= 2) d->interval = so_b16(s.at);
        else if (s.code == 0xe0 && s.size >= 5 && !memcmp(s.at, "JFIF", 5)) d->jfif = true;
        else if (s.code == 0xee && s.size >= 12 && !memcmp(s.at, "Adobe", 5)) { d->adobe = true; d->transform = s.at[11]; }
        else if (is_frame(s.code)) {
            if (d->count) break;
            r = open_frame(d, s, cut);
            if (!r && d->progressive) r = open_scans(d, at);
        } else if (s.code == 0xda) {
            d->at = at;
            over = take_scan(d, s);
            at = d->at;
        }
    }
    if (!r && !d->any && !d->given_up) r = SOTTO_BAD_FILE;
    if (!r) { finish(d); if (!colour(d, cut)) r = SOTTO_NO_MEMORY; }
    if (!r && d->given_up) r = SOTTO_NOT_FOUND;
    for (u32 i = 0; i < d->count; i++) { component *c = &d->c[i]; so_scaler_close(&c->to); so_free(c->strip); so_free(c->kept); so_free(c->seen); }
    so_free(d);
    return r;
}
