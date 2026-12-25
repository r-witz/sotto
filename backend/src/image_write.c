// Writes baseline JPEG. The Huffman tables are made for each picture, which saves about a tenth for small covers.
#include "image_in.h"

typedef struct code { u16 bits[256]; u8 length[256], counts[17], symbols[256]; u32 used; } code;

typedef struct writer {
    u32 *token;         // table << 28 | symbol << 16 | the bits that follow its code
    u32 count, room;
    // How often each symbol occurs: DC and AC of the brightness, then DC and AC of the colours.
    u32 seen[4][257];
    code codes[4];
    u8 *out;
    size_t size, most;
} writer;

// ---- Codes ----
// Finds codes of at most 16 bits from how often each symbol occurs, as in the JPEG standard (K.2).
static void code_make(code *c, u32 seen[257]) {
    i32 next[257];
    u8 length[257] = { 0 };
    u32 counts[64] = { 0 };
    for (u32 i = 0; i < 257; i++) next[i] = -1;
    seen[256] = 1; // takes the code of all ones, which is not allowed
    for (;;) {
        i32 a = -1, b = -1; // the two rarest symbols
        for (i32 i = 0; i < 257; i++) if (seen[i]) {
            if (a < 0 || seen[i] <= seen[a]) { b = a; a = i; }
            else if (b < 0 || seen[i] <= seen[b]) b = i;
        }
        if (b < 0) break;
        seen[a] += seen[b];
        seen[b] = 0;
        i32 i = a;
        for (;; i = next[i]) { length[i]++; if (next[i] < 0) break; }
        next[i] = b;
        for (i = b; i >= 0; i = next[i]) length[i]++;
    }
    for (u32 i = 0; i < 257; i++) if (length[i]) counts[SO_MIN(length[i], 63)]++;
    for (u32 i = 63; i > 16; i--) while (counts[i]) {
        u32 j = i - 2;
        while (!counts[j]) j--;
        counts[i] -= 2;
        counts[i - 1]++;
        counts[j + 1] += 2;
        counts[j]--;
    }
    u32 last = 16;
    while (!counts[last]) last--;
    counts[last]--; // the code of all ones
    c->used = 0;
    for (u32 l = 1; l < 64; l++) for (u32 i = 0; i < 256; i++) if ((u32)SO_MIN(length[i], 63) == l) c->symbols[c->used++] = (u8)i;
    u32 bits = 0, k = 0;
    for (u32 l = 1; l <= 16; l++, bits <<= 1) {
        c->counts[l] = (u8)counts[l];
        for (u32 i = 0; i < counts[l]; i++, bits++, k++) { c->bits[c->symbols[k]] = (u16)bits; c->length[c->symbols[k]] = (u8)l; }
    }
}

// ---- Blocks ----
// The transform of Arai, Agui and Nakajima, on four columns at once. The factors that it leaves out are part of the divisors.
static inline void eight(f32x4 v[8]) {
    f32x4 a0 = v[0] + v[7], a7 = v[0] - v[7], a1 = v[1] + v[6], a6 = v[1] - v[6], a2 = v[2] + v[5], a5 = v[2] - v[5], a3 = v[3] + v[4], a4 = v[3] - v[4];
    f32x4 b0 = a0 + a3, b3 = a0 - a3, b1 = a1 + a2, b2 = a1 - a2, z = (b2 + b3) * f4(0.707106781f);
    v[0] = b0 + b1; v[4] = b0 - b1; v[2] = b3 + z; v[6] = b3 - z;
    f32x4 c0 = a4 + a5, c1 = (a5 + a6) * f4(0.707106781f), c2 = a6 + a7, y = (c0 - c2) * f4(0.382683433f);
    f32x4 p = c0 * f4(0.541196100f) + y, q = c2 * f4(1.306562965f) + y, r = a7 + c1, s = a7 - c1;
    v[5] = s + p; v[3] = s - p; v[1] = r + q; v[7] = r - q;
}

