// Decodes every format through FFmpeg's libavformat and libavcodec, which read the file and decode the packets. This
// file keeps the time: which sample of the music a packet starts with, how much an encoder padded at both ends, what is
// missing after damage, and where a seek really landed. FFmpeg alone skips lost parts silently, and its seeks are not
// exact in every format.
#include "audio_in.h"
#ifndef AE_FF_PLAIN // a test build links static archives of FFmpeg whose names have no prefix
#include <aeffmpeg_names.h>
#endif
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <math.h>
#include <stdlib.h>

#define MPC_DELAY 481 // samples that a Musepack decoder outputs before the music

typedef struct {
    AVFormatContext *fc;
    AVIOContext *io;
    AVCodecContext *cc;
    AVPacket *pk;
    AVFrame *fr;
    AVStream *st;
    uint64_t base;             // where the file begins in the storage; tags may come before it
    bool draining, ready;      // ready: fr holds samples that were not given out yet

    // Positions and lengths in time are in samples of the output, counted from the first sample of the music. The
    // padding of the encoder is at negative positions. Only zero, prior, step and clock are in the unit of the time
    // stamps.
    int64_t zero;              // time stamp of the first packet
    uint32_t pad;              // samples before the music
    uint32_t told;             // how many of those the times in an Ogg file include
    int64_t shift;             // how far the time stamps are ahead of the music, because of joined files, jumps or lost packets
    int64_t before;            // the value of shift before the last jump of the time stamps
    bool jumped;               // the last packet changed shift because its time stamp jumped
    int64_t pos;               // the next sample to give out
    int64_t end;               // where the music ends, INT64_MAX if not known
    int64_t from;              // the target of the last seek: losses before it do not count as damage
    uint32_t usual;            // samples in a normal packet
    uint32_t grain;            // packets start at multiples of this; used where time stamps are coarse
    uint32_t loose;            // how many samples a time stamp may be off; 1: time stamps are exact
    AVRational tb;             // the unit of the time stamps, in seconds

    // WAV with compressed music inside. slot: bytes from one packet of AC-3 or DTS to the next, 0 if that varies.
    // block, per_block: bytes and samples in a block of ADPCM.
    uint32_t slot, block;
    uint32_t per_block;
    int64_t pause;             // silence before the first packet in such a file, which no packet mentions
    bool full;                 // DTS packets fill their slots: only then does FFmpeg know their places in the file

    int64_t skew;              // how much later than its first time stamp the music starts
    int64_t lean;              // what rounding took from the first time stamp, if that is known
    bool learn;                // lean is not known yet and is being measured on the first packets
    uint32_t learnt;           // how many packets were measured
    int64_t low, high;         // the smallest and the largest error among them
    uint32_t late;             // how much later than its time stamp a frame starts when the decoder begins in the middle of the file
    int64_t prior;             // time stamp of the previous packet
    uint32_t warm;             // samples to decode before the target of a seek, so that the output is right from there on
    bool hole;                 // this packet of DSD is a hole in the file, not music
    uint32_t still[AE_MAX_CHANNELS]; // how many bytes of only 0 bits or only 1 bits ended the previous packet of DSD
    uint8_t last[AE_MAX_CHANNELS];   // the last byte of that packet
    bool overlap;              // decoding a packet needs the one before it
    bool counted;              // the file has no times: FFmpeg counts packets, and only their places in the file show that bytes were lost

    // Ogg
    int64_t last_page, last_time; // place of the last page, whose time stamps may be off by what was cut at the end, and the time at its end
    bool lost_start;           // the first page with music is broken
    int64_t later;             // how much later than FFmpeg says that page is, until the next seek
    bool recorded;             // cut out of a running stream: the page after the headers is a much later one
    bool joined;               // several streams follow each other: only reading from the start gives their times
    bool relink;               // a joined stream has just begun, and the meaning of its time stamps is not known yet
    bool drop;                 // the next frame only starts the Vorbis decoder and has no sound
    int64_t link, over;        // link: where the stream of relink began. over: samples cut from the end of the stream before it
    bool tight;                // the length is not exact, but less than 2 ms off
    bool foreign;              // a joined stream lost its headers: this decoder would misread its packets
    uint32_t serial;           // serial number of the current stream
    int64_t page;              // place of the page that the last packet came from

    bool mute;                 // not one packet can be decoded, but the format is known
    bool cut;                  // the file stops inside its last page or fragment
    int64_t number;            // the position that a FLAC packet itself states, -1 if none
    int64_t number_zero;       // the same for the first packet
    bool whole;                // opening succeeded
    bool sure, close;          // sure: the length is exact. close: it is off by a packet at most
    bool trimmed, settle, lost;// trimmed: the last packet was cut on purpose. settle: the next one follows a break. lost: damage not counted yet
    uint64_t quiet;            // samples of silence to give out first
    uint64_t origin;           // where the file starts in the storage; base may be a later part of it
    int64_t music;             // length according to LAME or another header
    int64_t total;             // MP3 frames in the file, 0 if the header does not say
    uint32_t counts, like;     // counts: how often mp3_number ran. like: the header bits that all frames of this MP3 file share
    bool again;                // the place of the next MP3 frame must be counted anew
    bool fresh;                // relink was set by the current packet
    int64_t next_byte;         // where the next packet should be in the file
    double mean;               // average bytes in a packet
    int64_t take_first, take_last, take_length; // of the last packet sent: padding at its start and its end, and its length in time
    int16_t *buf;              // 8-bit samples widened to 16 bits
    size_t room;
    AVPacket *pk2;             // read ahead when a time stamp was not believed
    bool held;                 // pk2 is the next packet
    struct { uint64_t at; uint8_t b[8]; } fix[16]; // bytes of the file that FFmpeg gets to see changed, such as broken headers of fragments
    uint32_t fixes;
    uint64_t stop;             // where the file ends for FFmpeg, 0: at its real end
    int64_t index;             // fragmented MP4: length according to the index, 0 if there is none, below 0 if it is too long to read
    uint32_t scale;            // units per second of that length
    bool fragments;            // the file is a fragmented MP4

    // Read from the file here, because FFmpeg does not report it:
    int64_t exact;             // the length of the music, 0: not known
    uint32_t front;            // samples before it
    int64_t begin;             // place of the first packet

    // step_to: finding a place in MP3 and ADTS by headers alone
    int64_t step;              // length of every packet, in the unit of the time stamps; 0: this way cannot be used
    uint32_t step_like;        // the header bits that all packets share
    int64_t *steps;            // places of every STEPS-th packet
    size_t steps_n, steps_room;
    bool stepped;              // a seek used step_to. From then on FFmpeg's times and its own table of places are wrong
    int64_t clock;             // the time of the next packet after such a seek
} ff;

static bool ff_probe(const uint8_t *h, size_t n) { (void)h; return n >= 1; }

static int io_read(void *u, uint8_t *p, int n) {
    ae_decoder *d = u;
    const ff *f = d->state;
    uint64_t at = d->rd.pos;
    if (f->stop && n > 0 && (uint64_t)n > (at < f->stop ? f->stop - at : 0)) n = (int)(at < f->stop ? f->stop - at : 0);
    size_t k = ae_reader_read(&d->rd, p, n > 0 ? (size_t)n : 0);
    for (uint32_t i = 0; i < f->fixes; i++) for (uint32_t j = 0; j < 8; j++) if (f->fix[i].at + j >= at && f->fix[i].at + j - at < k)
        p[f->fix[i].at + j - at] = f->fix[i].b[j];
    return k ? (int)k : d->rd.failed ? AVERROR(EIO) : AVERROR_EOF;
}
static int64_t io_seek(void *u, int64_t to, int whence) {
    ae_decoder *d = u;
    const ff *f = d->state;
    uint64_t base = f->base, size = f->stop ? f->stop : d->rd.io.size;
    if (whence & AVSEEK_SIZE) return size == AE_UNKNOWN ? AVERROR(ENOSYS) : (int64_t)(size - base);
    whence &= ~AVSEEK_FORCE;
    if (whence == SEEK_CUR) to += (int64_t)(d->rd.pos - base);
    else if (whence == SEEK_END && size != AE_UNKNOWN) to += (int64_t)(size - base);
    else if (whence != SEEK_SET) return AVERROR(EINVAL);
    if (to < 0) return AVERROR(EINVAL);
    ae_reader_seek(&d->rd, base + (uint64_t)to);
    return to;
}
// Playlists and some containers name other files or addresses. Those are never opened.
static int no_open(AVFormatContext *c, AVIOContext **pb, const char *url, int flags, AVDictionary **o) {
    (void)c;
    (void)pb;
    (void)url;
    (void)flags;
    (void)o;
    return AVERROR(EPERM);
}

static bool is(const ff *f, const char *name) { return !strcmp(f->fc->iformat->name, name); }
static int64_t samples(const ae_decoder *d, int64_t t, AVRational tb) { return av_rescale_rnd(t, (int64_t)tb.num * d->info.rate, tb.den, AV_ROUND_NEAR_INF); }

// The number of samples in a frame of WMA. A packet holds parts of several frames. Its time stamp is that of the first
// frame that begins in it, but the decoder first gives the end of the frame before. So even in a perfect file the time
// stamps are up to two frames off.
static uint32_t wma_frame(const ff *f, uint32_t rate) {
    if (f->cc->codec_id == AV_CODEC_ID_WMAPRO || f->cc->codec_id == AV_CODEC_ID_WMALOSSLESS) return f->usual;
    return rate <= 16000                                                           ? 512
        : rate <= 22050 || (rate <= 32000 && f->cc->codec_id == AV_CODEC_ID_WMAV1) ? 1024
        : rate <= 48000                                                            ? 2048
        : rate <= 96000                                                            ? 4096
                                                                                   : 8192;
}

// True for WMA Lossless whose frames do not state their length. The decoder then gives the frames of a packet only when
// it gets the next packet, so they would carry the time stamp of that one.
static bool one_behind(const ff *f) {
    const AVCodecParameters *p = f->st->codecpar;
    return f->cc->codec_id == AV_CODEC_ID_WMALOSSLESS && p->extradata_size >= 18 && !(p->extradata[14] & 0x40);
}

// Sets what depends on the codec: overlap, warm, grain, late and unchecked.
static void learn_codec(ae_decoder *d, ff *f) {
    const AVCodecParameters *p = f->st->codecpar;
    const uint8_t *x = p->extradata;
    int n = p->extradata_size;
    f->overlap = true;
    f->warm = 16384;
    f->grain = f->usual;
    switch (f->cc->codec_id) {
        case AV_CODEC_ID_MP3: case AV_CODEC_ID_MP2: case AV_CODEC_ID_MP1: f->warm = 16 * 1152; break; // packets use bytes of many earlier ones
        // The high band of HE-AAC can restart only now and then. USAC stays silent until a packet that needs no other.
        case AV_CODEC_ID_AAC: case AV_CODEC_ID_AAC_LATM:
            f->warm = f->cc->profile == AV_PROFILE_AAC_USAC ? d->info.rate : f->usual > 1024 ? 28 * f->usual : 3 * f->usual;
            break;
        case AV_CODEC_ID_OPUS: f->warm = 48000; f->grain = 120; break;
        case AV_CODEC_ID_VORBIS:
            f->grain = 32;
            for (int i = 0; i + 30 <= n && i < 64; i++) if (!memcmp(x + i, "\1vorbis", 7)) { f->grain = (1u << (x[i + 28] & 15)) / 4; break; }
            break;
        case AV_CODEC_ID_WMAV1: case AV_CODEC_ID_WMAV2: { // frames may span packets: a decoder that starts in the middle loses two of them
            int at = f->cc->codec_id == AV_CODEC_ID_WMAV1 ? 2 : 4;
            f->grain = wma_frame(f, d->info.rate);
            f->late = n >= at + 2 && x[at] & 2 ? 2 * wma_frame(f, d->info.rate) : 0;
            break;
        }
        case AV_CODEC_ID_SPEEX: f->warm = 32 * f->usual; break;
        case AV_CODEC_ID_AC3: case AV_CODEC_ID_EAC3: case AV_CODEC_ID_DTS: case AV_CODEC_ID_TRUEHD: case AV_CODEC_ID_MLP: break;
        case AV_CODEC_ID_DSD_LSBF: case AV_CODEC_ID_DSD_MSBF: case AV_CODEC_ID_DSD_LSBF_PLANAR: case AV_CODEC_ID_DSD_MSBF_PLANAR: case AV_CODEC_ID_DST:
            f->warm = 4096; break;
        case AV_CODEC_ID_WAVPACK:
            f->overlap = d->info.codec == AE_CODEC_DSD;
            f->warm = f->overlap ? 4096 : 0;
            break;
        case AV_CODEC_ID_FLAC: if (n >= 34) f->grain = rd_be16(x + (n >= 42 && !memcmp(x, "fLaC", 4) ? 8 : 0)); // fall through
        default: if (d->info.lossless || (f->cc->codec_id >= AV_CODEC_ID_FIRST_AUDIO && f->cc->codec_id < AV_CODEC_ID_AMR_NB)) {
            f->overlap = false;
            f->warm = 0;
        }
    }
    if (!f->grain) f->grain = 1;
    d->unchecked = !(f->cc->codec_id == AV_CODEC_ID_FLAC || f->cc->codec_id == AV_CODEC_ID_WAVPACK || f->cc->codec_id == AV_CODEC_ID_TTA
        || f->cc->codec_id == AV_CODEC_ID_APE || f->cc->codec_id == AV_CODEC_ID_TAK
        || (f->cc->codec_id >= AV_CODEC_ID_FIRST_AUDIO && f->cc->codec_id < AV_CODEC_ID_ADPCM_IMA_QT)
        || d->info.codec == AE_CODEC_DSD);
}

