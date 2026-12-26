// An open file as the application sees it (ae_source): reading, seeking, DSD and loudness, on top of one decoder. Gaps
// that the decoder reports, and blocks that turn out to be broken, are hidden here with audio_conceal.c. Nothing here
// creates a thread.
#include "audio_conceal.h"
#include <math.h>
#include <stdlib.h>

const float ae_silence[2] = {0, 0};

enum { LOOK = 4 }; // how many blocks look_ahead decodes in advance
typedef struct {
    ae_block b;
    ae_result r;
    bool doubt, hurt; // doubt: what follows the block is broken. hurt: the block itself is broken, or something right before it
    uint8_t *copy;
    size_t size;
} ae_ahead;

struct ae_source {
    ae_decoder d;
    ae_block block;   // the decoded block being read; frames before `used` were read already
    size_t used;
    uint64_t pos;     // the next frame that ae_source_read gives
    uint64_t skip;    // frames to drop after a seek that landed early
    ae_dsd dsd;
    bool apart;       // DSD was read, so the decoder is no longer at pos
    ae_result ended;  // AE_OK while there may be more; otherwise why decoding stopped
    bool told;        // the read error in `ended` has been returned
    bool gap;         // a gap is being filled: the frames of `hidden` come before block
    // Blocks decoded in advance to judge the one before them, which is kept in `held`. ahead is a ring: `count` blocks
    // from `first` on.
    ae_ahead ahead[LOOK], held;
    uint32_t first, count;
    ae_conceal hidden;
    double made[AE_MAX_CHANNELS][AE_FADE]; // samples that fill the gap, on their way to the caller
};

// Why reading failed: the application interrupted it, or the storage did.
static ae_result failure(const ae_source *s) { return atomic_load(&s->d.rd.stopped) ? AE_ERR_STOPPED : AE_ERR_IO; }
void ae_source_interrupt(ae_source *s, int on) {
    atomic_store(&s->d.rd.stopped, on != 0);
    if (s->d.rd.io.interrupt) s->d.rd.io.interrupt(s->d.rd.io.user, on != 0);
}

static ae_result decode(ae_source *s, ae_block *b) {
    ae_result r = s->ended != AE_OK ? s->ended : s->d.ops->decode(&s->d, b);
    if (r == AE_OK && !b->frames) r = AE_ERR_CORRUPT;
    return s->d.rd.failed ? AE_ERR_IO : r;
}

static bool copy_block(ae_ahead *to, const ae_block *b, uint32_t ch) {
    to->b = *b;
    if (!b->stride) return true;
    size_t size = ae_kind_size(b->kind), one = b->frames * size;
    if (one * ch > to->size) {
        uint8_t *p = realloc(to->copy, one * ch);
        if (!p) return false;
        to->copy = p;
        to->size = one * ch;
    }
    for (uint32_t c = 0; c < ch; c++) {
        for (size_t i = 0; i < b->frames; i++) memcpy(to->copy + c * one + i * size, (const uint8_t *)b->ch[c] + i * b->stride * size, size);
        to->b.ch[c] = to->copy + c * one;
    }
    to->b.stride = 1;
    return true;
}

// Judges a block that is suddenly loud. It is kept aside while the next ones are decoded. If one of them is broken,
// this one is taken for broken too, because damage often covers several packets, and is silenced. In an undamaged file
// nothing changes.
static ae_result look_ahead(ae_source *s, ae_block *b) {
    uint32_t ch = s->d.info.channels;
    bool broken = false, lossless = s->d.info.lossless;
    if (!copy_block(&s->held, b, ch)) return AE_ERR_MEMORY;
    *b = s->held.b;
    for (uint32_t i = 0; i < (lossless ? 1 : LOOK) && !broken; i++) { // lossless packets do not depend on each other
        ae_ahead *a = &s->ahead[(s->first + i) % LOOK];
        if (i == s->count) {
            ae_block next;
            uint64_t before = s->d.damaged;
            a->r = decode(s, &next);
            s->count++;
            if (a->r == AE_OK && !copy_block(a, &next, ch)) a->r = AE_ERR_MEMORY;
            a->hurt = a->r == AE_OK && (!next.stride || s->d.damaged != before || (!lossless && ae_conceal_peak(&next, ch) > 2));
        }
        if (a->r != AE_OK) break;
        broken = a->hurt || (lossless && ae_conceal_stops(b, &a->b, ch));
    }
    if (broken) {
        s->hidden.level = s->hidden.was;
        s->hidden.wary = 2ull * s->d.info.rate;
        s->d.damaged += b->frames;
        ae_block_silence(b, ch, b->frames);
    }
    return AE_OK;
}

