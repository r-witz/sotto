// Makes real FLAC files for tests, with tags, a picture and some seconds at a constant low level. They need only a few
// bytes per second, so a library of 100,000 is made quickly.
#ifndef FLAC_H
#define FLAC_H
#include "../src/base.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct flac { u8 *at; size_t size, room; u32 rate; /* 0: 44100, or 48000 */ } flac;
static inline void flac_put(flac *f, const void *bytes, size_t n) {
    if (f->size + n > f->room) { f->room = (f->size + n) * 2; f->at = realloc(f->at, f->room); if (!f->at) abort(); }
    if (n) memcpy(f->at + f->size, bytes, n);
    f->size += n;
}
static inline void flac_big(flac *f, u64 v, int bytes) {
    u8 b[8];
    for (int i = 0; i < bytes; i++) b[i] = (u8)(v >> 8 * (bytes - 1 - i));
    flac_put(f, b, (size_t)bytes);
}
static inline void flac_little(flac *f, u32 v) { u8 b[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) }; flac_put(f, b, 4); }
static inline u32 flac_crc(const u8 *p, size_t n, u32 poly, int bits) {
    u32 c = 0;
    while (n--) { c ^= (u32)*p++ << (bits - 8); for (int i = 0; i < 8; i++) c = c << 1 ^ (c >> (bits - 1) & 1 ? poly : 0); c &= (1u << bits) - 1; }
    return c;
}
// tags: "TITLE=a", "ARTIST=b" ..., NULL. picture may be NULL. f must be zero, or an earlier one to be reused (its size
// is reset to 0).
static inline void flac_make(flac *f, const char *const *tags, const void *picture, size_t picture_size, u32 seconds) {
    u32 count = 0;
    size_t comments = 4 + 4;
    f->size = 0;
    for (; tags[count]; count++) comments += 4 + strlen(tags[count]);
    u32 rate = f->rate ? f->rate : 44100;
    u64 samples = (u64)seconds * rate, frames = seconds ? (samples + 4095) / 4096 : 3; // 0: a quarter of a second
    flac_put(f, "fLaC", 4);
    flac_big(f, 0, 1); flac_big(f, 34, 3);
    flac_big(f, 4096, 2); flac_big(f, 4096, 2); flac_big(f, 0, 6);
    flac_big(f, (u64)rate << 44 | (u64)1 << 41 | (u64)15 << 36 | frames * 4096, 8);
    flac_big(f, 0, 8); flac_big(f, 0, 8);
    flac_big(f, picture ? 4 : 0x84, 1); flac_big(f, comments, 3);
    flac_little(f, 0); flac_little(f, count);
    for (u32 i = 0; i < count; i++) { flac_little(f, (u32)strlen(tags[i])); flac_put(f, tags[i], strlen(tags[i])); }
    if (picture) {
        const char *type = ((const u8 *)picture)[0] == 0xff ? "image/jpeg" : "image/png";
        flac_big(f, 0x86, 1); flac_big(f, 32 + strlen(type) + picture_size, 3);
        flac_big(f, 3, 4); flac_big(f, strlen(type), 4); flac_put(f, type, strlen(type)); flac_big(f, 0, 4);
        flac_big(f, 0, 8); flac_big(f, 0, 8); flac_big(f, picture_size, 4); flac_put(f, picture, picture_size);
    }
    for (u64 i = 0; i < frames; i++) {
        size_t start = f->size;
        char number[4];
        flac_big(f, rate == 48000 ? 0xfff8ca18 : 0xfff8c918, 4);
        flac_put(f, number, so_utf8_put(number, (u32)(i & 0xffff))); // up to 0xd7ff frames: 90 minutes
        flac_big(f, flac_crc(f->at + start, f->size - start, 0x07, 8), 1);
        flac_big(f, 0, 1); flac_big(f, 100, 2); flac_big(f, 0, 1); flac_big(f, 100, 2);
        flac_big(f, flac_crc(f->at + start, f->size - start, 0x8005, 16), 2);
    }
}
#endif
