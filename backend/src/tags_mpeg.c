// Raw streams, which are nothing but frames one after another: MPEG audio (MP3 and the older layers), AAC in ADTS, AC-3
// and DTS. Finds the first frame, the format, the length and the ReplayGain that LAME writes.
#include "tags_in.h"

enum { MPEG = 1, ADTS, AC3, DTS };
typedef struct frame { u32 size, samples, rate, channels, kbps /* 0: varies, or not stated */, like /* the header bits that never change within a stream */;
    u8 kind, layer; } frame;

static bool mpeg_frame(const u8 *p, frame *f) {
    static const u16 kbps[5][15] = { // by version and layer; index 0 is free format
        { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 }, { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },
        { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 }, { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },
        { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 } };
    static const u16 rates[3] = { 44100, 48000, 32000 };
    // version 3 is MPEG-1, 2 is MPEG-2, 0 is MPEG-2.5; 1 is reserved
    u32 version = p[1] >> 3 & 3, layer = 4 - (p[1] >> 1 & 3), index = p[2] >> 4, rate = p[2] >> 2 & 3, padding = p[2] >> 1 & 1;
    if (version == 1 || layer == 4 || index == 15 || rate == 3) return false;
    f->kind = MPEG;
    f->layer = (u8)layer;
    f->rate = rates[rate] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    f->samples = layer == 1 ? 384 : layer == 3 && version != 3 ? 576 : 1152;
    f->kbps = kbps[version == 3 ? layer - 1 : layer == 1 ? 3 : 4][index];
    f->size = layer == 1 ? (12000 * f->kbps / f->rate + padding) * 4 : f->samples * 125 * f->kbps / f->rate + padding;
    f->channels = p[3] >> 6 == 3 ? 1 : 2;
    f->like = so_b32(p) & 0xfffe0c00;
    return true;
}

static bool adts_frame(const u8 *p, frame *f) {
    static const u32 rates[13] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    u32 rate = p[2] >> 2 & 15, channels = (p[2] & 1u) << 2 | p[3] >> 6;
    if (rate > 12) return false;
    *f = (frame){ .kind = ADTS, .rate = rates[rate], .channels = channels == 7 ? 8 : channels ? channels : 2, .samples = 1024u * ((p[6] & 3) + 1),
                  .size = (p[3] & 3u) << 11 | (u32)p[4] << 3 | p[5] >> 5, .like = so_b32(p) & 0xfffefdc0 };
    return f->size > 7;
}

static bool ac3_frame(const u8 *p, size_t n, frame *f) {
    static const u16 kbps[19] = { 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640 },
        rates[4] = { 48000, 44100, 32000, 0 };
    static const u8 channels[8] = { 2, 1, 2, 3, 3, 4, 4, 5 };
    so_bits b = { p, n, 16 };
    u32 version = p[5] >> 3, mode, rate;
    *f = (frame){ .kind = AC3, .samples = 1536 };
    if (version <= 10) {
        rate = p[4] >> 6;
        u32 code = p[4] & 63;
        if (rate == 3 || code > 37) return false;
        f->kbps = kbps[code / 2];
        f->size = rate == 0 ? f->kbps * 4 : rate == 1 ? (320u * f->kbps / 147 + (code & 1)) * 2 : f->kbps * 6u;
        f->rate = rates[rate];
        if (version > 8) { f->rate >>= version - 8; f->kbps >>= version - 8; }
        b.bit = 48;
        mode = so_take(&b, 3);
        so_take(&b, ((mode & 1) && mode != 1 ? 2u : 0u) + (mode & 4 ? 2u : 0u) + (mode == 2 ? 2u : 0u));
    } else if (version <= 16) {
        u32 type = so_take(&b, 2), stream = so_take(&b, 3), blocks = 3;
        f->size = (so_take(&b, 11) + 1) * 2;
        rate = so_take(&b, 2);
        if (rate == 3) f->rate = rates[so_take(&b, 2)] / 2;
        else { f->rate = rates[rate]; blocks = so_take(&b, 2); }
        mode = so_take(&b, 3);
        f->samples = type == 1 || stream ? 0 : blocks == 3 ? 1536 : (blocks + 1) * 256; // dependent and additional substreams add no playing time
    } else return false;
    f->channels = channels[mode] + so_take(&b, 1);
    f->like = f->rate;
    return f->rate && f->size > 7;
}

