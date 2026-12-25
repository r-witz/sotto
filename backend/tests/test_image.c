// Tests the picture decoder: files of every kind that show the same picture (tests/pictures), turned, cut off, damaged,
// with failing memory and with false sizes in the header.
#include "test.h"
#include "../fuzz/fuzz_image.c"
#include <dirent.h>
#include <math.h>
#include <pthread.h>

static u8 *read_file(const char *folder, const char *name, size_t *size) {
    char path[4096];
    snprintf(path, sizeof path, "%.*s/%s/%s", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__, folder, name);
    FILE *f = fopen(path, "rb");
    CHECK(f, "%s", path);
    if (!f) exit(1);
    u8 *b = malloc(1 << 20);
    *size = fread(b, 1, 1 << 20, f);
    fclose(f);
    return b;
}

static double psnr(const so_image *a, const so_image *b) {
    if (a->width != b->width || a->height != b->height || !a->rgba || !b->rgba) return 0;
    double sum = 0;
    size_t n = (size_t)a->width * a->height;
    for (size_t i = 0; i < n * 4; i++) if (i % 4 != 3) { double d = (double)a->rgba[i] - b->rgba[i]; sum += d * d; }
    return sum > 0 ? 10 * log10(65025 * 3 * (double)n / sum) : 99;
}

// least: the required PSNR against plain.png; 99 means identical bytes. For files with fewer colours it is the value of
// another decoder (Pillow), less 1 dB.
static const struct { const char *name; double least;
} files[] = { { "plain.png", 99 }, { "444.jpg", 38 }, { "444_progressive.jpg", 38 }, { "422.jpg", 30 }, { "422_progressive.jpg", 30 }, { "420.jpg", 28 },
    { "420_progressive.jpg", 28 }, { "440.jpg", 30 }, { "411.jpg", 26 }, { "odd.jpg", 28 }, { "alone.jpg", 28 }, { "restart.jpg", 28 },
    { "restart_progressive.jpg", 28 }, { "ycck.jpg", 28 }, { "cmyk.jpg", 38 }, { "interlaced.png", 99 }, { "deep.png", 99 }, { "deep_interlaced.png", 99 },
    { "alpha.png", 99 }, { "lossless.webp", 99 }, { "lossy.webp", 28 }, { "plain.bmp", 99 }, { "palette.gif", 28 }, { "palette.png", 28 },
    { "palette.bmp", 28 } };

// Every file, stopped at each point where the decoder checks whether to stop. With one check more, the picture is
// complete.
static void test_stop(void) {
    static const char *const names[] = { "444.jpg", "420.jpg", "420_progressive.jpg", "444_progressive.jpg", "restart_progressive.jpg", "cmyk.jpg", "grey.jpg",
        "plain.png", "interlaced.png", "deep_interlaced.png", "palette.png", "lossless.webp", "lossy.webp", "plain.bmp", "palette.gif" };
    static const u32 sides[] = { 0, 17 };
    bool stop = false;
    for (u32 i = 0; i < SO_LEN(names) * 4; i++) {
        size_t size;
        u8 *b = read_file("pictures", names[i / 4], &size);
        so_image whole, m;
        u32 side = sides[i % 2], looks = 1;
        if (i % 4 > 1) size -= size / 3; // cut off
        i32 fine = so_image_decode(b, size, side, &whole);
        for (;; looks++) {
            so_test_looks = looks;
            i32 r = so_image_decode_until(b, size, side, &stop, &m);
            bool ended = so_test_looks; // the decoder finished before it was stopped
            so_test_looks = 0;
            if (ended) { CHECK(r == fine && (r ? !m.rgba : psnr(&m, &whole) == 99), "%s", names[i / 4]); so_free(m.rgba); break; }
            CHECK(r == SOTTO_NOT_FOUND && !m.rgba && !m.width, "%s: %d at look %u", names[i / 4], r, looks);
        }
        CHECK(fine || looks > 5, "%s: %u looks", names[i / 4], looks);
        stop = true;
        CHECK(so_image_decode_until(b, size, side, &stop, &m) == SOTTO_NOT_FOUND && !m.rgba);
        stop = false;
        so_free(whole.rgba);
        free(b);
    }
}

