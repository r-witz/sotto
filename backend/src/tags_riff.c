// Formats made of chunks, each with a name and a size: WAV, RF64, W64, AIFF, CAF, DSF and DFF. Also AU, which has a
// single header.
#include "tags_in.h"

typedef struct chunks {
    so_in *in;
    u32 name, size;                  // the sizes in bytes of these two fields of a chunk header
    bool big, whole;                 // big: big-endian; whole: the size includes the header
    u32 align;
} chunks;

static bool chunk(const chunks *c, u64 at, u64 end, u8 name[4], u64 *body, u64 *size, u64 *next) {
    const u8 *p = at < end && end - at >= c->name + c->size ? so_get(c->in, at, c->name + c->size) : NULL;
    if (!p) return false;
    memcpy(name, p, 4);
    for (int i = 0; i < 4; i++) if (p[i] < ' ' || p[i] > '~') return false;
    p += c->name;
    u64 n = c->size == 8 ? (c->big ? so_b64(p) : so_l64(p)) : c->big ? so_b32(p) : so_l32(p), left = end - at - c->name - c->size;
    if (c->whole) { if (n < c->name + c->size) return false; n -= c->name + c->size; }
    *body = at + c->name + c->size;
    *size = n;
    *next = n >= left ? end : SO_MIN(at + (c->name + c->size + n + c->align - 1) / c->align * c->align, end);
    return true;
}

u32 so_wave_format(so_in *in, const u8 *p, size_t n) {
    static const struct { u16 kind; u8 codec, lossless; } kinds[] = {
        { 1, SOTTO_CODEC_PCM, 1 }, { 3, SOTTO_CODEC_PCM, 1 }, { 6, SOTTO_CODEC_PCM, 0 }, { 7, SOTTO_CODEC_PCM, 0 }, { 0x55, SOTTO_CODEC_MP3, 0 },
        { 0xff, SOTTO_CODEC_AAC, 0 }, { 0x1610, SOTTO_CODEC_AAC, 0 }, { 0x160, SOTTO_CODEC_WMA, 0 }, { 0x161, SOTTO_CODEC_WMA, 0 },
        { 0x162, SOTTO_CODEC_WMA, 0 }, { 0x163, SOTTO_CODEC_WMA, 1 }, { 0xf1ac, SOTTO_CODEC_FLAC, 1 }, { 0x6c61, SOTTO_CODEC_ALAC, 1 }
    };
    u32 kind = so_l16(p), bits = so_l16(p + 14), codec = SOTTO_CODEC_OTHER;
    bool lossless = false;
    if (kind == 0xfffe && n >= 26) {
        kind = so_l16(p + 24);
        if (so_l16(p + 18) && so_l16(p + 18) < bits) bits = so_l16(p + 18);
    }
    for (u32 i = 0; i < SO_LEN(kinds); i++) if (kinds[i].kind == kind) { codec = kinds[i].codec; lossless = kinds[i].lossless; }
    so_format(in, codec, so_l32(p + 4), bits, so_l16(p + 2), lossless);
    return kind;
}