static ae_codec codec_of(enum AVCodecID id) {
    switch (id) {
        case AV_CODEC_ID_FLAC: return AE_CODEC_FLAC;
        case AV_CODEC_ID_MP3: return AE_CODEC_MP3;
        case AV_CODEC_ID_OPUS: return AE_CODEC_OPUS;
        case AV_CODEC_ID_VORBIS: return AE_CODEC_VORBIS;
        case AV_CODEC_ID_WAVPACK: return AE_CODEC_WAVPACK;
        case AV_CODEC_ID_ALAC: return AE_CODEC_ALAC;
        case AV_CODEC_ID_AAC: case AV_CODEC_ID_AAC_LATM: return AE_CODEC_AAC;
        case AV_CODEC_ID_DSD_LSBF: case AV_CODEC_ID_DSD_MSBF: case AV_CODEC_ID_DSD_LSBF_PLANAR: case AV_CODEC_ID_DSD_MSBF_PLANAR: case AV_CODEC_ID_DST:
            return AE_CODEC_DSD;
        default: return id >= AV_CODEC_ID_FIRST_AUDIO && id < AV_CODEC_ID_ADPCM_IMA_QT ? AE_CODEC_PCM : AE_CODEC_EXTERNAL;
    }
}

#ifdef AE_FUZZ
int ae_fuzz_trusting; // 1: checksums are ignored, so that a fuzzer reaches the code after them
#endif

static ae_result open_codec(ff *f) {
    const AVCodec *codec = avcodec_find_decoder(f->st->codecpar->codec_id);
    if (!codec) return AE_ERR_UNSUPPORTED;
    avcodec_free_context(&f->cc);
    f->cc = avcodec_alloc_context3(codec);
    if (!f->cc) return AE_ERR_MEMORY;
    if (avcodec_parameters_to_context(f->cc, f->st->codecpar) < 0) return AE_ERR_UNSUPPORTED;
    f->cc->request_sample_fmt = AV_SAMPLE_FMT_FLT; // libopus would round to 16 bits
    f->cc->thread_count = 1;
    f->cc->pkt_timebase = f->st->time_base;
    if (codec->id == AV_CODEC_ID_AC3 || codec->id == AV_CODEC_ID_EAC3) av_opt_set_int(f->cc->priv_data, "cons_noisegen", 1, 0); // makes its noise repeatable
    f->cc->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;                                  // this file cuts the padding itself
    f->cc->err_recognition = AV_EF_CRCCHECK | AV_EF_BUFFER | AV_EF_EXPLODE;       // refuse broken packets instead of guessing
#ifdef AE_FUZZ
    if (ae_fuzz_trusting) f->cc->err_recognition = 0;
#endif
    return avcodec_open2(f->cc, codec, NULL) < 0 ? AE_ERR_UNSUPPORTED : AE_OK;
}

// The length of an MP3 frame in bytes, from its header; 0 if it is not one.
static int mp3_length(const uint8_t *p, int n) {
    static const uint16_t kbit[2][16] = {{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}};
    static const uint16_t hz[4] = {44100, 48000, 32000, 0};
    if (n < 4 || p[0] != 0xFF || (p[1] & 0xE6) != 0xE2) return 0;
    int version = p[1] >> 3 & 3, low = version != 3, rate = hz[p[2] >> 2 & 3] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    return version == 1 || !rate ? 0 : (low ? 72 : 144) * 1000 * kbit[low][p[2] >> 4] / rate + (p[2] >> 1 & 1);
}

// The same, but 0 also for a frame that does not match this stream, because random bytes may look like a header.
static int mp3_own(const ff *f, const uint8_t *p, int n) { return n < 4 || (f->like && (rd_be32(p) & 0xFFFE0C00) != f->like) ? 0 : mp3_length(p, n); }

// The length of an MP3 or ADTS packet for step_to, from its first 7 bytes; 0 if it does not match the first packet of
// the file.
static int step_length(const ff *f, const uint8_t *p) {
    if (f->cc->codec_id == AV_CODEC_ID_MP3) { int n = (rd_be32(p) & 0xFFFE0C00) == f->step_like ? mp3_length(p, 4) : 0; return n < 24 ? 0 : n; }
    int n = (p[3] & 3) << 11 | p[4] << 3 | p[5] >> 5;
    return (rd_be32(p) & 0xFFFFFDC0) != f->step_like || (p[1] & 0xF6) != 0xF0 || (p[6] & 3) || n < 7 ? 0 : n;
}

// The number of the first sample of a FLAC frame, from its header, or -1.
static int64_t flac_number(const ff *f, const uint8_t *p, int n) {
    if (n < 16 || p[0] != 0xFF || (p[1] & 0xFE) != 0xF8) return -1;
    uint64_t v = p[4];
    int more = v < 0x80 ? 0 : v < 0xC0 ? -1 : v < 0xE0 ? 1 : v < 0xF0 ? 2 : v < 0xF8 ? 3 : v < 0xFC ? 4 : v < 0xFE ? 5 : v == 0xFE ? 6 : -1;
    if (more < 0) return -1;
    if (more) v &= 0x3Fu >> more;
    for (int i = 0; i < more; i++) { if ((p[5 + i] & 0xC0) != 0x80) return -1; v = v << 6 | (p[5 + i] & 0x3F); }
    if (p[1] & 1) return (int64_t)v; // blocks of varying size: the header counts samples, not frames
    const uint8_t *x = f->st->codecpar->extradata;
    int size = f->st->codecpar->extradata_size;
    if (size >= 42 && !memcmp(x, "fLaC", 4)) { x += 8; size -= 8; }
    return size >= 34 ? (int64_t)(v * rd_be16(x)) : -1;
}

static bool find_block(ae_decoder *d, ff *f);
static ae_kind kind_of(enum AVSampleFormat s) {
    return s == AV_SAMPLE_FMT_DBL ? AE_KIND_F64 : s == AV_SAMPLE_FMT_FLT ? AE_KIND_F32 : s == AV_SAMPLE_FMT_S32 ? AE_KIND_S32 : AE_KIND_S16;
}

// Finds the first MP3 frame at or after `at` that is followed by another one like it. 0 if there is none within 1 MB.
static uint64_t first_frame(ae_reader *r, uint64_t at) {
    for (uint64_t last = at + (1 << 20); at < last;) {
        size_t n, i = 0;
        ae_reader_seek(r, at);
        const uint8_t *h = ae_reader_peek(r, AE_PEEK_MAX, &n);
        for (; i + 2048 < n || (n < AE_PEEK_MAX && i + 4 < n); i++) {
            size_t next = i + (size_t)mp3_length(h + i, 4);
            if (next > i && next + 4 <= n && mp3_length(h + next, 4) && !((rd_be32(h + i) ^ rd_be32(h + next)) & 0xFFFE0C00)) return at + i;
        }
        if (n < AE_PEEK_MAX) break;
        at += i;
    }
    r->failed = false;
    return 0;
}

// Finds where the music of an MP3 or ADTS file ends. Tags may follow it (APE, ID3v1, Lyrics3), and FFmpeg takes parts
// of a large tag for music.
static uint64_t before_tags(ae_reader *r) {
    uint64_t start = r->pos, end = r->io.size;
    for (int k = 0; k < 8 && end >= start + 160; k++) {
        size_t n;
        uint64_t size = 0;
        ae_reader_seek(r, end - 160);
        const uint8_t *e = ae_reader_peek(r, 160, &n) + 160;
        if (n < 160) break;
        if (!memcmp(e - 32, "APETAGEX", 8)) size = (uint64_t)rd_le32(e - 20) + (e[-9] & 0x80 ? 32 : 0);
        else if (!memcmp(e - 9, "LYRICS200", 9)) { for (int i = -15; i < -9; i++) size = size * 10 + (e[i] & 15u); size += 15; }
        else if (!memcmp(e - 128, "TAG", 3)) size = 128;
        if (!size || size > end - start) break;
        end -= size;
    }
    r->failed = false;
    ae_reader_seek(r, start);
    return end;
}

// Reads what iTunes stores about an MP3 file in the comment iTunSMPB of its ID3 tags. The tags lie before the offset
// `end`. said receives the padding at the start, the padding at the end and the length, all in samples. False if there
// is no such comment.
static bool itunes_says(ae_reader *r, uint64_t end, uint64_t said[3]) {
    uint64_t back = r->pos;
    bool found = false;
    for (uint64_t at = 0, tag_end; at + 10 <= end && !found; at = tag_end) {
        size_t n;
        ae_reader_seek(r, at);
        const uint8_t *h = ae_reader_peek(r, 14, &n);
        if (n < 14 || memcmp(h, "ID3", 3) || h[3] < 2 || h[3] > 4) break;
        int version = h[3], name = version == 2 ? 3 : 4, head = version == 2 ? 6 : 10;
        tag_end = at + 10 + rd_safe32(h + 6) + (h[5] & 0x10 ? 10 : 0);
        at += 10 + (version > 2 && h[5] & 0x40 ? version == 3 ? 4 + (uint64_t)rd_be32(h + 10) : rd_safe32(h + 10) : 0);
        for (int k = 0; k < 1000 && at + 10 < tag_end && !found; k++) {
            ae_reader_seek(r, at);
            h = ae_reader_peek(r, 512, &n);
            if (n < 10 || !h[0]) break;
            uint64_t size = version == 2 ? rd_be32(h + 2) & 0xFFFFFF : version == 3 ? rd_be32(h + 4) : rd_safe32(h + 4);
            if (!memcmp(h, "COMM", (size_t)name) || !memcmp(h, "TXXX", (size_t)name)) {
                char text[512], *p;
                if (n > sizeof text) n = sizeof text; // peek may give more than was asked for
                size_t m = 0; // keep printable ASCII only: that works for every text encoding of ID3
                for (size_t i = (size_t)head + 1; i < n && i < head + size; i++) if (h[i] >= ' ' && h[i] < 127) text[m++] = (char)h[i];
                text[m] = 0;
                if ((p = strstr(text, "iTunSMPB"))) {
                    p += 8;
                    strtoull(p, &p, 16);
                    for (int i = 0; i < 3; i++) said[i] = strtoull(p, &p, 16);
                    found = said[0] < 1 << 14 && said[1] < 1 << 20 && said[2] > 0 && said[2] < 1ull << 40;
                }
            }
            at += (uint64_t)head + size;
        }
    }
    r->failed = false;
    ae_reader_seek(r, back);
    return found;
}

// The number of the MP3 frame at a place in the file. The header says how many frames there are, so the ones from there
// to the end are counted. -1 if unknown. It counts at most 65 times between two seeks, because each time it reads the
// file to its end.
static int64_t mp3_number(ae_decoder *d, ff *f, int64_t place) {
    ae_reader *r = &d->rd;
    if (!f->total || r->io.size == AE_UNKNOWN || f->counts++ > 64) return -1;
    uint64_t back = r->pos, at = f->base + (uint64_t)place, end = f->stop ? f->stop : r->io.size;
    int64_t behind = 0;
    while (at + 4 <= end) {
        size_t n, i = 0;
        ae_reader_seek(r, at);
        const uint8_t *h = ae_reader_peek(r, AE_PEEK_MAX, &n);
        if (n > end - at) n = (size_t)(end - at);
        if (n < 4) break;
        while (i + 4 <= n) {
            int k = mp3_own(f, h + i, (int)(n - i));
            if (k > 0 && i && i + (size_t)k + 4 > n && at + n < end) break; // judge this frame from the next window, which shows what follows it
            if (k > 0 && (i + (size_t)k + 4 > n || mp3_own(f, h + i + k, 4) > 0 || at + i + (uint64_t)k + 128 >= end)) { behind++; i += (size_t)k; }
            else i++;
        }
        at += i;
    }
    r->failed = false;
    ae_reader_seek(r, back);
    return behind <= f->total ? f->total - behind : -1;
}

// The length of the Ogg page at an offset, 0 if there is none or its checksum is wrong. *number: the page number it
// states.
static uint64_t page_whole(ae_reader *r, uint64_t at, uint32_t *number) {
    uint8_t p[4096];
    ae_reader_seek(r, at);
    if (ae_reader_read(r, p, 27) != 27 || memcmp(p, "OggS", 5) || ae_reader_read(r, p + 27, p[26]) != p[26]) return 0;
    uint32_t want = rd_le32(p + 22), crc = 0;
    size_t body = 0, n = 27u + p[26];
    *number = rd_le32(p + 18);
    for (size_t i = 0; i < p[26]; i++) body += p[27 + i];
    uint64_t length = n + body;
    memset(p + 22, 0, 4);
    for (;;) {
        for (size_t i = 0; i < n; i++) { crc ^= (uint32_t)p[i] << 24; for (int b = 0; b < 8; b++) crc = crc << 1 ^ (crc >> 31 ? 0x04C11DB7u : 0); }
        if (!body) break;
        n = body < sizeof p ? body : sizeof p;
        if (ae_reader_read(r, p, n) != n) return 0;
        body -= n;
    }
    return crc == want ? length : 0;
}

