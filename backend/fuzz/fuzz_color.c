// The input describes a cover: its size, and pixels, bars, a gradient or noise. The colours must be readable as
// docs/colours.md says, in both themes.
#define labs color_labs // stdlib.h has a function with this name
#include "../src/color.c" // with its checks, which the other fuzzers leave out
#undef labs
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

static double light_of(uint32_t c) { // as WCAG defines it, without the tables of color.c
    double sum = 0;
    static const double parts[3] = { 0.0722, 0.7152, 0.2126 };
    for (int i = 0; i < 3; i++) { double v = (c >> 8 * i & 255) / 255.0; sum += parts[i] * (v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4)); }
    return sum;
}
static double contrast(uint32_t a, uint32_t b) { double x = light_of(a), y = light_of(b); return x > y ? (x + 0.05) / (y + 0.05) : (y + 0.05) / (x + 0.05); }

static void check(const uint8_t *rgba, uint32_t width, uint32_t height, int light) {
    static color_engine_look a, b;
    memset(&a, 1, sizeof a);
    memset(&b, 2, sizeof b);
    MUST(color_engine_look_of(rgba, width, height, light, &a) == 1 && color_engine_look_of(rgba, width, height, light, &b) == 1);
    MUST(!memcmp(&a, &b, sizeof a)); // no byte may be left unset
    uint32_t ground = light ? 0xffffff : 0x0a0a0c;
    double off = 0.02; // the error of the tables
    MUST(a.fill <= 0xffffff && a.line <= 0xffffff && a.text <= 0xffffff && a.on_fill <= 0xffffff);
    MUST(contrast(a.fill, a.on_fill) >= (light ? 3.5 : 5) - off);
    MUST(contrast(a.line, ground) >= (light ? 3.1 : 5) - off);
    MUST(contrast(a.text, ground) >= (light ? 4.8 : 7) - off);
    MUST(a.opacity > 0.1f && a.opacity <= (light ? 0.921f : 0.721f));
    int bad = 0, count = 0;
    for (int i = 0; i < COLOR_ENGINE_LENGTH; i += 4) {
        const uint8_t *p = a.backdrop + i;
        MUST(p[3] == 255);
        if (i / 4 % 9) continue;
        double under = light ? 250 : 10, sum = 0;
        static const double parts[3] = { 0.2126, 0.7152, 0.0722 };
        for (int c = 0; c < 3; c++) {
            double v = (p[c] * (double)a.opacity + under * (1 - (double)a.opacity)) / 255;
            sum += parts[c] * (v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4));
        }
        bad += light ? sum < 0.47 - 0.002 : sum > 0.085 + 0.0005;
        count++;
    }
    MUST(bad <= count * 6 / 100);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 8) return 0;
    uint32_t kind = data[0] % 5, most = data[0] >= 250 ? 1500 : 260; // mostly small: large ones only take longer
    uint32_t width = (data[1] | (uint32_t)data[2] << 8) % most + 1, height = (data[3] | (uint32_t)data[4] << 8) % most + 1;
    if (data[5] == 255) width = 8192, height = height % 8 + 1; // the longest side
    if (data[5] == 254) height = 8192, width = width % 8 + 1;
    const uint8_t *p = data + 6;
    size -= 6;
    uint8_t *rgba = malloc((size_t)width * height * 4); // exactly as large as announced
    uint32_t dice = 1;
    MUST(rgba);
    for (uint32_t y = 0; y < height; y++) for (uint32_t x = 0; x < width; x++) {
        size_t at = kind == 0 ? ((size_t)y * width + x) * 3 : kind == 1 ? (size_t)((uint64_t)x * (size / 3) / width) * 3
            : kind == 2 ? (size_t)((uint64_t)y * (size / 3) / height) * 3 : kind == 3 ? (size_t)(x / 16 + y / 16 * 97) * 3 : 0;
        uint8_t *to = rgba + ((size_t)y * width + x) * 4;
        for (int c = 0; c < 3; c++) to[c] = p[(at + (size_t)c) % size];
        if (kind == 4) { // two colours, mixed at random or by position
            dice = dice * 1664525u + 1013904223u;
            uint32_t part = p[0] & 1 ? dice >> 24 : (x * 255 / width + y * 255 / height) / 2;
            for (int c = 0; c < 3; c++) to[c] = (uint8_t)((p[(size_t)c % size] * part + p[(size_t)(c + 3) % size] * (255 - part)) / 255);
        }
        to[3] = (uint8_t)(x ^ y);
    }
    check(rgba, width, height, 0);
    check(rgba, width, height, 1);
    free(rgba);
    return 0;
}