// Gets the next block of the decoder, or opens or extends a gap where samples are lost. The last AE_FADE frames of a
// gap are held back until the block after it is decoded, because the start of that block decides how the gap must end.
static ae_result advance(ae_source *s) {
    ae_conceal *h = &s->hidden;
    uint32_t ch = s->d.info.channels;
    s->used = s->block.frames = 0;
    while (!s->gap || (h->open && h->length - h->at <= AE_FADE)) {
        ae_block *b = &s->block;
        ae_result r;
        if (s->count) {
            ae_ahead *a = &s->ahead[s->first];
            *b = a->b;
            r = a->r;
            s->first = (s->first + 1) % LOOK;
            s->count--;
        } else r = decode(s, b);
        if (r != AE_OK) {
            b->frames = 0;
            s->ended = r;
            if (!s->gap) return r;
            ae_conceal_end(h, NULL, ch);
            break;
        }
        if (s->d.unchecked) {
            int loud = ae_conceal_loud(h, b, ch, s->d.info.rate);
            if (loud > 1) {
                s->d.damaged += b->frames;
                ae_block_silence(b, ch, b->frames);
            } else if (loud && (r = look_ahead(s, b)) != AE_OK) return s->ended = r;
        }
        if (b->stride) {
            if (s->gap) ae_conceal_end(h, b, ch);
            ae_conceal_keep(h, b, ch);
            break;
        }
        if (!s->gap) { ae_conceal_begin(h, ch, s->d.info.rate); s->gap = true; }
        h->length += b->frames;
        b->frames = 0;
    }
    return AE_OK;
}

const char *ae_result_text(ae_result r) {
    switch (r) {
        case AE_OK: return "ok";
        case AE_END: return "end";
        case AE_ERR_ARGUMENT: return "invalid argument";
        case AE_ERR_MEMORY: return "out of memory";
        case AE_ERR_IO: return "cannot read the file";
        case AE_ERR_FORMAT: return "unknown format";
        case AE_ERR_CORRUPT: return "damaged file";
        case AE_ERR_LIMIT: return "beyond the supported limits";
        case AE_ERR_UNSUPPORTED: return "unsupported variant";
        case AE_ERR_DEVICE: return "output device error";
        case AE_ERR_BUSY: return "too many pending requests";
        case AE_ERR_STOPPED: return "stopped";
    }
    return "unknown";
}

size_t ae_format_size(ae_format f) {
    switch (f) {
        case AE_S16: return 2;
        case AE_S24: return 3;
        case AE_S32: case AE_F32: return 4;
        case AE_F64: return 8;
        default: return 0;
    }
}

// There is one decoder. The interface allows more: they are tried in this order, until one accepts the file.
static const ae_decoder_ops *const decoders[] = {&ae_dec_ffmpeg};

// The length of the ID3v2 tag at h, 0 if there is none.
static uint64_t id3_size(const uint8_t *h, size_t n) {
    if (n < 10 || memcmp(h, "ID3", 3) != 0 || h[3] == 0xFF || h[4] == 0xFF || ((h[6] | h[7] | h[8] | h[9]) & 0x80)) return 0;
    return 10 + rd_safe32(h + 6) + (h[5] & 0x10 ? 10 : 0);
}

static ae_result open_reader(ae_reader *rd, ae_source **out) {
    ae_source *s = calloc(1, sizeof *s);
    if (!s) { ae_reader_free(rd); return AE_ERR_MEMORY; }
    s->d.rd = *rd;
    ae_reader *r = &s->d.rd;
    // Some taggers put ID3 tags in front of any format, so they are skipped here for every decoder.
    size_t n;
    const uint8_t *h = ae_reader_peek(r, 64, &n);
    for (int i = 0; i < 8; i++) {
        uint64_t tag = id3_size(h, n);
        if (!tag || !ae_reader_skip(r, tag)) break;
        h = ae_reader_peek(r, 64, &n);
    }
    uint64_t start = r->pos;
    ae_result res = r->failed ? AE_ERR_IO : AE_ERR_FORMAT;
    bool variant = false; // a decoder knew the format but not this variant of it; another one might
    for (size_t i = 0; i < sizeof decoders / sizeof *decoders && res == AE_ERR_FORMAT; i++) {
        ae_reader_seek(r, start);
        h = ae_reader_peek(r, 64, &n);
        if (!decoders[i]->probe(h, n)) continue;
        s->d.ops = decoders[i];
        s->d.state = NULL;
        memset(&s->d.info, 0, sizeof s->d.info);
        res = s->d.ops->open(&s->d);
        const ae_info *f = &s->d.info;
        if (res == AE_OK && (f->channels < 1 || f->channels > AE_MAX_CHANNELS || f->rate < AE_MIN_RATE || f->rate > AE_MAX_RATE)) res = AE_ERR_LIMIT;
        if (res != AE_OK) s->d.ops->close(&s->d);
        if (res == AE_ERR_UNSUPPORTED && !r->failed) { variant = true; res = AE_ERR_FORMAT; }
    }
    if (res == AE_ERR_FORMAT && variant) res = AE_ERR_UNSUPPORTED;
    if (res != AE_OK) {
        if (r->failed) res = AE_ERR_IO;
        ae_reader_free(r);
        free(s);
        return res;
    }
    if (s->d.info.codec == AE_CODEC_DSD && !ae_dsd_find(r, start, &s->d.info, &s->dsd)) s->dsd.frames = 0;
    *out = s;
    return AE_OK;
}