static void test_kinds(void) {
    so_image plain, m, n;
    size_t size;
    u8 *b = read_file("pictures", "plain.png", &size);
    CHECK(!so_image_decode(b, size, 0, &plain));
    CHECK(plain.width == 59 && plain.height == 43);
    CHECK(plain.rgba[(5 * 59 + 6) * 4] == 250 && plain.rgba[(5 * 59 + 6) * 4 + 1] == 40 && plain.rgba[(5 * 59 + 6) * 4 + 2] == 30);
    free(b);
    for (u32 i = 0; i < SO_LEN(files); i++) {
        b = read_file("pictures", files[i].name, &size);
        CHECK(!so_image_decode(b, size, 0, &m), "%s", files[i].name);
        CHECK(psnr(&m, &plain) >= files[i].least, "%s: %.1f dB", files[i].name, psnr(&m, &plain));
        so_free(m.rgba);
        for (u32 side = 1; side < 50; side++) { // cropping to a square and scaling down gives the same as doing so from the pixels
            CHECK(!so_image_decode(b, size, side, &m), "%s", files[i].name);
            CHECK(!so_image_shrink(&plain, side, &n));
            CHECK(m.width == SO_MIN(side, 43u) && m.height == m.width);
            CHECK(psnr(&m, &n) >= (files[i].least == 99 ? 99 : 26), "%s at %u: %.1f dB", files[i].name, side, psnr(&m, &n));
            so_free(m.rgba);
            so_free(n.rgba);
        }
        free(b);
    }
    // Transparent parts must be black in both.
    b = read_file("pictures", "hole.png", &size);
    CHECK(!so_image_decode(b, size, 0, &m));
    free(b);
    b = read_file("pictures", "hole_alpha.png", &size);
    CHECK(!so_image_decode(b, size, 0, &n));
    free(b);
    CHECK(psnr(&m, &n) == 99 && !m.rgba[(20 * 59 + 30) * 4] && m.rgba[(20 * 59 + 30) * 4 + 3] == 255);
    so_free(m.rgba);
    so_free(n.rgba);
    b = read_file("pictures", "grey.jpg", &size);
    CHECK(!so_image_decode(b, size, 0, &m) && m.rgba[0] == m.rgba[1] && m.rgba[1] == m.rgba[2]);
    so_free(m.rgba);
    free(b);
    b = read_file("pictures", "one_colour.webp", &size); // lossy, and as small as such a file gets: 1200 px in 2.6 kB
    CHECK(!so_image_decode(b, size, 96, &m) && m.width == 96 && m.rgba[0] > 250 && m.rgba[96 * 96 * 4 - 2] > 250);
    so_free(m.rgba);
    free(b);
    static const struct {
        u32 width, height;
        bool fine;
    } limits[] = { { 4000, 4000, true }, { 4000, 4001, false }, { 16383, 976, true }, { 16383, 977, false } };
    for (u32 i = 0; i < SO_LEN(limits); i++) { // the same file with another size in its header and enough bytes after it
        static u8 large[20000];
        u32 width, height, w = limits[i].width, h = limits[i].height;
        b = read_file("pictures", "one_colour.webp", &size);
        memcpy(large, b, size);
        free(b);
        CHECK(!memcmp(large + 12, "VP8 ", 4) && !memcmp(large + 23, "\x9d\x01\x2a", 3));
        memcpy(large + 26, (u8[4]){ (u8)w, (u8)(w >> 8), (u8)h, (u8)(h >> 8) }, 4);
        bool ok = so_image_size(large, sizeof large, &width, &height);
        CHECK(ok == limits[i].fine && (!ok || (width == w && height == h)), "%u x %u", w, h);
        if (!ok) CHECK(so_image_decode(large, sizeof large, 96, &m) == SOTTO_BAD_FILE && !m.rgba);
    }
    { // a lossless file with a colour profile before the picture and EXIF after it, as other programs write them
        b = read_file("pictures", "lossless.webp", &size);
        CHECK(!so_image_decode(b, size, 0, &m) && !memcmp(b + 12, "VP8L", 4));
        static u8 more[1 << 20];
        const u32 w1 = m.width - 1, h1 = m.height - 1, vp8l = 8 + so_l32(b + 16) + (b[16] & 1);
        const u8 head[] = { 'V', 'P', '8', 'X', 10, 0, 0, 0, 0x28, 0, 0, 0, (u8)w1, (u8)(w1 >> 8), 0, (u8)h1, (u8)(h1 >> 8), 0, 'I', 'C', 'C', 'P', 3, 0, 0, 0,
            'a', 'b', 'c', 0 };
        const u8 tail[] = { 'E', 'X', 'I', 'F', 4, 0, 0, 0, 'I', 'I', 42, 0 };
        memcpy(more, b, 12);
        memcpy(more + 12, head, sizeof head);
        memcpy(more + 12 + sizeof head, b + 12, vp8l);
        memcpy(more + 12 + sizeof head + vp8l, tail, sizeof tail);
        size_t all = 12 + sizeof head + vp8l + sizeof tail;
        for (u32 i = 0; i < 4; i++) more[4 + i] = (u8)((all - 8) >> 8 * i);
        u32 width, height;
        CHECK(so_image_size(more, all, &width, &height) && width == m.width && height == m.height);
        CHECK(!so_image_decode(more, all, 0, &n) && psnr(&m, &n) == 99);
        so_free(m.rgba);
        so_free(n.rgba);
        free(b);
    }
    b = read_file("crashes/image", "webp_goes_on_with_zeros", &size); // 2.3 kB that claim 7000 x 7000 pixels: decoding all of it would take 21 billion cycles
    CHECK(so_image_decode(b, size, 96, &m) == SOTTO_BAD_FILE && !m.rgba);
    free(b);
    b = read_file("pictures", "arith.jpg", &size); // arithmetic coding is not supported, and the error says so
    CHECK(so_image_decode(b, size, 0, &m) == SOTTO_BAD_FILE && !m.rgba);
    free(b);
    so_free(plain.rgba);
}

