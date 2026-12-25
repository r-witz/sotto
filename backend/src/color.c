/* Color Engine: see color.h for what it does, and docs/colours.md for how. Floating-point numbers are only added,
 * subtracted, multiplied, divided and square-rooted. IEEE 754 defines these operations to the last bit, so results do
 * not depend on the compiler, the processor or its maths library. */
#include "color.h"

#include <stddef.h>

#include "color_tables.h"

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#if defined(_WIN32) && defined(COLOR_ENGINE_SHARED)
/* The library uses no C library, so nothing else gives the DLL its entry point. */
int __stdcall DllMainCRTStartup(void *module, unsigned long reason, void *reserved);
int __stdcall DllMainCRTStartup(void *module, unsigned long reason, void *reserved) {
  (void)module, (void)reason, (void)reserved;
  return 1;
}
#endif

#if !defined(__GNUC__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "Color Engine needs Clang or GCC, and a little-endian processor"
#endif

/* NOINLINE is for functions that are called from several places or once per row: there is only one copy of them, and
 * the stack of a finished step does not stay in use. SMALL is for functions that run only a few times per picture: they
 * are compiled for size. */
#define NOINLINE __attribute__((noinline))
#if defined(__clang__)
#define SMALL __attribute__((minsize))
#else
#define SMALL __attribute__((cold))
#endif

/* Vectors of four lanes */
#define LANES 4
typedef float vf __attribute__((vector_size(16)));
typedef int32_t vi __attribute__((vector_size(16)));
static vi as_int(vf x) { return (vi)x; }
static vf as_float(vi x) { return (vf)x; }
static vf to_float(vi x) { return __builtin_convertvector(x, vf); }
static vi to_int(vf x) { return __builtin_convertvector(x, vi); }
static vf pick(vi mask, vf a, vf b) { return (vf)((mask & (vi)a) | (~mask & (vi)b)); }
#if defined(__clang__)
static vf rootv(vf x) { return __builtin_elementwise_sqrt(x); }
#else
static vf rootv(vf x) {
  for (int i = 0; i < LANES; i++) x[i] = __builtin_sqrtf(x[i]);
  return x;
}
#endif
/* The red, green and blue of LANES pixels */
static void split(const uint8_t *p, vf *colour) {
  vi v;
  __builtin_memcpy(&v, p, sizeof v);
  colour[0] = to_float(v & 255), colour[1] = to_float(v >> 8 & 255), colour[2] = to_float(v >> 16 & 255);
}
typedef uint16_t vh __attribute__((vector_size(16)));
typedef uint8_t vb __attribute__((vector_size(16)));
/* Writes LANES opaque pixels, whose channels are in sixteenths of a byte value. */
static void put_pixels(uint16_t *p, vi r, vi g, vi b) {
  vi rg = r | g << 16, ba = b | 255 * 16 << 16;
  vi first = __builtin_shufflevector(rg, ba, 0, 4, 1, 5), last = __builtin_shufflevector(rg, ba, 2, 6, 3, 7);
  __builtin_memcpy(p, &first, sizeof first);
  __builtin_memcpy(p + 8, &last, sizeof last);
}
static vh load_half(const uint16_t *p) {
  vh v;
  __builtin_memcpy(&v, p, sizeof v);
  return v;
}
static vh low(vb x) { return __builtin_convertvector(__builtin_shufflevector(x, x, 0, 1, 2, 3, 4, 5, 6, 7), vh); }
static vh high(vb x) { return __builtin_convertvector(__builtin_shufflevector(x, x, 8, 9, 10, 11, 12, 13, 14, 15), vh); }
/* The mean of the 4 pixels at a, and the mean of the 4 pixels at b */
static vh means(const uint8_t *a, const uint8_t *b) {
  vb x, y;
  __builtin_memcpy(&x, a, sizeof x);
  __builtin_memcpy(&y, b, sizeof y);
  vb first = (vb)__builtin_shufflevector((vi)x, (vi)y, 0, 4, 1, 5), last = (vb)__builtin_shufflevector((vi)x, (vi)y, 2, 6, 3, 7);
  return (low(first) + low(last) + (high(first) + high(last)) + 2) >> 2;
}
/* Loads 4 numbers; the other 4 lanes are 0. */
static vh load_low(const uint16_t *p) {
  vh v = {0};
  __builtin_memcpy(&v, p, 8);
  return v;
}
/* Adds the two halves of a, and the two halves of b. */
typedef int64_t vd __attribute__((vector_size(16)));
static vh halves(vh a, vh b) { return (vh)__builtin_shufflevector((vd)a, (vd)b, 0, 2) + (vh)__builtin_shufflevector((vd)a, (vd)b, 1, 3); }
/* x * by / 65536, rounded down */
static vh times(vh x, vh by) {
  typedef uint32_t wide __attribute__((vector_size(32)));
  return __builtin_convertvector(__builtin_convertvector(x, wide) * __builtin_convertvector(by, wide) >> 16, vh);
}
typedef uint8_t vb8 __attribute__((vector_size(8)));
/* Stores 8 numbers as bytes. */
static void put_half(uint8_t *p, vh x) {
  vb8 v = __builtin_convertvector(x, vb8);
  __builtin_memcpy(p, &v, 8);
}

