// Reads from storage that is not a plain file: short and slow reads, an unknown size that can only be read forwards, a
// connection that drops and comes back, a stream without end. The result must match the plain file sample for sample.
// usage: test_io CORPUS_DIR
#include "../src/audio.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

#ifdef __has_feature
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define WATCHED 1
#endif
#endif

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s, %s: ", name, mode); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { const uint8_t *p; size_t n; uint64_t next; unsigned rng; int fail_every, brief; bool forward, endless; long backwards, dropped; size_t loop;
    } store;
static int64_t rd(void *u, uint64_t at, void *out, size_t n) {
    store *s = u;
    s->rng = s->rng * 1103515245u + 12345u;
    unsigned r = s->rng >> 16;
    if (s->forward) { if (at != s->next) { s->backwards++; return -1; } }
    if (s->fail_every && r % (unsigned)s->fail_every == 0) { s->dropped++; return -1; }
    if (s->endless) { // repeats the same music for ever
        size_t i = at < s->n ? (size_t)at : s->loop + (size_t)((at - s->loop) % (s->n - s->loop));
        if (n > s->n - i) n = s->n - i;
        memcpy(out, s->p + i, n);
        s->next = at + n;
        return (int64_t)n;
    }
    if (at >= s->n) return 0;
    if (n > s->n - at) n = s->n - (size_t)at;
    if (s->brief) { size_t most = r % 5 == 0 ? 1 + r % 7 : 1 + r % 3000; if (n > most) n = most; if (r % 50 == 0) usleep(200); }
    memcpy(out, s->p + at, n);
    s->next = at + n;
    return (int64_t)n;
}

static float *all(ae_source *s, size_t *frames, ae_result *end, uint32_t ch) {
    size_t cap = 1 << 20, got;
    float *o = malloc(cap * ch * 4);
    *frames = 0;
    for (int errors = 0; errors < 20000;) {
        if (*frames + 1000 > cap) { cap *= 2; o = realloc(o, cap * ch * 4); }
        *end = ae_source_read(s, o + *frames * ch, 1000, AE_F32, &got);
        if (*end == AE_ERR_IO) { errors++; continue; }
        if (*end != AE_OK) break;
        *frames += got;
    }
    return o;
}

// A damaged MP3 file says how many frames it has, and these are counted from the end to find the position again. The
// result must not depend on how much of the file each read returns.
static void damaged(const char *path) {
    const char *name = "damaged g_all.mp3", *mode = "short reads";
    FILE *fp = fopen(path, "rb");
    CHECK(fp, "missing");
    if (!fp) return;
    static uint8_t whole[1 << 20], p[1 << 20];
    size_t n = fread(whole, 1, sizeof whole, fp), a, b;
    fclose(fp);
    unsigned rng = 1;
    int differ = 0;
    for (int k = 0; k < 150; k++) {
        memcpy(p, whole, n);
        for (int h = 0; h < 8; h++)
            for (size_t at = 5000 + (size_t)rand_r(&rng) % (n - 10000), i = 0; i < 3000 && at + i < n; i++) p[at + i] = (uint8_t)(rand_r(&rng) >> 8);
        store st = {.p = p, .n = n, .rng = (unsigned)k, .brief = 1};
        ae_source *s, *t;
        ae_result r = ae_source_open_memory(p, n, &s), q = ae_source_open_io(&(ae_io){.user = &st, .read = rd, .size = n}, &t), end;
        CHECK(r == q, "%d: %s, %s", k, ae_result_text(r), ae_result_text(q));
        if (r != AE_OK || q != AE_OK) continue;
        ae_info i;
        ae_source_info(s, &i);
        float *x = all(s, &a, &end, i.channels), *y = all(t, &b, &end, i.channels);
        differ += a != b || memcmp(x, y, a * i.channels * 4) || ae_source_damaged_frames(s) != ae_source_damaged_frames(t);
        free(x);
        free(y);
        ae_source_close(s);
        ae_source_close(t);
    }
    CHECK(!differ, "%d of 150 give something else", differ);
}

