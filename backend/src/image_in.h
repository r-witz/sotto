// Shared by image*.c only: vectors of four floats, the scaler, and the functions that each decoder offers to image.c.
#ifndef SO_IMAGE_IN_H
#define SO_IMAGE_IN_H
#include "image.h"
#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#define SO_MOST_SIDE 65535u         // largest side of a picture
#define SO_MOST_PIXELS 100000000u   // for pictures that are read row by row
#define SO_MOST_WHOLE 50000000u     // for pictures that must be in memory as a whole: 200 MB
#define SO_MOST_LOSSY 16000000u     // for lossy WebP, where a file can make every pixel cost 420 cycles

typedef float f32x4 __attribute__((vector_size(16)));
typedef i32 i32x4 __attribute__((vector_size(16)));
typedef i16 i16x8 __attribute__((vector_size(16)));
typedef u8 u8x16 __attribute__((vector_size(16)));
typedef u8 u8x8 __attribute__((vector_size(8)));
typedef i16 i16x4 __attribute__((vector_size(8)));

static inline f32x4 f4(float x) { return (f32x4){ x, x, x, x }; }
static inline f32x4 f4_load(const float *p) { f32x4 v; memcpy(&v, p, 16); return v; }
static inline void f4_store(float *p, f32x4 v) { memcpy(p, &v, 16); }
static inline u8x16 u16_load(const u8 *p) { u8x16 v; memcpy(&v, p, 16); return v; }
static inline void u16_store(u8 *p, u8x16 v) { memcpy(p, &v, 16); }
static inline i16x8 widen(const u8 *p) { u8x8 v; memcpy(&v, p, 8); return __builtin_convertvector(v, i16x8); } // the 8 bytes at p

// Converts to bytes, limited to 0 to 255. Floats are rounded.
static inline u8x16 i16_bytes(i16x8 a, i16x8 b) {
#if defined(__SSE2__)
    return (u8x16)_mm_packus_epi16((__m128i)a, (__m128i)b);
#elif defined(__ARM_NEON)
    return (u8x16)vcombine_u8(vqmovun_s16((int16x8_t)a), vqmovun_s16((int16x8_t)b));
#else
    u8x16 r;
    for (int i = 0; i < 8; i++) { r[i] = (u8)SO_MIN(SO_MAX(a[i], 0), 255); r[i + 8] = (u8)SO_MIN(SO_MAX(b[i], 0), 255); }
    return r;
#endif
}
static inline u8x16 f16_bytes(f32x4 a, f32x4 b, f32x4 c, f32x4 d) {
#if defined(__SSE2__)
    __m128i l = _mm_packs_epi32(_mm_cvtps_epi32((__m128)a), _mm_cvtps_epi32((__m128)b)),
            h = _mm_packs_epi32(_mm_cvtps_epi32((__m128)c), _mm_cvtps_epi32((__m128)d));
    return (u8x16)_mm_packus_epi16(l, h);
#elif defined(__ARM_NEON)
#define SO_ROUND(v) vqmovn_s32(vcvtq_s32_f32(vaddq_f32((float32x4_t)(v), vdupq_n_f32(0.5f))))
    return (u8x16)i16_bytes((i16x8)vcombine_s16(SO_ROUND(a), SO_ROUND(b)), (i16x8)vcombine_s16(SO_ROUND(c), SO_ROUND(d)));
#undef SO_ROUND
#else
    f32x4 v[4] = { a, b, c, d };
    u8x16 r;
    for (int i = 0; i < 16; i++) { float x = v[i / 4][i % 4] + 0.5f; r[i] = (u8)(x > 0 ? x < 255 ? x : 255 : 0); }
    return r;
#endif
}
// Rounds to 16-bit integers. The values have to fit.
static inline void f8_shorts(i16 *to, f32x4 a, f32x4 b) {
#if defined(__SSE2__)
    _mm_storeu_si128((__m128i *)(void *)to, _mm_packs_epi32(_mm_cvtps_epi32((__m128)a), _mm_cvtps_epi32((__m128)b)));
#else
    for (int i = 0; i < 4; i++) { to[i] = (i16)(a[i] + (a[i] < 0 ? -0.5f : 0.5f)); to[i + 4] = (i16)(b[i] + (b[i] < 0 ? -0.5f : 0.5f)); }
#endif
}
// Exchanges rows and columns.
static inline void turn4(f32x4 v[4]) {
    f32x4 a = __builtin_shufflevector(v[0], v[1], 0, 4, 1, 5), b = __builtin_shufflevector(v[2], v[3], 0, 4, 1, 5);
    f32x4 c = __builtin_shufflevector(v[0], v[1], 2, 6, 3, 7), d = __builtin_shufflevector(v[2], v[3], 2, 6, 3, 7);
    v[0] = __builtin_shufflevector(a, b, 0, 1, 4, 5); v[1] = __builtin_shufflevector(a, b, 2, 3, 6, 7);
    v[2] = __builtin_shufflevector(c, d, 0, 1, 4, 5); v[3] = __builtin_shufflevector(c, d, 2, 3, 6, 7);
}