/* A vector with x in every lane */
#define ALL(x) ((vf){0} + (x))

typedef union {
  vf v;
  float f[LANES];
} floats;
typedef union {
  vi v;
  int32_t i[LANES];
} ints;

/* The cells of the accent and the pixels of the small backdrop both come ROW to a row. Each row is processed in several
 * short passes over all of it instead of one long pass: the processor can then work on several vectors at once, where a
 * long chain of operations on one vector would make it wait. */
#define ROW 48
#define GROUPS (ROW / LANES)
typedef union {
  vf v[GROUPS];
  float f[ROW];
} row_floats;
typedef union {
  vi v[GROUPS];
  int32_t i[ROW];
} row_ints;

static vf load(const float *p) {
  vf v;
  __builtin_memcpy(&v, p, sizeof v);
  return v;
}
static void store(float *p, vf v) { __builtin_memcpy(p, &v, sizeof v); }

/* Limits x to 0 to most. */
static vf within(vf x, float most) {
  x = pick(x < 0, ALL(0), x);
  return pick(x > most, ALL(most), x);
}

static double root(double x) { return __builtin_sqrt(x); }
static double clamp(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }

/* Cube root for x > 0: a third of the exponent as a first guess, then two Halley steps. Where x can be 0, the caller
 * adds TINY first, which changes no other result. Without it the steps would need subnormal numbers, which 32-bit ARM
 * treats as zero, and end in 0 / 0. */
#define TINY 1e-30f
static vf root_guess(vf x) { return as_float(to_int(to_float(as_int(x)) * 0.333333333f) + 0x2a514067); }
static vf root_step(vf x, vf t) {
  vf c = t * t * t;
  return t * ((c + x + x) / (c + c + x));
}
static vf cube_root(vf x) { return root_step(x, root_step(x, root_guess(x))); }

/* log2 for x > 0 that is not subnormal */
static vf log_2(vf x) {
  vi i = as_int(x), e = (i - 0x3f3504f3) >> 23; /* leaves a mantissa in [sqrt(1/2), sqrt(2)) */
  vf m = as_float(i - e * (1 << 23));
  vf s = (m - 1.0f) / (m + 1.0f), z = s * s;
  return to_float(e) + s * (2.88539008f + z * (0.961800076f + z * (0.576584342f + z * 0.434259941f)));
}

/* 2^x for -120 < x < 120 */
static vf exp_2(vf x) {
  vi e = to_int(x + pick(x < 0, ALL(-0.5f), ALL(0.5f)));
  vf f = x - to_float(e);
  vf p = 1.0f + f * (0.693147181f + f * (0.240226507f + f * (0.0555041087f + f * (0.00961812911f +
         f * (0.00133335581f + f * 0.000154035304f)))));
  return p * as_float((e + 127) * (1 << 23));
}

/* --- Colour spaces ----------------------------------------------------------------------------------------------- */

/* half_linear[2 * v] is byte v in linear light. half_linear[2 * v + 1] is the smallest linear value that rounds to v + 1. */
static float to_linear(uint32_t byte) { return half_linear[2 * byte]; }

static NOINLINE SMALL uint32_t to_byte(double linear) {
  uint32_t lo = 0;
  for (uint32_t step = 128; step; step >>= 1)
    lo += (uint32_t)(linear >= (double)half_linear[2 * (lo + step) - 1]) * step;
  return lo;
}

typedef struct {
  vf L, a, b;
} labs;

/* Converts groups of LANES colours to OKLab, in place. On entry L, a and b hold linear red, green and blue. */
static NOINLINE void to_labs(labs *c, int groups) {
  labs t[GROUPS];
  for (int i = 0; i < groups; i++) {
    vf r = c[i].L, g = c[i].a, b = c[i].b;
    c[i].L = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b + TINY;
    c[i].a = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b + TINY;
    c[i].b = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b + TINY;
    t[i] = (labs){root_guess(c[i].L), root_guess(c[i].a), root_guess(c[i].b)};
  }
  for (int k = 0; k < 2; k++)
    for (int i = 0; i < groups; i++) t[i] = (labs){root_step(c[i].L, t[i].L), root_step(c[i].a, t[i].a), root_step(c[i].b, t[i].b)};
  for (int i = 0; i < groups; i++) {
    vf l = t[i].L, m = t[i].a, s = t[i].b;
    c[i].L = 0.2104542553f * l + 0.793617785f * m - 0.0040720468f * s;
    c[i].a = 1.9779984951f * l - 2.428592205f * m + 0.4505937099f * s;
    c[i].b = 0.0259040371f * l + 0.7827717662f * m - 0.808675766f * s;
  }
}

/* The linear light of one channel of LANES pixels */
static vf linear_of(const uint8_t *p) {
  floats x;
  for (int i = 0; i < LANES; i++) x.f[i] = to_linear(p[i * 4]);
  return x.v;
}

typedef struct {
  double r, g, b;
} rgb;

/* From OKLab to linear red, green and blue, which can lie outside 0 to 1 */
static rgb from_lab(double L, double a, double b) {
  double l = L + 0.3963377774 * a + 0.2158037573 * b;
  double m = L - 0.1055613458 * a - 0.0638541728 * b;
  double s = L - 0.0894841775 * a - 1.291485548 * b;
  l = l * l * l, m = m * m * m, s = s * s * s;
  rgb o;
  o.r = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
  o.g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
  o.b = -0.0041960863 * l - 0.7034186147 * m + 1.707614701 * s;
  return o;
}

