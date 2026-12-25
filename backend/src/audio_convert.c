// Converts the blocks that decoders give to interleaved samples of any format. It rounds to nearest and does not dither
// or resample.
#include "audio_in.h"

// Rounds a float sample to an integer and clips it. NaN becomes silence.
#define TO_INT(name, half, lo, hi) \
    static inline int32_t name(double v) { \
        v *= (half); \
        v = v != v ? 0 : v < (lo) ? (lo) : v > (hi) ? (hi) : v; \
        return (int32_t)__builtin_rint(v); \
    }
TO_INT(f_s16, 32768.0, -32768.0, 32767.0)
TO_INT(f_s24, 8388608.0, -8388608.0, 8388607.0)
TO_INT(f_s32, 2147483648.0, -2147483648.0, 2147483647.0)

static inline int32_t i_s16(int32_t x) { x = ((x >> 15) + 1) >> 1; return x > 32767 ? 32767 : x; }
static inline int32_t i_s24(int32_t x) { x = ((x >> 7) + 1) >> 1; return x > 8388607 ? 8388607 : x; }

typedef struct { uint8_t b[3]; } s24;
static inline s24 pack24(int32_t v) { return (s24){{(uint8_t)v, (uint8_t)((uint32_t)v >> 8), (uint8_t)((uint32_t)v >> 16)}}; }

// One loop per pair of formats. Stereo has a loop of its own, so that the compiler can vectorise it.
#define LOOP(IN, OUT, EXPR) do { \
        OUT *restrict o = out; \
        size_t st = b->stride; \
        if (channels == 2 && st == 1) { \
            const IN *restrict l = (const IN *)b->ch[0] + from, *restrict r = (const IN *)b->ch[1] + from; \
            for (size_t i = 0; i < n; i++) { \
                { IN x = l[i]; o[2 * i] = (OUT)(EXPR); } \
                { IN x = r[i]; o[2 * i + 1] = (OUT)(EXPR); } \
            } \
        } else if (packed) { \
            const IN *restrict s = (const IN *)b->ch[0] + from * st; \
            for (size_t i = 0; i < n * channels; i++) { IN x = s[i]; o[i] = (OUT)(EXPR); } \
        } else for (uint32_t c = 0; c < channels; c++) { \
            const IN *restrict s = (const IN *)b->ch[c] + from * st; \
            for (size_t i = 0; i < n; i++) { IN x = s[i * st]; o[i * channels + c] = (OUT)(EXPR); } \
        } \
    } while (0)
#define LOOP24(IN, EXPR) do { \
        s24 *restrict o = out; \
        size_t st = b->stride; \
        for (uint32_t c = 0; c < channels; c++) { \
            const IN *restrict s = (const IN *)b->ch[c] + from * st; \
            for (size_t i = 0; i < n; i++) { IN x = s[i * st]; o[i * channels + c] = pack24(EXPR); } \
        } \
    } while (0)
#define SHL(x) ((int32_t)((uint32_t)(x) << sh))

void ae_convert(const ae_block *b, size_t from, size_t n, uint32_t channels, ae_format format, void *out) {
    if (b->stride == 0) { memset(out, 0, n * channels * ae_format_size(format)); return; }
    int sh = b->shift;
    size_t width = ae_kind_size(b->kind);
    bool packed = b->stride == channels; // input that is already interleaved in the right order is copied in one run
    for (uint32_t c = 1; c < channels; c++) packed = packed && (const uint8_t *)b->ch[c] == (const uint8_t *)b->ch[0] + c * width;
    switch (b->kind) {
        case AE_KIND_S32:
            switch (format) {
                case AE_S16: LOOP(int32_t, int16_t, i_s16(SHL(x))); break;
                case AE_S24: LOOP24(int32_t, i_s24(SHL(x))); break;
                case AE_S32: LOOP(int32_t, int32_t, SHL(x)); break;
                case AE_F32: LOOP(int32_t, float, (float)SHL(x) * 0x1p-31f); break;
                case AE_F64: LOOP(int32_t, double, SHL(x) * 0x1p-31); break;
                default: break;
            }
            break;
        case AE_KIND_S16:
            switch (format) {
                case AE_S16: LOOP(int16_t, int16_t, x); break;
                case AE_S24: LOOP24(int16_t, x * 256); break;
                case AE_S32: LOOP(int16_t, int32_t, x * 65536); break;
                case AE_F32: LOOP(int16_t, float, (float)x * 0x1p-15f); break;
                case AE_F64: LOOP(int16_t, double, x * 0x1p-15); break;
                default: break;
            }
            break;
        case AE_KIND_F32:
            switch (format) {
                case AE_S16: LOOP(float, int16_t, f_s16(x)); break;
                case AE_S24: LOOP24(float, f_s24(x)); break;
                case AE_S32: LOOP(float, int32_t, f_s32(x)); break;
                case AE_F32: LOOP(float, float, x); break;
                case AE_F64: LOOP(float, double, x); break;
                default: break;
            }
            break;
        case AE_KIND_F64:
            switch (format) {
                case AE_S16: LOOP(double, int16_t, f_s16(x)); break;
                case AE_S24: LOOP24(double, f_s24(x)); break;
                case AE_S32: LOOP(double, int32_t, f_s32(x)); break;
                case AE_F32: LOOP(double, float, x); break;
                case AE_F64: LOOP(double, double, x); break;
                default: break;
            }
            break;
    }
}
