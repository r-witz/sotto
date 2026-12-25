// libFuzzer: any bytes through every parser and decoder. The last bytes of the input control the reads and seeks.
// FFmpeg is built with coverage too (fuzz/audio.sh), so the fuzzer finds its way through it.
#include "../src/audio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(c) do { if (!(c)) { fprintf(stderr, "broken promise: %s, line %d\n", #c, __LINE__); abort(); } } while (0)

extern int ae_fuzz_trusting;

// An Ogg page has a checksum over all of its bytes. It is corrected after each change, otherwise nothing after it would
// be reached.
size_t LLVMFuzzerMutate(uint8_t *data, size_t size, size_t most);
size_t LLVMFuzzerCustomMutator(uint8_t *data, size_t size, size_t most, unsigned seed) {
    size = LLVMFuzzerMutate(data, size, most);
    if (seed % 16 == 0) return size; // pages with wrong checksums are wanted as well
    for (size_t i = 0; i + 27 <= size; i++) {
        if (memcmp(data + i, "OggS", 4)) continue;
        size_t n = 27 + (size_t)data[i + 26];
        if (i + n > size) break;
        for (size_t k = 27, all = n; k < all; k++) n += data[i + k];
        if (n > size - i) n = size - i;
        uint32_t crc = 0;
        memset(data + i + 22, 0, 4);
        for (size_t k = 0; k < n; k++) { crc ^= (uint32_t)data[i + k] << 24; for (int b = 0; b < 8; b++) crc = crc << 1 ^ (crc >> 31 ? 0x04C11DB7u : 0); }
        for (int k = 0; k < 4; k++) data[i + 22 + (size_t)k] = (uint8_t)(crc >> 8 * k);
        i += n - 1;
    }
    return size;
}

typedef struct { const uint8_t *p; size_t n; unsigned rng, calls; int mode; } mem;
static int64_t rd(void *u, uint64_t off, void *out, size_t n) {
    mem *m = u;
    m->rng = m->rng * 1103515245u + 12345u;
    if (off >= m->n) return 0;
    if (n > m->n - off) n = m->n - (size_t)off;
    if ((m->mode & 1) && n > 1) n = 1 + (m->rng >> 16) % n;            // short reads
    if ((m->mode & 2) && (m->rng >> 16) % 64 == 0) return -1;          // an occasional failure
    memcpy(out, m->p + off, n);
    return (int64_t)n;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 4) return 0;
    const uint8_t *ctl = data + size - 4;
    mem m = {data, size - 4, ctl[0] * 77u, 0, ctl[1] & 3};
    ae_fuzz_trusting = ctl[1] >> 3 & 1;
    ae_source *s = NULL;
    ae_result r = ae_source_open_io(&(ae_io){.user = &m, .read = rd, .size = ctl[1] & 4 ? AE_UNKNOWN : m.n}, &s);
    MUST((r == AE_OK) == (s != NULL));
    if (r != AE_OK) return 0;
    ae_info i;
    ae_source_info(s, &i);
    MUST(i.channels >= 1 && i.channels <= AE_MAX_CHANNELS && i.rate >= AE_MIN_RATE && i.rate <= AE_MAX_RATE);
    ae_format f = (ae_format)(1 + ctl[2] % 5);
    size_t bytes = ae_format_size(f) * i.channels, got, want = 1 + ctl[3] * 9u;
    uint8_t *buf = malloc(want * bytes); // the exact size, so that one byte too many is caught
    uint64_t total = 0;
    for (int k = 0; k < 400 && total < 300000; k++) {
        r = ae_source_read(s, buf, want, f, &got);
        MUST(got <= want && (r == AE_OK) == (got > 0));
        if (r != AE_OK) break;
        if (f == AE_F64 && !i.is_float) for (size_t j = 0; j < got * i.channels; j++) MUST(fabs(((double *)buf)[j]) <= 64);
        total += got;
        MUST(ae_source_position(s) == total);
        ae_source_info(s, &i);
        if (i.frames_exact) MUST(total <= i.frames);
    }
    for (int k = 0; k < 6; k++) {
        uint64_t to = k == 5 ? UINT64_MAX - ctl[0] : (uint64_t)ctl[k % 4] * (i.frames == AE_UNKNOWN ? 1000 : i.frames / 200 + 1) + ctl[(k + 1) % 4];
        r = ae_source_seek(s, to);
        for (int j = 0; r == AE_OK && j < 3; j++) { r = ae_source_read(s, buf, want, f, &got); MUST(got <= want); }
    }
    free(buf);
    ae_source_close(s);
    return 0;
}