static uint32_t pack(rgb c) { return to_byte(c.r) << 16 | to_byte(c.g) << 8 | to_byte(c.b); }

static int in_gamut(rgb c) {
  return c.r >= -0.001 && c.r <= 1.001 && c.g >= -0.001 && c.g <= 1.001 && c.b >= -0.001 && c.b <= 1.001;
}

static double luminance(uint32_t c) {
  return 0.2126 * (double)to_linear(c >> 16 & 255) + 0.7152 * (double)to_linear(c >> 8 & 255) +
         0.0722 * (double)to_linear(c & 255);
}

/* The WCAG contrast ratio of two colours. */
static double contrast_of(uint32_t a, uint32_t b) {
  double x = luminance(a), y = luminance(b);
  return x > y ? (x + 0.05) / (y + 0.05) : (y + 0.05) / (x + 0.05);
}

/* --- From a seed to an accent ------------------------------------------------------------------------------------ */

#define INK 0x0a0a0cu
#define WHITE 0xffffffu

/* A colour as OKLab lightness, chroma, and the direction of its hue (cosine and sine) */
typedef struct {
  double L, C, x, y;
} seed_t;

/* The colour with this lightness and hue, and with as much chroma up to C as a screen can show */
static NOINLINE SMALL uint32_t show(double L, double C, const seed_t *s) {
  rgb c;
  do {
    c = from_lab(L, C * s->x, C * s->y);
    C -= 0.004;
  } while (C > 0 && !in_gamut(c));
  return pack(c);
}

/* The same, but with at least this contrast to `ground`: darkened step by step when the ground is white, lightened when
 * it is INK. It stops at a lightness of 0.3 or 0.95. */
static NOINLINE SMALL uint32_t show_on(uint32_t ground, double L, double C, const seed_t *s, double contrast) {
  double step = ground == INK ? 0.01 : -0.01;
  uint32_t c = show(L, C, s);
  while (contrast_of(c, ground) < contrast && (ground == INK ? L < 0.95 : L > 0.3)) c = show(L += step, C, s);
  return c;
}

/* The lightness at which this hue is purest on a screen: low for blue and red, high for yellow. The search finds the
 * highest ratio of chroma to lightness that keeps every channel at or above 0. With that ratio, the hue is purest where
 * the brightest channel reaches 1. */
static SMALL double purest(const seed_t *s) {
  double lo = 0, hi = 0.8;
  for (int i = 0; i < 16; i++) {
    double S = (lo + hi) * 0.5;
    rgb c = from_lab(1, S * s->x, S * s->y);
    if (c.r >= 0 && c.g >= 0 && c.b >= 0)
      lo = S;
    else
      hi = S;
  }
  rgb c = from_lab(1, lo * s->x, lo * s->y);
  double most = c.r > c.g ? c.r : c.g;
  floats L = {cube_root(ALL((float)(1 / (c.b > most ? c.b : most))) + TINY)};
  return (double)L.f[0];
}

/* Rises from 0 at lo to 1 at hi. */
static double ramp(double v, double lo, double hi) { return clamp((v - lo) / (hi - lo), 0, 1); }

/* The lightness of the accent on the dark theme. Every colour reads well at 0.76, but red turns pink there. So the
 * colour's own tone is found first, between the lightness at which its hue is purest and the one it has on the cover.
 * If that is lighter than 0.76, it is used. If it is darker, the result moves from 0.76 towards it: one half of the way
 * for warm colours (hues of 15 to 115 degrees, fading out to 0 and 130), the other half for vivid ones. A vivid red
 * goes all the way, while a dull blue, which looks tired when dark, stays light. */
static SMALL double dark_lightness(const seed_t *s) {
  double own = 0.76 + (clamp(purest(s), 0.64, 0.86) - 0.76) * ramp(s->C, 0, 0.12);
  own = 0.65 * own + 0.35 * clamp(s->L, 0.64, 0.86);
  if (own > 0.76) return own;
  double warm = ramp(s->x * 0.42261826174069944 + s->y * 0.90630778703664994, 0.42261826174069944, 0.64278760968653933);
  double vivid = ramp(s->C, 0.07, 0.11);
  return 0.76 + (own - 0.76) * 0.5 * (warm + vivid);
}

static SMALL void paint(const seed_t *s, int light, color_engine_look *out) {
  double C = clamp(s->C * (light ? 2 : 1.95), light ? 0.14 : 0.095, light ? 0.26 : 0.24);
  if (!light) {
    double L = dark_lightness(s);
    out->fill = out->line = show_on(INK, L, C, s, 5);
    out->text = show_on(INK, L, C, s, 7);
    out->on_fill = INK;
    return;
  }
  out->text = show_on(WHITE, 0.6, C, s, 4.8);
  /* Yellows, 62 to 125 degrees: a bright fill under dark text, and something darker for thin lines */
  if (s->y * 0.46947156278589081 - s->x * 0.88294759285892694 > 0 &&
      s->x * 0.81915204428899178 + s->y * 0.57357643635104609 > 0) {
    out->fill = show(0.8, C < 0.15 ? 0.15 : C, s);
    out->line = show_on(WHITE, 0.72, C, s, 3.1);
    out->on_fill = INK;
  } else {
    out->fill = out->line = show_on(WHITE, 0.66, C, s, 3.5);
    out->on_fill = WHITE;
  }
}