static void wave(so_in *in, u64 at, bool sony) { // sony: W64, with names of 16 bytes and sizes of 8
    static const struct { char name[5]; u8 what; } info[] = {
        { "INAM", SO_TITLE }, { "IART", SO_ARTIST }, { "IPRD", SO_ALBUM }, { "IGNR", SO_GENRE }, { "ICRD", SO_DATE }, { "IPRT", SO_TRACK },
        { "ITRK", SO_TRACK }, { "ICMT", SO_COMMENT }, { "IMUS", SO_COMPOSER }
    };
    chunks c = { .in = in, .name = sony ? 16 : 4, .size = sony ? 8 : 4, .whole = sony, .align = sony ? 8 : 2 },
        inner = { .in = in, .name = 4, .size = 4, .align = 2 };
    u64 end = in->file->size, body, size, next, wide = 0, data = 0, fact = 0;
    u32 kind = 0, block = 0, second = 0;
    u8 name[4];
    const u8 *p;
    at += sony ? 40 : 12;
    while (chunk(&c, at, end, name, &body, &size, &next)) {
        if (so_is(name, "ds64") && (p = so_get(in, body, 16))) wide = so_l64(p + 8);
        else if (so_is(name, "fmt ") && (p = so_get(in, body, 16))) {
            const u8 *all;
            size_t n = so_some(in, body, (size_t)SO_MIN(size, (u64)40), &all);
            if (n >= 16) { kind = so_wave_format(in, all, n); block = so_l16(all + 12); second = so_l32(all + 8); }
        } else if (so_is(name, "fact") && size >= 4 && (p = so_get(in, body, 4))) fact = so_l32(p);
        else if (so_is(name, "data") && !data) {
            if (!sony && size == UINT32_MAX && wide) {
                size = wide;
                next = SO_MIN(body + SO_MIN(size + (size & 1), end), end);
            } else if (!size && !sony) next = end; // written to a pipe, so the size was never filled in
            data = SO_MIN(size ? size : end - body, end - body);
        } else if (so_is(name, "LIST") || so_is(name, "list")) {
            in->kind = 20;
            u64 text, length, after;
            if ((p = so_get(in, body, 4)) && so_is(p, "INFO")) for (u64 i = body + 4; chunk(&inner, i, next, name, &text, &length, &after); i = after)
                for (u32 k = 0; k < SO_LEN(info); k++) if (so_is(name, info[k].name)) {
                    so_flow f = { .in = in, .at = text, .left = SO_MIN(length, after - text) };
                    so_put_flow(in, info[k].what, 0, SO_LATIN, &f, f.left);
                }
        } else if ((name[0] | 32) == 'i' && (name[1] | 32) == 'd' && name[2] == '3') { in->kind = 0; so_id3v2(in, body); }
        at = next;
    }
    in->sound = data;
    bool plain = kind == 1 || kind == 3 || kind == 6 || kind == 7;
    if (plain && block) so_length(in, data / block, 0, true);
    else if (fact) so_length(in, fact, 0, true);
    else if (second) so_length(in, so_scale(data, in->out->format.rate, second), 0, false);
}

static void aiff(so_in *in, u64 at) {
    static const char exact[] = "NONEtwossowtraw in24in3242ni23nifl32FL32fl64FL64";
    chunks c = { .in = in, .name = 4, .size = 4, .big = true, .align = 2 };
    u64 body, size, next;
    u8 name[4];
    const u8 *p;
    bool compressed = (p = so_get(in, at + 8, 4)) && so_is(p, "AIFC");
    at += 12;
    for (; chunk(&c, at, in->file->size, name, &body, &size, &next); at = next) {
        u32 what = so_is(name, "NAME") ? SO_TITLE : so_is(name, "AUTH") ? SO_ARTIST : so_is(name, "ANNO") ? SO_COMMENT : SO_NOTHING;
        if (so_is(name, "COMM") && (p = so_get(in, body, compressed ? 22 : 18))) {
            u32 power = so_b16(p + 8) & 0x7fff;
            u64 rate = power <= 16446 && power > 16382 ? so_b64(p + 10) >> (16446 - power) : 0;
            bool pcm = true, lossless = true;
            if (compressed) {
                lossless = false;
                for (u32 i = 0; i < sizeof exact - 1; i += 4) lossless |= so_is(p + 18, exact + i);
                pcm = lossless || (p[18] | 32) == 'u' || (p[18] | 32) == 'a'; // ulaw or alaw
            }
            so_format(in, pcm ? SOTTO_CODEC_PCM : SOTTO_CODEC_OTHER, rate < 1 << 30 ? (u32)rate : 0, so_b16(p + 6), so_b16(p), lossless);
            so_length(in, so_b32(p + 2), 0, true);
        } else if (so_is(name, "SSND")) in->sound = next - body;
        else if (so_is(name, "ID3 ")) { in->kind = 0; so_id3v2(in, body); }
        else if (what != SO_NOTHING) {
            so_flow f = { .in = in, .at = body, .left = next - body };
            in->kind = 20;
            so_put_flow(in, what, 0, SO_LATIN, &f, SO_MIN(size, next - body));
        }
    }
}

