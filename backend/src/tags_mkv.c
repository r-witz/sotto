// Matroska and WebM, which are elements nested in elements, each with an id and a size. The music itself is not read.
#include "tags_in.h"

enum {
    SEGMENT = 0x18538067, SEEK_HEAD = 0x114d9b74, SEEK = 0x4dbb, SEEK_ID = 0x53ab, SEEK_AT = 0x53ac,
    INFO = 0x1549a966, TIME_SCALE = 0x2ad7b1, DURATION = 0x4489, TITLE = 0x7ba9,
    TRACKS = 0x1654ae6b, TRACK = 0xae, TRACK_TYPE = 0x83, CODEC = 0x86, SETUP = 0x63a2, DELAY = 0x56aa,
    SOUND = 0xe1, RATE = 0xb5, OUT_RATE = 0x78b5, CHANNELS = 0x9f, DEPTH = 0x6264, CLUSTER = 0x1f43b675,
    TAGS = 0x1254c367, TAG = 0x7373, TARGETS = 0x63c0, LEVEL = 0x68ca, OF_CHAPTER = 0x63c4, SIMPLE = 0x67c8, TAG_NAME = 0x45a3, TAG_TEXT = 0x4487,
    FILES = 0x1941a469, FILE_ = 0x61a7, FILE_NAME = 0x466e, FILE_KIND = 0x4660, FILE_DATA = 0x465c
};

typedef struct mkv {
    so_in *in;
    u64 segment, first;              // the start of the segment's content, and the first cluster (the music)
    u64 later[8]; u32 later_id[8], laters; // positions and ids of elements listed in the seek head
    u64 scale; double length;
    u64 delay, samples;
    // Of the element being read:
    sotto_format format; u32 type; char codec[24]; bool taken;
    u32 level; bool chapter;
    char name[64]; u32 name_size;
    u32 file_kind; bool image; so_flow data;
} mkv;

static double number(const u8 *p, u64 size) {
    if (size == 4) { u32 v = so_b32(p); float f; memcpy(&f, &v, 4); return f; }
    if (size == 8) { u64 v = so_b64(p); double f; memcpy(&f, &v, 8); return f; }
    return 0;
}

static void track_ends(mkv *m) {
    static const struct { char name[16]; u8 codec, lossless; } kinds[] = {
        { "A_PCM/", SOTTO_CODEC_PCM, 1 }, { "A_FLAC", SOTTO_CODEC_FLAC, 1 }, { "A_ALAC", SOTTO_CODEC_ALAC, 1 }, { "A_WAVPACK4", SOTTO_CODEC_WAVPACK, 1 },
        { "A_TTA1", SOTTO_CODEC_OTHER, 1 }, { "A_TRUEHD", SOTTO_CODEC_OTHER, 1 }, { "A_MPEG/L3", SOTTO_CODEC_MP3, 0 }, { "A_AAC", SOTTO_CODEC_AAC, 0 },
        { "A_VORBIS", SOTTO_CODEC_VORBIS, 0 }, { "A_OPUS", SOTTO_CODEC_OPUS, 0 }
    };
    if (m->type == 1) m->in->out->video = true;
    if (m->type != 2 || m->taken) return;
    m->taken = true;
    if (m->format.codec) { m->in->out->format = m->format; return; } // set by track_setup
    m->format.codec = SOTTO_CODEC_OTHER;
    for (u32 i = 0; i < SO_LEN(kinds); i++) if (!memcmp(m->codec, kinds[i].name, strlen(kinds[i].name))) {
        m->format.codec = kinds[i].codec;
        m->format.lossless = kinds[i].lossless;
    }
    if (!m->format.rate) m->format.rate = 8000; // the default of the format
    so_format(m->in, m->format.codec, m->format.rate, m->format.bits, m->format.channels ? m->format.channels : 1, m->format.lossless);
}

