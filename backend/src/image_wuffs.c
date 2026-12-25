// What Wuffs does for us: zlib for PNG, and all of WebP, GIF and BMP. Wuffs is written in a language that rules out
// reads and writes out of bounds.
#include "image_in.h"

// Wuffs decodes a lossy WebP in a single call that can take seconds. Its loop over the blocks reads the size of the
// picture again each time, so a call of look() before each block can end it by setting that size to 0. These macros add
// the call without changing the vendored file: where Wuffs calls the function, the third argument is v_mbx; where it
// declares the function, that is "uint32_t a_mbx", and the macro leaves it alone.
static void look(void *vp8);
#define CALL_v_mbx ~, look_and_decode
#define SECOND(a, b, ...) b
#define CHOOSE(...) SECOND(__VA_ARGS__)
#define look_and_decode(d, work, x, y) (look(d), (wuffs_vp8__decoder__decode_one_macroblock)(d, work, x, y))
#define wuffs_vp8__decoder__decode_one_macroblock(d, work, x, y) CHOOSE(CALL_##x, wuffs_vp8__decoder__decode_one_macroblock, ~)(d, work, x, y)

#define WUFFS_IMPLEMENTATION
#define WUFFS_CONFIG__STATIC_FUNCTIONS
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__ADLER32
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__BMP
#define WUFFS_CONFIG__MODULE__DEFLATE
#define WUFFS_CONFIG__MODULE__GIF
#define WUFFS_CONFIG__MODULE__VP8
#define WUFFS_CONFIG__MODULE__WEBP
#define WUFFS_CONFIG__MODULE__ZLIB
#define WUFFS_CONFIG__DST_PIXEL_FORMAT__ENABLE_ALLOWLIST
#define WUFFS_CONFIG__DST_PIXEL_FORMAT__ALLOW_RGBA_PREMUL
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wattributes" // gcc's sanitizers do not know one of the attributes for clang
#endif
#include "../vendor/wuffs/wuffs-v0.4.c"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// ---- Zlib ----
struct so_unzip { wuffs_zlib__decoder d; u64 done; u8 work[WUFFS_ZLIB__DECODER_WORKBUF_LEN_MAX_INCL_WORST_CASE]; };

so_unzip *so_unzip_new(void) {
    so_unzip *z = so_alloc(1, sizeof *z);
    if (z && wuffs_zlib__decoder__initialize(&z->d, sizeof z->d, WUFFS_VERSION, WUFFS_INITIALIZE__ALREADY_ZEROED).repr) { so_free(z); z = NULL; }
    if (z) wuffs_zlib__decoder__set_quirk(&z->d, WUFFS_BASE__QUIRK_IGNORE_CHECKSUM, 1);
    return z;
}
void so_unzip_free(so_unzip *z) { so_free(z); }

so_unzip_state so_unzip_run(so_unzip *z, const u8 **in, const u8 *in_end, u8 **out, u8 *out_end) {
    wuffs_base__io_buffer from = wuffs_base__ptr_u8__reader((u8 *)*in, (size_t)(in_end - *in), false);
    wuffs_base__io_buffer to = wuffs_base__ptr_u8__writer(*out, (size_t)(out_end - *out));
    // Wuffs keeps the last 32 kB of output itself, and finds its place in them by this position.
    to.meta.pos = z->done;
    wuffs_base__status s = wuffs_zlib__decoder__transform_io(&z->d, &to, &from, wuffs_base__make_slice_u8(z->work, sizeof z->work));
    *in += from.meta.ri;
    *out += to.meta.wi;
    z->done += to.meta.wi;
    return !s.repr                                      ? SO_UNZIP_END
        : s.repr == wuffs_base__suspension__short_read  ? SO_UNZIP_MORE_IN
        : s.repr == wuffs_base__suspension__short_write ? SO_UNZIP_MORE_ROOM
                                                        : SO_UNZIP_BAD;
}