// The EXIF orientation says where row 0 and column 0 are.
static void test_turns(void) {
    size_t size;
    u8 *b = read_file("pictures", "444.jpg", &size), *t = malloc(size + 36);
    so_image plain, m;
    CHECK(!so_image_decode(b, size, 0, &plain));
    for (u8 turn = 0; turn < 10; turn++) for (u32 big = 0; big < 2; big++) {
        const u8 little[36] = { 0xff, 0xe1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x12, 1, 3, 0, 1, 0, 0, 0, turn, 0, 0, 0 };
        const u8 other[36] = { 0xff, 0xe1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 42, 0, 0, 0, 8, 0, 1, 1, 0x12, 0, 3, 0, 0, 0, 1, 0, turn, 0, 0 };
        memcpy(t, b, 2);
        memcpy(t + 2, big ? other : little, 36);
        memcpy(t + 38, b + 2, size - 2);
        u32 w = 0, h = 0, wide = plain.width, high = plain.height, wrong = 0;
        CHECK(!so_image_decode(t, size + 36, 0, &m) && so_image_size(t, size + 36, &w, &h));
        bool across = turn >= 5 && turn <= 8;
        CHECK(m.width == (across ? high : wide) && m.height == (across ? wide : high) && w == m.width && h == m.height, "turn %u", turn);
        for (u32 y = 0; y < high; y++) for (u32 x = 0; x < wide; x++) { // where the stored pixel x, y must appear
            u32 r = wide - 1 - x, d = high - 1 - y, tx, ty;
            switch (turn) {
                case 2: tx = r; ty = y; break;
                case 3: tx = r; ty = d; break;
                case 4: tx = x; ty = d; break;
                case 5: tx = y; ty = x; break;
                case 6: tx = d; ty = x; break;
                case 7: tx = d; ty = r; break;
                case 8: tx = y; ty = r; break;
                default: tx = x; ty = y;
            }
            wrong += !!memcmp(m.rgba + ((size_t)ty * m.width + tx) * 4, plain.rgba + ((size_t)y * wide + x) * 4, 4);
        }
        CHECK(!wrong, "turn %u: %u pixels", turn, wrong);
        so_free(m.rgba);
    }
    so_free(plain.rgba);
    free(b);
    free(t);
}