static void track_setup(mkv *m, const u8 *p, size_t n) { // comes after the codec id, but before or after the rate
    sotto_format *f = &m->format, was = *f;
    if (!memcmp(m->codec, "A_FLAC", 6) && n >= 42) { m->samples = so_flac_info(m->in, p + 8); *f = m->in->out->format; }
    else if (!memcmp(m->codec, "A_OPUS", 6) && n >= 19) { so_opus_head(m->in, p, n); *f = m->in->out->format; }
    else if (!memcmp(m->codec, "A_MS/ACM", 8) && n >= 16) { so_wave_format(m->in, p, n); *f = m->in->out->format; }
    else if (!memcmp(m->codec, "A_ALAC", 6) && n >= 24) { f->bits = p[5]; if (p[9]) f->channels = p[9]; if (so_b32(p + 20)) f->rate = so_b32(p + 20); }
    else if (!memcmp(m->codec, "A_AAC", 5)) { so_aac_setup(f, p, n); if (was.rate > f->rate) f->rate = was.rate; }
}

// Level 50 describes the album, level 30 the track. The specification says that a missing level means the album, but in
// practice such tags describe the track.
static void tag_ends(mkv *m, so_flow text) {
    if (m->chapter || !m->name_size) return;
    u32 rank = 0, what = so_what(m->name, m->name_size, &rank);
    bool album = m->level >= 50;
    if (m->name_size == 11 && !memcmp(m->name, "PART_NUMBER", 11)) what = album ? SO_DISC : SO_TRACK;
    else if (m->name_size == 11 && !memcmp(m->name, "TOTAL_PARTS", 11)) what = m->level > 50 ? SO_DISCS : SO_TRACKS;
    else if (m->name_size == 15 && !memcmp(m->name, "REPLAYGAIN_GAIN", 15)) what = album ? SO_ALBUM_GAIN : SO_TRACK_GAIN;
    else if (m->name_size == 15 && !memcmp(m->name, "REPLAYGAIN_PEAK", 15)) what = album ? SO_ALBUM_PEAK : SO_TRACK_PEAK;
    else if (album && what == SO_TITLE) what = SO_ALBUM;
    else if (album && what == SO_SORT_TITLE) what = SO_SORT_ALBUM;
    else if (album && (what == SO_ARTIST || what == SO_SORT_ARTIST)) {
        so_flow again = text;
        so_put_flow(m->in, what == SO_ARTIST ? SO_ALBUM_ARTIST : SO_SORT_ALBUM_ARTIST, 1, SO_UTF8, &again, again.left);
        rank = 3;
    }
    so_put_flow(m->in, what, rank, SO_UTF8, &text, text.left);
}

static bool element(so_in *in, u64 at, u64 end, u32 *id, u64 *body, u64 *next) {
    const u8 *p;
    size_t n = at < end ? so_some(in, at, (size_t)SO_MIN(end - at, (u64)12), &p) : 0, i = 0;
    if (n < 2 || !p[0]) return false;
    u32 more = (u32)__builtin_clz((u32)p[0]) - 24;
    if (more > 3 || n < more + 2) return false;
    for (*id = 0; i <= more; i++) *id = *id << 8 | p[i];
    if (!p[i]) return false;
    more = (u32)__builtin_clz((u32)p[i]) - 24;
    if (n < i + more + 1) return false;
    u64 size = p[i++] & (0x7fu >> more), all = 0x7fu >> more;
    for (u32 k = 0; k < more; k++) { size = size << 8 | p[i++]; all = all << 8 | 0xff; }
    *body = at + i;
    *next = size == all || size > end - *body ? end : *body + size; // all ones: size unknown, up to the end
    return true;
}