// ---- Whole pictures ----
typedef struct any_decoder {
    union { wuffs_webp__decoder webp; wuffs_gif__decoder gif; wuffs_bmp__decoder bmp; };
    const bool *stop;
    bool given_up; // stop was true
} any_decoder;
static bool give_up(any_decoder *d) { return d->given_up = d->given_up || so_stopped(d->stop); }

// Called before each block of a lossy WebP; see the macros above.
static void look(void *vp8) {
    wuffs_vp8__decoder *v = vp8;
    if (give_up((any_decoder *)(void *)((u8 *)vp8 - offsetof(any_decoder, webp.private_data.f_vp8))))
        v->private_impl.f_mbw = v->private_impl.f_mbh = v->private_impl.f_width = v->private_impl.f_height = 0;
}

static wuffs_base__image_decoder *decoder_for(any_decoder *d, u8 first) {
    const u32 zeroed = WUFFS_INITIALIZE__ALREADY_ZEROED;
    if (first == 'R')
        return wuffs_webp__decoder__initialize(&d->webp, sizeof d->webp, WUFFS_VERSION, zeroed).repr
            ? NULL
            : wuffs_webp__decoder__upcast_as__wuffs_base__image_decoder(&d->webp);
    if (first == 'G')
        return wuffs_gif__decoder__initialize(&d->gif, sizeof d->gif, WUFFS_VERSION, zeroed).repr
            ? NULL
            : wuffs_gif__decoder__upcast_as__wuffs_base__image_decoder(&d->gif);
    return wuffs_bmp__decoder__initialize(&d->bmp, sizeof d->bmp, WUFFS_VERSION, zeroed).repr
        ? NULL
        : wuffs_bmp__decoder__upcast_as__wuffs_base__image_decoder(&d->bmp);
}

// Wuffs refuses a lossless WebP that also has a colour profile, EXIF or XMP. This makes a file of the picture alone and
// sets *size to its length. NULL: that is not needed, or there is no memory.
static u8 *picture_alone(const u8 *p, size_t *size) {
    if (*size < 30 || p[0] != 'R' || memcmp(p + 12, "VP8X", 4)) return NULL;
    for (size_t at = 12; *size - at >= 8;) {
        size_t n = so_l32(p + at + 4), left = *size - at;
        if (!memcmp(p + at, "VP8L", 4)) {
            n = SO_MIN(n + 8 + (n & 1), left);
            u8 *b = so_alloc(n + 12, 1);
            if (!b) return NULL;
            memcpy(b, p, 12);
            memcpy(b + 12, p + at, n);
            u32 rest = (u32)n + 4;
            for (u32 i = 0; i < 4; i++) b[4 + i] = (u8)(rest >> 8 * i);
            *size = n + 12;
            return b;
        }
        if (n > left - 8) break;
        at += SO_MIN(n + 8 + (n & 1), left);
    }
    return NULL;
}

i32 so_other_head(const u8 *p, size_t size, so_head *out) {
    any_decoder *d = so_alloc(1, sizeof *d);
    if (!d) return SOTTO_NO_MEMORY;
    wuffs_base__image_decoder *w = decoder_for(d, p[0]);
    wuffs_base__image_config ic = { 0 };
    size_t plain = size;
    u8 *alone = picture_alone(p, &plain);
    wuffs_base__io_buffer in = wuffs_base__ptr_u8__reader(alone ? alone : (u8 *)p, plain, true);
    bool ok = w && !wuffs_base__image_decoder__decode_image_config(w, &ic, &in).repr;
    *out = (so_head){ wuffs_base__pixel_config__width(&ic.pixcfg), wuffs_base__pixel_config__height(&ic.pixcfg), 1 };
    so_free(alone);
    so_free(d);
    if (p[0] == 'R') for (size_t at = 12; size - at >= 8;) {
        u32 n = so_l32(p + at + 4);
        // After the end of its data a lossy picture goes on with zeros, at 420 cycles per pixel, so a false size would
        // cost seconds. libwebp writes at least a byte for every 576 pixels, even when they all have one colour.
        u64 pixels = (u64)out->width * out->height;
        if (!memcmp(p + at, "VP8 ", 4) && (pixels / 1024 > size || pixels > SO_MOST_LOSSY)) ok = false;
        if (n > size - at - 8) break;
        if (!memcmp(p + at, "EXIF", 4)) out->turn = so_exif_turn(p + at + 8, n);
        at += SO_MIN((size_t)n + 8 + (n & 1), size - at);
    }
    return ok ? SOTTO_OK : SOTTO_BAD_FILE;
}