// True if all pages from the start of a stream, at `at`, up to `stop` are present and undamaged. If a header is
// missing, FFmpeg decodes the stream with the tables of the previous one, which gives loud noise.
static bool headers_whole(ae_decoder *d, uint64_t at, uint64_t stop) {
    ae_reader *r = &d->rd;
    uint64_t back = r->pos;
    uint32_t number = 0;
    while (at < stop) {
        uint32_t says;
        uint64_t length = page_whole(r, at, &says);
        if (!length || says != number++) break;
        at += length;
    }
    r->failed = false;
    ae_reader_seek(r, back);
    return at == stop;
}

// The end time of the old stream, as stated by its last page before a new stream begins; -1 if there is none. Looks at
// up to 200 kB before `place`. *begin: where the new stream starts, or 0.
static int64_t link_end(ae_decoder *d, ff *f, int64_t place, uint64_t *begin) {
    *begin = 0;
    ae_reader *r = &d->rd;
    if (r->io.size == AE_UNKNOWN || place <= 0) return -1;
    uint64_t back = r->pos, stop = f->base + (uint64_t)place, from = stop - f->base > 200000 ? stop - 200000 : f->base;
    int64_t time = -1, end = -1;
    for (; from < stop; from += AE_PEEK_MAX - 32) {
        size_t n;
        ae_reader_seek(r, from);
        const uint8_t *h = ae_reader_peek(r, AE_PEEK_MAX, &n);
        for (size_t i = 0; i + 27 <= n && i < AE_PEEK_MAX - 32 && from + i < stop; i++) {
            if (h[i] != 'O' || memcmp(h + i, "OggS", 5)) continue;
            if (h[i + 5] & 2) { end = time; time = -1; *begin = from + i; } // a stream begins
            else if ((int64_t)rd_le64(h + i + 6) >= 0) time = (int64_t)rd_le64(h + i + 6);
        }
    }
    r->failed = false;
    ae_reader_seek(r, back);
    return end;
}

// True if this packet of DSD contains a hole. A file that was not written to its end has holes of zeros, and in DSD
// those are not silence but the highest voltage there is. More than 16 equal bytes of 0x00 or 0xFF in one channel are a
// hole, and so are 4 at the end of the packet, where the rest of the run is not visible yet. Music never has so many.
static bool still(ff *f) {
    enum AVCodecID id = f->cc->codec_id;
    const uint8_t *x = f->pk->data;
    uint32_t channels = (uint32_t)f->cc->ch_layout.nb_channels;
    bool planar = id == AV_CODEC_ID_DSD_LSBF_PLANAR || id == AV_CODEC_ID_DSD_MSBF_PLANAR, found = false;
    if ((!planar && id != AV_CODEC_ID_DSD_LSBF && id != AV_CODEC_ID_DSD_MSBF) || !channels || channels > AE_MAX_CHANNELS || f->pk->size <= 0) return false;
    size_t n = (size_t)f->pk->size / channels;
    for (uint32_t c = 0; c < channels; c++) {
        uint32_t run = f->still[c];
        uint8_t was = f->last[c];
        for (size_t i = 0; i < n; i++) {
            uint8_t b = planar ? x[c * n + i] : x[i * channels + c];
            run = b != 0 && b != 0xFF ? 0 : b == was ? run + 1 : 1;
            was = b;
            found |= run > 16;
        }
        found |= run >= 4;
        f->still[c] = run < 17 ? run : 17;
        f->last[c] = was;
    }
    return found;
}

// Decodes the next frame into fr. AE_ERR_CORRUPT: a packet was lost, but more may follow.
static ae_result next_frame(ae_decoder *d) {
    ff *f = d->state;
    for (int tries = 0; tries < 100000; tries++) {
        int r = avcodec_receive_frame(f->cc, f->fr);
        if (r >= 0) return AE_OK;
        if (r != AVERROR(EAGAIN) && r != AVERROR_EOF) return AE_ERR_CORRUPT;
        if (r == AVERROR_EOF || f->draining) return d->rd.failed ? AE_ERR_IO : AE_END;
        av_packet_unref(f->pk);
        if (f->held) { av_packet_move_ref(f->pk, f->pk2); f->held = false; r = 0; }
        else r = av_read_frame(f->fc, f->pk);
        if (d->rd.failed) return AE_ERR_IO;
        if (r < 0) {
            if (is(f, "wv") && find_block(d, f)) { f->lost = true; continue; }
            if (r != AVERROR_EOF && !avio_feof(f->io)) { f->lost = true; if (++tries < 1000) continue; } // a read error inside the file: go on
            f->draining = true;
            avcodec_send_packet(f->cc, NULL);
            continue;
        }
        if (f->pk->stream_index != f->st->index) continue;
        if (f->stepped) { f->pk->pts = f->pk->dts = f->clock; f->clock += f->pk->duration; }
        size_t n;
        if (av_packet_get_side_data(f->pk, AV_PKT_DATA_ENCRYPTION_INFO, &n)) return AE_ERR_UNSUPPORTED; // FFmpeg would decode it anyway, to noise
        const uint8_t *s = av_packet_get_side_data(f->pk, AV_PKT_DATA_SKIP_SAMPLES, &n);
        f->take_first = s && n >= 8 ? rd_le32(s) : 0;
        f->take_last = s && n >= 8 ? rd_le32(s + 4) : 0;
        if (f->stepped) f->take_first = f->take_last = 0; // after step_to, FFmpeg takes this packet for the start of the file
        f->take_length = f->pk->duration > 0 ? samples(d, f->pk->duration, f->tb) : 0;
        if (is(f, "wv")) f->next_byte = f->pk->pos + f->pk->size - 1;
        if (f->counted && f->pk->pos >= 0) {
            int64_t gone = f->next_byte > 0 ? f->pk->pos - f->next_byte : 0;
            int own = f->cc->codec_id == AV_CODEC_ID_MP3 ? mp3_own(f, f->pk->data, f->pk->size) : 0;
            // A broken frame is attached to this one. Cut it off; the next packet then shows it as missing bytes.
            if (own > 0 && own < f->pk->size) { f->pk->size = own; f->again = true; }
            f->next_byte = f->pk->pos + f->pk->size;
            if (gone > 0 && f->mean >= 1 && f->usual && gone < 1 << 26) { // bytes that belong to no packet: estimate how many were lost
                double lost = (double)gone / f->mean + 0.5;
                if (lost >= 1) { f->shift -= (int64_t)lost * f->usual; f->settle = f->overlap; f->again = true; }
            }
            if (f->cc->codec_id == AV_CODEC_ID_MP3 && !own && f->mean >= 1) { // no valid header: FFmpeg took several broken frames for one
                int64_t more = (int64_t)(f->pk->size / f->mean + 0.5) - 1;
                if (more > 0 && more < 10000) f->shift -= more * f->usual;
                f->again = true;
            } else f->mean += (f->pk->size - f->mean) / (f->mean < 1 ? 1 : 64);
        }
        if (f->cc->codec_id == AV_CODEC_ID_MP3 && f->usual) {
            int own = mp3_own(f, f->pk->data, f->pk->size);
            if (own > 0 && f->again && f->pk->pts != AV_NOPTS_VALUE) {
                int64_t number = mp3_number(d, f, f->pk->pos);
                if (number >= 0) f->shift = samples(d, f->pk->pts - f->zero, f->tb) - number * f->usual;
                f->again = false;
            }
        }
        s = av_packet_get_side_data(f->pk, AV_PKT_DATA_NEW_EXTRADATA, &n);
        if (s && n && f->usual) { // a joined stream begins, with its own headers
            f->joined = f->relink = f->fresh = true;
            f->link = f->pos > 0 ? f->pos : 0;
            f->drop = f->cc->codec_id == AV_CODEC_ID_VORBIS;
            uint8_t *x = av_mallocz(n + AV_INPUT_BUFFER_PADDING_SIZE);
            if (!x) return AE_ERR_MEMORY;
            memcpy(x, s, n);
            av_free(f->st->codecpar->extradata);
            f->st->codecpar->extradata = x;
            f->st->codecpar->extradata_size = (int)n;
            ae_result e = open_codec(f);
            if (e != AE_OK) return e;
            uint64_t begin;
            if (is(f, "ogg") && d->rd.io.size != AE_UNKNOWN) {
                link_end(d, f, f->pk->pos, &begin);
                f->foreign = !begin || !headers_whole(d, begin, f->base + (uint64_t)f->pk->pos);
            }
        } else if (f->take_first && f->usual && f->pos > 0) { f->joined = f->relink = f->fresh = true; f->link = f->pos; avcodec_flush_buffers(f->cc); }
        if (f->joined && d->rd.io.size != AE_UNKNOWN && is(f, "ogg") && f->pk->pos >= 0 && f->pk->pos != f->page && f->usual) {
            size_t k;
            uint64_t back = d->rd.pos;
            ae_reader_seek(&d->rd, f->base + (uint64_t)f->pk->pos);
            const uint8_t *h = ae_reader_peek(&d->rd, 27, &k);
            uint32_t serial = k >= 27 && !memcmp(h, "OggS", 4) ? rd_le32(h + 14) : f->serial;
            d->rd.failed = false;
            ae_reader_seek(&d->rd, back);
            f->page = f->pk->pos;
            if (!f->fresh && f->serial && serial != f->serial) {
                f->relink = f->fresh = true;
                f->link = f->pos > 0 ? f->pos : 0;
                f->foreign = f->cc->codec_id != AV_CODEC_ID_FLAC; // FLAC packets can be decoded without the headers and have checksums
            }
            f->serial = serial;
        }
        if (f->foreign) { f->lost = true; f->fresh = false; continue; }
        if (one_behind(f)) { int64_t own = f->pk->pts; f->pk->pts = f->prior; f->prior = own; }
        f->number = f->cc->codec_id == AV_CODEC_ID_FLAC ? flac_number(f, f->pk->data, f->pk->size) : -1;
        f->hole = still(f);
        if (f->hole) memset(f->pk->data, 0x69, (size_t)f->pk->size); // DSD silence for the filter; the packet is used only here
        // FFmpeg also marks the last packet of a PCM file without a stated length as corrupt, although it is only
        // shorter.
        bool shorter = f->cc->codec_id >= AV_CODEC_ID_FIRST_AUDIO && f->cc->codec_id < AV_CODEC_ID_ADPCM_IMA_QT;
        if (((f->pk->flags & AV_PKT_FLAG_CORRUPT) && !shorter) || avcodec_send_packet(f->cc, f->pk) < 0) { f->again = true; return AE_ERR_CORRUPT; }
    }
    return AE_ERR_CORRUPT;
}

// Finds the sample *at where the frame in fr starts. t: its time stamp. alone: the decoder has just started here, after
// a seek. False if nothing states its time.
static bool place(const ae_decoder *d, const ff *f, int64_t t, bool alone, int64_t *at) {
    if (f->number >= 0 && f->number_zero >= 0 && !f->joined) { *at = f->number - f->number_zero - f->shift; return true; }
    if (t == AV_NOPTS_VALUE) return false;
    // The place in the file states the time here, so that a pause between two packets is heard.
    if (f->slot && f->full && f->pk->pos >= f->begin) { *at = (f->pk->pos - f->begin) / 4 - f->shift; return true; }
    if (f->per_block && f->pk->pos >= f->begin) { *at = (f->pk->pos - f->begin) / f->block * f->per_block - f->shift; return true; }
    int64_t raw;
    if (__builtin_sub_overflow(t, f->zero, &raw)) return false;
    raw = samples(d, raw, f->tb);
    if (raw == INT64_MIN || raw > INT64_MAX / 4 || raw < -INT64_MAX / 4) return false;
    raw += f->lean;
    if (f->pk->pos == f->begin) raw += f->later;
    if (alone && f->loose > 1 && raw >= 0) raw = (raw + f->grain / 2) / f->grain * f->grain; // to a packet start
    if (alone && raw > 0) raw += f->late;
    *at = raw - f->pad - f->skew - f->shift;
    return true;
}

// Measures lean. Time stamps in whole milliseconds are off by up to half of one, and all of them also by what rounding
// took from the first one. That common part is the middle of the errors seen in the first 24 packets. off: the error of
// one packet, in samples. Without this, a seek in Vorbis lands on the start of the wrong packet, 64 samples away.
static void learn_lean(ff *f, int64_t off) {
    if (off > f->loose || off < -(int64_t)f->loose) { f->learn = false; return; }
    if (!f->learnt || off < f->low) f->low = off;
    if (!f->learnt || off > f->high) f->high = off;
    if (++f->learnt < 24) return;
    f->lean -= (f->low + f->high) / 2;
    f->learn = false;
}