// Transforms a block, then divides and rounds its coefficients. out is in the order of the file. Returns a bit for
// every coefficient that is not 0.
static u64 block_in(const float *in, size_t stride, const float *divide, i16 out[64]) {
    f32x4 a[8], b[8];
    i16 t[64];
    for (u32 y = 0; y < 8; y++) { a[y] = f4_load(in + y * stride); b[y] = f4_load(in + y * stride + 4); }
    eight(a);
    eight(b);
    turn4(a); turn4(a + 4); turn4(b); turn4(b + 4);
    for (u32 k = 0; k < 4; k++) { f32x4 v = a[k + 4]; a[k + 4] = b[k]; b[k] = v; }
    eight(a);
    eight(b);
    for (u32 k = 0; k < 8; k++) f8_shorts(t + (size_t)k * 8, a[k] * f4_load(divide + (size_t)k * 8), b[k] * f4_load(divide + (size_t)k * 8 + 4));
    u64 there = 0;
    for (u32 k = 0; k < 64; k++) { out[k] = t[so_jpeg_place[k]]; there |= (u64)(out[k] != 0) << k; }
    return there;
}

// value is the number that follows the code, and size its length in bits.
static inline void put(writer *w, u32 table, u32 symbol, i32 value, u32 size) {
    w->seen[table][symbol]++;
    w->token[w->count++] = table << 28 | symbol << 16 | ((u32)(value < 0 ? value - 1 : value) & ((1u << size) - 1));
}
static inline u32 size_of(i32 v) { return v ? 32 - (u32)__builtin_clz((u32)(v < 0 ? -v : v)) : 0; }

static void put_block(writer *w, u32 tables, const i16 c[64], u64 there, i32 *before) {
    i32 step = c[0] - *before;
    *before = c[0];
    put(w, tables, size_of(step), step, size_of(step));
    u32 at = 0;
    for (there &= ~(u64)1; there; there &= there - 1) {
        u32 k = (u32)__builtin_ctzll(there), run = k - at - 1, size = size_of(c[k]);
        for (; run > 15; run -= 16) put(w, tables + 1, 0xf0, 0, 0);
        put(w, tables + 1, run << 4 | size, c[k], size);
        at = k;
    }
    if (at < 63) put(w, tables + 1, 0, 0, 0);
}

// ---- The file ----
// Once the room is used up, bytes are only counted.
static void byte(writer *w, u32 v) { if (w->size < w->most) w->out[w->size] = (u8)v; w->size++; }
static void bytes(writer *w, const void *p, size_t n) { for (size_t i = 0; i < n; i++) byte(w, ((const u8 *)p)[i]); }

static void write_code(writer *w, u32 table) {
    static const u8 id[4] = { 0x00, 0x10, 0x01, 0x11 };
    const code *c = &w->codes[table];
    bytes(w, (u8[]){ 0xff, 0xc4, (u8)((19 + c->used) >> 8), (u8)(19 + c->used), id[table] }, 5);
    bytes(w, c->counts + 1, 16);
    bytes(w, c->symbols, c->used);
}

static void write_tokens(writer *w) {
    u64 held = 0;
    u32 count = 0;
    for (u32 i = 0; i < w->count; i++) {
        u32 t = w->token[i], symbol = t >> 16 & 255, more = symbol & 15;
        const code *c = &w->codes[t >> 28];
        held = (held << c->length[symbol] | c->bits[symbol]) << more | (t & 0xffff);
        for (count += c->length[symbol] + more; count >= 8;) {
            count -= 8;
            u32 b = (u32)(held >> count) & 255;
            byte(w, b);
            if (b == 255) byte(w, 0);
        }
    }
    if (!count) return;
    u32 b = ((u32)(held << (8 - count)) | ((1u << (8 - count)) - 1)) & 255;
    byte(w, b);
    if (b == 255) byte(w, 0);
}

// The tables of the standard, in the order of the file. They stand for quality 50.
static const u8 quant[2][64] = {
    { 16, 11, 12, 14, 12, 10, 16, 14, 13, 14, 18, 17, 16, 19, 24, 40, 26, 24, 22, 22, 24, 49, 35, 37, 29, 40, 58, 51, 61, 60, 57, 51,
      56, 55, 64, 72, 92, 78, 64, 68, 87, 69, 55, 56, 80, 109, 81, 87, 95, 98, 103, 104, 103, 62, 77, 113, 121, 112, 100, 120, 92, 101, 103, 99 },
    { 17, 18, 18, 24, 21, 24, 47, 26, 26, 47, 99, 66, 56, 66, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
      99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99 }
};