static void caf(so_in *in, u64 at) {
    static const struct { char name[5]; u8 codec, lossless; } kinds[] = {
        { "lpcm", SOTTO_CODEC_PCM, 1 }, { "alac", SOTTO_CODEC_ALAC, 1 }, { "flac", SOTTO_CODEC_FLAC, 1 }, { "aac ", SOTTO_CODEC_AAC, 0 },
        { "aach", SOTTO_CODEC_AAC, 0 }, { "aacp", SOTTO_CODEC_AAC, 0 }, { "opus", SOTTO_CODEC_OPUS, 0 }, { ".mp3", SOTTO_CODEC_MP3, 0 },
        { "ulaw", SOTTO_CODEC_PCM, 0 }, { "alaw", SOTTO_CODEC_PCM, 0 }
    };
    chunks c = { .in = in, .name = 4, .size = 8, .big = true, .align = 1 };
    u64 body, size, next;
    u32 packet = 0, frames = 0;
    u8 name[4];
    const u8 *p;
    for (at += 8; chunk(&c, at, in->file->size, name, &body, &size, &next); at = next) {
        if (so_is(name, "desc") && (p = so_get(in, body, 32))) {
            u64 raw = so_b64(p);
            double rate;
            memcpy(&rate, &raw, 8);
            u32 codec = SOTTO_CODEC_OTHER, bits = so_b32(p + 28), flags = so_b32(p + 12);
            bool lossless = false;
            for (u32 i = 0; i < SO_LEN(kinds); i++) if (so_is(p + 8, kinds[i].name)) { codec = kinds[i].codec; lossless = kinds[i].lossless; }
            if (codec == SOTTO_CODEC_ALAC || codec == SOTTO_CODEC_FLAC) bits = flags == 1 ? 16 : flags == 2 ? 20 : flags == 3 ? 24 : flags == 4 ? 32 : bits;
            packet = so_b32(p + 16);
            frames = so_b32(p + 20);
            so_format(in, codec, rate >= 1 && rate < 1e9 ? (u32)rate : 0, bits, so_b32(p + 24), lossless);
        } else if (so_is(name, "data")) {
            in->sound = next - SO_MIN(body + 4, next);
            if (packet) so_length(in, in->sound / packet * frames, 0, true);
        } else if (so_is(name, "pakt") && (p = so_get(in, body, 24)) && so_b64(p + 8) < 1ull << 50) so_length(in, so_b64(p + 8), 0, true);
        else if (so_is(name, "kuki") && in->out->format.codec == SOTTO_CODEC_ALAC && size >= 24 && size <= 64 && (p = so_get(in, body, (size_t)size))) {
            in->out->format.bits = p[size - 19]; // the ALAC configuration, alone or after boxes of 12 bytes
        } else if (so_is(name, "info") && (p = so_get(in, body, 4))) {
            u64 i = body + 4;
            for (u32 count = so_b32(p); count && i < next; count--) { // each entry: name, zero, text, zero
                size_t n = so_some(in, i, (size_t)SO_MIN(next - i, (u64)65536), &p), first = 0, second;
                while (first < n && p[first]) first++;
                for (second = first + 1; second < n && p[second]; second++) {}
                if (!first || second >= n) break;
                u32 rank = 0, what = so_what(p, first, &rank);
                so_put(in, what, rank, SO_UTF8, p + first + 1, second - first - 1);
                i += second + 1;
            }
        }
    }
}

