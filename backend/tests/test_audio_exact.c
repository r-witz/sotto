// Compares every file of the corpus with FFmpeg, with the original samples and with the MD5 in FLAC files. Then checks
// that reads of odd sizes and seeks give the same samples as one straight read.
// usage: test_exact CORPUS_DIR
#include "../bench/audio_ff.h"
#include "../src/audio.h"
#include <libavutil/md5.h>
#include <math.h>
#include <stdbool.h>

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s: ", name); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { void *p; size_t samples; int channels, rate, kind; } audio; // kind: 0 s32, 1 f32, 2 f64

static audio decode_ff(const uint8_t *file, size_t n) {
    audio a = {0};
    ff_dec d;
    if (ff_open(&d, file, n) < 0) { ff_close(&d); return a; }
    a.channels = d.cc->ch_layout.nb_channels;
    a.rate = d.cc->sample_rate;
    size_t cap = 0;
    for (int eof = 0;;) {
        if (!eof && av_read_frame(d.fc, d.pk) < 0) { eof = 1; avcodec_send_packet(d.cc, NULL); }
        else if (!eof) { if (d.pk->stream_index == d.stream) avcodec_send_packet(d.cc, d.pk); av_packet_unref(d.pk); }
        int r;
        while ((r = avcodec_receive_frame(d.cc, d.fr)) >= 0) {
            a.channels = d.fr->ch_layout.nb_channels; // parametric stereo is only known after decoding
            a.rate = d.fr->sample_rate;
            size_t need = a.samples + (size_t)d.fr->nb_samples * (size_t)a.channels;
            if (need > cap) { cap = need * 2; a.p = realloc(a.p, cap * 8); }
            int f = av_get_packed_sample_fmt(d.fr->format);
            a.kind = f == AV_SAMPLE_FMT_FLT ? 1 : f == AV_SAMPLE_FMT_DBL ? 2 : 0;
            a.samples += ff_store(d.fr, (uint8_t *)a.p + a.samples * (a.kind == 2 ? 8 : 4));
        }
        if (eof) break;
    }
    ff_close(&d);
    return a;
}

static audio decode_ae(ae_source *s, unsigned seed) {
    audio a = {0};
    ae_info i;
    ae_source_info(s, &i);
    a.channels = (int)i.channels;
    a.rate = (int)i.rate;
    a.kind = !i.is_float ? 0 : i.native == AE_F64 ? 2 : 1;
    size_t cap = 0, got, size = a.kind == 2 ? 8 : 4;
    for (;;) {
        size_t want = seed ? 1 + (size_t)rand_r(&seed) % 5000 : 4096;
        if (a.samples + want * i.channels > cap) { cap = (a.samples + want * i.channels) * 2; a.p = realloc(a.p, cap * size); }
        ae_result r = ae_source_read(s, (uint8_t *)a.p + a.samples * size, want, a.kind == 0 ? AE_S32 : a.kind == 1 ? AE_F32 : AE_F64, &got);
        if (r != AE_OK) { if (r != AE_END) a.rate = -(int)r; break; }
        a.samples += got * i.channels;
    }
    return a;
}

