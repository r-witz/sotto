// Makes DSD files in memory. Every byte differs from DSD silence, and a few in a row identify their track and frame.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static inline uint8_t dsd_byte(unsigned id, uint32_t c, uint64_t frame) {
    uint64_t x = (frame + 1) * 0x9E3779B97F4A7C15u ^ (id * 8191u + c + 1) * 0xD1B54A32D192ED03u;
    x ^= x >> 29; x *= 0xBF58476D1CE4E5B9u; x ^= x >> 32;
    return (uint8_t)x == 0x69 ? 0x68 : (uint8_t)x;
}
static uint8_t dsd_reversed(uint8_t b) { uint8_t r = 0; for (int i = 0; i < 8; i++) r |= (uint8_t)((b >> i & 1) << (7 - i)); return r; }
static uint8_t *dsd_put(uint8_t *p, uint64_t v, int bytes, bool big) {
    for (int i = 0; i < bytes; i++) p[big ? bytes - 1 - i : i] = (uint8_t)(v >> 8 * i);
    return p + bytes;
}
static uint8_t *dsd_text(uint8_t *p, const char *s) { memcpy(p, s, strlen(s)); return p + strlen(s); }
// kind 0: DSF, 1: DSF with the oldest bit in the highest place, 2: DFF. rate: bits per second; frames: bytes of one
// channel.
static uint8_t *dsd_file(int kind, unsigned id, uint32_t rate, uint32_t ch, uint32_t frames, size_t *n) {
    static const char *const names[] = {"", "C   ", "SLFTSRGT", "SLFTSRGTC   ", "SLFTSRGTLS  RS  ", "SLFTSRGTC   LS  RS  ", "SLFTSRGTC   LFE LS  RS  "};
    size_t blocks = (frames + 4095) / 4096, size = kind == 2 ? (size_t)frames * ch : blocks * 4096 * ch;
    uint8_t *file = calloc(1, size + 512), *p = file;
    if (kind == 2) {
        p = dsd_text(p, "FRM8"); uint8_t *all = p; p += 8;
        p = dsd_text(p, "DSD FVER"); p = dsd_put(p, 4, 8, true); p = dsd_put(p, 0x01050000, 4, true);
        p = dsd_text(p, "PROP"); uint8_t *prop = p; p += 8;
        p = dsd_text(p, "SND FS  "); p = dsd_put(p, 4, 8, true); p = dsd_put(p, rate, 4, true);
        p = dsd_text(p, "CHNL"); p = dsd_put(p, 2 + strlen(names[ch]), 8, true); p = dsd_put(p, ch, 2, true); p = dsd_text(p, names[ch]);
        p = dsd_text(p, "CMPR"); p = dsd_put(p, 19, 8, true); p = dsd_text(p, "DSD \016not compressed"); p++;
        dsd_put(prop, (uint64_t)(p - prop - 8), 8, true);
        p = dsd_text(p, "DSD "); p = dsd_put(p, size, 8, true);
        for (uint32_t f = 0; f < frames; f++) for (uint32_t c = 0; c < ch; c++) *p++ = dsd_byte(id, c, f);
        p += size & 1;
        dsd_put(all, (uint64_t)(p - all - 8), 8, true);
    } else {
        p = dsd_text(p, "DSD "); p = dsd_put(p, 28, 8, false); p = dsd_put(p, 92 + size, 8, false); p = dsd_put(p, 0, 8, false);
        p = dsd_text(p, "fmt "); p = dsd_put(p, 52, 8, false); p = dsd_put(p, 1, 4, false); p = dsd_put(p, 0, 4, false);
        p = dsd_put(p, ch < 5 ? ch : ch + 1, 4, false); p = dsd_put(p, ch, 4, false); p = dsd_put(p, rate, 4, false);
        p = dsd_put(p, kind == 1 ? 8 : 1, 4, false); p = dsd_put(p, frames * 8ull, 8, false); p = dsd_put(p, 4096, 4, false); p = dsd_put(p, 0, 4, false);
        p = dsd_text(p, "data"); p = dsd_put(p, 12 + size, 8, false);
        for (uint32_t c = 0; c < ch; c++) for (uint32_t f = 0; f < frames; f++) {
            uint8_t b = dsd_byte(id, c, f);
            p[(f / 4096 * ch + c) * 4096ull + f % 4096] = kind ? b : dsd_reversed(b);
        }
        p += size;
    }
    *n = (size_t)(p - file);
    return file;
}