i32 so_other_decode(const u8 *p, size_t size, const so_cut *cut) {
    any_decoder *d = so_alloc(1, sizeof *d);
    wuffs_base__image_decoder *w = d ? decoder_for(d, p[0]) : NULL;
    wuffs_base__image_config ic = { 0 };
    u8 *alone = picture_alone(p, &size);
    wuffs_base__io_buffer in = wuffs_base__ptr_u8__reader(alone ? alone : (u8 *)p, size, true);
    i32 r = !d ? SOTTO_NO_MEMORY : w && !wuffs_base__image_decoder__decode_image_config(w, &ic, &in).repr ? SOTTO_OK : SOTTO_BAD_FILE;
    u8 *work = NULL, *all = NULL;
    so_shrinker to = { 0 };
    u32 wide = wuffs_base__pixel_config__width(&ic.pixcfg), high = wuffs_base__pixel_config__height(&ic.pixcfg);
    if (r) goto end;
    d->stop = cut->stop;
    u64 work_size = wuffs_base__image_decoder__workbuf_len(w).max_incl;
    size_t all_size = (size_t)wide * high * 4;
    work = work_size < SIZE_MAX / 2 ? so_alloc((size_t)work_size, 1) : NULL;
    all = so_alloc((size_t)wide * high, 4);
    if (!work || !all || !so_shrinker_open(&to, cut->left, cut->top, cut->wide, cut->high, cut->to_wide, cut->to_high, cut->out)) {
        r = SOTTO_NO_MEMORY;
        goto end;
    }
    wuffs_base__pixel_config__set(&ic.pixcfg, WUFFS_BASE__PIXEL_FORMAT__RGBA_PREMUL, 0, wide, high);
    wuffs_base__pixel_buffer pixels = { 0 };
    wuffs_base__status s = wuffs_base__pixel_buffer__set_from_slice(&pixels, &ic.pixcfg, wuffs_base__make_slice_u8(all, all_size));
    bool more = !s.repr;
    // In small steps, as Wuffs cannot be stopped inside a call.
    for (in.meta.wi = in.meta.ri; more && !give_up(d);) {
        in.meta.wi = SO_MIN(in.meta.wi + 1024, size);
        in.meta.closed = in.meta.wi == size;
        s = wuffs_base__image_decoder__decode_frame(w, &pixels, &in, WUFFS_BASE__PIXEL_BLEND__SRC, wuffs_base__make_slice_u8(work, (size_t)work_size), NULL);
        more = s.repr == wuffs_base__suspension__short_read && !in.meta.closed;
    }
    if (give_up(d)) { r = SOTTO_NOT_FOUND; goto end; }
    if (s.repr) { // cut off or damaged: accepted if some of it was decoded
        if (!all[0] && !memcmp(all, all + 1, all_size - 1)) { r = SOTTO_BAD_FILE; goto end; } // all bytes are 0
    }
    for (u32 y = cut->top; y < cut->top + cut->high && !give_up(d); y++) so_shrinker_row(&to, all + ((size_t)y * wide + cut->left) * 4);
    if (d->given_up) r = SOTTO_NOT_FOUND;
end:
    so_shrinker_close(&to);
    so_free(all);
    so_free(work);
    so_free(alone);
    so_free(d);
    return r;
}