// Files cut off anywhere are refused, or give the right size with correct first rows. Changed bytes and failing memory
// must not cause a crash.
static void test_damage(void) {
    for (u32 i = 0; i < SO_LEN(files); i++) {
        size_t size;
        u8 *b = read_file("pictures", files[i].name, &size);
        so_image whole, m;
        CHECK(!so_image_decode(b, size, 0, &whole));
        u32 shown = 0;
        for (size_t n = 0; n < size; n += size > 3000 ? 7 : 1) {
            u8 *part = malloc(n + 1); // an exact allocation, so that the sanitizer sees a read past the end
            memcpy(part, b, n);
            if (!so_image_decode(part, n, 0, &m)) {
                CHECK(m.width == whole.width && m.height == whole.height);
                shown++;
                if (n > size * 9 / 10 && !strstr(files[i].name, "progressive") && !strstr(files[i].name, "interlaced") && !strstr(files[i].name, "alone") &&
                    !strstr(files[i].name, "bmp") && !strstr(files[i].name, "webp"))
                    CHECK(!memcmp(m.rgba, whole.rgba, (size_t)whole.width * 4 * 4), "%s cut at %zu", files[i].name, n);
            }
            so_free(m.rgba);
            free(part);
        }
        CHECK(shown || strstr(files[i].name, "webp"), "%s: nothing shown when cut off", files[i].name);
        for (u32 k = 0; k < 300; k++) {
            u64 r = so_hash(&(u32[2]){ i, k }, 8, 5);
            size_t at = (size_t)(r % size);
            u8 was = b[at];
            b[at] = (u8)(r >> 56);
            so_image_decode(b, size, k % 3 ? 20 : 0, &m);
            so_free(m.rgba);
            b[at] = was;
        }
        for (u32 side = 0; side < 40; side += 20) for (u32 fail = 1; fail < 200; fail++) {
            so_fail_alloc(fail);
            i32 r = so_image_decode(b, size, side, &m);
            so_fail_alloc(0);
            CHECK(r ? !m.rgba : m.rgba != NULL);
            so_free(m.rgba);
            if (!r) { CHECK(fail > 3, "%s", files[i].name); break; }
            CHECK(r == SOTTO_NO_MEMORY || r == SOTTO_BAD_FILE);
        }
        so_free(whole.rgba);
        free(b);
    }
}

// A few bytes that claim to be a large picture must not cost much time.
static void test_claims(void) {
    u8 png[70] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 0, 0, 0, 0, 0, 8, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 20, 'I',
        'D', 'A', 'T', 0x78, 1 };
    u8 jpeg[220] = { 0xff, 0xd8, 0xff, 0xdb, 0, 67 };
    u8 gif[40] = { 'G', 'I', 'F', '8', '9', 'a', 0, 0, 0, 0, 0x80, 0, 0, 1, 2, 3, 4, 5, 6, 0x2c, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 0x4c, 1, 0 };
    u8 bmp[60] = { 'B', 'M', 60, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 24, 0 };
    memset(jpeg + 7, 1, 64);
    const u8 rest[] = { 0xff, 0xc0, 0, 11, 8, 0, 0, 0, 0, 1, 1, 0x11, 0, 0xff, 0xc4, 0, 20, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xc4, 0,
        20, 0x10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xda, 0, 8, 1, 1, 0, 0, 63, 0, 0, 0 };
    memcpy(jpeg + 71, rest, sizeof rest);
    static const u32 sizes[][2] = { { 65535, 65535 }, { 10000, 10000 }, { 65535, 1500 }, { 7000, 7000 }, { 1, 65535 }, { 0, 5 } };
    for (u32 i = 0; i < SO_LEN(sizes); i++) for (u32 side = 0; side < 200; side += 96) for (u32 kind = 0; kind < 6; kind++) {
        u32 w = sizes[i][0], h = sizes[i][1];
        u8 *p = kind < 2 ? png : kind < 4 ? jpeg : kind == 4 ? gif : bmp;
        size_t n = kind < 2 ? sizeof png : kind < 4 ? sizeof jpeg : kind == 4 ? sizeof gif : sizeof bmp;
        if (kind < 2) { png[18] = (u8)(w >> 8); png[19] = (u8)w; png[22] = (u8)(h >> 8); png[23] = (u8)h; png[28] = kind == 1; }
        else if (kind < 4) { jpeg[72] = kind == 3 ? 0xc2 : 0xc0; jpeg[76] = (u8)(h >> 8); jpeg[77] = (u8)h; jpeg[78] = (u8)(w >> 8); jpeg[79] = (u8)w; }
        else if (kind == 4) { gif[6] = gif[24] = (u8)w; gif[7] = gif[25] = (u8)(w >> 8); gif[8] = gif[26] = (u8)h; gif[9] = gif[27] = (u8)(h >> 8); }
        else { bmp[18] = (u8)w; bmp[19] = (u8)(w >> 8); bmp[22] = (u8)h; bmp[23] = (u8)(h >> 8); }
        so_image m;
        double start = (double)so_now();
        i32 r = so_image_decode(p, n, side, &m);
        double took = (double)so_now() - start;
        if (getenv("SO_SHOW")) printf("%u x %u kind %u side %u: %d in %.2f\n", w, h, kind, side, r, took);
        CHECK(!r || !m.rgba);
        CHECK((u64)w * h <= 100000000 || r == SOTTO_BAD_FILE, "%u x %u, kind %u", w, h, kind);
        so_free(m.rgba);
    }
}