static void dsf(so_in *in, u64 at) {
    const u8 *p = so_get(in, at, 80);
    if (!p || !so_is(p + 28, "fmt ")) return;
    u64 tag = so_l64(p + 20);
    so_format(in, SOTTO_CODEC_DSD, so_l32(p + 56), 1, so_l32(p + 52), true);
    so_length(in, so_l64(p + 64), 0, true);
    in->sound = (tag ? tag : in->file->size) - at - 92;
    in->told = (u64)in->out->format.rate * in->out->format.channels;
    if (tag) so_id3v2(in, at + tag);
}

static void dff(so_in *in, u64 at, u64 end, int depth) {
    chunks c = { .in = in, .name = 4, .size = 8, .big = true, .align = 2 };
    u64 body, size, next;
    u8 name[4];
    const u8 *p;
    sotto_format *f = &in->out->format;
    for (; chunk(&c, at, end, name, &body, &size, &next); at = next) {
        u32 what = so_is(name, "DITI") ? SO_TITLE : so_is(name, "DIAR") ? SO_ARTIST : SO_NOTHING;
        if (depth < 2 && so_is(name, "PROP")) dff(in, body + 4, next, depth + 1);
        else if (depth < 2 && so_is(name, "DIIN")) dff(in, body, next, depth + 1);
        else if (so_is(name, "FS  ") && (p = so_get(in, body, 4))) f->rate = so_b32(p);
        else if (so_is(name, "CHNL") && (p = so_get(in, body, 2))) f->channels = so_b16(p);
        else if (so_is(name, "DSD ")) { in->sound = next - body; if (f->channels) so_length(in, in->sound / f->channels * 8, 0, true); }
        else if (so_is(name, "DST ") || (so_is(name, "CMPR") && (p = so_get(in, body, 4)) && so_is(p, "DST "))) { // compressed: cannot be played
            in->problem = SOTTO_NOT_SUPPORTED;
            return;
        } else if (so_is(name, "ID3 ")) { in->kind = 0; so_id3v2(in, body); }
        else if (what != SO_NOTHING && (p = so_get(in, body, 4))) {
            so_flow t = { .in = in, .at = body + 4, .left = next - SO_MIN(body + 4, next) };
            u64 n = SO_MIN((u64)so_b32(p), t.left);
            in->kind = 20;
            so_put_flow(in, what, 0, SO_LATIN, &t, n);
        }
    }
}

static void au(so_in *in, u64 at) {
    static const u8 bits[8] = { 0, 8, 8, 16, 24, 32, 32, 64 };
    const u8 *p = so_get(in, at, 24);
    if (!p) return;
    u32 kind = so_b32(p + 12), channels = so_b32(p + 20), size = so_b32(p + 8);
    bool law = kind == 1 || kind == 27, known = law || (kind && kind < 8);
    u64 start = at + so_b32(p + 4), left = in->file->size - SO_MIN(start, in->file->size);
    so_format(in, known ? SOTTO_CODEC_PCM : SOTTO_CODEC_OTHER, so_b32(p + 16), known && !law ? bits[kind] : 0, channels, known && !law);
    in->sound = size == UINT32_MAX || size > left ? left : size;
    u64 frame = (u64)(law ? 8 : known ? bits[kind] : 0) / 8 * channels;
    if (frame) so_length(in, in->sound / frame, 0, true);
}

bool so_riff(so_in *in, u64 at) {
    const u8 *p = so_get(in, at, 28);
    if (!p) return false;
    if (so_is(p, "riff")) { if (!so_is(p + 24, "wave")) return false; wave(in, at, true); }
    else if (so_is(p, "FORM")) { if (memcmp(p + 8, "AIF", 3)) return false; aiff(in, at); }
    else if (so_is(p, "caff")) caf(in, at);
    else if (so_is(p, "DSD ")) dsf(in, at);
    else if (so_is(p, "FRM8")) {
        so_format(in, SOTTO_CODEC_DSD, 0, 1, 0, true);
        dff(in, at + 16, in->file->size, 0);
    } else if (so_is(p, ".snd")) au(in, at);
    else { if (!so_is(p + 8, "WAVE")) return false; wave(in, at, false); }
    return in->out->format.rate != 0;
}
