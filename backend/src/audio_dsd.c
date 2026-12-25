// Reads the unconverted DSD of DSF and DFF files. FFmpeg opens the same files, but gives them only as PCM. Compressed
// DSD (DST) is not read here.
#include "audio_in.h"

static uint8_t turned(uint8_t b) { // reverses the order of the bits
    b = (uint8_t)(b >> 4 | b << 4);
    b = (uint8_t)((b >> 2 & 0x33) | (b & 0x33) << 2);
    return (uint8_t)((b >> 1 & 0x55) | (b & 0x55) << 1);
}

// Shows n bytes at a file offset; NULL if they are not all there.
static const uint8_t *look(ae_reader *r, uint64_t at, size_t n) {
    size_t got;
    ae_reader_seek(r, at);
    const uint8_t *x = ae_reader_peek(r, n, &got);
    return got >= n ? x : NULL;
}

static bool dsf(ae_reader *r, uint64_t at, uint32_t channels, uint32_t rate, ae_dsd *o) {
    const uint8_t *x = look(r, at, 92);
    if (!x || memcmp(x, "DSD ", 4) || rd_le64(x + 4) != 28 || memcmp(x + 28, "fmt ", 4) || rd_le64(x + 32) != 52 || memcmp(x + 80, "data", 4)) return false;
    uint32_t bits = rd_le32(x + 60);
    if (rd_le32(x + 40) != 1 || rd_le32(x + 44) != 0 || rd_le32(x + 52) != channels || rd_le32(x + 56) != rate || (bits != 1 && bits != 8)
        || rd_le32(x + 72) != 4096) return false;
    *o = (ae_dsd){.data = at + 92, .frames = rd_le64(x + 64) / 8, .block = 4096, .turned = bits == 1};
    if (!o->frames || o->frames > 1ull << 50) return false;
    uint64_t before = (o->frames - 1) / 4096 * 4096; // the last group of blocks is complete, except for padding at its end
    o->size = before * channels + (channels - 1) * 4096ull + (o->frames - before);
    return rd_le64(x + 84) >= 12 && rd_le64(x + 84) - 12 >= o->size;
}

static bool dff(ae_reader *r, uint64_t at, uint32_t channels, uint32_t rate, ae_dsd *o) {
    const uint8_t *x = look(r, at, 16);
    if (!x || memcmp(x, "FRM8", 4) || memcmp(x + 12, "DSD ", 4)) return false;
    at += 16;
    bool plain = false, fast = false, wide = false;
    for (int i = 0; i < 64 && (x = look(r, at, 12)); i++) {
        uint64_t size = rd_be64(x + 4);
        if (size > 1ull << 50) return false;
        if (!memcmp(x, "DSD ", 4)) {
            *o = (ae_dsd){.data = at + 12, .frames = size / channels, .size = size / channels * channels, .block = 1};
            return plain && fast && wide && o->frames;
        }
        if (!(x = look(r, at, 16))) return false;
        // PROP contains chunks of the same layout: step over its header only, and read them like the others.
        if (!memcmp(x, "PROP", 4)) { if (memcmp(x + 12, "SND ", 4)) return false; at += 16; continue; }
        if (!memcmp(x, "FS  ", 4)) fast = rd_be32(x + 12) == rate;
        else if (!memcmp(x, "CHNL", 4)) wide = rd_be16(x + 12) == channels;
        else if (!memcmp(x, "CMPR", 4)) plain = !memcmp(x + 12, "DSD ", 4);
        at += 12 + size + (size & 1);
    }
    return false;
}

// Replaces holes with DSD silence. A file that was not written to its end contains runs of zeros, and in DSD those are
// not silence but the highest voltage there is. More than AE_DSD_STILL equal bytes of 0x00 or 0xFF in a row are never
// music. Returns how many of the frames from `from` up to `to` were replaced, counted in the worst channel.
size_t ae_dsd_mend(uint8_t *x, size_t frames, uint32_t channels, size_t from, size_t to) {
    size_t all = 0;
    for (uint32_t c = 0; c < channels; c++) {
        size_t mine = 0;
        for (size_t i = 0, n; i < frames; i += n) {
            uint8_t b = x[i * channels + c];
            n = 1;
            if (b != 0 && b != 0xFF) continue;
            while (i + n < frames && x[(i + n) * channels + c] == b) n++;
            if (n <= AE_DSD_STILL) continue;
            for (size_t k = i; k < i + n; k++) { x[k * channels + c] = AE_DSD_SILENCE; mine += k >= from && k < to; }
        }
        if (mine > all) all = mine;
    }
    return all;
}

// Finds the DSD of a file that FFmpeg has opened; the file starts at offset `at`. True only if FFmpeg and this file
// agree on its rate, channels and length, and all of its data is there.
bool ae_dsd_find(ae_reader *r, uint64_t at, const ae_info *i, ae_dsd *o) {
    uint64_t back = r->pos, end = r->io.size;
    uint32_t rate = i->rate * 8;
    bool ok = end != AE_UNKNOWN && (dsf(r, at, i->channels, rate, o) || dff(r, at, i->channels, rate, o));
    ok = ok && i->frames_exact && o->frames == i->frames && o->data <= end && o->size <= end - o->data;
    r->failed = false;
    ae_reader_seek(r, back);
    return ok;
}

// Reads frames from frame `at` on; all of them must lie inside the file. False: they could not be read.
bool ae_dsd_read(ae_reader *r, const ae_dsd *d, uint32_t channels, uint64_t at, uint8_t *out, size_t frames) {
    uint64_t back = r->pos;
    bool ok = true;
    if (d->block == 1) {
        ae_reader_seek(r, d->data + at * channels);
        ok = ae_reader_read(r, out, frames * channels) == frames * channels;
    } else for (size_t done = 0, n; done < frames && ok; done += n) {
        uint64_t group = (at + done) / d->block, in = (at + done) % d->block;
        n = d->block - in < frames - done ? (size_t)(d->block - in) : frames - done;
        for (uint32_t c = 0; c < channels && ok; c++) {
            const uint8_t *x = look(r, d->data + (group * channels + c) * d->block + in, n);
            uint8_t *to = out + done * channels + c;
            ok = x != NULL;
            if (ok && d->turned) for (size_t i = 0; i < n; i++) to[i * channels] = turned(x[i]);
            else if (ok) for (size_t i = 0; i < n; i++) to[i * channels] = x[i];
        }
    }
    ae_reader_seek(r, back); // FFmpeg reads on from there
    return ok;
}