// 300 MB of zeros follow the music, as a full disk or a broken download leaves them. They must not be read through in
// search of another chunk.
typedef struct { const uint8_t *p; size_t n; uint64_t size, given; } hollow;
static int64_t rd_hollow(void *u, uint64_t at, void *out, size_t n) {
    hollow *h = u;
    if (at >= h->size) return 0;
    if (n > h->size - at) n = (size_t)(h->size - at);
    memset(out, 0, n);
    if (at < h->n) memcpy(out, h->p + at, n < h->n - at ? n : h->n - (size_t)at);
    h->given += n;
    return (int64_t)n;
}
static void zeros_behind(void) {
    enum { FRAMES = 44100, HEAD = 68 };
    static const uint8_t wav[44] = "RIFF\x34\xb1\x02\0WAVEfmt \x10\0\0\0\1\0\2\0\x44\xac\0\0\x10\xb1\x02\0\4\0\x10\0data\x10\xb1\x02";
    static const uint8_t caf[HEAD] =
        "caff\0\1\0\0desc\0\0\0\0\0\0\0\x20\x40\xe5\x88\x80\0\0\0\0lpcm\0\0\0\2\0\0\0\4\0\0\0\1\0\0\0\2\0\0\0\20data\0\0\0\0\0\2\xb1\x14";
    static uint8_t p[HEAD + FRAMES * 4];
    for (int k = 0; k < 2; k++) {
        const char *name = k ? "caf" : "wav", *mode = "zeros behind the music";
        size_t head = k ? HEAD : sizeof wav, got, frames = 0;
        memset(p, 5, sizeof p);
        memcpy(p, k ? caf : wav, head);
        hollow h = {p, head + FRAMES * 4, 300000000, 0};
        ae_source *s;
        ae_result r = ae_source_open_io(&(ae_io){.user = &h, .read = rd_hollow, .size = h.size}, &s);
        CHECK(r == AE_OK, "open: %s", ae_result_text(r));
        if (r != AE_OK) continue;
        ae_info i;
        ae_source_info(s, &i);
        static int16_t x[4096 * AE_MAX_CHANNELS];
        while (ae_source_read(s, x, 4096, AE_S16, &got) == AE_OK) frames += got;
        CHECK(h.given < 4000000, "%llu bytes read", (unsigned long long)h.given);
        CHECK(i.frames == frames && frames / FRAMES == 1 && frames < FRAMES + 8, "says %llu frames, gives %zu", (unsigned long long)i.frames, frames);
        ae_source_close(s);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    zeros_behind();
    static const struct { const char *name; bool stream;
        } files[] = {{"b_l5.flac", 1}, {"b.wav", 1}, {"m_00.mp3", 1}, {"g_all.mp3", 1}, {"v_00.ogg", 1}, {"v_05.ogg", 1}, {"o_00.opus", 1}, {"o_04.opus",
        1}, {"n_flac.oga", 1},
        {"n_chain.ogg", 1}, {"q_00.aac", 1}, {"q_00.m4a", 0}, {"q_frag.mp4", 1}, {"q.mka", 1}, {"q.ts", 1}, {"n_flac.mka", 1}, {"n_opus.webm",
            1}, {"n_vorbis.webm", 1}, {"k_00.wv", 1}, {"k_15.wv", 0}, {"l_fast.m4a", 0},
        {"n_alac.caf", 0}, {"a_s24.aiff", 1}, {"n_24.w64", 1}, {"y_64.dsf", 1}, {"n_flac.mp4", 0}, {"n_opus.mp4", 0}, {"n_late.opus", 1}, {"n_late.mka", 1}};
    int refused = 0;
    char broken[4096];
    snprintf(broken, sizeof broken, "%s/g_all.mp3", argv[1]);
    damaged(broken);
    for (size_t k = 0; k < sizeof files / sizeof *files; k++) {
        const char *name = files[k].name, *mode = "plain";
        char path[4096];
        snprintf(path, sizeof path, "%s/%s", argv[1], name);
        FILE *fp = fopen(path, "rb");
        CHECK(fp, "missing");
        if (!fp) continue;
        fseek(fp, 0, SEEK_END);
        size_t n = (size_t)ftell(fp), frames, f2;
        rewind(fp);
        uint8_t *p = malloc(n);
        n = fread(p, 1, n, fp);
        fclose(fp);
        ae_source *s;
        ae_result r = ae_source_open_memory(p, n, &s), end;
        CHECK(r == AE_OK, "%s", ae_result_text(r));
        if (r != AE_OK) continue;
        ae_info i, j;
        ae_source_info(s, &i);
        float *good = all(s, &frames, &end, i.channels);
        ae_source_close(s);
        for (int m = 0; m < 6; m++) {
            store st = {.p = p, .n = n, .rng = 7u * (unsigned)m + 1};
            mode = (const char *[]){"short and slow reads", "forwards only, size unknown", "forwards only, short", "drops now and then", "drops often",
                "drops, short, forwards only"}[m];
            st.brief = m == 0 || m == 2 || m == 5;
            st.forward = m == 1 || m == 2 || m == 5;
            r = ae_source_open_io(&(ae_io){.user = &st, .read = rd, .size = st.forward ? AE_UNKNOWN : n}, &s);
            if (files[k].stream) CHECK(st.backwards == 0, "went back %ld times while opening", st.backwards);
            if (st.forward && !files[k].stream && r != AE_OK) { refused++; continue; } // its tables are at the end
            CHECK(r == AE_OK, "open: %s", ae_result_text(r));
            if (r != AE_OK) continue;
            st.fail_every = m == 3 ? 40 : m == 4 ? 6 : m == 5 ? 60 : 0;
            ae_source_info(s, &j);
            CHECK(j.rate == i.rate && j.channels == i.channels, "another format");
            float *o = all(s, &f2, &end, i.channels);
            size_t bad = 0;
            while (bad < f2 * i.channels && bad < frames * i.channels && o[bad] == good[bad]) bad++;
            CHECK(end == AE_END, "ended with %s", ae_result_text(end));
            CHECK(f2 == frames, "%zu frames instead of %zu (%ld drops)", f2, frames, st.dropped);
            CHECK(bad == (f2 < frames ? f2 : frames) * i.channels, "differs from frame %zu on (%ld drops)", bad / i.channels, st.dropped);
            CHECK(!st.backwards, "went back");
            free(o);
            ae_source_close(s);
        }
        free(good);
        free(p);
    }
    // A stream without end keeps playing and takes no more memory.
    static const char *endless[] = {"m_00.mp3", "q_00.aac", "q.ts"};
    for (int k = 0; k < 3; k++) {
        const char *name = endless[k], *mode = "without end";
        char path[4096];
        snprintf(path, sizeof path, "%s/%s", argv[1], name);
        FILE *fp = fopen(path, "rb");
        if (!fp) continue;
        static uint8_t p[1 << 22];
        size_t n = fread(p, 1, sizeof p, fp), got;
        fclose(fp);
        size_t head = k == 0 ? 1043 : 0; // skips the frame that gives the length of the file, which a radio station does not send
        store st = {.p = p + head, .n = n - head, .rng = 3, .forward = true, .endless = true};
        ae_source *s;
        ae_result r = ae_source_open_io(&(ae_io){.user = &st, .read = rd, .size = AE_UNKNOWN}, &s);
        CHECK(r == AE_OK, "open: %s", ae_result_text(r));
        if (r != AE_OK) continue;
        static float b[4096 * 8];
        struct rusage a, z;
        uint64_t total = 0;
        while (total < 1000000 && ae_source_read(s, b, 4096, AE_F32, &got) == AE_OK) total += got;
        getrusage(RUSAGE_SELF, &a);
        while (total < 60000000 && (r = ae_source_read(s, b, 4096, AE_F32, &got)) == AE_OK) total += got;
        getrusage(RUSAGE_SELF, &z);
        CHECK(total >= 60000000, "stopped after %llu frames: %s", (unsigned long long)total, ae_result_text(r));
#ifndef WATCHED // sanitizers keep freed memory on purpose
        CHECK(z.ru_maxrss - a.ru_maxrss < 4096, "%ld KiB more memory", z.ru_maxrss - a.ru_maxrss);
#endif
        ae_source_close(s);
    }
    printf("%d checks, %d failures; %d times a file with its tables at the end was refused as a stream\n", checks, failures, refused);
    return failures != 0;
}