i32 so_image_jpeg(const so_image *in, u32 quality, u8 **out, size_t *size) {
    *out = NULL;
    *size = 0;
    if (!in->rgba || !in->width || !in->height || in->width > SO_MOST_SIDE || in->height > SO_MOST_SIDE || !quality || quality > 100) return SOTTO_BAD_ARGUMENT;
    static const float aan[8] = { 1, 1.387039845f, 1.306562965f, 1.175875602f, 1, 0.785694958f, 0.541196100f, 0.275899379f };
    u32 across = (in->width + 7) / 8, down = (in->height + 7) / 8, scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    size_t stride = (size_t)across * 8;
    writer *w = so_alloc(1, sizeof *w);
    float *rows = so_alloc(stride * 8, 3 * sizeof(float));
    u8 table[2][64];
    float divide[2][64];
    i32 before[3] = { 0 }, r = SOTTO_NO_MEMORY;
    if (!w || !rows) goto end;
    for (u32 t = 0; t < 2; t++) for (u32 k = 0; k < 64; k++) {
        u32 q = (quant[t][k] * scale + 50) / 100, p = so_jpeg_place[k];
        table[t][k] = (u8)SO_MAX(1, SO_MIN(q, 255));
        divide[t][p] = 1 / (table[t][k] * aan[p / 8] * aan[p % 8] * 8);
    }
    for (u32 by = 0; by < down; by++) {
        for (u32 y = 0; y < 8; y++) { // beyond the right and bottom edges the last pixel is repeated
            const u8 *p = in->rgba + (size_t)SO_MIN(by * 8 + y, in->height - 1) * in->width * 4;
            float *l = rows + y * stride, *cb = l + stride * 8, *cr = cb + stride * 8;
            for (size_t x = 0; x < stride; x++) {
                float red = p[0], green = p[1], blue = p[2], bright = 0.299f * red + 0.587f * green + 0.114f * blue;
                l[x] = bright - 128;
                cb[x] = (blue - bright) * 0.564334f;
                cr[x] = (red - bright) * 0.713267f;
                if (x + 1 < in->width) p += 4;
            }
        }
        if (!so_reserve(&w->token, &w->room, (u64)w->count + (u64)across * 3 * 68)) goto end;
        for (u32 bx = 0; bx < across; bx++) for (u32 c = 0; c < 3; c++) {
            i16 block[64];
            u64 there = block_in(rows + stride * 8 * c + (size_t)bx * 8, stride, divide[c > 0], block);
            put_block(w, c ? 2 : 0, block, there, &before[c]);
        }
    }
    for (u32 t = 0; t < 4; t++) code_make(&w->codes[t], w->seen[t]);
    // The first pass finds the length of the file, the second one writes it.
    for (u32 pass = 0; pass < 2; pass++) {
        if (pass && !(w->out = so_resize(NULL, w->size, 1))) goto end;
        w->most = pass ? w->size : 0;
        w->size = 0;
        bytes(w, "\xff\xd8\xff\xe0\0\x10JFIF\0\1\1\0\0\1\0\1\0\0\xff\xdb\0\x84\0", 25);
        bytes(w, table[0], 64);
        byte(w, 1);
        bytes(w, table[1], 64);
        bytes(w,
            (u8[]){ 0xff, 0xc0, 0, 17, 8, (u8)(in->height >> 8), (u8)in->height, (u8)(in->width >> 8), (u8)in->width, 3, 1, 0x11, 0, 2, 0x11, 1, 3, 0x11, 1 },
            19);
        for (u32 t = 0; t < 4; t++) write_code(w, t);
        bytes(w, (u8[]){ 0xff, 0xda, 0, 12, 3, 1, 0, 2, 0x11, 3, 0x11, 0, 63, 0 }, 14);
        write_tokens(w);
        bytes(w, (u8[]){ 0xff, 0xd9 }, 2);
    }
    *out = w->out;
    *size = w->size;
    r = SOTTO_OK;
end:
    if (w) so_free(w->token);
    so_free(rows);
    so_free(w);
    return r;
}