static bool dts_frame(const u8 *p, size_t n, frame *f) {
    static const u32 rates[16] = { 0, 8000, 16000, 32000, 0, 0, 11025, 22050, 44100, 0, 0, 12000, 24000, 48000, 96000, 192000 };
    static const u8 channels[16] = { 1, 2, 2, 2, 2, 3, 3, 4, 4, 5, 6, 6, 6, 7, 8, 8 };
    // The same bits come in four layouts: words of 16 or of 14 bits, each in either byte order.
    u32 mark = so_b32(p);
    if (mark != 0x7ffe8001 && mark != 0xfe7f0180 && mark != 0x1fffe800 && mark != 0xff1f00e8) return false;
    bool swapped = p[0] == 0xfe || p[0] == 0xff, narrow = p[0] == 0x1f || p[0] == 0xff;
    u8 h[16] = { 0 };
    for (u32 i = 0, bit = 0; i + 1 < SO_MIN(n, (size_t)18); i += 2) {
        u32 word = swapped ? so_l16(p + i) : so_b16(p + i);
        for (int k = narrow ? 13 : 15; k >= 0 && bit < 128; k--, bit++) h[bit / 8] |= (u8)((word >> k & 1) << (7 - bit % 8));
    }
    so_bits b = { h, sizeof h, 39 };
    u32 blocks = so_take(&b, 7) + 1, size = so_take(&b, 14) + 1, mode = so_take(&b, 6);
    *f = (frame){ .kind = DTS, .samples = blocks * 32, .size = narrow ? size * 8 / 7 : size, .rate = rates[so_take(&b, 4)] };
    b.bit += 15;
    f->channels = (mode < 16 ? channels[mode] : 8) + (so_take(&b, 2) ? 1 : 0);
    f->like = f->rate;
    return f->rate && size >= 96 && blocks >= 6;
}

static bool frame_at(so_in *in, u64 at, frame *f) {
    const u8 *p;
    size_t n = so_some(in, at, 18, &p);
    if (n < 8) return false;
    if (p[0] == 0xff && (p[1] & 0xf6) == 0xf0) return adts_frame(p, f);
    if (p[0] == 0xff && p[1] >= 0xe0) return mpeg_frame(p, f);
    if (p[0] == 0x0b && p[1] == 0x77) return ac3_frame(p, n, f);
    if (!dts_frame(p, n, f)) return false;
    if ((p = so_get(in, at + f->size, 12)) && so_b32(p) == 0x64582025) { // DTS-HD: an extension follows and states its own size
        so_bits b = { p, 12, 42 };
        bool wide = so_take(&b, 1);
        so_take(&b, wide ? 12 : 8);
        f->size += so_take(&b, wide ? 20 : 16) + 1;
    }
    f->kbps = (u32)so_scale(f->size, f->rate, f->samples * 125ull);
    return true;
}

// Whether a frame starts at `at` and `more` frames follow it, or at least one if the file ends there. A few bytes can
// look like a frame by chance: executables, for example, are full of 0xffff, which reads as the start of a Layer I
// frame. So Layer I is not accepted after `junk`, which means that something else came before `at`.
static bool frames_from(so_in *in, u64 at, u64 end, u32 more, bool junk, frame *first) {
    if (!frame_at(in, at, first) || !first->size || !first->samples || (junk && first->layer == 1)) return false;
    frame f = *first;
    for (u32 k = 0; k < more; k++) {
        at += f.size;
        if (at < end && frame_at(in, at, &f) && f.kind == first->kind && f.like == first->like && f.size) continue;
        return k > 0 && at + 160 >= end && !(junk && at > end); // the file ends here, perhaps with an ID3v1 tag
    }
    return true;
}

