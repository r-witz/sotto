// Decodes PNG row by row: a picture of 3000 x 3000 needs a few hundred kB, not 36 MB. Only interlaced pictures are put
// together in memory. The zlib data is decompressed by Wuffs (image_wuffs.c). Checksums are ignored, so that a damaged
// picture is shown as far as it goes.
#include "image_in.h"

typedef struct decoder {
    const u8 *at, *end;         // the next chunk
    const u8 *in, *in_end;      // what is left of the current IDAT chunk
    u32 width, height, depth, kind, channels, size; // size: bytes of a pixel, at least 1
    bool interlaced, clear;     // clear: one colour is transparent
    u16 clear_colour[3];
    u8 palette[256][4];         // already laid on black
    so_unzip *zip;
    // Rows as they come out of zlib: `from` is the next unread byte, and `to` is the end of the data. The row above the
    // next one stays here until that one is done.
    u8 *raw;
    size_t raw_size, from, to;
    bool over;                  // no more data will come
} decoder;

static bool next_chunk(decoder *d, u32 *kind, const u8 **body, u32 *size) {
    if (d->end - d->at < 8) return false;
    *size = so_b32(d->at);
    *kind = so_b32(d->at + 4);
    *body = d->at + 8;
    size_t left = (size_t)(d->end - *body);
    d->at = *size + (u64)4 > left ? d->end : *body + *size + 4;
    *size = (u32)SO_MIN((size_t)*size, left);
    return true;
}
#define KIND(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

static bool open_file(decoder *d, const u8 *p, size_t size) {
    u32 kind, n;
    const u8 *b;
    *d = (decoder){ .at = p + 8, .end = p + size };
    if (!next_chunk(d, &kind, &b, &n) || kind != KIND('I', 'H', 'D', 'R') || n < 13) return false;
    d->width = so_b32(b);
    d->height = so_b32(b + 4);
    d->depth = b[8];
    d->kind = b[9];
    d->interlaced = b[12];
    static const u8 channels[7] = { 1, 0, 3, 1, 2, 0, 4 }, depths[7] = { 1 | 2 | 4 | 8 | 16, 0, 8 | 16, 1 | 2 | 4 | 8, 8 | 16, 0, 8 | 16 };
    if (d->kind > 6 || !channels[d->kind] || !(depths[d->kind] & d->depth) || (d->depth & (d->depth - 1)) || b[10] || b[11] || b[12] > 1) return false;
    d->channels = channels[d->kind];
    d->size = SO_MAX(d->channels * d->depth / 8, 1u);
    return true;
}

i32 so_png_head(const u8 *p, size_t size, so_head *out) {
    decoder d;
    if (!open_file(&d, p, size)) return SOTTO_BAD_FILE;
    if (d.interlaced && (u64)d.width * d.height > SO_MOST_WHOLE) return SOTTO_BAD_FILE;
    *out = (so_head){ d.width, d.height, 1 };
    u32 kind, n;
    for (const u8 *b; next_chunk(&d, &kind, &b, &n) && kind != KIND('I', 'E', 'N', 'D');) if (kind == KIND('e', 'X', 'I', 'f')) out->turn = so_exif_turn(b, n);
    return SOTTO_OK;
}