/* --- From pixels to cells ---------------------------------------------------------------------------------------- */

/* The cover is averaged into two grids of cells: 48 x 48 for the accent, and 62 x 62 for the backdrop. The backdrop is
 * computed at half its size, with EDGE more cells on every side for the blur to read from. */
#define CELLS ((uint32_t)ROW)
#define SIDE ((int)COLOR_ENGINE_SIDE)
#define HALF ROW
#define EDGE 7
#define FULL (HALF + 2 * EDGE)

/* A cover of any size is read at POINTS x POINTS points, so the time hardly depends on its size. A point is 4
 * neighbouring pixels in each of two rows. */
#define POINTS (2u * FULL)

#define SMALL_COVER 200 /* pixels */

#define ACCENT_ROW (CELLS * 4) /* bytes */
#define BACKDROP_ROW ((FULL + LANES) * 4) /* padded, as whole vectors are read past the last cell */
typedef struct {
  uint8_t accent[CELLS * ACCENT_ROW], backdrop[FULL * BACKDROP_ROW];
} all_cells;

typedef vh points_row[FULL]; /* each vector holds two points */

/* Averages two rows of points into a row of backdrop cells, two cells at a time. A cell is 2 x 2 points, and each point
 * is the sum of two rows of pixels: hence the division by 8. */
static void backdrop_cells(const points_row a, const points_row b, uint8_t *out) {
  for (uint32_t k = 0; k < FULL; k += 2, out += 8) {
    vh one = a[k] + b[k], two = a[k + 1] + b[k + 1];
    put_half(out, (halves(one, two) + 4) >> 3);
  }
}

/* How the cells of the accent lie on the points, both across and down: cell k covers 2 or 3 points, from[k] up to but
 * not including from[k + 1]. */
typedef struct {
  uint8_t from[CELLS + 1];
  uint16_t wide[CELLS * 4]; /* all ones for cells of 3 points */
} layout;

/* Averages the last `tall` (2 or 3) rows of points, up to row y, into a row of accent cells, two cells at a time. */
static void accent_cells(const points_row *rows, uint32_t y, uint32_t tall, const layout *l, uint8_t *out) {
  points_row sums;
  for (uint32_t k = 0; k < FULL; k++) {
    sums[k] = rows[y % 3][k] + rows[(y + 2) % 3][k];
    if (tall > 2) sums[k] += rows[(y + 1) % 3][k];
  }
  /* 65536 / count, plus a little, so that an exact mean is not rounded down to the number below. The results are right
   * for every possible sum. */
  vh two = (vh){0} + (uint16_t)(65536 / (4 * tall) + 1), three = (vh){0} + (uint16_t)(65536 / (6 * tall) + 1), half = (vh){0} + (uint16_t)tall;
  for (uint32_t k = 0; k < CELLS; k += 2, out += 8) {
    const uint16_t *a = (const uint16_t *)sums + l->from[k] * 4, *b = (const uint16_t *)sums + l->from[k + 1] * 4;
    vh wide = load_half(l->wide + k * 4), one = load_half(a), other = load_half(b);
    vh sum = halves(one, other) + ((vh)__builtin_shufflevector((vd)load_low(a + 8), (vd)load_low(b + 8), 0, 2) & wide);
    put_half(out, times(sum + 2 * half + (half & wide), (wide & three) | (~wide & two)));
  }
}

/* Reads two rows of pixels into one row of points. `at` is where the first point lies and `step` the distance between
 * points, both in 65536ths of a pixel. */
static NOINLINE void read_rows(const uint8_t *upper, const uint8_t *lower, uint32_t width, uint32_t at, uint32_t step, points_row out) {
  uint32_t a = at >> 16; /* the second of the 4 pixels */
  /* Only the first point can start before the row, and only the last two can end after it. */
  a += !a;
  for (uint32_t k = 0; k < FULL; k++) {
    uint32_t b = (at + step) >> 16;
    if (k == FULL - 1) a = a + 3 > width ? width - 3 : a, b = b + 3 > width ? width - 3 : b;
    size_t i = (size_t)a * 4 - 4, j = (size_t)b * 4 - 4;
    out[k] = means(upper + i, upper + j) + means(lower + i, lower + j);
    at += 2 * step, a = at >> 16;
  }
}