ae_result ae_source_open_io(const ae_io *io, ae_source **out) {
    if (out) *out = NULL;
    if (!io || !io->read || !out) { if (io && io->close) io->close(io->user); return AE_ERR_ARGUMENT; }
    ae_reader rd;
    ae_result r = ae_reader_init(&rd, io);
    if (r != AE_OK) { ae_reader_free(&rd); return r; }
    return open_reader(&rd, out);
}

void ae_source_close(ae_source *s) {
    if (!s) return;
    s->d.ops->close(&s->d);
    for (int i = 0; i < LOOK; i++) free(s->ahead[i].copy);
    free(s->held.copy);
    ae_reader_free(&s->d.rd);
    free(s);
}

void ae_source_info(const ae_source *s, ae_info *out) { *out = s->d.info; }
uint64_t ae_source_position(const ae_source *s) { return s->pos; }
uint64_t ae_source_damaged_frames(const ae_source *s) { return s->d.damaged; }

ae_result ae_source_read(ae_source *s, void *out, size_t frames, ae_format format, size_t *got) {
    if (got) *got = 0;
    size_t size = ae_format_size(format);
    if (!s || !out || !got || !size || !frames) return AE_ERR_ARGUMENT;
    uint32_t ch = s->d.info.channels;
    if (frames > SIZE_MAX / (size * ch)) return AE_ERR_ARGUMENT;
    if (atomic_load(&s->d.rd.stopped)) return AE_ERR_STOPPED;
    if (s->apart) {
        ae_result r = ae_source_seek(s, s->pos);
        if (r != AE_OK) return r;
    }
    // If reading failed, the error is returned once. The next call tries again from the same sample.
    if (s->ended == AE_ERR_IO) {
        if (!s->told) { s->told = true; return AE_ERR_IO; }
        if (s->d.rd.io.size != AE_UNKNOWN) {
            ae_result r = ae_source_seek(s, s->pos);
            if (r != AE_OK) return s->ended = r;
        }
        s->ended = AE_OK;
    }
    s->told = false;
    size_t done = 0;
    while (done < frames) {
        if (s->gap || s->used == s->block.frames) {
            if (!s->gap || (s->hidden.open && s->hidden.length - s->hidden.at <= AE_FADE)) {
                bool over = s->ended != AE_OK; // the end was known before, or a seek went past it: this says nothing about the length
                ae_result r = advance(s);
                if (r != AE_OK) {
                    if (r == AE_END && !over && !s->d.info.frames_exact) { // now the length is known; the end may lie before a seek target
                        s->pos -= s->skip < s->pos ? s->skip : s->pos;
                        s->skip = 0;
                        s->d.info.frames = s->pos + done;
                        s->d.info.frames_exact = 1;
                    }
                    break;
                }
            }
            if (s->gap) {
                ae_conceal *h = &s->hidden;
                uint64_t left = h->length - h->at - (h->open ? AE_FADE : 0);
                if (!left) { s->gap = false; h->past = s->block.frames ? h->past : 0; continue; }
                size_t n = left < AE_FADE ? (size_t)left : AE_FADE;
                if (s->skip && s->skip < n) n = (size_t)s->skip;
                if (!s->skip && n > frames - done) n = frames - done;
                double *made[AE_MAX_CHANNELS];
                ae_block b = {.kind = AE_KIND_F64, .frames = n, .stride = 1};
                for (uint32_t c = 0; c < ch; c++) b.ch[c] = made[c] = s->made[c];
                ae_conceal_read(h, ch, n, made);
                if (s->skip) { s->skip -= n; continue; }
                ae_convert(&b, 0, n, ch, format, (uint8_t *)out + done * ch * size);
                done += n;
                continue;
            }
        }
        size_t n = s->block.frames - s->used;
        if (s->skip) {
            size_t k = s->skip < n ? (size_t)s->skip : n;
            s->skip -= k;
            s->used += k;
            continue;
        }
        if (n > frames - done) n = frames - done;
        ae_convert(&s->block, s->used, n, ch, format, (uint8_t *)out + done * ch * size);
        s->used += n;
        done += n;
    }
    s->pos += done;
    // Some files are longer than their header says. All of the music is given.
    if (done && s->pos > s->d.info.frames) { s->d.info.frames = s->pos; s->d.info.frames_exact = 0; }
    *got = done;
    if (done || s->ended != AE_ERR_IO) return done ? AE_OK : s->ended;
    s->told = true;
    return failure(s);
}