static void elements(mkv *m, u64 at, u64 end, u32 in_id) {
    so_in *in = m->in;
    u32 id;
    for (u64 body, next; element(in, at, end, &id, &body, &next); at = next) {
        u64 size = next - body, whole = 0;
        const u8 *p;
        so_flow f = { .in = in, .at = body, .left = size };
        switch (id) {
            case SEGMENT: m->segment = body; elements(m, body, next, id); return;
            case CLUSTER: m->first = at; return; // elements after the music are found through the seek head
            case TRACK: m->type = 0; m->format = (sotto_format){ 0 }; memset(m->codec, 0, sizeof m->codec); elements(m, body, next, id); track_ends(m);
                continue;
            case TAG: m->level = 0; m->chapter = false; elements(m, body, next, id); continue;
            case SIMPLE: if (in_id == SIMPLE) continue; m->name_size = 0; elements(m, body, next, id); continue;
            case FILE_: m->file_kind = 0; m->image = false; m->data.left = 0; elements(m, body, next, id);
                if (m->image && m->data.left) so_put_picture(in, m->file_kind, &m->data, m->data.left, 0);
                continue;
            case SEEK_HEAD: case SEEK: case INFO: case TRACKS: case SOUND: case TAGS: case TARGETS: case FILES: elements(m, body, next, id); continue;
            case SETUP: { size_t n = so_some(in, body, (size_t)SO_MIN(size, (u64)64), &p); track_setup(m, p, n); continue; }
            case TITLE: so_put_flow(in, SO_TITLE, 1, SO_UTF8, &f, size); continue;
            case TAG_TEXT: tag_ends(m, f); continue;
            case FILE_DATA: m->data = f; continue;
            default:;
        }
        size_t n = so_some(in, body, (size_t)SO_MIN(size, (u64)64), &p);
        for (size_t i = 0; i < n && i < 8; i++) whole = whole << 8 | p[i];
        switch (id) {
            case SEEK_ID: if (m->laters < SO_LEN(m->later)) m->later_id[m->laters] = (u32)whole; break;
            case SEEK_AT: if (m->laters < SO_LEN(m->later) && whole < in->file->size) m->later[m->laters++] = m->segment + whole; break;
            case TIME_SCALE: m->scale = whole; break;
            case DURATION: m->length = number(p, n == size ? size : 0); break;
            case TRACK_TYPE: m->type = (u32)whole; break;
            case CODEC: memcpy(m->codec, p, SO_MIN(n, sizeof m->codec - 1)); break;
            case DELAY: if (!m->taken && !m->delay) m->delay = whole; break;
            case RATE: case OUT_RATE: {
                double r = number(p, n == size ? size : 0);
                if (r >= 1 && r < 1e8) m->format.rate = SO_MAX(m->format.rate, (u32)r);
                break;
            }
            case CHANNELS: m->format.channels = (u32)whole; break;
            case DEPTH: m->format.bits = (u32)whole; break;
            case LEVEL: m->level = (u32)whole; break;
            case OF_CHAPTER: m->chapter = whole != 0; break;
            case TAG_NAME: memcpy(m->name, p, n); m->name_size = (u32)n; break;
            case FILE_NAME: if (n >= 6 && !memcmp(p, "cover.", 6)) m->file_kind = 3; break;
            case FILE_KIND: m->image = n > 6 && !memcmp(p, "image/", 6); break;
            default:;
        }
    }
}

bool so_matroska(so_in *in, u64 at) {
    mkv m = { .in = in, .scale = 1000000 };
    u64 end = in->file->size;
    elements(&m, at, end, 0);
    for (u32 i = 0; m.first && i < m.laters; i++) {
        u32 id, wanted = m.later_id[i];
        u64 body, next;
        if (m.later[i] > m.first && (wanted == TAGS || wanted == FILES || wanted == INFO || wanted == TRACKS)
            && element(in, m.later[i], end, &id, &body, &next) && id == wanted) elements(&m, m.later[i], next, 0);
    }
    if (!m.taken) return false;
    double us = m.length * (double)m.scale / 1000 - (double)m.delay / 1000;
    if (m.samples) so_length(in, m.samples, 0, true);
    // For a lossy codec this includes the padding at the end, up to one packet.
    else if (us >= 1 && us < 1e15) {
        so_length(in, (u64)(us + 0.5), 1000000, in->out->format.lossless);
        in->held = in->samples + m.delay / 1000;
    }
    in->sound = end - SO_MIN(m.first + (in->out->picture_at > m.first ? in->out->picture_size : 0), end);
    // Subtracts 7 bytes of overhead per packet. `packet` is its length in samples, which is fixed except for Vorbis (up
    // to 1024).
    u32 codec = in->out->format.codec, packet = codec == SOTTO_CODEC_OPUS ? 960 : codec == SOTTO_CODEC_AAC || codec == SOTTO_CODEC_VORBIS ? 1024
        : codec == SOTTO_CODEC_MP3 ? 1152 : 0;
    if (packet && us >= 1 && us < 1e15) in->sound -= SO_MIN((u64)(us / 1e6 * in->out->format.rate / packet) * 7, in->sound / 8);
    return true;
}
