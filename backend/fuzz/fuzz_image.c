// Any bytes as a picture file. The last two bytes choose the requested size and the allocation that fails; decoders
// ignore them.
#include "../src/image_in.h"
#include <stdio.h>
#include <stdlib.h>
#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

static void check(const so_image *m, u32 side, u32 width, u32 height) {
    u32 least = SO_MIN(width, height), want = SO_MIN(side, least);
    MUST(m->rgba && m->width == (side ? want : width) && m->height == (side ? want : height));
    for (size_t i = 3; i < (size_t)m->width * m->height * 4; i += 4) MUST(m->rgba[i] == 255);
}

int LLVMFuzzerTestOneInput(const u8 *p, size_t n) {
    static const u32 sides[8] = { 96, 320, 640, 0, 1, 7, 33, 5000 };
    u32 side = n ? sides[p[n - 1] % 8] : 0, fail = n > 1 && p[n - 2] < 128 ? p[n - 2] % 64 : 0, width = 0, height = 0;
    so_image m, again, small;
    bool known = so_image_size(p, n, &width, &height);
    if (known && (u64)width * height > 1000000 && (!side || side == 5000)) side = 96; // correct, but too slow to run often
    if (fail) {
        so_fail_alloc(fail);
        i32 r = so_image_decode(p, n, side, &m);
        so_fail_alloc(0);
        MUST(!r == (m.rgba != NULL));
        if (!r) check(&m, side, width, height);
        so_free(m.rgba);
    }
    bool stop = false;
    so_test_looks = n ? 1 + p[n - 1] / 8 * (1u + p[n - 1] % 8 * 5) : 1; // the decoder is stopped there, if it checks that often
    i32 other = so_image_decode_until(p, n, side, &stop, &again);
    bool ended = so_test_looks;
    so_test_looks = 0;
    i32 r = so_image_decode(p, n, side, &m);
    MUST(!r == (m.rgba != NULL) && (known || r));
    MUST(ended ? other == r : other == SOTTO_NOT_FOUND);
    MUST(!other == (again.rgba != NULL) && (other || !memcmp(m.rgba, again.rgba, (size_t)m.width * m.height * 4)));
    so_free(again.rgba);
    if (r) return 0;
    check(&m, side, width, height);
    u8 *file = NULL;
    size_t size = 0;
    if ((u64)m.width * m.height < 300000) {
        MUST(!so_image_jpeg(&m, 1 + p[n - 1] % 100, &file, &size));
        MUST(so_image_size(file, size, &width, &height) && width == m.width && height == m.height);
        MUST(!so_image_decode(file, size, 0, &again) && again.width == m.width && again.height == m.height);
        so_free(again.rgba);
        so_free(file);
    }
    MUST(!so_image_shrink(&m, 20, &small));
    check(&small, 20, m.width, m.height);
    so_free(small.rgba);
    so_free(m.rgba);
    return 0;
}
