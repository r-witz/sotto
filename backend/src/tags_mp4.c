// MP4, M4A, M4B, MOV and 3GP, which are boxes nested in boxes. Reads the box headers and the content of the few boxes
// that matter.
#include "tags_in.h"

typedef struct track {
    u32 id, clock;
    u64 length;                      // in units of clock
    i64 skip; u64 cut;               // from the edit list: the start of the music in units of clock, and its length in units of mp4.clock
    u32 average;                     // bits per second, as stated by the file
    bool sound, sight, film;         // sight: a picture track; film: with moving pictures
    sotto_format format;
} track;

typedef struct mp4 {
    so_in *in;
    u32 clock;                       // units per second of the movie header
    u64 parts_told;                  // the total length of the fragments as stated, in units of clock
    u64 index, index_clock;          // the total length from the segment index (sidx), and its clock
    track now, best;                 // the track being read, and the one that was chosen
    u32 defaults[8][2]; u32 default_count; // for fragments: track id, delta
    u32 fragment, fragment_delta;    // track id and delta of the fragment being read
    u64 fragments_end, fragments_sum;// the end of the last fragment, and the sum of all, in units of the track's clock
    bool fragments;
    u64 music;                       // size of the music data in bytes
} mp4;

static bool box(so_in *in, u64 at, u64 end, u8 name[4], u64 *body, u64 *next) {
    const u8 *p;
    if (at + 8 > end) return false;
    size_t n = so_some(in, at, 16, &p);
    if (n < 8) return false;
    u64 size = so_b32(p);
    memcpy(name, p + 4, 4);
    *body = at + 8;
    if (size == 1) { if (n < 16) return false; size = so_b64(p + 8); *body = at + 16; }
    if (!size) size = end - at; // up to the end of the enclosing box or file
    if (size < *body - at) return false;
    *next = size < end - at ? at + size : end;
    return *body <= *next;
}

// Reads the AudioSpecificConfig of AAC. Rate and channels are those of the decoded sound: with an SBR or PS extension,
// those of the extension.
void so_aac_setup(sotto_format *f, const u8 *p, size_t n) {
    static const u32 rates[13] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    static const u8 channels[16] = { 0, 1, 2, 3, 4, 5, 6, 8, 0, 0, 0, 7, 8, 24, 8, 0 };
    so_bits b = { p, n, 0 };
    u32 type = so_take(&b, 5), index, rate, layout;
    if (type == 31) type = 32 + so_take(&b, 6);
    index = so_take(&b, 4);
    rate = index == 15 ? so_take(&b, 24) : index < 13 ? rates[index] : 0;
    layout = so_take(&b, 4);
    if (rate) f->rate = rate;
    if (channels[layout]) f->channels = channels[layout];
    bool stereo = type == 29;
    if (type == 5 || type == 29) {
        index = so_take(&b, 4);
        rate = index == 15 ? so_take(&b, 24) : index < 13 ? rates[index] : 0;
    } else {
        rate = 0;
        so_take(&b, 1);
        if (so_take(&b, 1)) so_take(&b, 14);
        so_take(&b, 1);
        if (layout && b.bit + 16 <= n * 8 && so_take(&b, 11) == 0x2b7 && so_take(&b, 5) == 5 && so_take(&b, 1)) {
            index = so_take(&b, 4);
            rate = index == 15 ? so_take(&b, 24) : index < 13 ? rates[index] : 0;
            stereo = b.bit + 12 <= n * 8 && so_take(&b, 11) == 0x548 && so_take(&b, 1);
        }
    }
    if (rate) f->rate = rate;
    if (stereo && f->channels == 1) f->channels = 2;
}

static size_t descriptor(const u8 *p, size_t n, u8 *tag) { // an MPEG-4 descriptor; returns the size of its header, 0: broken
    size_t i = 1;
    if (n < 2) return 0;
    *tag = p[0];
    while (i < n && i < 4 && p[i] & 128) i++;
    return i + 1;
}