// Measures a tone in one channel: its gain, its delay in samples, and what is left without it, below 20 kHz and in
// total.
static void measure_tone(const float *x, size_t frames, int ch, int c, double hz, double rate, double *gain, double *delay, double *rest, double *all) {
    size_t a = frames / 4, n = frames / 2;
    double w = 2 * M_PI * hz / rate, ss = 0, cc = 0, sc = 0, xs = 0, xc = 0;
    for (size_t i = a; i < a + n; i++) {
        double s = sin(w * (double)i), k = cos(w * (double)i), v = x[i * (size_t)ch + (size_t)c];
        ss += s * s;
        cc += k * k;
        sc += s * k;
        xs += v * s;
        xc += v * k;
    }
    double det = ss * cc - sc * sc, p = (xs * cc - xc * sc) / det, q = (xc * ss - xs * sc) / det;
    *gain = hypot(p, q);
    *delay = -atan2(q, p) / w;
    double *r = malloc(n * sizeof *r), sum = 0;
    for (size_t i = 0; i < n; i++) {
        r[i] = x[(a + i) * (size_t)ch + (size_t)c] - p * sin(w * (double)(a + i)) - q * cos(w * (double)(a + i));
        sum += r[i] * r[i];
    }
    *all = sqrt(sum / (double)n);
    enum { HALF = 512 };
    double h[2 * HALF + 1], fc = 20000 / rate;
    for (int i = -HALF; i <= HALF; i++)
        h[i + HALF] = (i ? sin(2 * M_PI * fc * i) / (M_PI * i) : 2 * fc) * (0.42 + 0.5 * cos(M_PI * i / HALF) + 0.08 * cos(2 * M_PI * i / HALF));
    sum = 0;
    size_t m = 0;
    for (size_t i = HALF; i + HALF < n; i += 7, m++) {
        double v = 0;
        for (int k = -HALF; k <= HALF; k++) v += h[k + HALF] * r[i + (size_t)(k + HALF) - HALF];
        sum += v * v;
    }
    *rest = sqrt(sum / (double)m);
    free(r);
}

static char *slurp_manifest(const char *dir) {
    char path[4096];
    snprintf(path, sizeof path, "%s/manifest.json", dir);
    size_t n;
    char *t = (char *)load(path, &n);
    t[n] = 0;
    return t;
}
static bool field(const char *line, const char *key, char *out) { // reads just enough JSON for the manifest of tests/audio_corpus.py
    char k[32];
    snprintf(k, sizeof k, "\"%s\": \"", key);
    const char *p = strstr(line, k);
    if (!p) return false;
    p += strlen(k);
    size_t n = strcspn(p, "\"");
    memcpy(out, p, n);
    out[n] = 0;
    return true;
}

