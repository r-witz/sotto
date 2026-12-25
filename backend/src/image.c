// Reads pictures: finds out what format a file has, decodes the part that is wanted and turns it upright. The decoders
// themselves are in image_jpeg.c, image_png.c and image_wuffs.c.
#include "image_in.h"

#if defined(SO_TEST)
u32 so_test_looks;
#endif

typedef struct format { i32 (*head)(const u8 *, size_t, so_head *); i32 (*decode)(const u8 *, size_t, const so_cut *); u32 most; } format;
static const format jpeg = { so_jpeg_head, so_jpeg_decode, SO_MOST_PIXELS }, png = { so_png_head, so_png_decode, SO_MOST_PIXELS },
    other = { so_other_head, so_other_decode, SO_MOST_WHOLE };

static const format *format_of(const u8 *p, size_t size) {
    if (size < 16) return NULL;
    if (p[0] == 0xff && p[1] == 0xd8) return &jpeg;
    if (!memcmp(p, "\x89PNG\r\n\x1a\n", 8)) return &png;
    if ((!memcmp(p, "RIFF", 4) && !memcmp(p + 8, "WEBP", 4)) || !memcmp(p, "GIF8", 4) || !memcmp(p, "BM", 2)) return &other;
    return NULL;
}

// The orientation from the first directory of a TIFF block. Any value but 2 to 8 means upright.
u32 so_exif_turn(const u8 *p, size_t size) {
    if (size < 8 || (memcmp(p, "II*\0", 4) && memcmp(p, "MM\0*", 4))) return 1;
    bool little = p[0] == 'I';
    size_t at = little ? so_l32(p + 4) : so_b32(p + 4);
    if (at > size - 2) return 1;
    u32 count = little ? so_l16(p + at) : so_b16(p + at);
    for (at += 2; count && size - at >= 12; count--, at += 12) {
        if ((little ? so_l16(p + at) : so_b16(p + at)) != 0x112) continue;
        u32 turn = little ? so_l16(p + at + 8) : so_b16(p + at + 8);
        return turn >= 1 && turn <= 8 ? turn : 1;
    }
    return 1;
}

// Reads the header. NULL when the file is not a picture we can read, or when the picture is too large.
static const format *read_head(const void *bytes, size_t size, so_head *out) {
    const format *f = bytes ? format_of(bytes, size) : NULL;
    if (!f || f->head(bytes, size, out)) return NULL;
    return out->width && out->height && out->width <= SO_MOST_SIDE && out->height <= SO_MOST_SIDE && (u64)out->width * out->height <= f->most ? f : NULL;
}

bool so_image_size(const void *bytes, size_t size, u32 *width, u32 *height) {
    so_head h;
    if (!read_head(bytes, size, &h)) return false;
    *width = h.turn > 4 ? h.height : h.width;
    *height = h.turn > 4 ? h.width : h.height;
    return true;
}

// Applies an EXIF orientation. 2 to 4: mirrored, turned by 180 degrees, flipped top to bottom. 5 to 8: rows and columns
// exchanged, alone or together with one of these three.
static i32 turn_picture(so_image *m, u32 turn, const bool *stop) {
    if (turn < 2) return SOTTO_OK;
    u32 wide = turn > 4 ? m->height : m->width, high = turn > 4 ? m->width : m->height;
    // Whether source columns and rows are read from the far end.
    bool right = turn == 2 || turn == 3 || turn == 7 || turn == 8, down = turn == 3 || turn == 4 || turn == 6 || turn == 7;
    u8 *to = so_resize(NULL, (size_t)wide * high, 4);
    if (!to) return SOTTO_NO_MEMORY;
    for (u32 y = 0; y < high; y++) {
        if (so_stopped(stop)) { so_free(to); return SOTTO_NOT_FOUND; }
        for (u32 x = 0; x < wide; x++) {
            u32 sx = turn > 4 ? y : x, sy = turn > 4 ? x : y;
            if (right) sx = m->width - 1 - sx;
            if (down) sy = m->height - 1 - sy;
            memcpy(to + ((size_t)y * wide + x) * 4, m->rgba + ((size_t)sy * m->width + sx) * 4, 4);
        }
    }
    so_free(m->rgba);
    *m = (so_image){ wide, high, to };
    return SOTTO_OK;
}

// Allocates the result, and works out which part of the picture goes into it (see so_image_decode for side).
static bool cut_out(u32 width, u32 height, u32 side, so_image *out, so_cut *cut) {
    u32 least = SO_MIN(width, height);
    *cut = (so_cut){ 0, 0, width, height, width, height, NULL, NULL };
    if (side) {
        side = SO_MIN(side, least);
        *cut = (so_cut){ (width - least) / 2, (height - least) / 2, least, least, side, side, NULL, NULL };
    }
    *out = (so_image){ cut->to_wide, cut->to_high, so_resize(NULL, (size_t)cut->to_wide * cut->to_high, 4) };
    cut->out = out->rgba;
    return out->rgba != NULL;
}

i32 so_image_decode(const void *bytes, size_t size, u32 side, so_image *out) { return so_image_decode_until(bytes, size, side, NULL, out); }

i32 so_image_decode_until(const void *bytes, size_t size, u32 side, const bool *stop, so_image *out) {
    so_head h;
    so_cut cut;
    *out = (so_image){ 0 };
    const format *f = read_head(bytes, size, &h);
    if (!f) return SOTTO_BAD_FILE;
    if (!cut_out(h.width, h.height, side, out, &cut)) return SOTTO_NO_MEMORY;
    cut.stop = stop;
    i32 r = f->decode(bytes, size, &cut);
    if (!r) r = turn_picture(out, h.turn, stop);
    if (r) { so_free(out->rgba); *out = (so_image){ 0 }; }
    return r;
}

i32 so_image_shrink(const so_image *in, u32 side, so_image *out) {
    so_shrinker s;
    so_cut cut;
    *out = (so_image){ 0 };
    if (!in->rgba || !in->width || !in->height || in->width > SO_MOST_SIDE || in->height > SO_MOST_SIDE) return SOTTO_BAD_ARGUMENT;
    if (cut_out(in->width, in->height, side, out, &cut) && so_shrinker_open(&s, cut.left, cut.top, cut.wide, cut.high, cut.to_wide, cut.to_high, cut.out)) {
        for (u32 y = 0; y < cut.high; y++) so_shrinker_row(&s, in->rgba + ((size_t)(cut.top + y) * in->width + cut.left) * 4);
        so_shrinker_close(&s);
        return SOTTO_OK;
    }
    so_free(out->rgba);
    *out = (so_image){ 0 };
    return SOTTO_NO_MEMORY;
}