static void sound_setup(mp4 *m, u64 at, u64 end, int depth) { // the boxes inside a sample description
    u8 name[4], tag;
    track *t = &m->now;
    for (u64 body, next; box(m->in, at, end, name, &body, &next); at = next) {
        const u8 *p;
        size_t n = so_some(m->in, body, (size_t)SO_MIN(next - body, (u64)256), &p);
        if (so_is(name, "wave") && depth < 2) sound_setup(m, body, next, depth + 1);
        else if (so_is(name, "esds") && n > 4) {
            size_t i = 4 + descriptor(p + 4, n - 4, &tag);
            if (tag == 3 && i + 3 <= n) i += 3 + (p[i + 2] & 128 ? 2 : 0) + (p[i + 2] & 32 ? 2 : 0);
            if (i >= n) continue;
            size_t head = descriptor(p + i, n - i, &tag);
            if (!head || tag != 4 || i + head + 13 > n) continue;
            i += head;
            u8 kind = p[i];
            t->format.codec = kind == 0x40 || (kind >= 0x66 && kind <= 0x68) ? SOTTO_CODEC_AAC : kind == 0x69 || kind == 0x6b ? SOTTO_CODEC_MP3
                : kind == 0xdd ? SOTTO_CODEC_VORBIS : SOTTO_CODEC_OTHER;
            t->average = so_b32(p + i + 9);
            i += 13;
            if (i >= n || t->format.codec != SOTTO_CODEC_AAC) continue;
            head = descriptor(p + i, n - i, &tag);
            if (head && tag == 5 && i + head < n) so_aac_setup(&t->format, p + i + head, SO_MIN(n - i - head, (size_t)p[i + head - 1]));
        } else if (so_is(name, "alac") && n >= 28 && so_b32(p + 24)) {
            t->format.bits = p[9];
            t->format.channels = p[13];
            t->format.rate = so_b32(p + 24);
        } else if (so_is(name, "dfLa") && n >= 42) {
            so_flac_info(m->in, p + 8);
            t->format = m->in->out->format;
        } else if (so_is(name, "dOps") && n >= 2) t->format.channels = p[1];
        else if (so_is(name, "pcmC") && n >= 6) t->format.bits = p[5];
    }
}

static void sample_description(mp4 *m, u64 at, u64 end) {
    static const struct { char name[5]; u8 codec, bits; } kinds[] = {
        { "mp4a", SOTTO_CODEC_AAC, 0 }, { "alac", SOTTO_CODEC_ALAC, 16 }, { "fLaC", SOTTO_CODEC_FLAC, 16 }, { "Opus", SOTTO_CODEC_OPUS, 0 },
        { ".mp3", SOTTO_CODEC_MP3, 0 }, { "twos", SOTTO_CODEC_PCM, 16 }, { "sowt", SOTTO_CODEC_PCM, 16 }, { "raw ", SOTTO_CODEC_PCM, 8 },
        { "in24", SOTTO_CODEC_PCM, 24 }, { "in32", SOTTO_CODEC_PCM, 32 }, { "FL32", SOTTO_CODEC_PCM, 32 }, { "FL64", SOTTO_CODEC_PCM, 64 },
        { "fl32", SOTTO_CODEC_PCM, 32 }, { "fl64", SOTTO_CODEC_PCM, 64 }, { "lpcm", SOTTO_CODEC_PCM, 0 }, { "ipcm", SOTTO_CODEC_PCM, 16 },
        { "fpcm", SOTTO_CODEC_PCM, 32 }, { "ulaw", SOTTO_CODEC_PCM, 8 }, { "alaw", SOTTO_CODEC_PCM, 8 }
    };
    u8 name[4];
    u64 body, next;
    const u8 *p;
    if (!box(m->in, at + 8, end, name, &body, &next)) return;
    m->now.film = m->now.sight && !so_is(name, "jpeg") && !so_is(name, "png ") && !so_is(name, "mjpa"); // chapter tracks may hold still images
    if (!m->now.sound || !(p = so_get(m->in, body, 28))) return;
    u32 version = so_b16(p + 8), codec = SOTTO_CODEC_OTHER, bits = 0;
    so_format(m->in, 0, 0, 0, 0, false);
    m->now.format = (sotto_format){ .channels = so_b16(p + 16), .rate = so_b16(p + 24) };
    for (u32 i = 0; i < SO_LEN(kinds); i++) if (so_is(name, kinds[i].name)) { codec = kinds[i].codec; bits = kinds[i].bits; }
    m->now.format.codec = codec;
    m->now.format.lossless = codec == SOTTO_CODEC_ALAC || codec == SOTTO_CODEC_FLAC || (codec == SOTTO_CODEC_PCM && name[1] != 'l');
    m->now.format.bits = bits ? bits : codec == SOTTO_CODEC_PCM ? so_b16(p + 18) : 0;
    body += version == 1 ? 44 : 28;
    if (version == 2 && (p = so_get(m->in, body, 36))) { // the QuickTime description for high sample rates
        u64 raw = so_b64(p + 4);
        double rate;
        memcpy(&rate, &raw, 8);
        m->now.format.rate = rate >= 1 && rate < 1e8 ? (u32)rate : 0;
        m->now.format.channels = so_b32(p + 12);
        if (codec == SOTTO_CODEC_PCM) m->now.format.bits = so_b32(p + 20);
        body += 36;
    }
    if (codec == SOTTO_CODEC_OPUS) m->now.format.rate = 48000;
    if (body < next) sound_setup(m, body, next, 0);
    if (!m->now.format.lossless) m->now.format.bits = 0;
}