static NOINLINE SMALL void read_cover(const uint8_t *rgba, uint32_t width, uint32_t height, all_cells *out) {
  points_row rows[3]; /* a ring of the last three */
  layout l;
  for (uint32_t k = 0; k <= CELLS; k++) l.from[k] = (uint8_t)(k * POINTS / CELLS);
  for (uint32_t k = 0; k < CELLS * 4; k++) l.wide[k] = l.from[k / 4 + 1] - l.from[k / 4] > 2 ? 0xffff : 0;
  uint32_t step = (width << 16) / POINTS;
  for (uint32_t y = 0, j = 0; y < POINTS; y++) {
    const uint8_t *row[2];
    for (uint32_t i = 0; i < 2; i++) row[i] = rgba + (size_t)((4 * y + 2 * i + 1) * height / (4 * POINTS)) * width * 4;
    /* Each row of points starts at a different offset, so that a regular pattern in the cover cannot line up with the points. */
    uint32_t shift = (uint32_t)((uint64_t)step * ((y * 40503 + 32768) & 0xffff) >> 16);
    /* In a small cover 4 neighbouring pixels would be too wide for a point: one pixel is used 4 times instead. */
    if (width < SMALL_COVER) {
      uint32_t points[2][POINTS * 4];
      for (uint32_t i = 0; i < 2; i++)
        for (uint32_t x = 0; x < POINTS * 4; x++) __builtin_memcpy(&points[i][x], row[i] + (size_t)((shift + x / 4 * step) >> 16) * 4, 4);
      read_rows((const uint8_t *)points[0], (const uint8_t *)points[1], POINTS * 4, 1 << 16, 4 << 16, rows[y % 3]);
    } else {
      read_rows(row[0], row[1], width, shift, step, rows[y % 3]);
    }
    if (y % 2) backdrop_cells(rows[(y + 2) % 3], rows[y % 3], out->backdrop + y / 2 * BACKDROP_ROW);
    if (y + 1 == l.from[j + 1]) accent_cells(rows, y, y + 1 - l.from[j], &l, out->accent + j * ACCENT_ROW), j++;
  }
}

/* --- From cells to a seed ---------------------------------------------------------------------------------------- */

/* There are no hard limits here: the weight of a cell changes gradually, and hues are compared over wide windows with
 * soft edges. Small differences between two files of the same cover therefore hardly ever change the choice. */

#define HUES 72 /* of 5 degrees each */

/* Totals for each hue: the weight of its cells, and their lightness, chroma and direction, each multiplied by the weight */
typedef struct {
  float weight[HUES];
  vf sum[HUES];
} hues_t;

/* Rises from 0 at lo to 1 at hi. */
static vf rise(vf x, float lo, float hi) {
  return within((x - lo) * (1 / (hi - lo)), 1);
}

/* The absolute value */
static vf size_of(vf x) { return as_float(as_int(x) & 0x7fffffff); }

/* The hue of a direction, in 72nds of a turn: an arc tangent that is accurate to a third of a degree */
static vi hue_of(vf x, vf y) {
  vf across = size_of(x), up = size_of(y);
  vi steep = (up > across);
  vf t = pick(steep, across, up) / (pick(steep, up, across) + 1e-20f);
  vf turn = t * (11.1428128f - 2.19956613f * t * t);
  turn = pick(steep, 18.0f - turn, turn);
  turn = pick(x < 0, 36.0f - turn, turn);
  turn = pick(y < 0, 72.0f - turn, turn);
  vi hue = to_int(turn);
  return hue & (hue < HUES);
}

/* Whether LANES cells are all too grey to count. A colour whose red and green, and whose green and blue, differ by 2 or
 * less never counts: this was checked for all of them. */
static int all_grey(const uint8_t *cells) {
  vi v;
  __builtin_memcpy(&v, cells, sizeof v);
  vi red = v & 255, green = v >> 8 & 255, blue = v >> 16 & 255;
  vd far = (vd)(((red - green + 2) | (green - red + 2) | (green - blue + 2) | (blue - green + 2)) >> 31);
  return !(far[0] | far[1]);
}

/* Adds a row of cells to the totals of their hues. Returns `coloured` plus the number of cells in the row that have a
 * colour; faint colours count in part. */
static NOINLINE float add_cells(const uint8_t *cells, hues_t *hues, float coloured) {
  labs c[GROUPS];
  vf C[GROUPS], power[GROUPS], sum[ROW];
  row_floats weight, count;
  row_ints hue;
  int groups = 0;
  for (int i = 0; i < GROUPS; i++, cells += LANES * 4)
    if (!all_grey(cells)) c[groups++] = (labs){linear_of(cells), linear_of(cells + 1), linear_of(cells + 2)};
  to_labs(c, groups);
  for (int i = 0; i < groups; i++) {
    C[i] = rootv(c[i].a * c[i].a + c[i].b * c[i].b);
    /* `seen` is 0 for grey, black and white. */
    vf seen = rise(C[i], 0.008f, 0.032f) * rise(c[i].L, 0.12f, 0.22f) * (1.0f - rise(c[i].L, 0.95f, 0.99f));
    count.v[i] = seen * (0.35f * rise(C[i], 0.014f, 0.034f) + 0.65f * rise(C[i], 0.025f, 0.055f));
    weight.v[i] = seen, power[i] = 1.9f * log_2(C[i] + 1e-9f);
  }
  for (int i = 0; i < groups; i++) weight.v[i] *= exp_2(power[i]);
  for (int i = 0; i < groups; i++) {
    vf w = weight.v[i], per = w / (C[i] + 1e-9f), L = c[i].L * w, Cw = C[i] * w, x = c[i].a * per, y = c[i].b * per;
    hue.v[i] = hue_of(c[i].a, c[i].b);
    /* Transpose: from one vector per quantity to one vector per cell */
    vf p = __builtin_shufflevector(L, Cw, 0, 4, 1, 5), q = __builtin_shufflevector(L, Cw, 2, 6, 3, 7);
    vf r = __builtin_shufflevector(x, y, 0, 4, 1, 5), s = __builtin_shufflevector(x, y, 2, 6, 3, 7);
    vf *cell = &sum[i * LANES];
    cell[0] = __builtin_shufflevector(p, r, 0, 1, 4, 5), cell[1] = __builtin_shufflevector(p, r, 2, 3, 6, 7);
    cell[2] = __builtin_shufflevector(q, s, 0, 1, 4, 5), cell[3] = __builtin_shufflevector(q, s, 2, 3, 6, 7);
  }
  for (int i = 0; i < groups * LANES; i++) {
    int h = hue.i[i];
    hues->weight[h] += weight.f[i], hues->sum[h] += sum[i], coloured += count.f[i];
  }
  return coloured;
}

