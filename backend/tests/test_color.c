// Runs the checks of fuzz_color.c on covers with one colour (a grid through all colours) and with two: text on the
// colours must always be readable.
#include "../fuzz/fuzz_color.c"
#include "test.h"

int main(void) {
    static uint8_t cover[8 * 8 * 4];
    uint32_t dice = 1;
    for (uint32_t i = 0; i < 9 * 9 * 9 + 500; i++) {
        uint32_t one = (i % 9 * 255 / 8) | (i / 9 % 9 * 255 / 8) << 8 | (i / 81 % 9 * 255 / 8) << 16, other = one;
        if (i >= 9 * 9 * 9) { dice = dice * 1664525u + 1013904223u; other = dice >> 8; }
        for (uint32_t k = 0; k < 64; k++) for (uint32_t c = 0; c < 4; c++) cover[k * 4 + c] = (uint8_t)((k % 8 < i % 7 ? one : other) >> 8 * c);
        check(cover, 8, 8, 0);
        check(cover, 8, 8, 1);
        test_checks += 2;
    }
    return test_end("color");
}