static void item(mp4 *m, const u8 *name, u64 at, u64 end) { // one entry of the tag list: a "data" box for each value
    static const struct { char name[5]; u8 what; } names[] = {
        { "\xa9" "nam", SO_TITLE }, { "\xa9" "ART", SO_ARTIST }, { "\xa9" "alb", SO_ALBUM }, { "aART", SO_ALBUM_ARTIST }, { "\xa9" "gen", SO_GENRE },
        { "\xa9" "day", SO_DATE }, { "\xa9" "wrt", SO_COMPOSER }, { "\xa9" "lyr", SO_LYRICS }, { "\xa9" "cmt", SO_COMMENT }, { "\xa9" "lab", SO_LABEL },
        { "\xa9" "pub", SO_LABEL }, { "soar", SO_SORT_ARTIST }, { "soaa", SO_SORT_ALBUM_ARTIST }, { "soal", SO_SORT_ALBUM }, { "sonm", SO_SORT_TITLE },
        { "cpil", SO_COMPILATION }, { "trkn", SO_TRACK }, { "disk", SO_DISC }, { "gnre", SO_GENRE }
    };
    so_in *in = m->in;
    u32 what = SO_NOTHING, rank = 0;
    bool cover = so_is(name, "covr"), named = so_is(name, "----");
    for (u32 i = 0; i < SO_LEN(names); i++) if (so_is(name, names[i].name)) what = names[i].what;
    if (what == SO_NOTHING && !cover && !named) return;
    u8 kind[4];
    for (u64 body, next; box(in, at, end, kind, &body, &next); at = next) {
        const u8 *p;
        if (named && so_is(kind, "name")) {
            size_t n = so_some(in, body + 4, (size_t)SO_MIN(next - SO_MIN(body + 4, next), (u64)64), &p);
            what = so_what(p, n, &rank);
            rank += what == SO_ALBUM_ARTIST; // aART wins
        }
        if (!so_is(kind, "data") || next - body <= 8 || !(p = so_get(in, body, 8))) continue;
        u32 type = so_b24(p + 1);
        u64 size = next - body - 8;
        so_flow f = { .in = in, .at = body + 8, .left = size };
        if (cover) { so_put_picture(in, 3, &f, size, 0); return; }
        if (what == SO_TRACK || what == SO_DISC || (what == SO_GENRE && name[0] == 'g') || (what == SO_COMPILATION && !named)) {
            if (named) { so_put_flow(in, what, rank, SO_UTF8, &f, size); continue; }
            if (!(p = so_get(in, body + 8, (size_t)SO_MIN(size, (u64)6)))) continue;
            if (what == SO_COMPILATION) so_put_number(in, what, p[size > 1 ? 1 : 0] | p[0] ? 1 : 0, 0);
            else if (what == SO_GENRE) {
                const char *g = size >= 2 && so_b16(p) ? so_genre_name(so_b16(p) - 1u) : NULL;
                if (g) so_put(in, what, 1, SO_UTF8, g, strlen(g));
            } else if (size >= 4) so_put_number(in, what, so_b16(p + 2), size >= 6 ? so_b16(p + 4) : 0);
        } else so_put_flow(in, what, rank, type == 2 ? SO_UTF16BE : SO_UTF8, &f, size);
    }
}