// Free format: a header without a bit rate, and the same header again where the next frame starts. The audio engine
// cannot play it.
static bool free_format(so_in *in, u64 at) {
    const u8 *p;
    frame f;
    size_t n = so_some(in, at, 6000, &p);
    if (n < 4 || p[0] != 0xff || p[1] < 0xe0 || !mpeg_frame(p, &f) || f.kbps) return false;
    for (size_t i = 24; i + 4 <= n; i++) if (p[i] == 0xff && (so_b32(p + i) & 0xfffefc00) == (so_b32(p) & 0xfffefc00)) return true;
    return false;
}

// Finds the length of a stream without a frame table. A small file is read completely; in a larger one a few places are
// sampled.
static void count_frames(so_in *in, u64 at, u64 end, const frame *first) {
    const u64 all = end - at;
    frame f;
    bool constant = first->kbps != 0;
    if (all <= 200000) {
        u64 samples = 0;
        bool exact = true;
        while (at + 8 <= end) {
            if (frame_at(in, at, &f) && f.kind == first->kind && f.like == first->like && f.size) {
                samples += f.samples;
                at += f.size;
                constant &= f.kbps == first->kbps;
            } else { at++; exact = false; }
        }
        if (constant) in->kbps = first->kbps;
        so_length(in, samples, 0, exact);
        return;
    }
    u64 samples = 0, bytes = 0;
    for (u32 k = constant ? 0 : 3; k < 19; k++) {
        // First the start, the middle and a place near the end. If they share one bit rate, the whole file is assumed
        // to have it. If not, 16 places spread over the file give an average.
        if (k == 3) {
            if (constant) break;
            samples = bytes = 0;
        }
        u64 from = k < 3 ? at + all / 2 * k - (k == 2 ? 8192 : 0) : at + all / 32 * (k * 2 - 5), stop = SO_MIN(from + 8000, end);
        while (from < stop && !frames_from(in, from, end, 2, false, &f)) from++;
        while (from < stop && frame_at(in, from, &f) && f.kind == first->kind && f.like == first->like && f.size) {
            constant &= f.kbps == first->kbps;
            bytes += f.size;
            samples += f.samples;
            from += f.size;
        }
    }
    if (constant) {
        in->kbps = first->kbps;
        samples = so_scale(all, first->rate, 125ull * first->kbps * first->samples) * first->samples;
    } else samples = so_scale(all, samples, bytes);
    so_length(in, samples, 0, false);
}

static u32 crc16(const u8 *p, size_t size) {
    u32 c = 0;
    for (size_t i = 0; i < size; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xa001 : 0); }
    return c;
}

typedef struct lame { u64 frames, bytes; u32 front, behind; bool padding, constant; double gain, peak; } lame;

// The table that encoders write into the first frame: Xing or Info, with the additions of LAME, or VBRI from Fraunhofer
// encoders.
static void read_table(so_in *in, u64 at, const frame *f, lame *l) {
    const u8 *p;
    size_t n = so_some(in, at, 512, &p), x = f->samples == 1152 ? (f->channels == 1 ? 21 : 36) : (f->channels == 1 ? 13 : 21);
    *l = (lame){ 0 };
    if (n >= 54 && so_is(p + 36, "VBRI")) { l->bytes = so_b32(p + 46); l->frames = so_b32(p + 50); return; }
    if (n < x + 16 || (!so_is(p + x, "Xing") && !so_is(p + x, "Info"))) return;
    l->constant = so_is(p + x, "Info");
    u32 flags = so_b32(p + x + 4);
    size_t i = x + 8;
    if (flags & 1) { l->frames = so_b32(p + i); i += 4; }
    if (flags & 2) { l->bytes = so_b32(p + i); i += 4; }
    i += (flags & 4 ? 100u : 0u) + (flags & 8 ? 4u : 0u);
    if (i + 36 > n || (!so_is(p + i, "LAME") && !so_is(p + i, "Lavf") && !so_is(p + i, "Lavc"))) return;
    u32 delays = so_b24(p + i + 21), gain = so_b16(p + i + 15), peak = so_b32(p + i + 11);
    l->padding = true;
    l->front = delays >> 12;
    l->behind = delays & 4095;
    if (gain >> 13 == 1 && gain >> 10 & 7 && gain & 511 && (gain & 511) < 510 && crc16(p, i + 34) == so_b16(p + i + 34)) {
        l->gain = (gain & 511) / (gain & 512 ? -10.0 : 10.0);
        if (p[i] == 'L' && p[i + 4] == '3' && p[i + 5] == '.' && p[i + 6] == '9' && p[i + 7] < '5') l->gain += 6; // before 3.95 the target was 83 dB
        l->peak = peak / 8388608.0;
    }
}

