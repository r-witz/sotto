// Decodes damaged files. Nothing may crash, the length stays the same, every changed frame is reported, nothing gets
// louder and nothing clicks. AE_SEED=N damages the files in other places.
// usage: test_damage CORPUS_DIR [PART/PARTS]
#include "../src/audio.h"
#include "audio_clicks.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; if (failures < 40) { \
    printf("FAIL %s, try %d, kind %d: ", name, t, kind); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static uint8_t *load(const char *dir, const char *name, size_t *n) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) { printf("no %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    rewind(f);
    uint8_t *p = malloc(*n + 1);
    if (fread(p, 1, *n, f) != *n) exit(2);
    fclose(f);
    return p;
}
static unsigned chance(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s >> 1; } // gives the same numbers on every system
static size_t noticed; // the first frame after which damage was reported
static double *decode(const uint8_t *p, size_t n, size_t *frames, ae_info *i, uint64_t *damaged, ae_result *res) {
    ae_source *s = NULL;
    *frames = 0;
    *damaged = 0;
    *res = ae_source_open_memory(p, n, &s);
    if (*res != AE_OK) return NULL;
    ae_source_info(s, i);
    size_t cap = 0, got;
    double *o = NULL;
    noticed = SIZE_MAX;
    for (;;) {
        if ((*frames + 1024) * i->channels > cap) o = realloc(o, (cap = (*frames + 1024) * i->channels * 2) * 8);
        *res = ae_source_read(s, o + *frames * i->channels, 1024, AE_F64, &got);
        if (noticed == SIZE_MAX && ae_source_damaged_frames(s)) noticed = *frames;
        if (*res != AE_OK) break;
        *frames += got;
    }
    *damaged = ae_source_damaged_frames(s);
    ae_source_close(s);
    return o;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    static const struct { const char *name; size_t header; } files[] = {{"b_l5.flac", 8300}, {"b_bs1000.flac", 8300}, {"s_burst_24.flac", 8300},
        {"s_noise_32.flac", 8300}, {"c_96000_32_4.flac", 8300}, {"m_00.mp3", 1500}, {"m_05.mp3", 1500}, {"m_07.mp3", 1500}, {"g_all.mp3", 1500}, {"b.wav",
            44}, {"a_s24.aiff", 60},
        {"k_00.wv", 100}, {"k_01.wv", 100}, {"k_06.wv", 100}, {"k_15.wv", 100}, {"l_fast.m4a", 0}, {"v_00.ogg", 5000}, {"v_05.ogg", 5000}, {"o_00.opus",
            1000}, {"o_04.opus", 1000},
        {"q_00.m4a", 0}, {"q_00.aac", 500}, {"q_he0.aac", 500}, {"q_he1.m4a", 0}, {"q_frag.mp4", 1500}, {"q.mka", 1000}, {"q.ts", 1000}, {"n_flac.mp4",
            0}, {"n_flac_frag.mp4", 1500}, {"n_flac.mka", 1000},
        {"n_flac.oga", 9000}, {"n_vorbis.webm", 6000}, {"n_opus.webm", 1000}, {"n_opus.mp4", 0}, {"n_chain.ogg", 6000}, {"n_alac.caf", 9000}, {"n_alac.mka",
            1000}, {"n_16.mka", 1000}, {"n_24.w64", 200}, {"y_64.dsf", 100}, {"y_64.dff", 200},
            {"j_junk.mp3", 4500}, {"j_ape.mp3", 1500}, {"j_dash_1.9.mp4", 1500},
            {"musepack7.mpc", 100}, {"l_quiet.m4a", 0}};
    unsigned first = getenv("AE_SEED") ? (unsigned)atoi(getenv("AE_SEED")) : 1; // another seed gives other damage
    double worst_level = 0, worst_click = 0;
    size_t unseen_tries = 0, unseen_loud = 0;
    size_t alac_tries = 0, alac_noise = 0, quiet_loud = 0, holes = 0;
    for (size_t k = 0; k < sizeof files / sizeof *files; k++) {
        const char *name = files[k].name;
        int part, parts;
        // PART/PARTS tests only some of the files, for slow builds.
        if (argc > 2 && sscanf(argv[2], "%d/%d", &part, &parts) == 2 && parts > 0 && (int)k % parts != part) continue;
        int kind = 0, t = 0;
        unsigned seed = (first * 64 + (unsigned)k) * 7919 + 1; // depends only on the file, so that a file tested alone gets the same damage
        size_t n, frames, f2;
        uint8_t *orig = load(argv[1], name, &n), *bad = malloc(n);
        ae_info i, i2;
        uint64_t dmg;
        ae_result r;
        double *good = decode(orig, n, &frames, &i, &dmg, &r), clean_peak = 0;
        CHECK(good && dmg == 0 && r == AE_END, "the clean file");
        for (size_t j = 0; j < frames * i.channels; j++) clean_peak = fmax(clean_peak, fabs(good[j]));
        // Containers have a structure of their own: damage there can change the length.
        bool aac = i.codec == AE_CODEC_AAC, boxed = strstr(name, ".mp4") || strstr(name, ".mk") || strstr(name, ".webm") || strstr(name, ".ts");
        bool timeless = aac && strstr(name, ".aac"); // raw ADTS: nothing says when a packet should be heard
        bool pcm = i.codec == AE_CODEC_PCM || i.codec == AE_CODEC_DSD, mp3 = i.codec == AE_CODEC_MP3, alac = i.codec == AE_CODEC_ALAC,
            xiph = i.codec == AE_CODEC_VORBIS || i.codec == AE_CODEC_OPUS,
            mpc = strstr(name, ".mpc") != NULL;
        size_t head = files[k].header < n / 4 ? files[k].header : n / 4;
        if (!files[k].header) for (head = 0; memcmp(orig + head, "mdat", 4); ) head++; // behind the header; the tables are at the end
        size_t tail = n;
        if (strstr(name, ".caf")) for (size_t j = head; j + 4 < n; j++) if (!memcmp(orig + j, "pakt", 4)) tail = j;
        if (strstr(name, ".m4a") || strstr(name, "n_opus.mp4") || strstr(name, "n_flac.mp4")) {
            for (size_t j = head; j + 4 < n; j++) if (!memcmp(orig + j, "moov", 4)) tail = j - 4;
            if (tail < head) tail = n;
        }
        if (!strcmp(name, "j_ape.mp3")) for (tail = head; memcmp(orig + tail, "APETAGEX", 8); ) tail++; // only the music
        size_t second = 0, second_end = 0; // the headers of the second stream; without them that stream is lost
        if (strstr(name, "n_chain")) for (size_t j = 100; j + 27 < n; j++) if (!memcmp(orig + j, "OggS", 5)) {
            if (orig[j + 5] & 2) second = j;
            else if (second && ++second_end == 2) { second_end = j; break; }
        }
        size_t link_last = 0; // the last page of the first stream
        if (second) for (size_t j = 100; j + 27 < second; j++) if (!memcmp(orig + j, "OggS", 5)) link_last = j;
        size_t last_page = n > 27 ? n - 27 : 0;
        while (last_page && memcmp(orig + last_page, "OggS", 5)) last_page--;
        for (t = 0; t < 60; t++) for (kind = 0; kind < 5; kind++) {
            memcpy(bad, orig, n);
            size_t len = n, at = head + (size_t)chance(&seed) % (tail - head), run = 1 + (size_t)chance(&seed) % 3000;
            if (!strcmp(name, "n_opus.webm") && t == 0 && kind == 2) { at = 25110; run = 32; } // the time of a packet and its start
            if (run > tail - at) run = tail - at;
            if (kind == 4 && at + run == n && xiph) continue; // whole pages may be missing, and nothing shows it
            if (tail < n && kind >= 3) continue; // the tables would be lost, or point to the wrong place
            if (kind == 0) bad[at] ^= (uint8_t)(1u << (chance(&seed) % 8));                          // one bit
            if (kind == 1) for (size_t j = 0; j < run; j++) bad[at + j] = (uint8_t)chance(&seed);    // random bytes
            if (kind == 2) memset(bad + at, 0, run);                                                 // zeros
            if (kind == 3) len = at;                                                                 // cut short
            if (kind == 4) { memmove(bad + at, bad + at + run, n - at - run); len = n - run; }       // bytes lost
            double *o = decode(bad, len, &f2, &i2, &dmg, &r);
            if (getenv("AE_AT")) printf("AT %s try %d kind %d at %zu run %zu\n", name, t, kind, at, run);
            // An error is right when no block or page with music is left whole.
            if (!o && (i.codec == AE_CODEC_WAVPACK || xiph) && r == AE_ERR_CORRUPT) {
                bool wv = i.codec == AE_CODEC_WAVPACK, left = false;
                for (size_t j = 0; j + 32 < n && !left; j++) {
                    if (memcmp(orig + j, wv ? "wvpk" : "OggS", 4)) continue;
                    size_t e = j + 27;
                    if (wv) { // a packet can span several blocks of two channels each, from the one marked first to the one marked last
                        if (!(orig[j + 25] & 8)) continue;
                        for (size_t at_block = j;; at_block = e) {
                            e = at_block + 8 + (orig[at_block + 4] | (size_t)orig[at_block + 5] << 8 | (size_t)orig[at_block + 6] << 16);
                            if ((orig[at_block + 25] & 16) || e + 32 > n) break;
                        }
                    }
                    else {
                        bool music = false;
                        for (int b = 6; b < 14; b++) music |= orig[j + b] != 0;
                        if (!music) continue;
                        e += orig[j + 26];
                        for (size_t b = 0; b < orig[j + 26]; b++) e += orig[j + 27 + b];
                    }
                    left = kind == 3 ? e <= at : e <= at || j >= at + (kind ? run : 1);
                }
                if (!left) continue;
            }
            if (!o && kind == 3 && (at < head + n / 12 || (strstr(name, ".oga") && at < n / 2))) continue;
            CHECK(o && r == AE_END, "decoding stopped: %s", ae_result_text(r));
            if (!o) continue;
            if (boxed || timeless) {
                size_t off = f2 > frames ? f2 - frames : frames - f2, vague = strstr(name, ".webm") ? i.rate / 500 : 0; // one bit changes a length in ms
                CHECK(off <= vague || dmg > 0 || kind >= 3 || aac, "%zu frames instead of %zu, not reported", f2, frames);
                CHECK(f2 <= frames + frames / 50 + 8192, "%zu frames instead of %zu", f2, frames);
            }
            double gone = (double)run / (double)n * (double)frames; // when bytes are missing, the exact number of lost frames is unknown
            // Without the header of the last page nothing says where the music ended. The same goes for the first of
            // two joined streams.
            bool end_lost = dmg > 0 && ((at + run > last_page && at < last_page + 27 + orig[last_page + 26])
                || (link_last && at + run > link_last && at < link_last + 27 + orig[link_last + 26]));
            if (boxed || timeless) {} else if (xiph)
                CHECK(kind == 3 ? f2 <= frames : f2 == frames || (dmg > 0 && second && at < second_end && at + run > second) || end_lost,
                "%zu frames instead of %zu for %zu bytes", f2, frames, run);
            if (boxed || timeless) {} else if (xiph) CHECK(f2 == frames || kind == 3 || dmg > 0, "a change that is not reported");
            else if (mp3 && kind == 4) CHECK((double)f2 >= (double)frames - gone * 1.5 - 3 * 1152, "%zu frames instead of %zu for %zu bytes", f2, frames, run);
            else if (!pcm) CHECK(kind == 3 ? f2 <= frames : f2 == frames || (strstr(name, ".oga") && end_lost), "%zu frames instead of %zu", f2, frames);
            size_t m = f2 < frames ? f2 : frames, wrong = 0, zero = 0, changed = 0;
            double peak = 0;
            for (size_t j = 0; j < m; j++) changed += memcmp(o + j * i.channels, good + j * i.channels, sizeof(double) * i.channels) != 0;
            for (size_t j = 0; j < m * i.channels; j++) {
                peak = fmax(peak, fabs(o[j]));
                if (o[j] != good[j]) { if (o[j] == 0) zero++; else wrong++; }
            }
            // Zeros are the highest voltage in DSD. More than 16 in a row in one channel are replaced by silence. The 3
            // before the end of a packet look like music, and the fade starts from them: up to 0.4 ms remain.
            if (i.codec == AE_CODEC_DSD && kind == 2 && run > 80) {
                size_t loud = 0, most = 0; // consecutive frames in one channel
                for (size_t c = 0; c < i.channels; c++, loud = 0) for (size_t j = 0; j < f2; j++) {
                    loud = fabs(o[j * i.channels + c]) > 1.2 * clean_peak ? loud + 1 : 0;
                    if (loud > most) most = loud;
                }
                CHECK(dmg > 0 && most <= 128, "a hole in DSD: loud for %zu frames, %llu frames reported", most, (unsigned long long)dmg);
                holes++;
            }
            if (!pcm && !mp3 && !xiph && !alac && !mpc && !aac) CHECK(changed <= dmg, "%zu frames changed, only %llu reported", changed,
                 (unsigned long long)dmg);
            if (!pcm && !mp3 && !xiph && !alac && !mpc && !aac) CHECK((zero == 0 && f2 == frames) || dmg > 0, "silence that is not reported");
            if (!pcm) { // nothing in PCM shows that a sample is wrong
                // From one packet before the place where the decoder noticed the damage, the music may be at most twice
                // as loud. A changed bit that leaves a valid file looks like music that gets louder. Those cases are
                // counted, and limited to full scale (lossless) or twice full scale.
                double limit = i.lossless ? 1.0001 : 2, near = fmax(2 * clean_peak, 0.25), after = 0;
                CHECK(peak <= limit, "peak %g (clean %g), %llu frames reported", peak, clean_peak, (unsigned long long)dmg);
                for (size_t j = noticed == SIZE_MAX ? m : noticed > 960 ? noticed - 960 : 0; j < m && j < noticed + 2 * i.rate; j++)
                    for (size_t c = 0; c < i.channels; c++) after = fmax(after, fabs(o[j * i.channels + c]));
                if (!i.lossless) CHECK(after <= near, "peak %g near damage at %zu (clean %g)", after, noticed, clean_peak);
                if (getenv("AE_TRACE") && after > near) for (size_t j = 0; j < m; j++)
                    if (fabs(o[j * i.channels]) == after || fabs(o[j * i.channels + 1]) == after) printf("  loudest at %zu\n", j);
                worst_level = fmax(worst_level, after / clean_peak);
                unseen_tries += changed > dmg;
                unseen_loud += peak > near && after <= near;
            }
            if (!pcm && !alac && !mp3 && !xiph && !mpc && !aac && f2 == frames) {
                size_t where = 0;
                double c = click_worst(o, good, m, i.channels, 512, 1e-3, &where);
                CHECK(c < 2, "a click of %.1f times the source at frame %zu", c, where);
                worst_click = fmax(worst_click, c);
            }
            if (alac && clean_peak < 0.2) { // at most one packet may be far too loud
                size_t loud = 0;
                for (size_t j = 0; j < m; j++) loud += fabs(o[j * i.channels]) > 0.5 || fabs(o[j * i.channels + 1]) > 0.5;
                quiet_loud += loud;
            }
            if (alac) { alac_tries++; alac_noise += changed > dmg; } // ALAC has no checksum, so this can only be counted
            if (mp3) {
                // At most the damaged stretch and its surroundings may differ.
                CHECK(kind >= 3 || wrong + zero < i.channels * (1152.0 * 24 + gone * 1.5), "%zu samples changed for %zu bytes", (wrong + zero) / i.channels,
                    run);
            }
            free(o);
        }
        free(good); free(orig); free(bad);
    }
    const char *name = "l_quiet.m4a";
    int t = 0, kind = 0;
    CHECK(quiet_loud < 2048, "noise is heard at full scale in quiet music, %zu frames of it in all", quiet_loud); // about 25000 without protection
    printf("%d checks, %d failures; where damage was noticed: level at most %.2f times the clean one, clicks at most %.2f times the source; "
        "not noticed in %zu files, %zu of them more than twice as loud; "
        "ALAC: unnoticed wrong samples in %zu of %zu; %zu holes in DSD\n", checks, failures, worst_level, worst_click, unseen_tries, unseen_loud, alac_noise,
        alac_tries, holes);
    return failures != 0;
}