static u32 default_delta(const mp4 *m, u32 id) {
    for (u32 i = 0; i < m->default_count; i++) if (m->defaults[i][0] == id) return m->defaults[i][1];
    return 0;
}

static void run_of_samples(mp4 *m, u64 at, u64 end) { // the samples of one fragment run (trun)
    const u8 *p = so_get(m->in, at, 8);
    if (!p || m->fragment != m->best.id) return;
    u32 flags = so_b24(p + 1), count = so_b32(p + 4), each = 4u * (u32)__builtin_popcount(flags & 0xf00);
    at += 8 + (flags & 1 ? 4 : 0) + (flags & 4 ? 4 : 0);
    u64 sum = 0;
    if (!(flags & 0x100)) sum = (u64)count * m->fragment_delta;
    else for (; count && at + each <= end && (p = so_get(m->in, at, 4)); count--, at += each) sum += so_b32(p);
    m->fragments_sum += sum;
    m->fragments_end += sum;
}

static void boxes(mp4 *m, u64 at, u64 end, int depth, bool media) {
    static const char inside[] = "trakmdiaminfstbludtamvexedtstrafmoovmoof";
    so_in *in = m->in;
    u8 name[4];
    for (u64 body, next; box(in, at, end, name, &body, &next); at = next) {
        const u8 *p;
        u64 size = next - body;
        bool open = false;
        for (u32 i = 0; i < sizeof inside - 1; i += 4) open |= so_is(name, inside + i);
        if (open && depth < 8) {
            bool one = so_is(name, "trak");
            if (one) m->now = (track){ 0 };
            boxes(m, body, next, depth + 1, so_is(name, "mdia"));
            if (one && m->now.sound && m->now.format.codec && !m->best.sound) m->best = m->now;
            in->out->video |= one && m->now.film;
        } else if (so_is(name, "meta") && depth < 8) { // in MP4 a version comes first, in QuickTime it does not
            bool plain = size >= 8 && (p = so_get(in, body, 8)) && so_is(p + 4, "hdlr");
            boxes(m, body + (plain || size < 4 ? 0 : 4), next, depth + 1, false);
        } else if (so_is(name, "ilst")) {
            u8 what[4];
            for (u64 i = body, inner, after; box(in, i, next, what, &inner, &after); i = after) item(m, what, inner, after);
        } else if (so_is(name, "mvhd") && (p = so_get(in, body, 32))) m->clock = so_b32(p + (p[0] == 1 ? 20 : 12));
        else if (so_is(name, "tkhd") && (p = so_get(in, body, 24))) m->now.id = so_b32(p + (p[0] == 1 ? 20 : 12));
        else if (so_is(name, "mdhd") && (p = so_get(in, body, 24))) {
            bool wide = p[0] == 1;
            m->now.clock = so_b32(p + (wide ? 20 : 12));
            m->now.length = so_b32(p + 16);
            if (wide) m->now.length = (p = so_get(in, body + 24, 8)) ? so_b64(p) : 0;
            if (m->now.length == (wide ? UINT64_MAX : UINT32_MAX)) m->now.length = 0;
        } else if (media && so_is(name, "hdlr") && (p = so_get(in, body, 12))) m->now.sound = so_is(p + 8, "soun");
        else if (so_is(name, "vmhd")) m->now.sight = true;
        else if (so_is(name, "elst") && (p = so_get(in, body, 8))) {
            bool wide = p[0] == 1;
            u32 count = so_b32(p + 4), step = wide ? 20 : 12;
            for (u64 i = body + 8; count && i < body + 32768 && i + step <= next && (p = so_get(in, i, step)); count--, i += step) {
                i64 skip = wide ? (i64)so_b64(p + 8) : (i32)so_b32(p + 4);
                if (skip < 0) continue; // an empty edit: silence before the music
                if (!m->now.cut) m->now.skip = skip;
                m->now.cut += wide ? so_b64(p) : so_b32(p);
            }
        } else if (so_is(name, "stsd")) sample_description(m, body, next);
        else if (so_is(name, "mehd") && (p = so_get(in, body, 8))) m->parts_told = p[0] == 1 ? ((p = so_get(in, body + 4, 8)) ? so_b64(p) : 0) : so_b32(p + 4);
        else if (so_is(name, "trex") && (p = so_get(in, body, 24))) {
            m->fragments = true;
            if (m->default_count < 8) { m->defaults[m->default_count][0] = so_b32(p + 4); m->defaults[m->default_count++][1] = so_b32(p + 12); }
        } else if (so_is(name, "tfhd") && (p = so_get(in, body, 8))) {
            u32 flags = so_b24(p + 1), skip = 8 + (flags & 1 ? 8 : 0) + (flags & 2 ? 4 : 0);
            m->fragment = so_b32(p + 4);
            m->fragment_delta = flags & 8 && (p = so_get(in, body + skip, 4)) ? so_b32(p) : default_delta(m, m->fragment);
        } else if (so_is(name, "tfdt") && (p = so_get(in, body, 8))) {
            u64 start = p[0] == 1 ? ((p = so_get(in, body + 4, 8)) ? so_b64(p) : 0) : so_b32(p + 4);
            if (m->fragment == m->best.id) m->fragments_end = start;
        } else if (so_is(name, "trun")) run_of_samples(m, body, next);
        else if (so_is(name, "sidx") && (p = so_get(in, body, 32))) {
            u64 i = body + (p[0] == 1 ? 32 : 24);
            u32 count = so_b16(p + (p[0] == 1 ? 30 : 22)), clock = so_b32(p + 8);
            for (; count && i + 12 <= next && (p = so_get(in, i, 12)); count--, i += 12) m->index += so_b32(p + 4) & 0x7fffffff;
            m->index_clock = clock;
        } else if (so_is(name, "mdat")) m->music += size;
        if (!depth && so_is(name, "moov") && (!m->fragments || m->parts_told)) {
            if (!m->music) m->music = end - next; // the music follows and is assumed to fill the rest
            return;
        }
        if (!depth && m->fragments && m->index && so_is(name, "moof")) return;
    }
}