// One side of a scaled picture: which source samples make each output sample, and with what weights.
typedef struct so_span { u32 first, count; } so_span;
typedef struct so_axis {
    u32 from, count;    // the source samples that are used
    u32 to;             // output samples
    u32 most;           // room for weights per output sample
    so_span *span;      // one for each output sample; first is relative to from
    float *weight;      // most for each output sample; NULL: samples are copied unscaled
} so_axis;

// Where a coefficient of a JPEG file goes in its block, by its position in the file. Blocks are stored on their side
// (column * 8 + row), which saves turning them once. The last 16 entries are for damaged files.
extern const u8 so_jpeg_place[64 + 16];

// Scales a picture, or one colour plane of it. Source rows go in from the top, and finished rows are written as soon as possible.
typedef struct so_scaler {
    so_axis x, y;
    u32 lanes;          // 4: rows of RGBA; 1: rows of one component
    u32 seen;           // source rows so far
    u32 done, written;  // output rows that are complete, and those written to out
    u32 width, ring;    // floats in a row; rows in the ring, where output rows are added up
    float *rows;
    f32x4 *columns;
    u8 *out;
    size_t pitch;       // bytes from one output row to the next: to_wide * 4, also for one component, which fills a quarter of it
} so_scaler;
// Opens a scaler for the part of the source that starts at x0, y0 and is wide x high samples large; these need not be
// whole numbers. When it fails, everything has been freed.
bool so_scaler_open(so_scaler *s, u32 lanes, double x0, double wide, double y0, double high, u32 to_wide, u32 to_high, u8 *out);
void so_scaler_close(so_scaler *s);
// Takes count rows. The first one is row y of the source, and each begins with sample x.from. Rows must come in order;
// those that are not needed are skipped.
void so_scaler_rows(so_scaler *s, u32 y, const float *rows, size_t stride, u32 count);

// The same for rows of RGBA bytes. When the result is much smaller, whole blocks of pixels are averaged first.
typedef struct so_shrinker {
    so_scaler s;
    u32 left, wide;     // the columns wanted
    u32 top, high, seen;
    u32 block;          // side of the blocks that are averaged first
    u32 added;          // rows in sum so far
    u16 *sum;
    float *row;
} so_shrinker;
bool so_shrinker_open(so_shrinker *s, u32 left, u32 top, u32 wide, u32 high, u32 to_wide, u32 to_high, u8 *out);
void so_shrinker_close(so_shrinker *s);
// rgba begins with column `left`. The rows are top to top + high - 1, in order.
void so_shrinker_row(so_shrinker *s, const u8 *rgba);

// What a decoder is asked for: a part of the picture, and the size of the result. out has room for to_wide * to_high pixels.
typedef struct so_cut { u32 left, top, wide, high, to_wide, to_high; u8 *out; const bool *stop; } so_cut;
// Whether to give up. Decoders ask at least every few 100,000 cycles where that is possible. After the answer true they
// return SOTTO_NOT_FOUND, whatever happens later.
#if defined(SO_TEST)
extern u32 so_test_looks; // the nth call from now returns true (0: none)
#endif
static inline bool so_stopped(const bool *stop) {
#if defined(SO_TEST)
    if (stop && so_test_looks && !--so_test_looks) return true;
#endif
    return stop && __atomic_load_n(stop, __ATOMIC_RELAXED);
}
// The header: the size as stored, and the EXIF orientation (1 to 8).
typedef struct so_head { u32 width, height, turn; } so_head;

i32 so_jpeg_head(const u8 *p, size_t size, so_head *out);
i32 so_jpeg_decode(const u8 *p, size_t size, const so_cut *cut);
i32 so_png_head(const u8 *p, size_t size, so_head *out);
i32 so_png_decode(const u8 *p, size_t size, const so_cut *cut);
i32 so_other_head(const u8 *p, size_t size, so_head *out);  // WebP, GIF, BMP
i32 so_other_decode(const u8 *p, size_t size, const so_cut *cut);
u32 so_exif_turn(const u8 *p, size_t size);                 // the orientation in a TIFF block; 1 when there is none

typedef struct so_unzip so_unzip; // decompresses zlib data, with Wuffs
so_unzip *so_unzip_new(void);
void so_unzip_free(so_unzip *z);
typedef enum { SO_UNZIP_END, SO_UNZIP_MORE_IN, SO_UNZIP_MORE_ROOM, SO_UNZIP_BAD } so_unzip_state;
// Reads from *in, writes to *out, and moves both forward.
so_unzip_state so_unzip_run(so_unzip *z, const u8 **in, const u8 *in_end, u8 **out, u8 *out_end);
#endif
