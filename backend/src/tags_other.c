// WavPack, Monkey's Audio, Musepack, True Audio (TTA) and TAK. Reads their headers; so_tail reads the tags, which all
// of them have at the end of the file, mostly as APEv2.
#include "tags_in.h"
#include <math.h>

// The length of a WavPack file whose header does not state it because it was written to a pipe. The last block has its
// own position.
static u64 last_block(so_in *in, u64 at, u64 end) {
    for (u64 size = 1 << 16, before = 0; before < end - at && size <= 1 << 20; size *= 4) {
        const u8 *p;
        before = SO_MIN(size, end - at);
        size_t n = so_some(in, end - before, (size_t)before, &p);
        for (size_t i = n; i-- > 0;) if (p[i] == 'w' && n - i >= 32 && so_is(p + i, "wvpk") && p[i + 9] == 4
            && so_l32(p + i + 20)) return (u64)so_l32(p + i + 16) + so_l32(p + i + 20);
    }
    return 0;
}

bool so_wavpack(so_in *in, u64 at) {
    static const u32 rates[16] = { 6000, 8000, 9600, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 192000, 0 };
    const u8 *h;
    u64 start = at;
    while ((h = so_get(in, at, 32)) && so_is(h, "wvpk") && !so_l32(h + 20) && so_l32(h + 4) >= 24) at += 8 + (u64)so_l32(h + 4); // skips blocks without music
    if (!h || !so_is(h, "wvpk") || h[9] != 4) {
        if (!(h = so_get(in, start, 32)) || h[9] != 4) return false; // a file without music
        at = start;
    }
    u32 flags = so_l32(h + 24), rate = rates[flags >> 23 & 15], channels = flags & 4 ? 1 : 2, bits = ((flags & 3) + 1) * 8 - (flags >> 13 & 31);
    u64 samples = (u64)so_l32(h + 12) + ((u64)h[11] << 32) - h[11];
    bool unknown = so_l32(h + 12) == UINT32_MAX, dsd = flags >> 31;
    so_flow f = { .in = in, .at = at + 32, .left = SO_MAX(SO_MIN(so_l32(h + 4), 1u << 24), 24u) - 24 };
    // Unusual sample rates, channel counts and the DSD rate are in small metadata blocks after the header.
    if (!rate || dsd || (flags & 0x1800) != 0x1800) for (u32 k = 0; k < 64 && (h = so_flow_get(&f, 2)); k++) {
        u32 id = h[0], size = h[1] * 2u;
        if (id & 0x80) { if (!(h = so_flow_get(&f, 2))) break; size += (u32)so_l16(h) << 9; }
        so_flow piece = f;
        u32 n = size - (id & 0x40 && size ? 1 : 0);
        if ((id & 0x3f) == 0x27 && n >= 3 && !rate && (h = so_flow_get(&piece, SO_MIN(n, 4u)))) rate = so_l24(h) | (n > 3 ? (h[3] & 0x7fu) << 24 : 0);
        else if ((id & 0x3f) == 0x0d && n && (h = so_flow_get(&piece, SO_MIN(n, 6u)))) channels = n > 5 ? (h[0] | (h[2] & 15u) << 8) + 1 : h[0];
        else if ((id & 0x3f) == 0x0e && n && dsd && (h = so_flow_get(&piece, 1))) { rate = h[0] < 12 && rate < 1 << 19 ? rate << h[0] : rate; break; }
        if (!so_flow_skip(&f, size)) break;
    }
    if (dsd) { rate = rate < 1 << 28 ? rate * 8 : 0; samples *= 8; bits = 1; }
    so_format(in, dsd ? SOTTO_CODEC_DSD : SOTTO_CODEC_WAVPACK, rate, bits, channels, !(flags & 8));
    u64 end = so_tail(in, at, in->file->size);
    in->sound = end - start;
    if (unknown) samples = last_block(in, start, end) * (dsd ? 8 : 1);
    so_length(in, samples, 0, true);
    return rate != 0;
}

static bool monkey(so_in *in, u64 at) {
    const u8 *p = so_get(in, at, 32);
    if (!p) return false;
    u32 version = so_l16(p + 4), block, last, frames, bits;
    if (version >= 3980) {
        if (!(p = so_get(in, at + so_l32(p + 8), 24))) return false;
        block = so_l32(p + 4);
        last = so_l32(p + 8);
        frames = so_l32(p + 12);
        so_format(in, SOTTO_CODEC_APE, so_l32(p + 20), so_l16(p + 16), so_l16(p + 18), true);
    } else {
        u32 level = so_l16(p + 6), flags = so_l16(p + 8);
        block = version >= 3950 ? 73728 * 4 : version >= 3900 || (version >= 3800 && level >= 4000) ? 73728 : 9216;
        frames = so_l32(p + 24);
        last = so_l32(p + 28);
        bits = flags & 1 ? 8 : flags & 8 ? 24 : 16;
        so_format(in, SOTTO_CODEC_APE, so_l32(p + 12), bits, so_l16(p + 10), true);
    }
    if (frames) so_length(in, (u64)block * (frames - 1) + last, 0, true);
    return true;
}