// ---- Rows ----
static inline u8 paeth(i32 a, i32 b, i32 c) {
    i32 pa = b - c, pb = a - c, pc = pa + pb;
    pa = pa < 0 ? -pa : pa; pb = pb < 0 ? -pb : pb; pc = pc < 0 ? -pc : pc;
    return (u8)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

static inline i16x8 pixel(const u8 *p) { // 4 bytes
    u8x16 v = { 0 };
    const u8x16 none = { 0 };
    memcpy(&v, p, 4);
    return (i16x8)__builtin_shufflevector(v, none, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
}
// The absolute value
static inline i16x8 size_of(i16x8 v) { return (v ^ (v >> 15)) - (v >> 15); }

// Undoes the average or Paeth filter pixel by pixel (3 or 4 bytes), as each pixel needs the one before it. It reads 4
// bytes at a time, so it stops before the end of the row and returns where.
static inline size_t by_pixel(u8 *p, const u8 *up, size_t n, u32 size, bool average) {
    size_t i = size;
    i16x8 a = pixel(p), c = pixel(up);
    for (; i + 4 <= n; i += size) {
        i16x8 b = pixel(up + i), guess = (a + b) >> 1;
        if (!average) {
            i16x8 pa = b - c, pb = a - c, pc = size_of(pa + pb);
            pa = size_of(pa);
            pb = size_of(pb);
            i16x8 is_a = (pa <= pb) & (pa <= pc), is_b = pb <= pc;
            guess = (is_a & a) | (~is_a & ((is_b & b) | (~is_b & c)));
        }
        a = (pixel(p + i) + guess) & 255;
        c = b;
        u8x16 done = i16_bytes(a, a);
        memcpy(p + i, &done, size);
    }
    return i;
}

static void row_average(u8 *p, const u8 *up, size_t n, u32 size) {
    size_t i = 0;
    for (; i < size && i < n; i++) p[i] = (u8)(p[i] + up[i] / 2);
    if (size == 3) i = by_pixel(p, up, n, 3, true);
    if (size == 4) i = by_pixel(p, up, n, 4, true);
    for (; i < n; i++) p[i] = (u8)(p[i] + (p[i - size] + up[i]) / 2);
}

static void row_paeth(u8 *p, const u8 *up, size_t n, u32 size) {
    size_t i = 0;
    for (; i < size && i < n; i++) p[i] = (u8)(p[i] + up[i]);
    if (size == 3) i = by_pixel(p, up, n, 3, false);
    if (size == 4) i = by_pixel(p, up, n, 4, false);
    for (; i < n; i++) p[i] = (u8)(p[i] + paeth(p[i - size], up[i], up[i - size]));
}

static void unfilter(u32 filter, u8 *restrict p, const u8 *restrict up, size_t n, u32 size) {
    if (filter == 1) for (size_t i = size; i < n; i++) p[i] = (u8)(p[i] + p[i - size]);
    else if (filter == 2) for (size_t i = 0; i < n; i++) p[i] = (u8)(p[i] + up[i]);
    else if (filter == 3) row_average(p, up, n, size);
    else if (filter == 4) row_paeth(p, up, n, size);
}

static inline u8 on_black(u32 v, u32 alpha) { return (u8)((v * alpha + 127) / 255); }

// Converts count pixels, starting with pixel first of a row, to RGBA on black. In out they are step pixels apart.
static void to_rgba(const decoder *d, const u8 *row, u32 first, u32 count, u32 step, u8 *out) {
    u32 wide = d->depth == 16, bytes = d->size;
    const u8 *p = row + (size_t)first * bytes;
    size_t next = (size_t)step * 4;
    if (d->depth < 8) {
        u32 most = (1u << d->depth) - 1;
        for (u32 i = 0; i < count; i++, out += next) {
            size_t bit = (size_t)(first + i) * d->depth;
            u32 v = row[bit / 8] >> (8 - d->depth - bit % 8) & most;
            if (d->kind == 3) { memcpy(out, d->palette[v], 4); continue; }
            u8 grey = d->clear && v == d->clear_colour[0] ? 0 : (u8)(v * 255 / most);
            out[0] = out[1] = out[2] = grey;
            out[3] = 255;
        }
    } else if (d->kind == 3) for (u32 i = 0; i < count; i++, out += next) memcpy(out, d->palette[p[i]], 4);
    else if (d->kind == 2 && !wide && !d->clear)
        for (u32 i = 0; i < count; i++, p += 3, out += next) {
            out[0] = p[0];
            out[1] = p[1];
            out[2] = p[2];
            out[3] = 255;
        }
    else for (u32 i = 0; i < count; i++, p += bytes, out += next) {
        u32 colours = d->kind & 2 ? 3 : 1, alpha = 255, v[3];
        if (d->kind & 4) alpha = p[(size_t)colours << wide];
        if (d->clear) {
            bool same = true;
            for (u32 k = 0; k < colours; k++) same &= d->clear_colour[k] == (wide ? so_b16(p + (size_t)k * 2) : p[k]);
            if (same) alpha = 0;
        }
        for (u32 k = 0; k < 3; k++) v[k] = p[(size_t)(colours == 3 ? k : 0) << wide];
        out[0] = on_black(v[0], alpha); out[1] = on_black(v[1], alpha); out[2] = on_black(v[2], alpha);
        out[3] = 255;
    }
}

// Returns the next row of n bytes with its filter undone, or NULL when there are no more. first: there is no row above it.
static const u8 *next_row(decoder *d, size_t n, bool first) {
    while (d->to - d->from < n + 1) {
        if (d->over) return NULL;
        size_t keep = d->from - SO_MIN(d->from, n + 1); // where the row above begins
        if (d->raw_size - d->to < d->raw_size / 2 && keep) {
            memmove(d->raw, d->raw + keep, d->to - keep);
            d->from -= keep;
            d->to -= keep;
        }
        u8 *out = d->raw + d->to;
        const u8 *was = d->in;
        so_unzip_state r = so_unzip_run(d->zip, &d->in, d->in_end, &out, d->raw + d->raw_size);
        // The data has ended, is damaged, or makes no progress.
        if (r == SO_UNZIP_END || r == SO_UNZIP_BAD || (out == d->raw + d->to && d->in == was && was != d->in_end)) d->over = true;
        d->to = (size_t)(out - d->raw);
        while (r == SO_UNZIP_MORE_IN && d->in == d->in_end) {
            u32 kind, size;
            if (!next_chunk(d, &kind, &d->in, &size) || kind == KIND('I', 'E', 'N', 'D')) { d->in = d->in_end = NULL; d->over = true; break; }
            if (kind != KIND('I', 'D', 'A', 'T')) { d->in = d->in_end; continue; }
            d->in_end = d->in + size;
            if (size) break;
        }
    }
    u8 *row = d->raw + d->from + 1;
    d->from += n + 1;
    if (!first) { unfilter(row[-1], row, row - n - 1, n, d->size); return row; }
    memset(d->raw + d->raw_size, 0, n);
    unfilter(row[-1], row, d->raw + d->raw_size, n, d->size);
    return row;
}

static size_t row_bytes(const decoder *d, u32 pixels) { return ((size_t)pixels * d->channels * d->depth + 7) / 8; }

// An interlaced file holds seven coarse pictures that fill each other's gaps. When some of them are missing, the gaps
// are filled from those that are there.
static i32 read_interlaced(decoder *d, const so_cut *cut, so_shrinker *to) {
    static const u8 x0[7] = { 0, 4, 0, 2, 0, 1, 0 }, y0[7] = { 0, 0, 4, 0, 2, 0, 1 }, dx[7] = { 8, 8, 4, 4, 2, 2, 1 }, dy[7] = { 8, 8, 8, 4, 4, 2, 2 };
    static const u8 grid_x[8] = { 0, 8, 4, 4, 2, 2, 1, 1 }, grid_y[8] = { 0, 8, 8, 4, 4, 2, 2, 1 };
    u8 *all = so_alloc((size_t)d->width * d->height, 4);
    if (!all) return SOTTO_NO_MEMORY;
    u32 whole = 0;
    for (u32 pass = 0; pass < 7; pass++) {
        u32 wide = d->width > x0[pass] ? (d->width - x0[pass] + dx[pass] - 1) / dx[pass] : 0, y = y0[pass];
        if (wide) for (; y < d->height; y += dy[pass]) {
            if (so_stopped(cut->stop)) { so_free(all); return SOTTO_NOT_FOUND; }
            const u8 *row = next_row(d, row_bytes(d, wide), y == y0[pass]);
            if (!row) break;
            to_rgba(d, row, 0, wide, dx[pass], all + ((size_t)y * d->width + x0[pass]) * 4);
        }
        if (wide && y < d->height) break;
        whole = pass + 1;
    }
    for (u32 y = cut->top; y < cut->top + cut->high; y++) {
        if (so_stopped(cut->stop)) { so_free(all); return SOTTO_NOT_FOUND; }
        u8 *row = all + (size_t)y * d->width * 4;
        if (whole && whole < 7) for (u32 x = 0; x < d->width; x++) {
            const u8 *from = all + ((size_t)(y / grid_y[whole] * grid_y[whole]) * d->width + x / grid_x[whole] * grid_x[whole]) * 4;
            if (!row[(size_t)x * 4 + 3]) memcpy(row + (size_t)x * 4, from, 4);
        }
        so_shrinker_row(to, row + (size_t)cut->left * 4);
    }
    so_free(all);
    return SOTTO_OK;
}

i32 so_png_decode(const u8 *p, size_t size, const so_cut *cut) {
    decoder *d = so_alloc(1, sizeof *d);
    so_shrinker to = { 0 };
    u8 *line = NULL;
    i32 r = SOTTO_NO_MEMORY;
    if (!d) return r;
    open_file(d, p, size); // cannot fail here: so_png_head has already read this header
    for (u32 i = 0; i < 256; i++) d->palette[i][3] = 255;
    u32 kind = 0, n = 0;
    const u8 *b = NULL;
    while (kind != KIND('I', 'D', 'A', 'T')) {
        if (!next_chunk(d, &kind, &b, &n) || kind == KIND('I', 'E', 'N', 'D')) { r = SOTTO_BAD_FILE; goto end; }
        if (kind == KIND('P', 'L', 'T', 'E')) for (u32 i = 0; i < 256 && i * 3 + 2 < n; i++) memcpy(d->palette[i], b + (size_t)i * 3, 3);
        else if (kind == KIND('t', 'R', 'N', 'S')) {
            if (d->kind == 3) for (u32 i = 0; i < 256 && i < n; i++) for (u32 k = 0; k < 3; k++) d->palette[i][k] = on_black(d->palette[i][k], b[i]);
            else if (!(d->kind & 4) && n >= (d->kind ? 6 : 2)) {
                d->clear = true;
                for (u32 k = 0; k < (d->kind ? 3 : 1); k++) d->clear_colour[k] = so_b16(b + (size_t)k * 2);
            }
        }
    }
    d->in = b;
    d->in_end = b + n;
    size_t row = row_bytes(d, d->width);
    d->raw_size = SO_MAX((row + 1) * 4, (size_t)1 << 17);
    d->raw = so_alloc(d->raw_size + row + 8, 1); // followed by a row of zeros, which stands in for the row above the first one
    line = so_alloc((size_t)cut->wide + 1, 4);
    d->zip = so_unzip_new();
    if (!d->raw || !line || !d->zip || !so_shrinker_open(&to, cut->left, cut->top, cut->wide, cut->high, cut->to_wide, cut->to_high, cut->out)) goto end;
    r = d->interlaced ? read_interlaced(d, cut, &to) : SOTTO_OK;
    bool there = true;
    for (u32 y = 0; !d->interlaced && y < cut->top + cut->high; y++) {
        if (so_stopped(cut->stop)) { r = SOTTO_NOT_FOUND; goto end; }
        const u8 *at = there ? next_row(d, row, !y) : NULL;
        if (!at && !y) { r = SOTTO_BAD_FILE; goto end; }
        // The file is cut off: the rest is black.
        if (!at && there) { there = false; memset(line, 0, (size_t)cut->wide * 4); }
        if (y < cut->top) continue;
        if (at) to_rgba(d, at, cut->left, cut->wide, 1, line);
        so_shrinker_row(&to, line);
    }
end:
    so_shrinker_close(&to);
    so_unzip_free(d->zip);
    so_free(d->raw);
    so_free(line);
    so_free(d);
    return r;
}