// Learns from the page headers of an Ogg file what FFmpeg does not report. Sets:
// - joined: several streams follow each other, so a later page has another serial number, or page numbers fall;
// - last_page, last_time: where the last page is and what time it states, whether it is broken or not;
// - lost_start: a page with music before the first packet of FFmpeg is broken;
// - recorded: pages are missing after the headers, but nothing broken is in their place;
// - cut: the file does not end where its last page does.
static void look_at_ogg(ae_decoder *d, ff *f, int64_t first_page) {
    ae_reader *r = &d->rd;
    uint64_t back = r->pos, size = r->io.size, base = f->base;
    f->last_page = INT64_MAX;
    f->last_time = -1;
    if (size == AE_UNKNOWN || size - base < 100) return;
    uint32_t serial = 0, number = 0, headers = 0;
    uint64_t wide = 70000, behind = 0; // wide: how much of the end to search. behind: where the headers end
    for (int k = -1; k <= 8; k++) { // -1: the headers, up to the music. 0 to 7: one page at each eighth of the file. 8: the end
        uint64_t at = k < 0 ? base : k == 8 ? (size - base > 70000 ? size - 70000 : base) : base + (size - base) / 8 * (uint64_t)k;
        uint64_t stop = k < 0 ? base + (uint64_t)(first_page > 0 ? first_page : 0) + 27 : k == 8 ? size : at + 140000;
        size_t n;
        bool found = false;
        if (k == 8) { // in a small file the end overlaps what was already seen
            number = 0;
            if (wide > 70000) at = size - base > wide ? size - wide : base;
        }
        for (uint64_t from = at; from < size && from < stop && (k < 0 || k == 8 || !found); from += AE_PEEK_MAX - 32) {
            ae_reader_seek(r, from);
            const uint8_t *h = ae_reader_peek(r, AE_PEEK_MAX, &n);
            for (size_t i = 0; i + 27 <= n && i < AE_PEEK_MAX - 32 && from + i < stop; i++) {
                if (h[i] != 'O' || memcmp(h + i, "OggS", 5)) continue;
                int64_t time = (int64_t)rd_le64(h + i + 6);
                uint32_t s = rd_le32(h + i + 14), no = rd_le32(h + i + 18);
                if (k < 0) {
                    if (!found) f->serial = serial = s;
                    if (from + i < base + (uint64_t)first_page) {
                        if (time > 0) f->lost_start = true;
                        headers = no;
                        behind = from + i + 27u + h[i + 26];
                        for (size_t j = 0; j < h[i + 26]; j++) behind += i + 27 + j < n ? h[i + 27 + j] : 0;
                    }
                    else if (first_page > 0 && no > headers + 1 && headers) { // Pages are missing. If other bytes are in their place, they were broken.
                        if (behind == from + i) f->recorded = true; else f->lost_start = true;
                    }
                } else if ((s != serial || no < number) && !f->joined) { // a new stream, or just a broken page: its checksum decides
                    uint32_t says;
                    f->joined = page_whole(r, from + i, &says) > 0;
                    ae_reader_seek(r, from);
                    h = ae_reader_peek(r, AE_PEEK_MAX, &n);
                }
                if (k >= 0 && (s == serial || f->joined)) number = no;
                found = true;
                if (k == 8) {
                    f->last_page = (int64_t)(from + i - base);
                    if (time >= 0 && time / 100 < (int64_t)(size - base) * 1000) f->last_time = time;
                    uint64_t body = 27u + h[i + 26];
                    for (size_t j = 0; j < h[i + 26] && i + 27 + j < n; j++) body += h[i + 27 + j];
                    f->cut = from + i + body != size; // the page is cut short, or a broken one follows it
                }
                else if (k >= 0) break;
            }
        }
        if (k == 8 && !found && at > base && wide < 1 << 21) { wide *= 4; k--; } // the last pages are broken: search further back
    }
    r->failed = false;
    ae_reader_seek(r, back);
}

// FFmpeg's WavPack reader gives up when a block is not where it should be. This finds the next one and goes there.
// False if there is none.
static bool find_block(ae_decoder *d, ff *f) {
    ae_reader *r = &d->rd;
    uint64_t back = r->pos;
    for (uint64_t from = f->base + (uint64_t)f->next_byte + 1;; from += AE_PEEK_MAX - 32) {
        size_t n;
        ae_reader_seek(r, from);
        const uint8_t *h = ae_reader_peek(r, AE_PEEK_MAX, &n);
        for (size_t i = 0; i + 32 <= n; i++) {
            if (h[i] != 'w' || memcmp(h + i, "wvpk", 4) || h[i + 9] != 4) continue;
            f->next_byte = (int64_t)(from + i - f->base);
            ae_reader_seek(r, back);
            return avio_seek(f->io, f->next_byte, SEEK_SET) >= 0;
        }
        if (n < AE_PEEK_MAX) { ae_reader_seek(r, back); return false; }
    }
}

// True if h, with n bytes, is the header of an MP4 fragment (moof) in which every box is as long as it says.
static bool fragment_whole(const uint8_t *h, size_t n) {
    if (n < 16 || memcmp(h + 4, "moof", 4)) return false;
    uint64_t size = rd_be32(h);
    if (size > n) return n == AE_PEEK_MAX && size < 1 << 24; // too long to check: believe it
    bool data = false, head = false;
    for (size_t at = 8, end = size; at < end;) {
        if (end - at < 8) return false;
        uint32_t one = rd_be32(h + at);
        const uint8_t *t = h + at + 4;
        if (one < 8 || one > end - at) return false;
        if (!memcmp(t, "traf", 4)) { at += 8; continue; } // step into it: its boxes end where it ends
        if (!memcmp(t, "trun", 4)) {
            if (one < 16 || !head) return false;
            uint32_t flags = rd_be32(h + at + 8) & 0xFFFFFF;
            uint64_t each = 4u * (uint32_t)__builtin_popcount(flags & 0xF00), all = 16 + 4u * (uint32_t)__builtin_popcount(flags & 5)
                + each * rd_be32(h + at + 12);
            if (all != one) return false;
            data = true;
        } else for (int i = 0; i < 4; i++) if (t[i] < ' ' || t[i] > 'z') return false;
        if (!memcmp(t, "tfhd", 4)) { if (one < 16) return false; head = true; }
        at += one;
    }
    return data;
}

// Repairs FFmpeg's view of a fragmented MP4, the kind that streaming produces. FFmpeg gives up on the whole file at the
// first fragment header that is broken, or incomplete because a download stopped. Here such a header is presented to it
// (see fix) as unused space up to the next good one. The time stamps then show what is missing. Also reads the length
// from the index (sidx).
static void mend_fragments(ae_decoder *d, ff *f) {
    uint64_t covered = 0; // how far the indexes read so far reach
    static const char known[] = "ftyp moov moof mdat free skip sidx ssix styp mfra emsg uuid prft pssh udta meta wide";
    ae_reader *r = &d->rd;
    uint64_t back = r->pos, end = r->io.size, at = f->base, data = 0; // data: the mdat box right before `at`, 0 if another box is there
    size_t n;
    for (int k = 0; k < 100000 && at + 8 <= end; k++) {
        ae_reader_seek(r, at);
        const uint8_t *h = ae_reader_peek(r, 16, &n);
        if (n < 8) break;
        uint64_t size = rd_be32(h);
        if (size == 1 && n >= 16) size = (uint64_t)rd_be32(h + 8) << 32 | rd_be32(h + 12);
        if (size == 0) size = end - at;
        char name[5] = {(char)h[4], (char)h[5], (char)h[6], (char)h[7], 0};
        const char *place = strlen(name) == 4 ? strstr(known, name) : NULL;
        bool good = place && (place - known) % 5 == 0 && size >= 8, moof = !strcmp(name, "moof");
        if (moof) { h = ae_reader_peek(r, AE_PEEK_MAX, &n); f->fragments = true; good = good && fragment_whole(h, n) && size <= end - at; }
        if (good && (size <= end - at || !strcmp(name, "mdat"))) {
            if (!strcmp(name, "sidx") && at >= covered) { // an index of all that follows, or one of several
                h = ae_reader_peek(r, AE_PEEK_MAX, &n);
                size_t i = n > 32 && h[8] ? 40 : 32; // version 1 has two 64-bit numbers instead of 32-bit ones
                uint32_t entries = n >= i ? rd_be32(h + i - 4) & 0xFFFF : 0;
                covered = at + size + (n < i ? 0 : h[8] ? rd_be64(h + 28) : rd_be32(h + 24));
                f->scale = n >= i ? rd_be32(h + 16) : 0;
                if (i + 12ull * entries > n) f->index = INT64_MIN; // too long to read
                else for (; entries; entries--, i += 12) { covered += rd_be32(h + i) & INT32_MAX; if (!(h[i] & 0x80)) f->index += rd_be32(h + i + 4); }
                if (covered > at + size && covered <= end && f->index > 0) { at = covered; data = 0; f->fragments = true; continue; } // it is all there
            }
            data = strcmp(name, "mdat") ? 0 : at;
            if (size >= end - at) break;
            at += size;
            continue;
        }
        if (!f->fragments) break;
        uint64_t next = 0;
        for (uint64_t from = data ? data + 8 : at + 4; !next && from + 16 <= end; from += AE_PEEK_MAX - 16) {
            ae_reader_seek(r, from);
            h = ae_reader_peek(r, AE_PEEK_MAX, &n);
            if (n < 16) break;
            for (size_t i = 4; i + 12 <= n && i < AE_PEEK_MAX - 12 && !next; i++) if (h[i] == 'm' && !memcmp(h + i, "moof", 4)) {
                uint64_t start = from + i - 4;
                size_t m;
                ae_reader_seek(r, start);
                if (fragment_whole(ae_reader_peek(r, AE_PEEK_MAX, &m), m)) next = start;
                ae_reader_seek(r, from);
                h = ae_reader_peek(r, AE_PEEK_MAX, &n);
            }
        }
        f->cut = true; // reported at the end, in case no later time stamp reveals the loss
        if (!next || f->fixes == sizeof f->fix / sizeof *f->fix) { f->stop = at; break; }
        uint64_t start = data ? data : at;
        if (next - start < 8 || next - start > UINT32_MAX) { f->stop = at; break; }
        uint32_t size32 = (uint32_t)(next - start);
        f->fix[f->fixes].at = start;
        memcpy(f->fix[f->fixes++].b, (uint8_t[8]){(uint8_t)(size32 >> 24), (uint8_t)(size32 >> 16), (uint8_t)(size32 >> 8), (uint8_t)size32,
            data ? 'm' : 'f', data ? 'd' : 'r', data ? 'a' : 'e', data ? 't' : 'e'}, 8);
        at = next;
        data = 0;
    }
    r->failed = false;
    ae_reader_seek(r, back);
}

static uint64_t wav_music(ae_reader *r, uint64_t at) { // where the data of the WAV file at `at` begins; 0: not found
    uint64_t back = r->pos, to = 0;
    size_t n;
    at += 12;
    for (int k = 0; k < 100 && !to; k++) {
        ae_reader_seek(r, at);
        const uint8_t *h = ae_reader_peek(r, 8, &n);
        if (n < 8) break;
        uint32_t size = rd_le32(h + 4);
        if (!memcmp(h, "data", 4)) to = at + 8;
        at += 8 + (uint64_t)size + (size & 1);
    }
    r->failed = false;
    ae_reader_seek(r, back);
    return to;
}
static bool same_start(ae_reader *r, uint64_t a, uint64_t b) { // true if the packets at a and b begin with the same 4 bytes
    uint8_t first[4];
    size_t n, m;
    uint64_t back = r->pos;
    ae_reader_seek(r, a);
    const uint8_t *h = ae_reader_peek(r, 4, &n);
    if (n >= 4) memcpy(first, h, 4);
    ae_reader_seek(r, b);
    h = ae_reader_peek(r, 4, &m);
    bool same = n >= 4 && m >= 4 && !memcmp(h, first, 4);
    r->failed = false;
    ae_reader_seek(r, back);
    return same;
}

static ae_result open_at(ae_decoder *d);
static void ff_close(ae_decoder *d);

// Corrects the start of a file with `recorded` set. FFmpeg puts its first page at time 0 but believes the time stamp of
// the next one. Between them there would be silence for as long as the stream had been running. Decoding the first page
// shows how long that is; the file is then opened anew, and zero, later and end are corrected by it.
static ae_result begin_later(ae_decoder *d) {
    ff *f = d->state;
    int64_t at, next, count = f->fr->nb_samples;
    uint64_t base = f->base;
    if (!place(d, f, f->fr->pts, false, &at)) return AE_OK;
    ae_result r = AE_OK;
    int tries = 0;
    while (tries++ < 300 && (r = next_frame(d)) == AE_OK && f->pk->pos == f->begin) count += f->fr->nb_samples;
    bool good = r == AE_OK && tries < 300 && place(d, f, f->fr->pts, false, &next);
    ff_close(d);
    d->rd.failed = false;
    ae_reader_seek(&d->rd, base);
    r = open_at(d);
    f = d->state;
    int64_t before = good ? next - at - count : 0;
    if (r != AE_OK || !f->sure || before < d->info.rate / 5 || before >= f->end) return r;
    f->zero += before;
    f->later = before;
    f->end -= before;
    d->info.frames = (uint64_t)f->end;
    return r;
}