bool so_mp4(so_in *in, u64 at) {
    mp4 m = { .in = in };
    boxes(&m, at, in->file->size, 0, false);
    const track *t = &m.best;
    if (!t->sound || !t->clock) return false;
    in->out->format = t->format;
    in->sound = m.music;
    u64 all = t->length, music = 0, skip = (u64)t->skip;
    bool exact = true;
    if (!all || m.fragments) {
        u64 parts = m.index && m.index_clock ? (m.index_clock == t->clock ? m.index
            : m.index / m.index_clock * t->clock + m.index % m.index_clock * t->clock / m.index_clock)
            : SO_MAX(m.fragments_end, m.fragments_sum);
        if (parts > all && m.index) skip = 0; // the index counts only what is heard
        if (parts) all = SO_MAX(all, parts);
        else if (m.parts_told && m.clock) all = m.parts_told / m.clock * t->clock + m.parts_told % m.clock * t->clock / m.clock;
    }
    if (t->format.codec == SOTTO_CODEC_AAC || t->format.codec == SOTTO_CODEC_MP3) music = so_smpb(in, all, 0);
    if (!music) {
        music = all > skip ? all - skip : all;
        // The edit list gives the length in the movie clock, which is usually coarser. So the length is exact only if
        // nothing is cut at the end, or if both clocks are equal.
        if (t->cut && m.clock) {
            u64 cut = t->cut / m.clock * t->clock + t->cut % m.clock * t->clock / m.clock;
            if (cut + t->clock / m.clock + 1 < music) {
                if (m.fragments) exact = false; // the list covers only the first fragment
                else { music = cut; exact = m.clock == t->clock; }
            }
        }
    }
    so_length(in, music, t->clock, exact);
    in->held = all;
    in->told = t->average;
    return true;
}