static bool far_from(u64 a, u64 b) { return b && (a > b ? a - b : b - a) > b / 16; }

bool so_mpeg(so_in *in, u64 at, bool search) {
    u64 end = in->file->size, from = at;
    frame f;
    if (!frames_from(in, at, end, 2, false, &f)) {
        if (free_format(in, at)) { in->problem = SOTTO_NOT_SUPPORTED; return false; }
        if (!search) return false;
        const u8 *p;
        for (size_t n, i = 0; ; at += i) {
            if (at - from > 1 << 18 || (n = so_some(in, at, 8192, &p)) < 8) return false;
            for (i = 0; i + 8 <= n; i++) {
                u32 two = so_b16(p + i);
                if (two >= 0xffe0 || two == 0x0b77 || two == 0x7ffe || two == 0xfe7f || (two == 0x4944 && p[i + 2] == '3')) break;
            }
            if (i + 8 > n) { if (n < 8192) return false; continue; }
            if (p[i] == 'I') { // an ID3 tag after junk
                u64 behind = so_id3v2(in, at + i);
                if (behind > at + i) { at = from = behind; i = 0; continue; }
            }
            if (frames_from(in, at + i, end, 5, true, &f)) { at += i; break; }
            i++;
        }
    }
    lame l = { 0 };
    if (f.kind == MPEG && f.layer == 3) read_table(in, at, &f, &l);
    u32 codec = f.kind == ADTS ? SOTTO_CODEC_AAC : f.kind == MPEG && f.layer == 3 ? SOTTO_CODEC_MP3 : SOTTO_CODEC_OTHER;
    if (!l.frames || so_wants_tail(in) || far_from(end - at, l.bytes)) end = so_tail(in, at, end);
    so_format(in, codec, f.rate, 0, f.channels, false);
    in->sound = end - at;
    if (!l.frames) count_frames(in, at, end, &f);
    else {
        u64 all = l.frames * f.samples;
        if (far_from(in->sound, l.bytes)) so_length(in, so_scale(all, in->sound, l.bytes), 0, false); // truncated, or several files joined
        else if (l.padding && l.front + l.behind < all) so_length(in, all - l.front - l.behind, 0, true);
        else so_length(in, all, 0, true);
        // The frame that holds the table has no music and may differ in bit rate from the others, so the next frame is
        // asked.
        frame second;
        if (l.constant && frame_at(in, at + f.size, &second) && second.kind == MPEG) in->kbps = second.kbps;
        else if (!far_from(in->sound, l.bytes)) {
            in->sound = (l.bytes ? l.bytes : in->sound) - SO_MIN(f.size, l.bytes ? l.bytes : in->sound);
            in->held = all;
        }
    }
    // Without LAME's padding, that of iTunes is used if it fits the length. Without a frame table the length is an
    // estimate, so a small difference is allowed.
    if (!l.padding && !(l.frames && far_from(in->sound, l.bytes))) {
        u64 all = l.frames ? l.frames * f.samples : in->samples, music = so_smpb(in, all, l.frames ? 0 : all / 100 + 4 * f.samples);
        if (music) { in->held = all; so_length(in, music, 0, true); }
    }
    bool gains = false;
    for (u32 i = 0; i < in->values; i++) gains |= in->value[i].what >= SO_TRACK_GAIN && in->value[i].what <= SO_ALBUM_PEAK;
    if (l.gain != 0 && !gains) {
        so_put_gain(in, SO_TRACK_GAIN, l.gain);
        if (l.peak > 0) so_put_gain(in, SO_TRACK_PEAK, l.peak);
    }
    return true;
}
