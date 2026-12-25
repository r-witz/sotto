// What ae_source adds to the cost of FFmpeg: the same FFmpeg, called directly and through ae_source, in one program, by
// turns, from memory.
// usage: decode RUNS FILE...    Build: tests/audio_cc.sh OBJ_DIR OUT "-O2" bench/bench_audio_decode.c
#include "../src/audio.h"
#ifndef AE_FF_PLAIN
#include <aeffmpeg_names.h>
#endif
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint8_t *mem;
static size_t size, at;
static double now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static int rd(void *u, uint8_t *b, int n) {
    if ((size_t)n > size - at) n = (int)(size - at);
    if (n <= 0) return AVERROR_EOF;
    memcpy(b, mem + at, (size_t)n);
    at += (size_t)n;
    return n;
}
static int64_t sk(void *u, int64_t o, int w) {
    if (w & AVSEEK_SIZE) return (int64_t)size;
    at = (size_t)(w == SEEK_CUR ? (int64_t)at + o : w == SEEK_END ? (int64_t)size + o : o);
    return (int64_t)at;
}

static double plain(size_t *samples) {
    double t = now();
    at = 0; *samples = 0;
    AVFormatContext *fc = avformat_alloc_context();
    fc->pb = avio_alloc_context(av_malloc(32768), 32768, 0, NULL, rd, NULL, sk);
    AVIOContext *io = fc->pb;
    fc->error_recognition = AV_EF_CRCCHECK; // as in ae_source: damaged packets must be noticed
    if (avformat_open_input(&fc, "", NULL, NULL) < 0 || avformat_find_stream_info(fc, NULL) < 0) return -1;
    AVStream *s = fc->streams[av_find_best_stream(fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0)];
    const AVCodec *k = avcodec_find_decoder(s->codecpar->codec_id);
    AVCodecContext *c = avcodec_alloc_context3(k);
    avcodec_parameters_to_context(c, s->codecpar);
    c->thread_count = 1; c->pkt_timebase = s->time_base; c->request_sample_fmt = AV_SAMPLE_FMT_FLT;
    c->err_recognition = AV_EF_CRCCHECK;
    avcodec_open2(c, k, NULL);
    AVPacket *p = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    for (int more = 1; more;) {
        more = av_read_frame(fc, p) >= 0;
        if (more && p->stream_index != s->index) { av_packet_unref(p); continue; }
        avcodec_send_packet(c, more ? p : NULL);
        av_packet_unref(p);
        while (avcodec_receive_frame(c, f) >= 0) *samples += (size_t)f->nb_samples * (size_t)f->ch_layout.nb_channels;
    }
    av_frame_free(&f); av_packet_free(&p); avcodec_free_context(&c); avformat_close_input(&fc);
    av_freep(&io->buffer); avio_context_free(&io);
    return now() - t;
}
static double ours(size_t *samples) {
    static uint8_t b[4096 * 8 * 8];
    double t = now();
    ae_source *s;
    ae_info i;
    size_t got;
    *samples = 0;
    if (ae_source_open_memory(mem, size, &s) != AE_OK) return -1;
    ae_source_info(s, &i);
    while (ae_source_read(s, b, 4096, i.native, &got) == AE_OK) *samples += got * i.channels;
    ae_source_close(s);
    return now() - t;
}
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
int main(int argc, char **argv) {
    int runs = argc > 1 ? atoi(argv[1]) : 11;
    if (runs > 99) runs = 99;
    printf("%-22s %9s %9s %8s   million samples a second, median of %d (slowest and fastest quarter)\n", "", "ffmpeg", "ae", "ae/ff", runs);
    for (int k = 2; k < argc; k++) {
        FILE *f = fopen(argv[k], "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END); size = (size_t)ftell(f); rewind(f);
        mem = malloc(size); size = fread(mem, 1, size, f); fclose(f);
        double a[99], b[99];
        size_t na = 0, nb = 0;
        plain(&na); ours(&nb);
        for (int r = 0; r < runs; r++) { a[r] = plain(&na) / (double)na; b[r] = ours(&nb) / (double)nb; }
        qsort(a, (size_t)runs, sizeof *a, up); qsort(b, (size_t)runs, sizeof *b, up);
        const char *n = strrchr(argv[k], '/');
        printf("%-22s %9.1f %9.1f %8.3f   (%.1f-%.1f, %.1f-%.1f)\n", n ? n + 1 : argv[k], 1e-6 / a[runs / 2], 1e-6 / b[runs / 2], a[runs / 2] / b[runs / 2],
            1e-6 / a[runs * 3 / 4], 1e-6 / a[runs / 4], 1e-6 / b[runs * 3 / 4], 1e-6 / b[runs / 4]);
        free(mem);
    }
}
