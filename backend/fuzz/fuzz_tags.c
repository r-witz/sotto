// The input is a music file, and is also used as a text with lyrics. The same file is read whole, in short pieces, from
// a disk that fails, and without memory.
#include "../src/tags.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// zeros: this many zero bytes follow the data
typedef struct input { const u8 *data; size_t size; u64 zeros, seed, reads, bytes, fail; bool pieces; } input;

static i64 read_input(void *user, u64 at, void *to, size_t size) {
    input *in = user;
    u64 whole = in->size + in->zeros;
    if (++in->reads == in->fail) return -5;
    if (at >= whole) return 0;
    size = (size_t)SO_MIN((u64)size, whole - at);
    if (in->pieces) {
        in->seed = in->seed * 6364136223846793005u + 1442695040888963407u;
        u32 dice = (u32)(in->seed >> 40);
        size = dice & 1 && in->reads < 1000 ? SO_MIN(size, (size_t)(dice >> 1 & 15) + 1) : size - (size_t)(dice >> 1) % size / (in->reads < 1000 ? 1 : 8);
    }
    size_t real = at < in->size ? SO_MIN(size, (size_t)(in->size - at)) : 0;
    memcpy(to, in->data + SO_MIN(at, (u64)in->size), real);
    memset((u8 *)to + real, 0, size - real);
    in->bytes += size;
    return (i64)size;
}

#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

static void check_text(so_str t, bool lines) {
    MUST(t.at && !t.at[t.size]);
    for (const char *p = t.at, *end = p + t.size; p < end;) {
        const char *was = p;
        u32 c = so_utf8_next(&p, end);
        MUST(c != 0xfffd || p - was == 3);
        MUST((c >= 32 && c != 127) || (c == 0x1f && !lines) || (lines && (c == '\n' || c == '\t')));
    }
}

static void check_lyrics(so_str text) {
    so_lyrics l;
    i32 result = so_lyrics_parse(text, &l);
    MUST(result == SOTTO_OK || (result == SOTTO_NO_MEMORY && !l.lines));
    for (u32 i = 0; i < l.count; i++) {
        MUST(!i || l.times[i - 1] <= l.times[i]);
        check_text(so_str_of(l.lines[i]), false);
    }
    if (l.lines) so_free((void *)l.lines);
}

static bool same_float(float a, float b) { return (isnan(a) && isnan(b)) || a == b; }

static void same(const so_tags *a, const so_tags *b) {
    MUST(!memcmp(&a->format, &b->format, sizeof a->format) && a->length_ms == b->length_ms && a->samples == b->samples && a->length_exact == b->length_exact
        && a->video == b->video);
    for (u32 i = 0; i < SO_FIELDS; i++) MUST(a->field[i].size == b->field[i].size && !memcmp(a->field[i].at, b->field[i].at, a->field[i].size));
    MUST(a->year == b->year && a->track == b->track && a->tracks == b->tracks && a->disc == b->disc && a->discs == b->discs
        && a->compilation == b->compilation);
    MUST(same_float(a->track_gain, b->track_gain) && same_float(a->track_peak, b->track_peak) && same_float(a->album_gain, b->album_gain)
        && same_float(a->album_peak, b->album_peak));
    MUST(a->picture_at == b->picture_at && a->picture_size == b->picture_size && a->picture_base64 == b->picture_base64);
}

static i32 one(input *in, so_tags *t, u8 **picture, size_t *size) {
    so_reader r = { in, read_input, in->size + in->zeros };
    i32 result = so_tags_read(&r, t);
    *picture = NULL;
    *size = 0;
    if (!result && t->picture_size) {
        i32 other = so_tags_picture(&r, t, 1 << 20, picture, size);
        MUST(other || (*picture && *size && *size <= 1 << 20));
    }
    return result;
}

int LLVMFuzzerTestOneInput(const u8 *data, size_t size) {
    u64 seed = so_hash(data, size, 1);
    input whole = { .data = data, .size = size, .zeros = seed % 5 ? 0 : 1ull << (seed >> 32) % 40 }, parts = whole;
    so_tags a, b;
    u8 *picture_a, *picture_b;
    size_t size_a, size_b;
    i32 result_a = one(&whole, &a, &picture_a, &size_a);
    // Files must be read in few pieces, and large ones never as a whole. A hostile small file may be read repeatedly,
    // but not without end.
    MUST(whole.reads < 9000 && whole.bytes < 40 << 20);
    if (!result_a) {
        for (u32 i = 0; i < SO_FIELDS; i++) check_text(a.field[i], i == SO_LYRICS);
        MUST(a.format.rate && a.format.channels && a.format.codec);
        MUST(!a.picture_size || (a.picture_at < size + whole.zeros && a.picture_size <= size + whole.zeros));
        MUST(!a.length_exact || a.length_ms);
        MUST(a.format.kbps <= 1000000 && (a.length_ms || !a.format.kbps));
        if (a.field[SO_LYRICS].size) check_lyrics(a.field[SO_LYRICS]);
    } else MUST(result_a == SOTTO_BAD_FILE || result_a == SOTTO_NOT_SUPPORTED || result_a == SOTTO_NO_MEMORY);

    parts.pieces = true;
    parts.seed = seed;
    i32 result_b = one(&parts, &b, &picture_b, &size_b);
    MUST(result_a == result_b);
    if (!result_a) { same(&a, &b); MUST(size_a == size_b && (!size_a || !memcmp(picture_a, picture_b, size_a))); }
    so_free(picture_b);
    so_tags_free(&b);

    parts = whole; // a disk that fails
    parts.reads = 0;
    parts.fail = seed % (SO_MIN(whole.reads, 50) + 1) + 1;
    result_b = one(&parts, &b, &picture_b, &size_b);
    MUST(result_b == result_a || result_b < 0);
    so_free(picture_b);
    so_tags_free(&b);

    parts = whole; // no memory
    so_fail_alloc(seed / 7 % 12 + 1);
    result_b = one(&parts, &b, &picture_b, &size_b);
    so_fail_alloc(0);
    MUST(result_b == SOTTO_NO_MEMORY || result_b == result_a);
    if (!result_a && !result_b) same(&a, &b);
    so_free(picture_b);
    so_tags_free(&b);
    so_free(picture_a);
    so_tags_free(&a);

    if (size < 1 << 16) {
        check_lyrics((so_str){ (const char *)data, (u32)size });
        so_fail_alloc(seed % 4 + 1);
        check_lyrics((so_str){ (const char *)data, (u32)size });
        so_fail_alloc(0);
    }
    return 0;
}