typedef struct { const uint8_t *p; size_t n; uint64_t next; } stream; // a stream of unknown size that cannot seek back
static int64_t forwards(void *u, uint64_t at, void *out, size_t n) {
    stream *s = u;
    if (at != s->next) return -1;
    if (n > s->n - at) n = s->n - (size_t)at;
    memcpy(out, s->p + at, n);
    s->next += n;
    return (int64_t)n;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    char *text = slurp_manifest(argv[1]);
    double worst_mp3 = 0, worst_aac = 0;
    int files = 0, flacs = 0, md5s = 0, mp3s = 0;
    for (char *obj = strtok(text, "}"); obj; obj = strtok(NULL, "}")) {
        char name[256], kind[32], pcm[256], path[4600];
        if (!field(obj, "file", name) || !field(obj, "kind", kind)) continue;
        files++;
        snprintf(path, sizeof path, "%s/%s", argv[1], name);
        size_t n;
        uint8_t *file = load(path, &n);
        ae_source *s = NULL;
        ae_result r = ae_source_open_path(path, &s);
        if (!strcmp(name, "m_13.mp3")) {
            CHECK(r == AE_ERR_FORMAT, "free format is not supported, but: %s", ae_result_text(r));
            if (r != AE_OK) { free(file); continue; }
        }
        bool locked = !strcmp(kind, "encrypted");
        if (locked) {
            CHECK(r == AE_ERR_UNSUPPORTED && !s, "encrypted, but: %s", ae_result_text(r));
            stream from = {file, n, 0};
            r = ae_source_open_io(&(ae_io){.user = &from, .read = forwards, .size = AE_UNKNOWN}, &s);
            // In a stream, encryption marks behind the first 16 KB are not found.
            if (strcmp(name, "locked_far.webm")) CHECK(r != AE_OK && !s, "encrypted, but as a stream: %s", ae_result_text(r));
            ae_source_close(s);
            s = NULL;
        }
        else CHECK(r == AE_OK, "open: %s", ae_result_text(r));
        if (r != AE_OK || locked) { ae_source_close(s); free(file); continue; }
        ae_info info;
        ae_source_info(s, &info);
        if (field(obj, "lossless", pcm))
            CHECK(info.lossless == atoi(pcm) && (info.lossless || info.bits < 2), "lossless %d, %u bits", info.lossless, info.bits);
        if (!strcmp(kind, "dsd")) CHECK(info.codec == AE_CODEC_DSD && info.bits == 1, "codec %d, %u bits", info.codec, info.bits);
        audio a = decode_ae(s, 0), f = decode_ff(file, n);
        size_t size = a.kind == 2 ? 8 : 4;
        CHECK(a.rate > 0, "read error %d", a.rate);
        CHECK(ae_source_damaged_frames(s) == 0, "reported as damaged");
        CHECK(!info.frames_exact || info.frames * info.channels == a.samples, "length: says %llu, gives %zu", (unsigned long long)info.frames,
            a.samples / info.channels);
        if (field(obj, "told", pcm))
            CHECK(fabs((double)info.frames - (double)(a.samples / info.channels)) < 0.1 * info.rate, "length: says about %llu, gives %zu",
                (unsigned long long)info.frames, a.samples / info.channels);
        // The estimated length reaches beyond the real end.
        if (!info.frames_exact && info.frames != AE_UNKNOWN && info.frames * info.channels > a.samples + info.rate) {
            ae_source *o = NULL;
            ae_info i = {0};
            char tmp[64];
            size_t got;
            CHECK(ae_source_open_path(path, &o) == AE_OK, "cannot open it again");
            ae_source_seek(o, info.frames - 1);
            CHECK(ae_source_read(o, tmp, 1, AE_S16, &got) == AE_END, "no end behind the end");
            ae_source_info(o, &i);
            CHECK(i.frames * i.channels == a.samples, "after a jump behind the end it says %llu frames, not %zu", (unsigned long long)i.frames,
                a.samples / info.channels);
            ae_source_close(o);
        }
        char reference[32] = "";
        // FFmpeg refuses some WavPack files, and does not trim the end of all Ogg files. Then only the original counts.
        bool no_ref = field(obj, "reference", reference) && !strcmp(reference, "none");
        if (!f.samples && a.samples && !strcmp(kind, "wavpack")) no_ref = true;
        if (no_ref) {
            f.samples = a.samples;
            f.p = realloc(f.p, a.samples * size);
            memcpy(f.p, a.p, a.samples * size);
            f.kind = a.kind;
            f.channels = 0;
        }
        if (f.channels) CHECK(a.rate == f.rate && a.channels == f.channels, "format %d/%d, ffmpeg %d/%d", a.rate, a.channels, f.rate, f.channels);
        bool lossy = !strcmp(kind, "mp3") || !strcmp(kind, "vorbis") || !strcmp(kind, "opus") || !strcmp(kind, "aac") || !strcmp(kind, "chain")
            || !strcmp(kind, "dsd");
        if (!lossy) {
            CHECK(a.samples == f.samples, "%zu samples, ffmpeg %zu", a.samples, f.samples);
            CHECK(a.kind == f.kind, "kind %d, ffmpeg %d", a.kind, f.kind);
            if (a.samples == f.samples && a.kind == f.kind) CHECK(!a.samples || !memcmp(a.p, f.p, a.samples * size), "samples differ from ffmpeg");
        } else {
            bool mp3 = !strcmp(kind, "mp3");
            mp3s += mp3;
            size_t m = a.samples < f.samples ? a.samples : f.samples;
            CHECK(a.samples == f.samples, "%zu samples, ffmpeg %zu", a.samples, f.samples);
            double w = 0;
            for (size_t i = 0; i < m; i++) { double e = fabs((double)((float *)a.p)[i] - (f.kind == 1 ? ((float *)f.p)[i] : 0)); if (e > w) w = e; }
            CHECK(w < (mp3 ? 1e-5 : 1e-4), "largest difference with ffmpeg %g", w);
            if (mp3 && w > worst_mp3) worst_mp3 = w;
        }
        if (field(obj, "same", pcm)) { // the same packets in another container, or two files joined
            size_t at = 0;
            for (int k = 0; k < 2; k++) {
                if (k && !field(obj, "then", pcm)) break;
                snprintf(path, sizeof path, "%s/%s", argv[1], pcm);
                ae_source *o = NULL;
                CHECK(ae_source_open_path(path, &o) == AE_OK, "cannot open %s", pcm);
                if (!o) break;
                audio q = decode_ae(o, 0);
                CHECK(at + q.samples <= a.samples && !memcmp((float *)a.p + at, q.p, q.samples * 4), "differs from %s", pcm);
                at += q.samples;
                free(q.p);
                ae_source_close(o);
            }
            CHECK(at == a.samples, "%zu samples instead of %zu", a.samples, at);
        }
        if (field(obj, "behind", pcm)) { // the same music after a pause; near its start, a decoder may still be influenced by what came before
            char quiet[32] = "0";
            field(obj, "quiet", quiet);
            snprintf(path, sizeof path, "%s/%s", argv[1], pcm);
            ae_source *o = NULL;
            CHECK(ae_source_open_path(path, &o) == AE_OK, "cannot open %s", pcm);
            audio q = decode_ae(o, 0);
            size_t from = (size_t)atoi(quiet) * 2;
            double most = 0;
            CHECK(a.kind == 1 && a.samples == from + q.samples, "%zu samples instead of %zu", a.samples, from + q.samples);
            for (size_t i = 0; i < from && i < a.samples && a.kind == 1; i++) most = fmax(most, fabs((double)((float *)a.p)[i]));
            CHECK(most < 1e-6, "%g is heard in the pause", most);
            CHECK(a.samples != from + q.samples || !memcmp((float *)a.p + from, q.p, q.samples * 4), "differs from %s", pcm);
            free(q.p);
            ae_source_close(o);
        }
        if (field(obj, "ends", pcm)) { // equal to the end of the other file
            snprintf(path, sizeof path, "%s/%s", argv[1], pcm);
            ae_source *o = NULL;
            CHECK(ae_source_open_path(path, &o) == AE_OK, "cannot open %s", pcm);
            audio q = decode_ae(o, 0);
            CHECK(a.samples < q.samples && a.samples > (size_t)a.rate / 2 && !memcmp((uint8_t *)q.p + (q.samples - a.samples) * size, a.p, a.samples * size),
                "%zu samples are not the end of %s", a.samples, pcm);
            free(q.p);
            ae_source_close(o);
        }
        if (field(obj, "samples", pcm)) CHECK(a.samples / 2 == (size_t)atoi(pcm), "%zu samples instead of %s", a.samples / 2, pcm);
        if (field(obj, "near", pcm)) { // the same music, but parts of it are noise that each decoder generates itself
            snprintf(path, sizeof path, "%s/%s", argv[1], pcm);
            ae_source *o = NULL;
            CHECK(ae_source_open_path(path, &o) == AE_OK, "cannot open %s", pcm);
            audio q = decode_ae(o, 0);
            for (size_t from = 0; from < a.samples && q.samples == a.samples; from += a.samples / 50) { // compared in each of 50 parts
                double e = 0, p = 0;
                for (size_t i = from; i < a.samples && i < from + a.samples / 50; i++) {
                    double x = ((int32_t *)q.p)[i] / 0x1p31, y = ((int32_t *)a.p)[i] / 0x1p31;
                    e += (x - y) * (x - y);
                    p += x * x;
                }
                CHECK(e < 0.01 * p + 1e-6, "from %zu on it differs from %s by %g of %g", from / 2, pcm, sqrt(e), sqrt(p));
            }
            free(q.p);
            ae_source_close(o);
        }
        if (!strcmp(kind, "dsd")) for (int c = 0; c < 2; c++) { // tools/dsd.py: 997 Hz at 0.4 and 2991 Hz at 0.25
            double g, e;
            double late, all;
            measure_tone(a.p, a.samples / 2, 2, c, c ? 2991 : 997, a.rate, &g, &late, &e, &all);
            CHECK(fabs(g / (c ? 0.25 : 0.4) - 1) < 1e-5 && e < 1.2e-3 && fabs(late) < 16,
                "a tone comes out %.7f times as loud, %.2f samples late, with %.3g of noise up to 20 kHz and %.3g in all", g / (c ? 0.25 : 0.4), late, e, all);
        }
        bool flac = !strcmp(kind, "flac");
        flacs += flac;
        {
            if (!lossy && field(obj, "pcm", pcm)) {
                snprintf(path, sizeof path, "%s/%s", argv[1], pcm);
                size_t on;
                uint8_t *of = load(path, &on);
                audio o = decode_ff(of, on);
                CHECK(o.samples == a.samples && (!a.samples || !memcmp(o.p, a.p, a.samples * 4)), "differs from the original samples");
                free(o.p);
                free(of);
            }
            static const uint8_t none[16];
            if (flac && n > 42 && memcmp(file + 26, none, 16)) { // MD5 of the packed little-endian samples
                md5s++;
                int bytes = (int)(info.bits + 7) / 8;
                uint8_t *pk = malloc(a.samples * 4 + 1), digest[16];
                for (size_t i = 0; i < a.samples; i++) {
                    int32_t v = ((int32_t *)a.p)[i] >> (32 - info.bits);
                    for (int b = 0; b < bytes; b++) pk[i * (size_t)bytes + (size_t)b] = (uint8_t)(v >> (8 * b));
                }
                av_md5_sum(digest, pk, a.samples * (size_t)bytes);
                CHECK(!memcmp(digest, file + 26, 16), "MD5 differs from the one in the file");
                free(pk);
            }
        }
        // Reads of odd sizes, then seeks, must give the same samples.
        ae_source_seek(s, 0);
        audio b = decode_ae(s, 7);
        CHECK(b.samples == a.samples && (!a.samples || !memcmp(a.p, b.p, a.samples * size)), "reads of odd sizes differ");
        free(b.p);
        unsigned seed = 11;
        size_t frames = a.samples / info.channels;
        for (int k = 0; k < 40 && frames; k++) {
            size_t at = k == 0 ? frames - 1 : k == 1 ? 0 : (size_t)rand_r(&seed) % frames, got = 0;
            char tmp[300 * 8 * 8];
            r = ae_source_seek(s, at);
            CHECK(r == AE_OK, "seek to %zu: %s", at, ae_result_text(r));
            r = ae_source_read(s, tmp, 300, a.kind == 0 ? AE_S32 : a.kind == 1 ? AE_F32 : AE_F64, &got);
            size_t want = frames - at < 300 ? frames - at : 300;
            CHECK(r == AE_OK && got == want, "after a seek to %zu of %zu: %zu frames, %s", at, frames, got, ae_result_text(r));
            const uint8_t *right = (uint8_t *)a.p + at * info.channels * size;
            // HE-AAC, WMA and Speex contain noise that depends on everything decoded before. All other formats must
            // match in every bit.
            if (strstr(name, "q_he") || strstr(name, "x_wma") || strstr(name, "x_libspeex")) {
                double e = 0, p = 0;
                for (size_t i = 0; i < got * info.channels; i++) {
                    double x = ((const float *)right)[i], y = ((const float *)(void *)tmp)[i];
                    e += (x - y) * (x - y);
                    p += x * x;
                }
                e = sqrt(e / (double)(got * info.channels)); p = sqrt(p / (double)(got * info.channels));
                CHECK(e <= (strstr(name, "x_wma") ? 0.08 : 0.04) * p + 1e-4, "after a seek to %zu the error is %g of %g", at, e, p);
                if (e / (p + 1e-3) > worst_aac) worst_aac = e / (p + 1e-3);
            } else CHECK(!memcmp(tmp, right, got * info.channels * size), "samples after a seek to %zu differ", at);
        }
        ae_source_seek(s, frames);
        size_t got;
        char tmp[64];
        CHECK(ae_source_read(s, tmp, 1, AE_S16, &got) == AE_END, "no end after a seek to the end");
        ae_source_close(s);
        free(a.p);
        free(f.p);
        free(file);
    }
    printf("%d files (%d FLAC, %d with an MD5, %d MP3), %d checks, %d failures; "
        "largest MP3 difference with FFmpeg %.3g, largest AAC error after a seek %.2g of the signal\n", files, flacs, md5s, mp3s, checks, failures,
        worst_mp3, worst_aac);
    return failures != 0;
}