static ae_result ff_open(ae_decoder *d) {
    uint64_t base = d->rd.pos, origin = base;
    size_t n;
    const uint8_t *h = ae_reader_peek(&d->rd, 4, &n);
    bool wv = n >= 4 && !memcmp(h, "wvpk", 4), ogg = n >= 4 && !memcmp(h, "OggS", 4);
    int64_t time = 0; // the time stated by the last page before the new base
    ae_result r = open_at(d);
    // If the first packet of a WavPack file is broken, start at the next one: each packet states its position. If the
    // first stream of a joined Ogg file has no music left, start at the next stream.
    for (int k = 0; k < 8 && (wv || ogg) && (r == AE_ERR_CORRUPT || r == AE_ERR_UNSUPPORTED || (wv && r == AE_ERR_LIMIT)) && !d->rd.failed
        && d->rd.io.size != AE_UNKNOWN; k++) {
        ff_close(d);
        for (base++;; base += AE_PEEK_MAX - 32) {
            size_t i = 0;
            ae_reader_seek(&d->rd, base);
            h = ae_reader_peek(&d->rd, AE_PEEK_MAX, &n);
            for (; i + 32 <= n; i++) {
                if (wv && h[i] == 'w' && !memcmp(h + i, "wvpk", 4) && h[i + 9] == 4 && (h[i + 25] & 8)) break;
                if (!ogg || h[i] != 'O' || memcmp(h + i, "OggS", 5)) continue;
                if (h[i + 5] & 2) break;
                int64_t t = (int64_t)rd_le64(h + i + 6);
                if (t >= 0 && t / 100 < (int64_t)(d->rd.io.size - origin) * 1000) time = t;
            }
            if (i + 32 <= n) { base += i; break; }
            if (n < AE_PEEK_MAX) return r;
        }
        ae_reader_seek(&d->rd, base);
        r = open_at(d);
    }
    ff *f = d->state;
    if (r == AE_OK && f->recorded && !f->joined && f->number < 0 && f->ready) { r = begin_later(d); f = d->state; }
    if (r == AE_OK && f->cc->codec_id == AV_CODEC_ID_MP3 && is(f, "mp3") && !f->like && d->rd.io.size != AE_UNKNOWN) {
        // Something lies before the first frame. Open again from that frame, or FFmpeg does not read the padding stated
        // in it.
        uint64_t frame = first_frame(&d->rd, base + (uint64_t)(f->begin > 0 ? f->begin : 0));
        if (frame > base) {
            base = frame;
            ff_close(d);
            ae_reader_seek(&d->rd, base);
            r = open_at(d);
            f = d->state;
        }
    }
    if (f) f->origin = origin;
    if (r == AE_OK && ogg && base != origin) { // give silence for the part that is lost
        int64_t lost = time - f->told;
        f->joined = f->lost = true;
        f->sure = f->close = false;
        f->end = INT64_MAX;
        d->info.frames_exact = 0;
        if (lost > 0 && lost <= (int64_t)AE_MAX_GAP_SECONDS * d->info.rate) {
            f->quiet = (uint64_t)lost + f->pad;
            f->shift -= lost;
            if (d->info.frames != AE_UNKNOWN) d->info.frames += (uint64_t)lost;
        }
    }
    return r;
}

// Finds the audio tracks that the header of a Matroska or ASF file declares encrypted; bit n stands for the nth audio
// track. FFmpeg would open them and decode noise.
static uint64_t encrypted_tracks(ae_reader *r) {
    static const uint8_t asf[3][16] = { // Content Encryption, Extended Content Encryption, Advanced Content Encryption
        {0xFB, 0xB3, 0x11, 0x22, 0x23, 0xBD, 0xD2, 0x11, 0xB4, 0xB7, 0x00, 0xA0, 0xC9, 0x55, 0xFC, 0x6E},
        {0x14, 0xE6, 0x8A, 0x29, 0x22, 0x26, 0x17, 0x4C, 0xB9, 0x35, 0xDA, 0xE0, 0x7E, 0xE9, 0x28, 0x9C},
        {0x33, 0x85, 0x05, 0x43, 0x81, 0x69, 0xE6, 0x49, 0x9B, 0x74, 0xAD, 0x12, 0xCB, 0x86, 0xD5, 0x8C}};
    const uint64_t start = r->pos;
    uint64_t found = 0, tracks_end = UINT64_MAX, one = 1; // one: the bit of the current track
    bool locked = false, audio = false;
    size_t n;
    const uint8_t *h = ae_reader_peek(r, 30, &n);
    const bool wma = n >= 30 && !memcmp(h, "\x30\x26\xB2\x75\x8E\x66\xCF\x11", 8), mkv = n >= 30 && !memcmp(h, "\x1A\x45\xDF\xA3", 4);
    uint64_t at = wma ? 30 : 0;
    for (int k = 0; k < 10000 && (wma || mkv) && r->pos + at < tracks_end; k++) {
        if (at + 24 > AE_PEEK_MAX) { // a stream cannot go back, so only its first bytes are searched
            if (r->io.size == AE_UNKNOWN || at > r->io.size) break;
            r->pos += at;
            at = 0;
        }
        h = ae_reader_peek(r, (size_t)at + 24, &n);
        if (n < at + 24) break;
        h += at;
        if (wma) {
            uint64_t size = rd_le64(h + 16);
            for (int i = 0; i < 3; i++) if (!memcmp(h, asf[i], 16)) found = UINT64_MAX;
            if (found || size < 24 || size > INT64_MAX || !memcmp(h, "\x36\x26\xB2\x75", 4)) break; // the data object: the music begins here
            at += size;
            continue;
        }
        // An element of Matroska: its ID and its size. The leading zero bits of each give its length.
        if (h[0] < 16) break;
        int a = __builtin_clz(h[0]) - 23, l = h[a] ? __builtin_clz(h[a]) - 23 : 9;
        if (l > 8) break;
        uint32_t name = rd_be32(h) >> (32 - 8 * a);
        uint64_t size = h[a] & (0xFF >> l), value = 0;
        for (int i = 1; i < l; i++) size = size << 8 | h[a + i];
        for (uint64_t i = 0; i < size && i < 8; i++) value = value << 8 | h[(uint64_t)(a + l) + i];
        at += (uint64_t)(a + l);
        if (name == 0x1F43B675) break; // Cluster: the music
        if (name == 0xAE) { // TrackEntry
            if (audio) { found |= locked ? one : 0; one <<= 1; }
            locked = audio = false;
        }
        if (name == 0x83) audio = value == 2; // TrackType
        // ContentEncryption, or ContentEncodingType 1, which means encryption
        if (name == 0x5035 || (name == 0x5033 && value == 1)) locked = true;
        if (name == 0x1654AE6B) tracks_end = r->pos + at + size; // Tracks
        // Go into Segment, Tracks, TrackEntry, ContentEncodings and ContentEncoding, and past everything else.
        if (name != 0x18538067 && name != 0x1654AE6B && name != 0xAE && name != 0x6D80 && name != 0x6240) at += size;
    }
    r->pos = start;
    return found | (locked && audio ? one : 0);
}

