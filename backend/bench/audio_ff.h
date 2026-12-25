// The reference decoder: FFmpeg, called through the libavcodec API on a file in memory, with one thread.
#pragma once
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include "audio_util.h"

typedef struct { const uint8_t *p; size_t n, at; } ff_mem;
static int ff_read(void *u, uint8_t *b, int n) {
    ff_mem *m = u;
    size_t left = m->n - m->at;
    if (!left) return AVERROR_EOF;
    if ((size_t)n > left) n = (int)left;
    memcpy(b, m->p + m->at, (size_t)n);
    m->at += (size_t)n;
    return n;
}
static int64_t ff_seek(void *u, int64_t o, int w) {
    ff_mem *m = u;
    if (w == AVSEEK_SIZE) return (int64_t)m->n;
    int64_t t = w == SEEK_SET ? o : w == SEEK_CUR ? (int64_t)m->at + o : (int64_t)m->n + o;
    if (t < 0 || t > (int64_t)m->n) return -1;
    m->at = (size_t)t;
    return t;
}
// Interleaves a frame into out as left-justified s32, float or double. Returns samples written (frames * channels).
static size_t ff_store(const AVFrame *f, void *out) {
    int ch = f->ch_layout.nb_channels, n = f->nb_samples;
    #define EACH(T, O, V) for (int c = 0; c < ch; c++) { \
        const T *s = pl ? (const T *)f->extended_data[c] : (const T *)f->data[0] + c; \
        O *d = (O *)out + c; \
        for (int i = 0, st = pl ? 1 : ch; i < n; i++) { T x = s[i * st]; d[i * ch] = (V); } }
    int pl = av_sample_fmt_is_planar(f->format);
    switch (av_get_packed_sample_fmt(f->format)) {
        case AV_SAMPLE_FMT_U8: EACH(uint8_t, int32_t, (int32_t)((uint32_t)(x - 128) << 24)) break;
        case AV_SAMPLE_FMT_S16: EACH(int16_t, int32_t, (int32_t)((uint32_t)x << 16)) break;
        case AV_SAMPLE_FMT_S32: EACH(int32_t, int32_t, x) break;
        case AV_SAMPLE_FMT_FLT: EACH(float, float, x) break;
        case AV_SAMPLE_FMT_DBL: EACH(double, double, x) break;
        default: return 0;
    }
    return (size_t)n * (size_t)ch;
}
typedef struct { AVFormatContext *fc; AVCodecContext *cc; AVIOContext *io; ff_mem mem; AVPacket *pk; AVFrame *fr; int stream; } ff_dec;
static int ff_open(ff_dec *d, const uint8_t *p, size_t n) {
    memset(d, 0, sizeof *d);
    av_log_set_level(AV_LOG_QUIET);
    d->mem = (ff_mem){p, n, 0};
    d->io = avio_alloc_context(av_malloc(32768), 32768, 0, &d->mem, ff_read, NULL, ff_seek);
    d->fc = avformat_alloc_context();
    d->fc->pb = d->io;
    if (avformat_open_input(&d->fc, NULL, NULL, NULL) < 0 || avformat_find_stream_info(d->fc, NULL) < 0) return -1;
    d->stream = av_find_best_stream(d->fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (d->stream < 0) return -1;
    AVCodecParameters *cp = d->fc->streams[d->stream]->codecpar;
    // Opus: the decoder of FFmpeg is not the reference one and differs slightly; AE_FF_LIBOPUS selects libopus.
    const AVCodec *codec = NULL;
#ifdef AE_FF_LIBOPUS
    if (cp->codec_id == AV_CODEC_ID_OPUS) codec = avcodec_find_decoder_by_name("libopus");
#endif
    d->cc = avcodec_alloc_context3(codec ? codec : avcodec_find_decoder(cp->codec_id));
    avcodec_parameters_to_context(d->cc, cp);
    d->cc->thread_count = 1;
    // AC-3: the noise is made from the packet, as in the audio engine
    if (cp->codec_id == AV_CODEC_ID_AC3 || cp->codec_id == AV_CODEC_ID_EAC3) av_opt_set_int(d->cc->priv_data, "cons_noisegen", 1, 0);
    if (codec) d->cc->request_sample_fmt = AV_SAMPLE_FMT_FLT;
    d->cc->pkt_timebase = d->fc->streams[d->stream]->time_base;
    if (avcodec_open2(d->cc, NULL, NULL) < 0) return -1;
    d->pk = av_packet_alloc();
    d->fr = av_frame_alloc();
    return 0;
}
static void ff_close(ff_dec *d) {
    av_packet_free(&d->pk); av_frame_free(&d->fr); avcodec_free_context(&d->cc); avformat_close_input(&d->fc);
    if (d->io) { av_freep(&d->io->buffer); avio_context_free(&d->io); }
}