/* Adds up the hues around `at`, with weights that fall to 0 at `reach` hues from at + off. Returns the distance from
 * `at` to their centre. */
static NOINLINE SMALL float around(const hues_t *hues, int at, float off, float reach, floats *sum, float *weight) {
  float middle = 0;
  *weight = 0, sum->v = ALL(0);
  for (int d = -9; d <= 9; d++) {
    float far = (float)d - off, part = 1 - (far < 0 ? -far : far) / reach;
    if (part <= 0) continue;
    int h = (at + d + HUES) % HUES;
    float w = part * hues->weight[h];
    *weight += w, sum->v += part * hues->sum[h], middle += w * (float)d;
  }
  return *weight > 0 ? middle / *weight : 0;
}

/* The hue with the most weight around it. Neighbours count less with distance, and not at all from 6 hues away. */
static int fullest(const hues_t *hues) {
  enum { REACH_HUES = 5, PAD = 8 };
  float line[PAD + HUES + PAD], most = 0;
  int best = 0;
  for (int i = 0; i < PAD + HUES + PAD; i++) line[i] = hues->weight[(i + HUES - PAD) % HUES];
  for (int i = 0; i < HUES; i += LANES) {
    floats sum = {ALL(0)};
    for (int d = -REACH_HUES; d <= REACH_HUES; d++) sum.v += (1 - (float)(d < 0 ? -d : d) / 6) * load(line + PAD + i + d);
    for (int k = 0; k < LANES; k++)
      if (sum.f[k] > most) most = sum.f[k], best = i + k;
  }
  return best;
}

/* Chooses the colour of the cover: the mean of the cells around the fullest hue, where more colourful cells count more.
 * Returns 0 when less than 7 % of the cover has a colour. */
static SMALL int choose(const all_cells *cells, seed_t *out) {
  hues_t hues;
  for (int i = 0; i < HUES; i++) hues.weight[i] = 0, hues.sum[i] = ALL(0);
  float coloured = 0, weight;
  for (uint32_t j = 0; j < CELLS; j++) coloured = add_cells(cells->accent + j * ACCENT_ROW, &hues, coloured);
  if (coloured < 0.07f * (float)(CELLS * CELLS)) return 0;
  int best = fullest(&hues);
  floats sum; /* lightness, chroma and direction */
  /* The inner call finds the centre of the hues around `best`, and the outer one adds up the hues around that centre. */
  around(&hues, best, around(&hues, best, 0, 5, &sum, &weight), 5, &sum, &weight);
  double x = (double)sum.f[2], y = (double)sum.f[3], d = root(x * x + y * y);
  if (!(d > 0) || !(weight > 0)) return 0;
  out->L = (double)(sum.f[0] / weight);
  out->C = (double)(sum.f[1] / weight);
  out->x = x / d;
  out->y = y / d;
  return 1;
}

/* --- The picture behind the page --------------------------------------------------------------------------------- */

#define REACH 9 /* 3 standard deviations of about 3 cells */

/* The blur has a variance of 36 at full size, part of which comes from averaging into cells and from enlarging. That
 * leaves 8.75 for this step, at half size. The weights are 2^(-0.0824397 i^2), divided by the sum of all 19. */
static const float kernel[REACH + 1] = {0.135036081f, 0.127536058f, 0.107444093f, 0.0807418004f, 0.0541228577f,
                                         0.0323615484f, 0.0172601361f, 0.00821155868f, 0.00348476297f, 0.0013191289f};

/* A row as three planes: red, green and blue */
typedef float planes[3 * HALF];

/* Blurs half a plane of a row. Each result is the weighted sum of 19 values, one from each pointer in `at`, `from`
 * floats after it. It works on as many lanes at once as the registers hold, so that additions need not wait for each
 * other. */
#define SPAN (HALF / 2)
static NOINLINE void blur(const float *const *at, int from, float *out) {
  vf sum[SPAN / LANES];
  for (int g = 0; g < SPAN / LANES; g++) sum[g] = kernel[0] * load(at[REACH] + from + g * LANES);
  for (int i = 1; i <= REACH; i++) {
    const float *a = at[REACH - i] + from, *b = at[REACH + i] + from;
    for (int g = 0; g < SPAN / LANES; g++) sum[g] += kernel[i] * (load(a + g * LANES) + load(b + g * LANES));
  }
  for (int g = 0; g < SPAN / LANES; g++) store(out + g * LANES, sum[g]);
}