static double musepack_peak(u32 v) { return pow(10, v / 5120.0) / 32768; }

static bool musepack(so_in *in, u64 at) {
    static const u16 rates[8] = { 44100, 48000, 37800, 32000 };
    const u8 *p = so_get(in, at, 28);
    if (!p) return false;
    if (p[2] == '+') { // stream version 7
        u32 frames = so_l32(p + 4), last = so_l32(p + 20);
        so_format(in, SOTTO_CODEC_OTHER, rates[p[10] & 3], 0, 2, false);
        i32 track = (i16)so_l16(p + 14), album = (i16)so_l16(p + 18), track_peak = so_l16(p + 12), album_peak = so_l16(p + 16);
        if (track) so_put_gain(in, SO_TRACK_GAIN, track / 100.0);
        if (album) so_put_gain(in, SO_ALBUM_GAIN, album / 100.0);
        if (track_peak) so_put_gain(in, SO_TRACK_PEAK, track_peak / 32768.0);
        if (album_peak) so_put_gain(in, SO_ALBUM_PEAK, album_peak / 32768.0);
        // With the top bit set, the header states the length of the last frame. Otherwise only the filter delay of 481
        // samples is removed.
        u32 left = last >> 20 & 0x7ff;
        u64 all = (u64)frames * 1152, off = !(last >> 31) ? 481 : left && left < 1152 ? 1152 - left : 0;
        so_length(in, all > off ? all - off : 0, 0, last >> 31);
        return true;
    }
    so_flow f = { .in = in, .at = at + 4, .left = in->file->size - at - 4 };
    for (int k = 0; k < 16 && (p = so_flow_get(&f, 2)); k++) { // stream version 8 is made of packets
        u8 a = p[0], b = p[1];
        u64 size = 0, v[2] = { 0, 0 };
        u32 head = 2, n = 0;
        do { if (!(p = so_flow_get(&f, 1))) return in->out->format.rate != 0; size = size << 7 | (*p & 127); head++; } while (*p & 128 && head < 11);
        if (size < head || (a == 'A' && b == 'P')) break;
        size -= head;
        so_flow body = f;
        p = so_flow_get(&body, (size_t)SO_MIN(size, (u64)32));
        if (p && a == 'S' && b == 'H' && size >= 9) {
            u32 i = 5, most = (u32)SO_MIN(size, (u64)32);
            for (; n < 2 && i < most; i++) { v[n] = v[n] << 7 | (p[i] & 127); n += !(p[i] & 128); }
            if (i + 2 > most) return false;
            so_format(in, SOTTO_CODEC_OTHER, rates[p[i] >> 5], 0, (p[i + 1] >> 4) + 1u, false);
            so_length(in, v[0] > v[1] ? v[0] - v[1] : 0, 0, true);
        } else if (p && a == 'R' && b == 'G' && size >= 9 && p[0] == 1) {
            static const u8 whats[4] = { SO_TRACK_GAIN, SO_TRACK_PEAK, SO_ALBUM_GAIN, SO_ALBUM_PEAK };
            for (u32 i = 0; i < 4; i++) {
                u32 raw = so_b16(p + 1 + i * 2);
                if (raw) so_put_gain(in, whats[i], i & 1 ? musepack_peak(raw) : 64.82 - raw / 256.0);
            }
        }
        so_flow_skip(&f, size);
    }
    return in->out->format.rate != 0;
}

static bool tak(so_in *in, u64 at) {
    const u8 *p;
    for (at += 4; (p = so_get(in, at, 4)) && p[0] & 127;) {
        u32 type = p[0] & 127, size = so_l24(p + 1);
        // Fields from the lowest bit up: encoder 10 bits, 4 more bits, samples 35, data type 3, rate 18, depth 5,
        // channels 4.
        if (type == 1 && size >= 10 && (p = so_get(in, at + 4, 10))) {
            u64 low = so_l64(p), high = so_l16(p + 8);
            so_format(in, SOTTO_CODEC_OTHER, (u32)(low >> 52 | (high & 63) << 12) + 6000, (u32)(high >> 6 & 31) + 8, (u32)(high >> 11 & 15) + 1, true);
            so_length(in, low >> 14 & 0x7ffffffffu, 0, true);
            return true;
        }
        at += 4 + (u64)size;
    }
    return false;
}

bool so_other(so_in *in, u64 at) {
    const u8 *p = so_get(in, at, 22);
    if (!p) return false;
    bool good;
    if (so_is(p, "MAC ")) good = monkey(in, at);
    else if (so_is(p, "tBaK")) good = tak(in, at);
    else if (so_is(p, "TTA1")) {
        so_format(in, SOTTO_CODEC_OTHER, so_l32(p + 10), so_l16(p + 8), so_l16(p + 6), true);
        so_length(in, so_l32(p + 14), 0, true);
        good = true;
    } else good = musepack(in, at);
    in->sound = so_tail(in, at, in->file->size) - at;
    return good && in->out->format.rate;
}