static ae_result open_at(ae_decoder *d) {
    ff *f = calloc(1, sizeof *f);
    if (!f) return AE_ERR_MEMORY;
    d->state = f;
    f->base = d->rd.pos;
    f->prior = AV_NOPTS_VALUE;
    av_log_set_level(AV_LOG_QUIET);
    uint8_t *b = av_malloc(32768);
    if (!b) return AE_ERR_MEMORY;
    f->io = avio_alloc_context(b, 32768, 0, d, io_read, NULL, io_seek);
    if (!f->io) { av_free(b); return AE_ERR_MEMORY; }
    if (d->rd.io.size == AE_UNKNOWN) f->io->seekable = 0; // a stream: FFmpeg must not look at its end while opening
    f->fc = avformat_alloc_context();
    f->pk = av_packet_alloc();
    f->pk2 = av_packet_alloc();
    f->fr = av_frame_alloc();
    if (!f->fc || !f->pk || !f->pk2 || !f->fr) return AE_ERR_MEMORY;
    f->fc->pb = f->io;
    f->fc->flags |= AVFMT_FLAG_CUSTOM_IO;
    f->fc->io_open = no_open;
    f->fc->error_recognition = AV_EF_CRCCHECK;
    f->fc->protocol_whitelist = av_strdup("");
    size_t got;
    const uint8_t *h = ae_reader_peek(&d->rd, 16, &got);
    // Limit the probing of WAV and AIFF, or FFmpeg reads almost 1 MB before the first sound.
    if (got >= 4 && (!memcmp(h, "RIFF", 4) || !memcmp(h, "RF64", 4) || !memcmp(h, "FORM", 4))) {
        f->fc->max_ts_probe = f->fc->max_probe_packets = 4;
        // But if the file begins with silence, probe beyond it: DTS or AC-3 may follow, which would be heard as loud
        // noise if it is not recognised.
        uint64_t at = d->rd.pos, zero = at + 4096;
        for (bool silent = true; silent && zero - at < (d->rd.io.size == AE_UNKNOWN ? 8192u : 4u << 20);) {
            size_t n, i = 0;
            if (d->rd.io.size != AE_UNKNOWN) ae_reader_seek(&d->rd, zero);
            const uint8_t *x = ae_reader_peek(&d->rd, AE_PEEK_MAX, &n);
            if (d->rd.io.size == AE_UNKNOWN) i = 4096;
            size_t from = i;
            while (i < n && !x[i]) i++;
            silent = n > from && i == n;
            zero += i - from;
        }
        if (d->rd.io.size != AE_UNKNOWN) { ae_reader_seek(&d->rd, at); d->rd.failed = false; }
        h = ae_reader_peek(&d->rd, 16, &got);
        if (zero - at > 8192) f->fc->max_probe_packets = d->rd.io.size == AE_UNKNOWN ? 100 : (int)((zero - at) / 1024) + 64;
    }
    // If a file starts like a known format but cannot be opened, it is damaged, not of an unknown format.
    bool known = got >= 12 && (!memcmp(h, "OggS", 4) || !memcmp(h, "wvpk", 4) || !memcmp(h, "fLaC", 4) || !memcmp(h, "RIFF", 4) || !memcmp(h, "FORM", 4)
        || !memcmp(h, "caff", 4) || !memcmp(h, "DSD ", 4)
        || !memcmp(h, "FRM8", 4) || !memcmp(h + 4, "ftyp", 4) || !memcmp(h, "\x1A\x45\xDF\xA3", 4) || !memcmp(h, "MAC ", 4) || !memcmp(h, "TTA1", 4));
    { // MP3: read the length that LAME writes into the first frame now, because a stream cannot be read again
        size_t have;
        const uint8_t *x = ae_reader_peek(&d->rd, 2048, &have);
        int own = mp3_length(x, (int)have), low = have > 1 && (x[1] >> 3 & 3) != 3;
        for (int at = 4; own > 0 && at + 144 <= own && at + 144 <= (int)have && at < 64; at++)
            if ((!memcmp(x + at, "Xing", 4) || !memcmp(x + at, "Info", 4)) && (x[at + 7] & 15) == 15) {
                if (x[at + 120]) f->music = (int64_t)rd_be32(x + at + 8) * (low ? 576 : 1152) - (x[at + 141] << 4 | x[at + 142] >> 4)
                    - ((x[at + 142] & 15) << 8 | x[at + 143]);
                break;
            }
        bool adts = have > 1 && x[0] == 0xFF && (x[1] & 0xF6) == 0xF0;
        if ((own > 0 || adts) && d->rd.io.size != AE_UNKNOWN) f->stop = before_tags(&d->rd);
        h = ae_reader_peek(&d->rd, 80, &got);
    }
    if (got >= 24 && !memcmp(h, "MP+", 3) && (h[3] & 15) == 7) { // Musepack 7 states its packets, and how much of the last one is music
        uint32_t packets = rd_le32(h + 4), last = rd_le32(h + 20);
        bool gapless = last >> 31;
        last = last >> 20 & 2047;
        if (!last || last > 1152) last = 1152;
        f->front = MPC_DELAY;
        f->exact = (int64_t)packets * 1152 - (gapless ? 1152 - last : MPC_DELAY);
        if (gapless && last + MPC_DELAY > 1152 && packets < 1 << 24) { // the end of the music is in one more packet, which the header does not count
            uint32_t more = packets + 1;
            f->fix[0].at = f->base + 4;
            memcpy(f->fix[0].b, (uint8_t[4]){(uint8_t)more, (uint8_t)(more >> 8), (uint8_t)(more >> 16), (uint8_t)(more >> 24)}, 4);
            memcpy(f->fix[0].b + 4, h + 8, 4);
            f->fixes = 1;
        }
    } else if (got >= 48 && !memcmp(h, "MPCKSH", 6)) { // Musepack 8 states its length directly, in numbers with 7 bits per byte
        uint64_t v[3] = {0}; // the size of this packet, all samples, samples of silence before the music
        const uint8_t *x = h + 6;
        for (int k = 0; k < 3; k++) { do v[k] = v[k] << 7 | (*x & 127); while (*x++ & 128 && x < h + 34); if (!k) x += 5; }
        if (v[1] < 1ull << 40 && v[2] < v[1] && v[2] < 1 << 24) { f->front = MPC_DELAY + (uint32_t)v[2]; f->exact = (int64_t)(v[1] - v[2]); }
    } else if (got >= 80 && !memcmp(h, "DSD ", 4) && rd_le64(h + 64) < 1ull << 50) f->exact = (int64_t)(rd_le64(h + 64) / 8);
    if (got >= 12 && !memcmp(h + 4, "ftyp", 4) && d->rd.io.size != AE_UNKNOWN) mend_fragments(d, f);
    const uint64_t encrypted = encrypted_tracks(&d->rd);
    if (avformat_open_input(&f->fc, "", NULL, NULL) < 0) return d->rd.failed ? AE_ERR_IO : known ? AE_ERR_CORRUPT : AE_ERR_FORMAT; // this frees fc
    // Hide pictures and video. FFmpeg would read past seconds of music only to learn the format of a cover.
    for (unsigned k = 0; k < f->fc->nb_streams; k++) if (f->fc->streams[k]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
        f->fc->streams[k]->codecpar->codec_type = AVMEDIA_TYPE_ATTACHMENT;
        f->fc->streams[k]->discard = AVDISCARD_ALL;
    }
    if (avformat_find_stream_info(f->fc, NULL) < 0) return AE_ERR_UNSUPPORTED;
    int i = av_find_best_stream(f->fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (i < 0) return AE_ERR_UNSUPPORTED;
    f->st = f->fc->streams[i];
    uint32_t tag = f->st->codecpar->codec_tag;
    if (tag == MKTAG('d', 'r', 'm', 's') || tag == MKTAG('a', 'a', 'v', 'd')) return AE_ERR_UNSUPPORTED; // encrypted: iTunes, Audible
    int others = 0, before = 0;
    for (int k = 0; k < i; k++) before += f->fc->streams[k]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
    if (before < 64 && encrypted >> before & 1) return AE_ERR_UNSUPPORTED;
    for (unsigned k = 0; k < f->fc->nb_streams; k++) if ((int)k != i) {
        f->fc->streams[k]->discard = AVDISCARD_ALL;
        others += !(f->fc->streams[k]->disposition & AV_DISPOSITION_ATTACHED_PIC);
    }
    f->tb = f->st->time_base;
    ae_result r = open_codec(f);
    if (r != AE_OK) return r;
    d->info.rate = f->st->codecpar->sample_rate > 0 ? (uint32_t)f->st->codecpar->sample_rate : 44100;

    // The first packet shows where time begins, and the first frame shows the real format: AAC may turn out to have
    // twice the stated rate.
    int64_t first = AV_NOPTS_VALUE, pad = 0, first_byte = 0;
    bool empty = false;
    for (int k = 0; k < 500; k++) {
        r = next_frame(d);
        if (first == AV_NOPTS_VALUE && f->pk->data) {
            first = f->pk->pts != AV_NOPTS_VALUE ? f->pk->pts : f->pk->dts;
            pad = f->take_first;
            first_byte = f->pk->pos;
            if (first != AV_NOPTS_VALUE && first_byte >= 0 && f->pk->duration > 0 && f->pk->size >= 7
                && ((is(f, "mp3") && f->cc->codec_id == AV_CODEC_ID_MP3) || (is(f, "aac") && f->cc->codec_id == AV_CODEC_ID_AAC))) {
                f->step_like = rd_be32(f->pk->data) & (is(f, "mp3") ? 0xFFFE0C00 : 0xFFFFFDC0);
                if (step_length(f, f->pk->data) == f->pk->size) f->step = f->pk->duration;
            }
        }
        if (r != AE_ERR_CORRUPT) break;
        f->lost = true;
    }
    bool said = f->st->duration > 0 || f->fc->duration > 0; // the file claims to have music
    // A valid file without any music.
    if (r == AE_END && !f->lost && !said && f->cc->sample_rate > 0 && f->cc->ch_layout.nb_channels > 0 && f->st->nb_frames == 0
        && f->cc->sample_fmt != AV_SAMPLE_FMT_NONE) {
        f->fr->sample_rate = f->cc->sample_rate;
        f->fr->format = f->cc->sample_fmt;
        f->fr->ch_layout.nb_channels = f->cc->ch_layout.nb_channels;
        f->fr->nb_samples = 1;
        empty = true;
    } else if (r == AE_END && f->st->codecpar->sample_rate > 0 && f->st->codecpar->ch_layout.nb_channels > 0 && (said || is(f, "ogg"))) {
        f->lost = true;
        enum AVSampleFormat s = (enum AVSampleFormat)(f->cc->sample_fmt != AV_SAMPLE_FMT_NONE ? (int)f->cc->sample_fmt : f->st->codecpar->format);
        f->fr->format = s != AV_SAMPLE_FMT_NONE ? s : AV_SAMPLE_FMT_FLT;
        f->fr->sample_rate = f->st->codecpar->sample_rate;
        f->fr->ch_layout.nb_channels = f->st->codecpar->ch_layout.nb_channels;
        f->fr->nb_samples = 1024;
        first = 0;
        f->mute = true;
    } else if (r != AE_OK) return r == AE_END ? AE_ERR_CORRUPT : r;
    AVFrame *a = f->fr;
    if (a->sample_rate < 1 || a->ch_layout.nb_channels < 1 || a->nb_samples < 1) return AE_ERR_CORRUPT;
    if (a->ch_layout.nb_channels > AE_MAX_CHANNELS || a->sample_rate < AE_MIN_RATE || a->sample_rate > AE_MAX_RATE) return AE_ERR_LIMIT;
    if (f->cc->codec_id == AV_CODEC_ID_VORBIS && !pad) pad = a->nb_samples; // its first packet gives no sound
    f->number_zero = f->lost ? 0 : f->number;
    f->lost = false;
    ae_info *o = &d->info;
    const AVCodecDescriptor *desc = avcodec_descriptor_get(f->cc->codec_id);
    enum AVSampleFormat s = av_get_packed_sample_fmt((enum AVSampleFormat)a->format);
    uint32_t was = o->rate;
    *o = (ae_info){.codec = codec_of(f->cc->codec_id), .rate = (uint32_t)a->sample_rate, .channels = (uint32_t)a->ch_layout.nb_channels, .frames = AE_UNKNOWN};
    bool hybrid = false;
    if (o->codec == AE_CODEC_WAVPACK && f->pk->size >= 32 && !memcmp(f->pk->data, "wvpk", 4)) { // WavPack is also used for lossy music and for DSD
        uint32_t flags = rd_le32(f->pk->data + 24);
        hybrid = flags & 8; // hybrid: this file holds only the lossy part
        if (flags >> 31) o->codec = AE_CODEC_DSD;
    }
    o->lossless = desc && (desc->props & AV_CODEC_PROP_LOSSLESS) && (o->codec == AE_CODEC_WAVPACK ? !hybrid : !(desc->props & AV_CODEC_PROP_LOSSY))
        && o->codec != AE_CODEC_DSD;
    o->is_float = s == AV_SAMPLE_FMT_FLT || s == AV_SAMPLE_FMT_DBL;
    int raw = f->cc->bits_per_raw_sample, width = av_get_bytes_per_sample(s) * 8;
    if (f->cc->codec_id == AV_CODEC_ID_PCM_S24LE || f->cc->codec_id == AV_CODEC_ID_PCM_S24BE) raw = 24;
    o->bits = o->codec == AE_CODEC_DSD ? 1 : o->lossless ? (uint32_t)(raw > 0 && raw <= width ? raw : width) : 0;
    o->native = s == AV_SAMPLE_FMT_DBL ? AE_F64 : s == AV_SAMPLE_FMT_FLT ? AE_F32 : o->bits && o->bits <= 16 ? AE_S16
        : o->bits && o->bits <= 24 ? AE_S24 : width <= 16 ? AE_S16 : AE_S32;
    d->kind = kind_of(s);
    if (s != AV_SAMPLE_FMT_U8 && s != AV_SAMPLE_FMT_S16 && s != AV_SAMPLE_FMT_S32 && s != AV_SAMPLE_FMT_FLT && s != AV_SAMPLE_FMT_DBL)
        return AE_ERR_UNSUPPORTED;

    f->usual = (uint32_t)a->nb_samples;
    f->zero = first == AV_NOPTS_VALUE || (is(f, "wv") && d->rd.io.size != AE_UNKNOWN) ? 0 : first; // WavPack time stamps count from the start of the music
    f->pad = (uint32_t)(o->rate > was && pad ? pad * (o->rate / was) : pad); // the padding was counted at the rate in the header
    // For raw packets without a container, FFmpeg adds up the packet lengths, each rounded down to 1/90000 s. At 44.1
    // kHz that would lose 2 of every 1,000 samples, so use a unit in which a packet has its exact length.
    if (f->pk->duration > 0 && (is(f, "ac3") || is(f, "eac3") || is(f, "dts") || is(f, "mlp") || is(f, "truehd"))
        && f->pk->duration < INT32_MAX / (int64_t)o->rate && llabs(samples(d, f->pk->duration, f->tb) - (int64_t)f->usual) <= 1)
        f->tb = (AVRational){(int)f->usual, (int)(f->pk->duration * (int64_t)o->rate)};
    f->loose = (uint32_t)av_rescale_rnd(f->tb.num, o->rate, f->tb.den, AV_ROUND_UP) + 1;
    if (f->loose <= 2) f->loose = 1;
    f->begin = first_byte;
    f->counted = is(f, "mp3") || is(f, "aac") || is(f, "ac3") || is(f, "eac3") || is(f, "dts") || is(f, "loas");
    if (is(f, "ogg")) {
        look_at_ogg(d, f, first_byte);
        const uint8_t *x = f->st->codecpar->extradata;
        // From the header, so that it is known even if the first packet, which states it too, is lost.
        if (f->cc->codec_id == AV_CODEC_ID_OPUS && f->st->codecpar->extradata_size >= 19) f->told = f->pad = rd_le16(x + 10);
        // The length in STREAMINFO; 0: not known.
        if (f->cc->codec_id == AV_CODEC_ID_FLAC && f->st->codecpar->extradata_size >= 34) f->music = (int64_t)(x[13] & 15) << 32 | rd_be32(x + 14);
        if (f->lost_start) { f->zero = -(int64_t)f->pad; f->number_zero = 0; }
    } else if (d->rd.io.size != AE_UNKNOWN && f->number_zero > 0 && f->number_zero < (int64_t)AE_MAX_GAP_SECONDS * o->rate) f->number_zero = 0;
    if (f->cc->codec_id == AV_CODEC_ID_MP3 && is(f, "mp3") && d->rd.io.size != AE_UNKNOWN) { // the first frame of an MP3 file may state how many frames follow
        uint64_t back = d->rd.pos;
        size_t have;
        ae_reader_seek(&d->rd, f->base);
        const uint8_t *x = ae_reader_peek(&d->rd, 2048, &have);
        int n = (int)have, own = mp3_length(x, n), at = 0;
        f->like = own ? rd_be32(x) & 0xFFFE0C00 : 0;
        for (int i_1 = 4; own > 0 && i_1 + 12 <= own && i_1 + 12 <= n && i_1 < 64; i_1++)
            if ((!memcmp(x + i_1, "Xing", 4) || !memcmp(x + i_1, "Info", 4)) && (x[i_1 + 7] & 1)) {
                at = i_1;
                break;
            }
        if (at) {
            f->total = (int64_t)rd_be32(x + at + 8);
            if (first_byte > own) { // the first frames with music are broken
                int64_t number = mp3_number(d, f, first_byte);
                if (number < 0) number = (int64_t)((double)(first_byte - own) / (f->mean > 1 ? f->mean : 400) + 0.5);
                if (number > 0 && number * f->usual < (int64_t)AE_MAX_GAP_SECONDS * o->rate) f->shift = -number * f->usual;
            }
        }
        d->rd.failed = false;
        ae_reader_seek(&d->rd, back);
    }
    if (f->cc->codec_id == AV_CODEC_ID_MP3 && is(f, "mp3") && !f->pad && d->rd.io.size != AE_UNKNOWN) {
        uint64_t v[3];
        if (itunes_says(&d->rd, f->base, v)) { // believed if it fits the file. The 529 samples that a decoder adds are not in it
            int64_t all = (int64_t)(v[0] + v[1] + v[2]), rough = f->fc->duration > 0 ? av_rescale(f->fc->duration, o->rate, AV_TIME_BASE) : 0;
            if (f->total ? all == f->total * f->usual : llabs(all - rough) < all / 100 + 4 * f->usual) {
                f->front = (uint32_t)v[0] + 529;
                f->exact = (int64_t)v[2];
            }
        }
    }
    if (f->front) f->pad = f->front;
    if (is(f, "iff") && d->rd.io.size != AE_UNKNOWN && first_byte >= 12 && o->codec == AE_CODEC_DSD && f->cc->codec_id != AV_CODEC_ID_DST) {
        uint64_t back = d->rd.pos; // DFF: the size of the chunk with the music
        size_t have;
        ae_reader_seek(&d->rd, f->base + (uint64_t)first_byte - 12);
        const uint8_t *x = ae_reader_peek(&d->rd, 12, &have);
        if (have >= 12 && !memcmp(x, "DSD ", 4) && rd_be64(x + 4) < 1ull << 50) f->exact = (int64_t)(rd_be64(x + 4) / o->channels);
        d->rd.failed = false;
        ae_reader_seek(&d->rd, back);
    }
    if ((is(f, "wav") || is(f, "w64")) && f->usual) {
        uint32_t room = f->usual * 4, all = (uint32_t)f->pk->size, one = f->st->codecpar->block_align > 0 ? (uint32_t)f->st->codecpar->block_align : 0;
        // Packed: AC-3 or DTS in the place of 16-bit stereo samples, as on a CD.
        bool packed = is(f, "wav") && (f->cc->codec_id == AV_CODEC_ID_AC3 || f->cc->codec_id == AV_CODEC_ID_DTS);
        if (packed && f->pk->size != (int)room) {
            size_t have;
            uint64_t back = d->rd.pos;
            ae_reader_seek(&d->rd, f->base + (uint64_t)first_byte);
            const uint8_t *x = ae_reader_peek(&d->rd, 4, &have);
            packed = have >= 4 && !memcmp(x, "\x72\xF8\x1F\x4E", 4);
            d->rd.failed = false;
            ae_reader_seek(&d->rd, back);
        }
        if (packed && same_start(&d->rd, f->base + (uint64_t)first_byte, f->base + (uint64_t)first_byte + room)) f->slot = room;
        f->full = f->slot && f->cc->codec_id == AV_CODEC_ID_DTS && all == room;
        int64_t start = f->slot ? (int64_t)(wav_music(&d->rd, f->base) - f->base) : 0, quiet = first_byte - start;
        if (start > 0 && quiet >= 4 && quiet < (int64_t)AE_MAX_GAP_SECONDS * 4 * 4 * o->rate && (int64_t)f->tb.num * o->rate == f->tb.den) {
            f->pause = quiet / 4;
            f->zero -= f->pause;
            f->begin -= f->pause * 4;
        }
        // ADPCM: FFmpeg derives the time from the bytes per second, which the header rounds. Counting blocks is exact.
        if (f->cc->codec_id >= AV_CODEC_ID_ADPCM_IMA_QT && f->cc->codec_id < AV_CODEC_ID_AMR_NB && one && all && all % one == 0 && f->pk->duration > 0 &&
            f->pk->duration % (all / one) == 0) {
            f->block = one;
            f->per_block = (uint32_t)(f->pk->duration / (all / one));
        }
    }
    learn_codec(d, f);
    if (f->late || f->cc->codec_id == AV_CODEC_ID_WMAPRO || f->cc->codec_id == AV_CODEC_ID_WMALOSSLESS) f->loose = 3 * wma_frame(f, o->rate);
    // The first packet of Vorbis has no sound, but in Matroska it may take up time. The time stamps are not exact, so
    // round that to the grain.
    if (f->cc->codec_id == AV_CODEC_ID_VORBIS && is(f, "matroska,webm") && a->pts != AV_NOPTS_VALUE && first != AV_NOPTS_VALUE) {
        int64_t skew = samples(d, a->pts - first, f->tb);
        f->lean = first < 0 ? samples(d, first, f->tb) + (int64_t)f->pad : 0;
        if (llabs(f->lean) > f->loose) f->lean = 0;
        if (skew > 0 && skew <= 8192) f->skew = (skew + f->grain / 2) / f->grain * f->grain;
        f->learn = f->loose > 1 && !f->mute;
    }
    f->pos = -(int64_t)f->pad;
    f->end = INT64_MAX;
    f->ready = !empty && !f->mute;
    f->quiet = (uint64_t)f->pause;
    if (empty) { f->end = 0; f->sure = true; o->frames = 0; o->frames_exact = 1; f->whole = true; return AE_OK; }

    // The length.
    int64_t len = AV_NOPTS_VALUE;
    if (f->fc->duration_estimation_method != AVFMT_DURATION_FROM_BITRATE && f->st->duration != AV_NOPTS_VALUE)
        len = samples(d, f->st->duration, f->st->time_base);
    if (is(f, "ogg") && !f->joined && f->last_time > 0) len = f->last_time; // even if that page or the first one is broken
    else if (is(f, "ogg") && !f->joined && f->music > 0) len = f->music; // the last page is missing
    // In a fragmented MP4 that cannot be searched, only the length of the first fragment is known.
    if (d->rd.io.size == AE_UNKNOWN && !strncmp(f->fc->iformat->name, "mov", 3)) len = AV_NOPTS_VALUE;
    if (is(f, "mp3") && d->rd.io.size == AE_UNKNOWN && f->music > 0) { len = f->music; f->fc->duration_estimation_method = AVFMT_DURATION_FROM_STREAM; }
    f->sure = len > 0 && !f->joined && f->loose == 1 && !is(f, "mpegts") &&
        !(is(f, "wav") && !f->slot && (f->cc->codec_id == AV_CODEC_ID_AC3 || f->cc->codec_id == AV_CODEC_ID_EAC3 || f->cc->codec_id == AV_CODEC_ID_DTS)) &&
        !(is(f, "mp3") && f->fc->duration_estimation_method != AVFMT_DURATION_FROM_STREAM);
    if (len > 0) len -= f->told; // the length in an Ogg file includes it
    // A recording that begins in the middle of a stream.
    if (is(f, "ogg") && !f->joined && !f->lost_start && f->zero > 0 && len > f->zero && len - f->zero > f->pad) len -= f->zero + f->pad;
    if (f->recorded && !f->joined && f->number_zero > 0 && len > f->number_zero) len -= f->number_zero;
    bool mov = !strncmp(f->fc->iformat->name, "mov", 3);
    if (mov && len > 0 && (f->fragments ? f->index <= 0 : first == 0)) len -= f->pad;
    if (mov && f->index > 0 && f->index < 1ll << 40 && f->scale && o->rate % f->scale == 0) f->exact = f->index * (o->rate / f->scale);
    if (f->exact > 0) { len = f->exact; f->sure = true; }
    if (!f->sure && f->fc->duration != AV_NOPTS_VALUE) {
        len = av_rescale(f->fc->duration, o->rate, AV_TIME_BASE);
        f->close = !others && f->fc->duration_estimation_method != AVFMT_DURATION_FROM_BITRATE && !is(f, "mpegts");
    }
    bool webm_opus = f->close && f->cc->codec_id == AV_CODEC_ID_OPUS && is(f, "matroska,webm");
    if (webm_opus) { len -= f->pad; f->tight = true; } // the stated length includes the padding
    // If the file was cut out of a longer one, the length also includes the time before the first packet.
    if (f->close && len > 0 && (is(f, "matroska,webm") || is(f, "asf"))) {
        int64_t late = samples(d, f->zero, f->tb);
        if (late < 1ll << 40 && late > -(1ll << 40) && (late += f->lean + f->pad + f->skew) > f->loose) len -= late;
    }
    if (len > 0) o->frames = (uint64_t)len;
    o->frames_exact = f->sure;
    if (f->sure) f->end = len;
    f->whole = true;
    return AE_OK;
}

// Gives n samples of silence for music that was lost, and counts those after `from` as damaged.
static void give_silence(ae_decoder *d, ff *f, ae_block *b, uint64_t n) {
    int64_t from = f->pos;
    ae_block_silence(b, d->info.channels, (size_t)n);
    f->pos += (int64_t)n;
    if (f->pos > f->from) d->damaged += (uint64_t)(f->pos - (from > f->from ? from : f->from));
}

// Checks a time stamp that jumps. Matroska has no checksums for its packets, so one wrong bit can move a packet by
// seconds. at: where its time stamp puts the packet. n: its samples. True if the time stamp is wrong: the next packet
// lies where it would if this one simply followed the last.
static bool misplaced(ae_decoder *d, ff *f, int64_t at, int64_t n) {
    if (!is(f, "matroska,webm") || f->draining || f->pk->pts == AV_NOPTS_VALUE) return false;
    for (int k = 0; k < 100 && !f->held; k++) {
        if (av_read_frame(f->fc, f->pk2) < 0) return false;
        f->held = f->pk2->stream_index == f->st->index;
        if (!f->held) av_packet_unref(f->pk2);
    }
    if (!f->held || f->pk2->pts == AV_NOPTS_VALUE) return false;
    int64_t off = at + samples(d, f->pk2->pts - f->pk->pts, f->tb) - (f->pos + n);
    return off >= -2 * (int64_t)f->loose && off <= 2 * (int64_t)f->loose;
}

static ae_result ff_decode(ae_decoder *d, ae_block *b) {
    ff *f = d->state;
    if (f && f->whole && d->rd.failed) { // reading failed before, perhaps because of a lost connection: try again
        d->rd.failed = false;
        f->io->eof_reached = f->io->error = 0;
    }
    uint32_t ch = d->info.channels;
    const int64_t most = (int64_t)AE_MAX_GAP_SECONDS * d->info.rate;
    if (!f || !f->whole) return AE_ERR_IO; // a seek had to open the file again and failed
    for (int tries = 0; tries < 1000000; tries++) {
        if (f->pos >= f->end) {
            if (f->cut) { f->cut = false; d->damaged += f->usual; }
            return AE_END;
        }
        if (f->quiet) {
            uint64_t n = f->quiet < 65536 ? f->quiet : 65536;
            uint64_t left = (uint64_t)f->end - (uint64_t)f->pos; // unsigned: end may be INT64_MAX while pos is below 0
            if (n > left) n = left;
            if (f->pos < 0) { n = n < (uint64_t)-f->pos ? n : (uint64_t)-f->pos; f->pos += (int64_t)n; f->quiet -= n; continue; }
            if (f->pos < f->pause) { // real silence of the file: no damage, and nothing for ae_conceal to hide
                static const float quiet[4096];
                if (n > 4096) n = 4096;
                f->quiet -= n;
                f->pos += (int64_t)n;
                *b = (ae_block){.kind = AE_KIND_S32, .frames = (size_t)n, .stride = 1};
                for (uint32_t c = 0; c < ch; c++) b->ch[c] = quiet;
                return AE_OK;
            }
            f->quiet -= n;
            give_silence(d, f, b, n);
            return AE_OK;
        }
        if (!f->ready) {
            ae_result r = next_frame(d);
            if (r == AE_ERR_CORRUPT) { // the time of the next packet shows how much is missing; without times, assume one packet
                f->settle = f->overlap;
                f->lost = true;
                if (f->pk->pts == AV_NOPTS_VALUE) f->quiet = f->take_length > 0 ? (uint64_t)f->take_length : f->usual;
                continue;
            }
            if (r == AE_END) {
                // The file stops before the stated end: fill a short rest with silence.
                int64_t length = f->sure ? f->end : f->close && d->info.frames != AE_UNKNOWN ? (int64_t)d->info.frames : 0, rest = length - f->pos;
                if (f->joined && f->last_time > 0) { rest = f->last_time - f->told - (f->pos + (f->relink ? -f->link : f->shift)); f->trimmed = false; }
                f->lost |= f->cut;
                if (!f->trimmed && rest > (f->sure || f->joined ? 0 : d->info.lossless || f->tight ? 2 * (int64_t)f->loose : d->info.rate / 50)
                    && (f->pos > 0 || f->mute)) {
                    f->trimmed = true;
                    f->joined = f->cut = false;
                    if (rest <= most) { f->quiet = (uint64_t)rest; continue; }
                    f->lost = true;
                }
                if (f->lost) { d->damaged += f->usual; f->lost = false; }
                return AE_END;
            }
            if (r != AE_OK) return r;
        }
        if (f->fresh) { // the stream before a joined one may have lost its last page: fill that up
            f->fresh = false;
            uint64_t begin;
            int64_t end = is(f, "ogg") ? link_end(d, f, f->pk->pos, &begin) : -1, rest = end < 0 ? 0 : end - f->told - (f->pos + f->shift);
            if (rest > 0 && rest <= most) { f->quiet = (uint64_t)rest; f->link = f->pos + rest; f->shift -= rest; f->ready = true; continue; }
        }
        f->ready = false;
        AVFrame *a = f->fr;
        int64_t n = a->nb_samples, at = f->pos, skip = 0;
        if (n <= 0) continue;
        enum AVSampleFormat s = av_get_packed_sample_fmt((enum AVSampleFormat)a->format);
        ae_kind kind = kind_of(s);
        bool whole = kind == AE_KIND_S16 || kind == AE_KIND_S32, was_whole = d->kind == AE_KIND_S16 || d->kind == AE_KIND_S32;
        // Cut the padding at the end. The last packet of ALAC is already short. If the exact length is known, that does
        // the cutting instead: FFmpeg cuts too much when an Ogg file is a single page, and in the wrong place when MP3
        // frames are missing.
        bool own = (f->cc->codec_id == AV_CODEC_ID_ALAC && n < f->usual) || f->sure;
        int64_t keep = n - (own ? 0 : f->take_last);
        bool mov = !strncmp(f->fc->iformat->name, "mov", 3), wrong = false;
        if (mov && f->take_length > 0 && f->take_length != n && f->loose == 1) {
            // The tables of MP4 state the length of each packet. The last one is cut to it. In the middle, a packet
            // with another length is broken.
            if (f->take_length < keep) keep = f->take_length;
            wrong = f->sure && f->pos + (n > f->take_length ? n : f->take_length) + f->usual < f->end;
        }
        if (keep < n) f->over = n - (keep > 0 ? keep : 0);
        f->trimmed = keep < n;
        f->take_last = 0;
        if (keep <= 0) continue;
        n = keep;
        if (f->drop) { f->drop = false; f->over += f->take_length; continue; }
        if (f->take_first && f->pos > 0) skip = f->take_first; // padding in the middle: another file was joined
        f->take_first = 0;
        if (place(d, f, a->pts, false, &at)) {
            int64_t off = at + skip - f->pos;
            if (f->learn && !f->shift && !f->relink) learn_lean(f, off); else f->learn = false;
            if (f->relink) { // the first page of a new stream still continues the old times; then its own start at 0
                int64_t d0 = at - f->pos, d1 = d0 - f->over, d2 = off;
                if ((d0 >= -(int64_t)f->loose && d0 <= f->loose) || (d1 >= -(int64_t)f->loose && d1 <= f->loose)
                    || (d2 >= -(int64_t)f->loose && d2 <= f->loose)) {
                    f->shift += off;
                    off = 0;
                    f->over = 0;
                }
                else { off = at + f->shift + f->link - f->pos; at = f->pos + off; f->shift = -f->link; f->relink = false; skip = 0; }
            }
            if ((off > f->loose || off < -(int64_t)f->loose) && misplaced(d, f, at + skip, n - skip)) off = 0;
            // After one wrong time stamp, the next may be right again if judged by the shift from before the jump.
            int64_t old = off + f->shift - f->before;
            if (f->jumped && (off > f->loose || off < -(int64_t)f->loose) && old >= -(int64_t)f->loose && old <= most) {
                at += old - off;
                off = old;
                f->shift = f->before;
            }
            // Time stamps may drift slowly, as in files converted from others with rounded times. Follow the drift: a
            // lost packet would leave a larger hole.
            if (f->loose > 1 && !own && d->info.codec != AE_CODEC_PCM && f->cc->codec_id != AV_CODEC_ID_VORBIS &&
                (off > f->loose || off < -(int64_t)f->loose) && llabs(off) < f->usual / 2) {
                f->shift += off;
                off = 0;
            }
            f->jumped = false;
            int64_t limit = f->sure ? f->end : f->close && d->info.frames != AE_UNKNOWN ? (int64_t)d->info.frames + d->info.rate / 50 : INT64_MAX;
            if (off > f->loose && off <= most && at < limit) { // a hole
                f->settle = f->overlap;
                f->quiet = (uint64_t)off;
                f->ready = true;
                continue;
            }
            if (off > f->loose || off < -(int64_t)d->info.rate / 10) { // the time stamps jump, but the music goes on
                f->before = f->shift;
                f->jumped = true;
                f->shift += off;
            } else if (off < -(int64_t)f->loose) skip = -off + skip; // already given out
        }
        if (skip >= n) continue;
        bool bad = wrong || f->hole || f->settle || a->decode_error_flags || (a->flags & AV_FRAME_FLAG_CORRUPT) || (uint32_t)a->ch_layout.nb_channels != ch
            || (uint32_t)a->sample_rate != d->info.rate || (kind != d->kind && !(whole && was_whole));
        f->settle = false;
        f->lost = false;
        if (f->pos < 0) { int64_t k = -f->pos < n - skip ? -f->pos : n - skip; f->pos += k; skip += k; if (skip >= n) continue; } // padding
        n -= skip;
        if (n > f->end - f->pos) n = f->end - f->pos;
        if (bad) { give_silence(d, f, b, (uint64_t)n); return AE_OK; }
        f->pos += n;
        bool planar = av_sample_fmt_is_planar((enum AVSampleFormat)a->format);
        size_t size = (size_t)av_get_bytes_per_sample(s);
        *b = (ae_block){.kind = kind, .frames = (size_t)n, .stride = planar ? 1 : ch};
        for (uint32_t c = 0; c < ch; c++) b->ch[c] = planar ? a->extended_data[c] + (size_t)skip * size : a->data[0] + ((size_t)skip * ch + c) * size;
        if (size == 1) { // the rest of the library has no 8-bit samples
            size_t all = (size_t)n * ch;
            if (all > f->room) { free(f->buf); f->buf = malloc(all * sizeof(int16_t)); f->room = f->buf ? all : 0; if (!f->buf) return AE_ERR_MEMORY; }
            for (uint32_t c = 0; c < ch; c++) {
                int16_t *to = planar ? f->buf + c * (size_t)n : f->buf + c;
                for (size_t i = 0; i < (size_t)n; i++) to[i * b->stride] = (int16_t)((((const uint8_t *)b->ch[c])[i * b->stride] - 128) * 256);
                b->ch[c] = to;
            }
        }
        return AE_OK;
    }
    return AE_ERR_CORRUPT;
}

static void restart(ae_decoder *d, ff *f) {
    avcodec_flush_buffers(f->cc);
    av_packet_unref(f->pk);
    av_packet_unref(f->pk2);
    f->held = false;
    f->prior = AV_NOPTS_VALUE;
    memset(f->still, 0, sizeof f->still);
    f->draining = f->ready = f->settle = f->lost = f->trimmed = false;
    f->quiet = 0;
    f->next_byte = f->later = 0;
    d->rd.failed = false;
}

static void ff_close(ae_decoder *d) {
    ff *f = d->state;
    if (!f) return;
    avcodec_free_context(&f->cc);
    if (f->fc) avformat_close_input(&f->fc);
    if (f->io) { av_freep(&f->io->buffer); avio_context_free(&f->io); }
    av_packet_free(&f->pk);
    av_packet_free(&f->pk2);
    av_frame_free(&f->fr);
    free(f->buf);
    free(f->steps);
    free(f);
    d->state = NULL;
}

// Seeks in MP3 and ADTS files by packet headers alone. These files have no index, so FFmpeg would read, copy and parse
// every packet up to the target: half a second or more on an old phone for an hour of music. This works as long as the
// packets follow each other without a gap. It goes where FFmpeg would go, to the last packet that starts no later than
// `time`. Also seeks in WAV files with compressed music, whose packets have a fixed distance. False: FFmpeg must do the
// seek.
#define STEPS 64 // the place of every 64th packet is remembered
static bool step_to(ae_decoder *d, ff *f, int64_t time) {
    ae_reader *r = &d->rd;
    if (f->slot && time >= f->zero) {
        int64_t n = samples(d, time - f->zero, f->tb) / f->usual, there = f->begin + n * f->slot;
        uint8_t first[4];
        uint64_t back = r->pos;
        size_t m, k = 0;
        ae_reader_seek(r, f->base + (uint64_t)(f->begin + f->pause * 4));
        const uint8_t *h = ae_reader_peek(r, 4, &m);
        bool found = false;
        if (m >= 4) memcpy(first, h, 4);
        for (int tries = 0; m >= 4 && !found && tries < 1024; tries++, there += (int64_t)k) { // right there, or after a pause or damage
            ae_reader_seek(r, f->base + (uint64_t)there);
            h = ae_reader_peek(r, AE_PEEK_MAX, &m);
            for (k = 0; k + 4 <= m && memcmp(h + k, first, 4); k++) {}
            found = k + 4 <= m;
        }
        ae_reader_seek(r, back);
        if (r->failed || !found || av_seek_frame(f->fc, f->st->index, there, AVSEEK_FLAG_BYTE) < 0) return false;
        if (r->io.size == AE_UNKNOWN && avio_seek(f->fc->pb, there, SEEK_SET) < 0) return false; // FFmpeg would stop at the end that it knows
        f->clock = f->zero + (there - f->begin) / 4;
        return f->stepped = true;
    }
    if (!f->step || time - f->zero < f->step || r->io.size == AE_UNKNOWN || (f->total && !f->sure)) return false;
    if (!f->steps) {
        if (!(f->steps = malloc((f->steps_room = 256) * sizeof *f->steps))) return false;
        f->steps[f->steps_n++] = f->begin;
    }
    int64_t to = (time - f->zero) / f->step, last = (int64_t)f->steps_n - 1, i = (to / STEPS < last ? to / STEPS : last) * STEPS, place = 0;
    uint64_t back = r->pos, at = f->base + (uint64_t)f->steps[i / STEPS], end = f->stop ? f->stop : r->io.size;
    for (int length = 1; length && i <= to + 1;) { // the packet after the target must be there too
        size_t n, x = 0;
        ae_reader_seek(r, at);
        const uint8_t *h = ae_reader_peek(r, AE_PEEK_MAX, &n);
        if (at >= end || n > end - at) n = at < end ? (size_t)(end - at) : 0;
        if (n < 7) break;
        for (; i <= to + 1 && x + 7 <= n && (length = step_length(f, h + x)); x += (size_t)length, i++) {
            if (i == to) place = (int64_t)(at + x - f->base);
            if (i % STEPS || i / STEPS != (int64_t)f->steps_n) continue;
            if (f->steps_n == f->steps_room) {
                int64_t *more = realloc(f->steps, f->steps_room * 2 * sizeof *more);
                if (!more) { length = 0; break; }
                f->steps = more;
                f->steps_room *= 2;
            }
            f->steps[f->steps_n++] = (int64_t)(at + x - f->base);
        }
        at += x;
    }
    ae_reader_seek(r, back);
    if (r->failed || i <= to + 1 || av_seek_frame(f->fc, f->st->index, place, AVSEEK_FLAG_BYTE) < 0) return false;
    f->clock = f->zero + to * f->step;
    return f->stepped = true;
}

// Opens the file again from its start, but keeps the ae_info that the application already has.
static ae_result open_again(ae_decoder *d) {
    uint64_t base = ((ff *)d->state)->origin;
    ae_info was = d->info;
    ff_close(d);
    d->rd.failed = false;
    ae_reader_seek(&d->rd, base);
    ae_result r = ff_open(d);
    if (r == AE_OK && (d->info.rate != was.rate || d->info.channels != was.channels)) r = AE_ERR_CORRUPT;
    d->info = was;
    return r;
}

// True if an Ogg page does not tell when it begins. Its time is that of its end; the last page may be cut short, and
// some old files have pages without a time.
static bool page_says_little(ae_reader *r, uint64_t base, int64_t page) {
    size_t n;
    uint64_t back = r->pos;
    if (page < 0) return false;
    ae_reader_seek(r, base + (uint64_t)page);
    const uint8_t *h = ae_reader_peek(r, 27, &n);
    bool little = n >= 27 && !memcmp(h, "OggS", 4) && ((h[5] & 4) || rd_le64(h + 6) == UINT64_MAX);
    ae_reader_seek(r, back);
    return little;
}

static ae_result ff_seek(ae_decoder *d, uint64_t *frame) {
    ff *f = d->state;
    if (*frame > INT64_MAX / 4) return AE_END;
    int64_t to = (int64_t)*frame;
    if (!f) return AE_ERR_IO;
    d->rd.failed = false;
    if (f->io) { f->io->eof_reached = f->io->error = 0; f->io->seekable = AVIO_SEEKABLE_NORMAL; } // even for a stream: its storage may be able to seek
    if (f->whole && to >= f->end) return AE_END;
    f->from = to;
    for (int64_t at, pos = f->pos; f->learn; pos += f->fr->nb_samples) { // little or nothing was played yet: finish measuring lean first
        if ((!f->ready && next_frame(d) != AE_OK) || !place(d, f, f->fr->pts, false, &at)) f->learn = false; else learn_lean(f, at - pos);
        f->ready = false;
    }
    d->rd.failed = false;
    // Accept the place where FFmpeg lands only if its time stamp is reliable and lies early enough before the target.
    // Otherwise try further back.
    bool from_start = !f->whole || f->joined || (f->loose > 1 && d->info.codec == AE_CODEC_PCM) ||
        (f->cc->codec_id == AV_CODEC_ID_WMALOSSLESS && !one_behind(f));
    for (int64_t early = f->warm; !from_start; early = early * 4 + 4 * (int64_t)f->usual) {
        int64_t want = to + f->pad + f->skew - early;
        // The noise that HE-AAC adds to the high band repeats every 16 packets: keep its phase.
        if (f->cc->codec_id == AV_CODEC_ID_AAC && f->usual > 1024) want -= want % (16 * (int64_t)f->usual);
        if (want <= 0) break;
        int64_t time = f->zero + av_rescale_rnd(want, f->tb.den, (int64_t)f->tb.num * d->info.rate, AV_ROUND_DOWN);
        if (!step_to(d, f, time)) {
            if (d->rd.failed) return AE_ERR_IO;
            if (f->stepped) { // open anew, but keep the decoder: the noise it generates depends on what came before
                AVCodecContext *cc = f->cc;
                f->cc = NULL;
                ae_result r = open_again(d);
                f = d->state;
                if (r != AE_OK) { avcodec_free_context(&cc); return r; }
                avcodec_free_context(&f->cc);
                f->cc = cc;
                f->from = to;
                f->step = 0;
            }
            if (av_seek_frame(f->fc, f->st->index, time, AVSEEK_FLAG_BACKWARD) < 0) {
                if (d->rd.failed) return AE_ERR_IO;
                break;
            }
        }
        restart(d, f);
        f->shift = 0;
        f->again = f->fresh = f->jumped = false;
        f->counts = 0;
        ae_result r = next_frame(d);
        if (r == AE_OK && f->cc->codec_id == AV_CODEC_ID_VORBIS) r = next_frame(d); // the length of the first frame depends on a packet that was not read
        if (r == AE_ERR_IO || r == AE_ERR_UNSUPPORTED) return r;
        int64_t at;
        if (is(f, "ogg") && (f->pk->pos >= f->last_page || (f->recorded && f->pk->pos == f->begin) || page_says_little(&d->rd, f->base, f->pk->pos))) continue;
        if (r != AE_OK || !place(d, f, f->fr->pts, true, &at) || at > to - (int64_t)(f->warm < early ? f->warm : 0) / 2) continue;
        f->ready = true;
        f->take_first = 0;
        f->pos = at;
        *frame = at > 0 ? (uint64_t)at : 0;
        return AE_OK;
    }
    // Open again and decode from the start: the only way that gives the same samples in every format.
    ae_result r = open_again(d);
    if (r != AE_OK) return r;
    ((ff *)d->state)->from = to;
    *frame = 0;
    return AE_OK;
}

const ae_decoder_ops ae_dec_ffmpeg = {ff_probe, ff_open, ff_decode, ff_seek, ff_close};