int ae_source_has_dsd(const ae_source *s) { return s && s->dsd.frames; }
ae_result ae_source_read_dsd(ae_source *s, uint8_t *out, size_t frames, size_t *got) {
    if (got) *got = 0;
    if (!s || !out || !got || !frames) return AE_ERR_ARGUMENT;
    if (!s->dsd.frames) return AE_ERR_UNSUPPORTED;
    if (atomic_load(&s->d.rd.stopped)) return AE_ERR_STOPPED;
    if (s->pos >= s->dsd.frames) return AE_END;
    if (frames > s->dsd.frames - s->pos) frames = (size_t)(s->dsd.frames - s->pos);
    s->apart = true;
    enum { PIECE = 1024 };
    uint8_t x[(PIECE + 2 * AE_DSD_STILL) * AE_MAX_CHANNELS];
    uint32_t ch = s->d.info.channels;
    bool ok = true;
    while (*got < frames && ok) { // with the bytes around each piece, so that a hole is found whatever the size of the reads
        size_t n = frames - *got < PIECE ? frames - *got : PIECE, before = s->pos < AE_DSD_STILL ? (size_t)s->pos : AE_DSD_STILL;
        uint64_t left = s->dsd.frames - s->pos - n;
        size_t all = before + n + (left < AE_DSD_STILL ? (size_t)left : AE_DSD_STILL);
        ok = ae_dsd_read(&s->d.rd, &s->dsd, ch, s->pos - before, x, all);
        if (!ok) break;
        s->d.damaged += ae_dsd_mend(x, all, ch, before, before + n);
        memcpy(out + *got * ch, x + before * ch, n * ch);
        s->pos += n;
        *got += n;
    }
    s->d.rd.failed = false; // the next call tries again
    return *got ? AE_OK : failure(s);
}

ae_result ae_source_seek(ae_source *s, uint64_t frame) {
    if (!s) return AE_ERR_ARGUMENT;
    if (atomic_load(&s->d.rd.stopped)) return AE_ERR_STOPPED;
    if (s->d.info.frames != AE_UNKNOWN && s->d.info.frames_exact && frame > s->d.info.frames) frame = s->d.info.frames;
    uint64_t at = frame;
    s->used = s->block.frames = 0;
    s->skip = 0;
    s->ended = AE_OK;
    s->gap = s->apart = false;
    s->count = 0;
    s->hidden.past = 0;
    s->hidden.wary = s->hidden.muted = 0; // damage at the old place says nothing about the new one
    s->hidden.before[0] = s->hidden.before[1] = 0;
    ae_result r = s->d.ops->seek(&s->d, &at);
    if (r == AE_END) { s->ended = AE_END; s->pos = frame; return AE_OK; }
    if (r != AE_OK) { s->ended = r; return r == AE_ERR_IO ? failure(s) : r; }
    if (at > frame) return AE_ERR_CORRUPT;
    s->skip = frame - at;
    s->pos = frame;
    return AE_OK;
}

ae_result ae_source_loudness(ae_source *s, double *lufs, double *peak, void (*rest)(void *user), void *user) {
    if (!s || !lufs || !peak) return AE_ERR_ARGUMENT;
    enum { N = 2048 };
    uint32_t ch = s->d.info.channels;
    double *buf = malloc(sizeof(double) * N * ch);
    ae_loudness *l = ae_loudness_new(s->d.info.rate, ch);
    ae_result r = buf && l ? ae_source_seek(s, 0) : AE_ERR_MEMORY;
    size_t got, since = 0;
    while (r == AE_OK && (r = ae_source_read(s, buf, N, AE_F64, &got)) == AE_OK) {
        if (!ae_loudness_add(l, buf, got)) r = AE_ERR_MEMORY;
        if (rest && (since += got) >= s->d.info.rate) { rest(user); since = 0; }
    }
    if (r == AE_END) {
        *lufs = ae_loudness_result(l, peak);
        r = ae_source_seek(s, 0);
    }
    ae_loudness_free(l);
    free(buf);
    return r;
}