/* Blurs one row of the small picture along the row. Beyond its ends the last cell is repeated. */
static NOINLINE void blur_along(const uint8_t *cells, float *out) {
  enum { PAD = REACH - EDGE, LINE = FULL + 2 * PAD + LANES };
  float line[3][LINE];
  const float *at[2 * REACH + 1];
  for (int x = 0; x < FULL; x += LANES) {
    vf colour[3];
    split(cells + x * 4, colour);
    for (int c = 0; c < 3; c++) store(&line[c][x + PAD], colour[c]);
  }
  for (int c = 0; c < 3; c++)
    for (int x = 0; x < PAD; x++) line[c][x] = line[c][PAD], line[c][FULL + PAD + x] = line[c][FULL + PAD - 1];
  for (int i = 0; i <= 2 * REACH; i++) at[i] = line[0] + i;
  for (int i = 0; i < 6; i++) blur(at, i / 2 * LINE + i % 2 * SPAN, out + i * SPAN);
}

/* LANES entries of half_linear */
static vf from_table(vi at) {
  ints k = {at};
  floats x;
  for (int i = 0; i < LANES; i++) x.f[i] = half_linear[k.i[i]];
  return x.v;
}

/* Converts tints to bytes. A tint is never darker than 0.41. From there on this curve gives the right byte or the one
 * below it, and at most 254; the table tells which. */
static vi tint_byte(vf linear) {
  linear = pick(linear > 1, ALL(1), linear);
  vi guess = to_int(89.4f + linear * (225.9f - 60.6f * linear));
  return guess - (vi)(linear >= from_table(guess * 2 + 1));
}

/* Turns colours into clean pale tints and greys into white, like light through coloured paper. `bytes` holds LANES
 * values of red, of green and of blue in turn. */