static void test_shrink_and_write(void) {
    u32 seed = 1;
    for (u32 i = 0; i < 60; i++) { // a picture of one colour stays that colour when scaled
        u32 w = 1 + (seed = seed * 1103515245 + 12345) / 65536 % 300, h = 1 + (seed = seed * 1103515245 + 12345) / 65536 % 300,
            side = 1 + (seed = seed * 1103515245 + 12345) / 65536 % 120;
        so_image m = { w, h, malloc((size_t)w * h * 4) }, n;
        const u8 c[4] = { (u8)(i * 4), (u8)(255 - i * 3), (u8)(i & 1 ? 255 : 0), 255 };
        for (size_t k = 0; k < (size_t)w * h; k++) memcpy(m.rgba + k * 4, c, 4);
        CHECK(!so_image_shrink(&m, side, &n));
        u32 wrong = 0;
        for (size_t k = 0; k < (size_t)n.width * n.height; k++) wrong += !!memcmp(n.rgba + k * 4, c, 4);
        CHECK(!wrong, "%u x %u to %u", w, h, side);
        so_free(n.rgba);
        u8 *file;
        size_t size;
        CHECK(!so_image_jpeg(&m, 90, &file, &size));
        CHECK(!so_image_decode(file, size, 0, &n) && psnr(&m, &n) > 45, "%.1f", psnr(&m, &n));
        for (u32 fail = 1; fail < 50; fail++) {
            u8 *f2;
            so_fail_alloc(fail);
            i32 r = so_image_jpeg(&m, 90, &f2, &size);
            so_fail_alloc(0);
            CHECK(!r == (f2 != NULL));
            so_free(f2);
            if (!r) break;
        }
        so_free(n.rgba);
        so_free(file);
        free(m.rgba);
    }
    for (u32 fail = 1; fail < 50; fail++) {
        u8 some[40 * 40 * 4] = { 0 };
        so_image m = { 40, 40, some }, n;
        so_fail_alloc(fail);
        i32 r = so_image_shrink(&m, 9, &n);
        so_fail_alloc(0);
        CHECK(r == (n.rgba ? SOTTO_OK : SOTTO_NO_MEMORY) && (r || fail > 3));
        so_free(n.rgba);
        if (!r) break;
    }
    so_image none = { 0 }, out;
    u8 *file;
    size_t size;
    CHECK(so_image_shrink(&none, 10, &out) == SOTTO_BAD_ARGUMENT && so_image_jpeg(&none, 90, &file, &size) == SOTTO_BAD_ARGUMENT && !file);
    CHECK(so_image_decode(NULL, 0, 96, &out) == SOTTO_BAD_FILE && so_image_decode("", 0, 96, &out) == SOTTO_BAD_FILE);
}

static void *many(void *seen) { // every thread must get the same result
    for (u32 i = 0; i < SO_LEN(files) * 4; i++) {
        size_t size;
        u8 *b = read_file("pictures", files[i % SO_LEN(files)].name, &size);
        so_image m;
        CHECK(!so_image_decode(b, size, 24, &m));
        u64 h = m.rgba ? so_hash(m.rgba, 24 * 24 * 4, 0) : 0, before = 0;
        CHECK(__atomic_compare_exchange_n((u64 *)seen + i % SO_LEN(files), &before, h, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED) || before == h);
        so_free(m.rgba);
        free(b);
    }
    return NULL;
}

int main(void) {
    char path[4096];
    snprintf(path, sizeof path, "%.*s/crashes/image", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__);
    DIR *d = opendir(path);
    CHECK(d, "%s", path);
    for (struct dirent *e; d && (e = readdir(d));) if (e->d_name[0] != '.') {
        size_t size;
        u8 *b = read_file("crashes/image", e->d_name, &size);
        LLVMFuzzerTestOneInput(b, size);
        CHECK(true);
        free(b);
    }
    if (d) closedir(d);
    test_kinds();
    test_stop();
    test_turns();
#if defined(__SANITIZE_THREAD__)
    (void)test_damage; // slow with the thread sanitizer, and uses only one thread
#else
    test_damage();
#endif
    test_claims();
    test_shrink_and_write();
    pthread_t t[4];
    static u64 seen[SO_LEN(files)];
    for (u32 i = 0; i < 4; i++) pthread_create(&t[i], NULL, many, seen);
    for (u32 i = 0; i < 4; i++) pthread_join(t[i], NULL);
    return test_end("image");
}