static NOINLINE void pale(vi *bytes) {
  union {
    labs c[GROUPS];
    vf v[3 * GROUPS];
  } row;
  labs *c = row.c;
  for (int i = 0; i < 3 * GROUPS; i++) row.v[i] = from_table(bytes[i] * 2);
  to_labs(c, GROUPS);
  for (int i = 0; i < GROUPS; i++) {
    vf C = rootv(c[i].a * c[i].a + c[i].b * c[i].b);
    vf v = 1.0f - exp_2(-31.8237537f * C); /* 1 - e^(-1.5 C / 0.068) */
    vf k = 0.068f * v / (C + 1e-9f);
    c[i] = (labs){0.985f - 0.085f * v + 0.012f * (c[i].L - 0.5f), c[i].a * k, c[i].b * k};
  }
  for (int i = 0; i < GROUPS; i++) {
    vf L = c[i].L, a = c[i].a, b = c[i].b;
    vf l = L + 0.3963377774f * a + 0.2158037573f * b;
    vf m = L - 0.1055613458f * a - 0.0638541728f * b;
    vf s = L - 0.0894841775f * a - 1.291485548f * b;
    l = l * l * l, m = m * m * m, s = s * s * s;
    row.v[3 * i] = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    row.v[3 * i + 1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    row.v[3 * i + 2] = -0.0041960863f * l - 0.7034186147f * m + 1.707614701f * s;
  }
  for (int i = 0; i < 3 * GROUPS; i++) bytes[i] = tint_byte(row.v[i]);
}

#define SAMPLES (SIDE * SIDE / 9) /* every ninth pixel */

/* Copies to `to` the samples on which text is not readable at this opacity: those too light on the dark theme, or too
 * dark on the light one. The samples in `from` are `apart` bytes from each other. Returns how many were copied. */
static NOINLINE int unreadable(const uint8_t *from, int apart, int count, float opacity, int light, uint8_t *to) {
  /* linear: the linear light of each byte when it is drawn at this opacity over the page. The mix lies between two byte
   * values, and always below 255. */
  float under = (light ? 250.0f : 10.0f) * (1.0f - opacity), linear[256];
  int bad = 0;
  for (int i = 0; i < 256; i++) {
    float v = (float)i * opacity + under;
    int below = (int)v;
    float a = to_linear((uint32_t)below), b = to_linear((uint32_t)below + 1);
    linear[i] = a + (b - a) * (v - (float)below);
  }
  float sign = light ? -1 : 1, red = 0.2126f * sign, green = 0.7152f * sign, blue = 0.0722f * sign, limit = light ? -0.47f : 0.085f;
  for (int i = 0; i < count; i++, from += apart) {
    __builtin_memcpy(to + bad * 4, from, 4);
    bad += red * linear[from[0]] + green * linear[from[1]] + blue * linear[from[2]] > limit;
  }
  return bad;
}

/* A row of RGBA pixels in sixteenths of a byte value */
typedef uint16_t half_row[HALF * 4];

/* Makes a blurred row more vivid, turns it into pale tints on the light theme, and writes it in sixteenths. */
static NOINLINE void finish_row(const float *v, int light, uint16_t *to) {
  vi p[3 * GROUPS];
  float scale = light ? 1 : 16;
  for (int i = 0; i < GROUPS; i++) {
    vf red = load(v + i * LANES), green = load(v + HALF + i * LANES), blue = load(v + 2 * HALF + i * LANES);
    vf grey = 0.5f * (0.213f * red + 0.715f * green + 0.072f * blue); /* the same as saturate(1.5) in CSS */
    p[3 * i] = to_int(within(1.5f * red - grey, 255) * scale + 0.5f);
    p[3 * i + 1] = to_int(within(1.5f * green - grey, 255) * scale + 0.5f);
    p[3 * i + 2] = to_int(within(1.5f * blue - grey, 255) * scale + 0.5f);
  }
  if (light) pale(p);
  int unit = light ? 16 : 1;
  for (int i = 0; i < GROUPS; i++) put_pixels(to + i * LANES * 4, p[3 * i] * unit, p[3 * i + 1] * unit, p[3 * i + 2] * unit);
}

/* Writes one row of the result, twice as wide. It lies a quarter of the way from the row `near` to the row `far`, and
 * each of its pixels a quarter of the way to the next one. */
static NOINLINE void enlarge(const uint16_t *near, const uint16_t *far, uint8_t *out) {
  vh here = 3 * load_half(near) + load_half(far), before = __builtin_shufflevector(here, here, 0, 1, 2, 3, 0, 1, 2, 3);
  for (int k = 8; k <= HALF * 4; k += 8, out += 16) {
    vh next = k < HALF * 4 ? 3 * load_half(near + k) + load_half(far + k) : __builtin_shufflevector(here, here, 4, 5, 6, 7, 4, 5, 6, 7);
    vh middle = 3 * here + 128;
    vh left = middle + __builtin_shufflevector(before, here, 4, 5, 6, 7, 8, 9, 10, 11);
    vh right = middle + __builtin_shufflevector(here, next, 4, 5, 6, 7, 8, 9, 10, 11);
    vi v = (vi)__builtin_convertvector(__builtin_shufflevector(left, right, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15) >> 8, vb);
    v = __builtin_shufflevector(v, v, 0, 2, 1, 3); /* alternate the pixels from left and right */
    __builtin_memcpy(out, &v, sizeof v);
    before = here, here = next;
  }
}

/* Lowers the opacity in steps of 0.02, from 0.92 on the light theme or 0.72 on the dark one, until text is readable on
 * 94 % of the samples. Less opacity never makes text less readable, so this is a binary search, and samples that were
 * readable need not be looked at again. */
static SMALL float readable_opacity(const uint8_t *image, int light, uint8_t (*kept)[SAMPLES * 4]) {
  double most = light ? 0.92 : 0.72;
  int apart = 36, count = SAMPLES, turn = 0, low = 0, high = light ? 38 : 28;
  /* The highest opacity comes first: on the light theme it is nearly always right. */
  for (int step = 0; low < high; step = (low + high) / 2) {
    int bad = unreadable(image, apart, count, (float)(most - 0.02 * step), light, kept[turn]);
    if (bad <= SAMPLES * 6 / 100)
      high = step;
    else
      low = step + 1, image = kept[turn], apart = 4, count = bad, turn = !turn;
  }
  return (float)(most - 0.02 * low);
}

/* Draws the backdrop, and returns the opacity for it. */
static NOINLINE SMALL float draw_backdrop(const all_cells *cells, int light, uint8_t *out) {
  union { /* the samples are only needed when the picture is done */
    planes rows[2 * REACH + 1]; /* a ring of the last blurred rows */
    uint8_t kept[2][SAMPLES * 4];
  } work;
  half_row half[2]; /* the last two rows; each row of the result lies between them */
  uint8_t *row = out;
  for (int y = 0, done = 0; y <= HALF; y++, row += 2 * SIDE * 4) {
    uint16_t *now = half[y & 1], *before = half[!(y & 1)];
    if (y < HALF) {
      for (; done < FULL && done <= y + EDGE + REACH; done++) blur_along(cells->backdrop + done * BACKDROP_ROW, work.rows[done % (2 * REACH + 1)]);
      const float *at[2 * REACH + 1];
      for (int i = 0; i <= 2 * REACH; i++) {
        int from = y + i + EDGE - REACH; /* beyond the top and bottom the end rows are repeated */
        at[i] = work.rows[(from < 0 ? 0 : from >= FULL ? FULL - 1 : from) % (2 * REACH + 1)];
      }
      planes v;
      for (int i = 0; i < 6; i++) blur(at, i * SPAN, v + i * SPAN);
      finish_row(v, light, now);
    }
    if (y) enlarge(before, y < HALF ? now : before, row - SIDE * 4); /* nearer to the row before */
    if (y < HALF) enlarge(now, y ? before : now, row);
  }
  return readable_opacity(out, light, work.kept);
}

SMALL int color_engine_look_of(const uint8_t *rgba, uint32_t width, uint32_t height, int light, color_engine_look *out) {
  if (!width || !height || width > COLOR_ENGINE_MAX_SIDE || height > COLOR_ENGINE_MAX_SIDE) return 0;
  all_cells cells;
  read_cover(rgba, width, height, &cells);
  seed_t s;
  if (choose(&cells, &s))
    paint(&s, light, out);
  else
    out->fill = out->line = out->text = light ? INK : WHITE, out->on_fill = light ? WHITE : INK;
  out->opacity = draw_backdrop(&cells, light, out->backdrop);
  return 1;
}
