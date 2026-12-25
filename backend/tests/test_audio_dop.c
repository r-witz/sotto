// Tests DSD from the file to the card, unconverted: the source, the packing into DoP, and the whole engine with a card
// that only keeps time. Every frame given to a card that is open for DoP is checked. Built with -DAE_TEST.
// usage: test_dop EMPTY_DIR
#include "../src/audio_in.h"
#include "audio_dsd.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

extern uint32_t ae_device_test_rate;
extern int ae_dop_test_way;
extern const char *ae_dop_test_card;
extern void (*ae_device_test_opened)(uint32_t rate, uint32_t channels, ae_format format, int dop);
void ae_device_test_notify(ae_device *d, int type);
static _Atomic int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t dice(uint32_t n) { static uint32_t x = 1; x = x * 1664525u + 1013904223u; return (x >> 8) % n; }

static uint8_t *kept[4096];
static unsigned kept_n;
static ae_source *track(int kind, unsigned id, uint32_t rate, uint32_t ch, uint32_t frames) {
    size_t n;
    ae_source *s = NULL;
    uint8_t *f = kept[kept_n++] = dsd_file(kind, id, rate, ch, frames, &n);
    ae_result r = ae_source_open_memory(f, n, &s);
    CHECK(r == AE_OK, "kind %d, %u Hz, %u channels, %u frames: %s", kind, rate, ch, frames, ae_result_text(r));
    return s;
}
static void forget(void) { while (kept_n) free(kept[--kept_n]); }

// ------------------------------------------------------------------------------------------------ files

static bool has_dsd(const uint8_t *f, size_t n) {
    ae_source *s = NULL;
    bool yes = ae_source_open_memory(f, n, &s) == AE_OK && ae_source_has_dsd(s);
    ae_source_close(s);
    return yes;
}
static void files(void) {
    static const uint32_t rates[] = {2822400, 3072000, 5644800, 6144000, 11289600, 12288000}, lengths[] = {1, 2, 4095, 4096, 4097, 20001, 8192};
    static uint8_t out[8192 * 6];
    static double pcm[2048 * 6], all[20002 * 6];
    for (int kind = 0; kind < 3; kind++) for (uint32_t ch = 1; ch <= 6; ch++) for (int l = 0; l < 7; l++) {
        uint32_t frames = lengths[l], rate = rates[dice(6)];
        ae_source *s = track(kind, 7, rate, ch, frames);
        if (!s) continue;
        ae_info i;
        ae_source_info(s, &i);
        CHECK(ae_source_has_dsd(s) && i.codec == AE_CODEC_DSD && i.rate == rate / 8 && i.channels == ch && i.frames == frames, "kind %d, %u Hz, %u channels, "
            "%u frames: dsd %d, %u Hz, %u channels, %llu frames", kind, rate, ch, frames, ae_source_has_dsd(s), i.rate, i.channels,
            (unsigned long long)i.frames);
        size_t got, full = 0;
        while (ae_source_read(s, all + full * ch, frames + 1 - full, AE_F64, &got) == AE_OK) full += got;
        CHECK(full == frames, "as PCM %zu frames of %u", full, frames);
        uint64_t at = frames;
        for (int k = 0; k < 60; k++) {
            uint32_t what = dice(3), n = 1 + dice(what ? 5000 : 2048);
            if (what == 2 || at == frames) { at = dice(frames); CHECK(ae_source_seek(s, at) == AE_OK, "seek to %llu", (unsigned long long)at); }
            ae_result r = what ? ae_source_read_dsd(s, out, n, &got) : ae_source_read(s, pcm, n, AE_F64, &got);
            bool same = r == AE_OK && got && (!what || got == (n < frames - at ? n : frames - at));
            double off = 0;
            for (size_t f = 0; f < got; f++) for (uint32_t c = 0; c < ch; c++) {
                if (what) same &= out[f * ch + c] == dsd_byte(7, c, at + f);
                else off = fmax(off, fabs(pcm[f * ch + c] - all[(at + f) * ch + c])); // PCM read in between must come from the same position
            }
            CHECK(same && off < 1e-6, "kind %d, %u channels, %u frames: %s at %llu is wrong, off by %g: %s", kind, ch, frames, what ? "DSD" : "PCM",
                (unsigned long long)at, off, ae_result_text(r));
            at += got;
            CHECK(ae_source_position(s) == at, "position");
        }
        CHECK(ae_source_seek(s, frames) == AE_OK && ae_source_read_dsd(s, out, 9, &got) == AE_END && !got, "the end");
        ae_source_close(s);
        // A file that is cut short or slightly irregular is played as PCM.
        size_t n;
        uint8_t *f = dsd_file(kind, 7, rate, ch, frames, &n);
        size_t unused = kind == 2 ? frames * ch & 1 : (4096 - frames % 4096) % 4096;
        CHECK(has_dsd(f, n - unused) && !has_dsd(f, n - unused - 1), "kind %d, %u channels, %u frames: a file that is cut", kind, ch, frames);
        if (kind != 2) { f[73] = 8; CHECK(!has_dsd(f, n), "blocks of another size"); }
        free(f);
    }
    forget();
}

static void packing(void) {
    const uint8_t dsd[] = {0x12, 0xAB, 0x34, 0xCD, 0x69, 0x01, 0x96, 0x80}; // two channels, two frames
    static const uint8_t want[3][16] = {{0x34, 0x12, 0x05, 0xCD, 0xAB, 0x05, 0x96, 0x69, 0xFA, 0x80, 0x01, 0xFA},
        {0, 0x34, 0x12, 0x05, 0, 0xCD, 0xAB, 0x05, 0, 0x96, 0x69, 0xFA, 0, 0x80, 0x01, 0xFA},
        {0x34, 0x12, 0x05, 0, 0xCD, 0xAB, 0x05, 0, 0x96, 0x69, 0xFA, 0xFF, 0x80, 0x01, 0xFA, 0xFF}};
    for (int w = 0; w < 3; w++) {
        uint8_t out[16] = {0}, mark = 0x05;
        ae_dop_pack(dsd, 2, 2, (ae_dop_width)w, &mark, out);
        CHECK(!memcmp(out, want[w], 16) && mark == 0x05, "width %d", w);
    }
}

// ------------------------------------------------------------------------------------------------ the card

static uint8_t *tape;            // the DSD bytes the card received, channels interleaved
static size_t tape_n, tape_room; // in bytes
static uint32_t card_rate, card_channels;
static _Atomic int is_dop, opens, pcm_opens;
static _Atomic long pcm_heard, bytes_heard;
static uint8_t last_mark;
static ae_player *skips; // skips to another track while the card is being opened for this one
static ae_source *skips_to;
static void on_opened(uint32_t rate, uint32_t channels, ae_format f, int dop) {
    CHECK(!dop || f == AE_S32 || ae_dop_test_way > 1, "format %d", f);
    card_rate = rate;
    card_channels = channels;
    last_mark = 0;
    atomic_store(&is_dop, dop);
    atomic_fetch_add(dop ? &opens : &pcm_opens, 1);
    if (skips && rate == 705600 >> dop) {
        ae_player_set_current(skips, skips_to, &(ae_track){.id = 3});
        skips = NULL;
        usleep(30000); // until the player has noticed
    }
}
static void on_samples(const void *p, size_t n, uint32_t rate, uint32_t channels) {
    const uint8_t *x = p;
    bool good = rate == card_rate && channels == card_channels;
    if (!atomic_load(&is_dop)) {
        CHECK(good, "%u Hz, %u channels, opened with %u, %u", rate, channels, card_rate, card_channels);
        for (size_t i = 0; i < n * channels; i++) if (((const float *)p)[i] != 0) { atomic_fetch_add(&pcm_heard, 1); break; }
        return;
    }
    if (tape_n + n * channels * 2 > tape_room) tape = realloc(tape, tape_room = (tape_n + n * channels * 2) * 2);
    for (size_t i = 0; i < n; i++, x += 4 * channels) {
        good &= (x[3] == 0x05 || x[3] == 0xFA) && x[3] != last_mark;
        last_mark = x[3];
        for (uint32_t c = 0; c < channels; c++) good &= x[4 * c + 3] == last_mark && x[4 * c] == 0;
        for (uint32_t c = 0; c < channels; c++) tape[tape_n++] = x[4 * c + 2];
        for (uint32_t c = 0; c < channels; c++) tape[tape_n++] = x[4 * c + 1];
        if (x[2] != 0x69) atomic_fetch_add(&bytes_heard, 2);
    }
    CHECK(good, "a frame that is not DoP, or a mark that did not turn");
}

typedef struct { ae_player *p; ae_device *d; } engine;
static engine start(bool dop) {
    engine e = {0};
    tape_n = 0;
    atomic_store(&opens, 0); atomic_store(&pcm_opens, 0); atomic_store(&pcm_heard, 0); atomic_store(&bytes_heard, 0);
    ae_player_create(&(ae_player_config){.format = AE_F32}, &e.p);
    ae_result r = ae_device_open(e.p, &(ae_device_config){.backend = AE_BACKEND_NULL, .direct = 1, .latency = 0.02 + dice(999) * 1e-5, .dop = dop},
        &e.d); // random latency, so that the period is odd too
    CHECK(r == AE_OK, "open: %s", ae_result_text(r));
    return e;
}
static void finish(engine e) { ae_device_close(e.d); ae_player_destroy(e.p); forget(); }
static ae_output output(engine e) { ae_output o; ae_player_get_output(e.p, &o); return o; }
#define UNTIL(c) do { bool ok_ = false; for (int i_ = 0; i_ < 5000 && !(ok_ = (c)); i_++) usleep(1000); CHECK(ok_, "does not come: %s", #c); } while (0)
static bool ended(engine e) { ae_player_state s; ae_player_get_state(e.p, &s); return s.ended; }

// Reads the tape from frame i on. Silence is skipped; music must match the track from frame *f on. Returns the first
// frame that does not match.
static size_t follow(size_t i, uint32_t ch, unsigned id, uint64_t *f, uint64_t end) {
    for (size_t all = tape_n / ch; i < all && *f < end; i++) {
        if (tape[i * ch] == 0x69) { for (uint32_t c = 1; c < ch; c++) if (tape[i * ch + c] != 0x69) return i; continue; }
        for (uint32_t c = 0; c < ch; c++) if (tape[i * ch + c] != dsd_byte(id, c, *f)) return i;
        ++*f;
    }
    return i;
}
static size_t silence(size_t i, uint32_t ch) { // returns the first frame after the silence
    for (size_t all = tape_n; i * ch < all; i++) for (uint32_t c = 0; c < ch; c++) if (tape[i * ch + c] != 0x69) return i;
    return i;
}

static void plain(void) {
    static const uint32_t rates[] = {2822400, 3072000, 5644800, 11289600, 12288000}, channels[] = {2, 1, 6, 2, 2};
    for (int k = 0; k < 5; k++) for (int kind = 0; kind < 3; kind++) {
        uint32_t ch = channels[(k + kind) % 5], a = 50001 + 2 * dice(9999), b = 30000 + dice(9999);
        engine e = start(true);
        ae_player_set_current(e.p, track(kind, 1, rates[k], ch, a), &(ae_track){.id = 1});
        ae_player_set_next(e.p, track((kind + 1) % 3, 2, rates[k], ch, b), &(ae_track){.id = 2});
        ae_player_play(e.p);
        UNTIL(atomic_load(&bytes_heard) > 100);
        ae_output o = output(e);
        CHECK(o.dop && !o.why && o.bit_perfect && o.rate == rates[k] / 16 && o.device_rate == rates[k] / 16 && o.exclusive && o.format == AE_S32,
            "dop %d, why 0x%x, %u Hz, card %u Hz", o.dop, o.why, o.rate, o.device_rate);
        UNTIL(ended(e));
        finish(e);
        uint64_t f = 0, g = 0;
        size_t from = silence(0, ch), i = follow(from, ch, 1, &f, a), j = follow(i, ch, 2, &g, b);
        CHECK(f == a && g == b && silence(j, ch) == tape_n / ch, "wrong at frame %llu of %u, %llu of %u", (unsigned long long)f, a, (unsigned long long)g, b);
        CHECK(j - from == a + b, "%zu frames of silence in the music", j - from - a - b);
        CHECK(from >= rates[k] / 8 / 20, "only %zu frames of silence in front", from);
        CHECK(atomic_load(&opens) == 1 && !atomic_load(&pcm_heard), "opened %d times", opens);
    }
}

static void changes(void) {
    for (int way = 0; way < 4; way++) {
        engine e = start(true);
        const uint32_t n = 352800 * 2;
        ae_player_set_current(e.p, track(way % 3, 1, 2822400, 2, n), &(ae_track){.id = 1});
        ae_player_play(e.p);
        UNTIL(atomic_load(&bytes_heard) > 20000);
        double gains[AE_EQ_BANDS] = {3};
        uint32_t want = AE_WHY_DSD_CONVERTED | AE_WHY_LOSSY_SOURCE;
        if (way == 0) { ae_player_set_volume(e.p, 0.999); want |= AE_WHY_VOLUME; }
        if (way == 1) { ae_player_set_equaliser(e.p, gains); want |= AE_WHY_EQUALISER; }
        if (way == 2) { ae_player_set_gain(e.p, &(ae_track){.id = 1, .gain_db = -0.01}); want |= AE_WHY_TRACK_GAIN; }
        if (way == 3) { ae_player_set_crossfade(e.p, 2); want |= AE_WHY_CROSSFADE; }
        UNTIL(atomic_load(&pcm_heard) > 5);
        ae_output o = output(e);
        CHECK(!o.dop && o.why == want && o.rate == 352800, "way %d: dop %d, why 0x%x and not 0x%x, %u Hz", way, o.dop, o.why, want, o.rate);
        size_t before = tape_n / 2;
        long dsd = atomic_load(&bytes_heard);
        if (way == 0) ae_player_set_volume(e.p, 1);
        if (way == 1) ae_player_set_equaliser(e.p, NULL);
        if (way == 2) ae_player_set_gain(e.p, &(ae_track){.id = 1});
        if (way == 3) ae_player_set_crossfade(e.p, 0);
        UNTIL(atomic_load(&bytes_heard) > dsd + 20000);
        CHECK(output(e).dop, "way %d: no way back", way);
        ae_player_pause(e.p);
        usleep(50000);
        ae_player_play(e.p);
        UNTIL(ended(e));
        finish(e);
        uint64_t f = 0, g;
        size_t j = follow(0, 2, 1, &f, n), i;
        CHECK(j >= before, "way %d: wrong at frame %llu", way, (unsigned long long)f);
        for (i = before; i > 0 && tape[2 * i - 2] == 0x69; i--) {}
        CHECK(before - i >= 3528, "way %d: only %zu frames of silence before the card is closed", way, before - i);
        for (g = f; g < n - 4; g++) { bool here = true; for (size_t k = 0; k < 4; k++) here &= tape[(j + k) * 2] == dsd_byte(1, 0, g + k); if (here) break; }
        CHECK(g > f + 100 && g < n - 4, "way %d: goes on at frame %llu after %llu", way, (unsigned long long)g, (unsigned long long)f);
        i = follow(j, 2, 1, &g, n);
        CHECK(g == n && silence(i, 2) == tape_n / 2, "way %d: wrong at frame %llu of %u", way, (unsigned long long)g, n);
        CHECK(atomic_load(&opens) == 2 && atomic_load(&pcm_opens) == 1, "way %d: opened %d and %d times", way, opens, pcm_opens);
    }
}

static void refused(void) {
    for (int way = 0; way < 4; way++) {
        ae_device_test_rate = way == 1 ? 48000 : 0;
        engine e = start(way != 0);
        ae_player_set_current(e.p, track(0, 1, 2822400, 2, 352800), &(ae_track){.id = 1});
        ae_player_play(e.p);
        if (way == 2) { // unplugged
            UNTIL(atomic_load(&bytes_heard) > 20000);
            ae_device_test_notify(e.d, 1);
            ae_device_event ev = AE_DEVICE_NOTHING;
            UNTIL((ev = ae_device_poll_event(e.d)) != AE_DEVICE_NOTHING);
            CHECK(ev == AE_DEVICE_LOST, "event %d", ev);
            ae_player_play(e.p);
        }
        if (way == 3) { // a card without permission for DoP, opened while the track plays
            UNTIL(atomic_load(&bytes_heard) > 20000);
            ae_device_close(e.d);
            ae_device_open(e.p, &(ae_device_config){.backend = AE_BACKEND_NULL, .direct = 1, .latency = 0.02}, &e.d);
            ae_player_play(e.p);
        }
        UNTIL(atomic_load(&pcm_heard) > 5);
        ae_output o = output(e);
        uint32_t want = AE_WHY_LOSSY_SOURCE | AE_WHY_DSD_CONVERTED | (way == 1 || way == 2 ? AE_WHY_DSD_REFUSED : 0) | (way == 1 ? AE_WHY_RESAMPLED : 0);
        CHECK(!o.dop && o.why == want && atomic_load(&opens) == (way > 1),
            "way %d: dop %d, why 0x%x and not 0x%x, opened %d times", way, o.dop, o.why, want, opens);
        UNTIL(ended(e));
        finish(e);
        ae_device_test_rate = 0;
    }
}

// ------------------------------------------------------------------------------------------------ ALSA, with a card that is a file

static void in_time(const void *p, size_t n, uint32_t rate, uint32_t channels) { (void)p; (void)channels; usleep((unsigned)(n * 1000000ull / rate)); }
static void alsa(const char *dir) {
    static const uint32_t rates[] = {2822400, 3072000, 5644800, 11289600};
    char conf[4200], raw[4200];
    snprintf(conf, sizeof conf, "%s/asound.conf", dir);
    snprintf(raw, sizeof raw, "%s/card.raw", dir);
    FILE *f = fopen(conf, "w");
    if (!f) { CHECK(false, "cannot write %s", conf); return; }
    fprintf(f, "ctl.hw { @args [ CARD ] @args.CARD { type string } type hw card $CARD }\n");
    fprintf(f, "pcm.hw { @args [ CARD DEV ] @args.CARD { type string } @args.DEV { type integer default 0 }\n"
        " type file file \"%s\" format raw slave.pcm { type null } }\n", raw);
    fclose(f);
    setenv("ALSA_CONFIG_PATH", conf, 1);
    ae_dop_test_card = "Maker Converter at usb-1";
    ae_device_test_tap = in_time; // this card takes everything at once
    for (int way = 0; way < 3; way++) for (int k = 0; k < 4; k++) {
        uint32_t ch = (uint32_t[]){2, 6, 1, 2}[k], a = 60001 + 2 * dice(9999), b = 50000 + dice(9999);
        ae_dop_test_way = way + 1;
        remove(raw);
        engine e = {0};
        ae_player_create(&(ae_player_config){.format = AE_F32}, &e.p);
        ae_result r = ae_device_open(e.p, &(ae_device_config){.backend = AE_BACKEND_ALSA, .name = "hw:CARD=dsd,DEV=0", .direct = 1, .dop = 1}, &e.d);
        CHECK(r == AE_OK, "open: %s", ae_result_text(r));
        if (r != AE_OK) return;
        ae_player_set_current(e.p, track(k % 3, 1, rates[k], ch, a), &(ae_track){.id = 1});
        ae_player_set_next(e.p, track((k + 1) % 3, 2, rates[k], ch, b), &(ae_track){.id = 2});
        ae_player_play(e.p);
        UNTIL(output(e).dop);
        ae_output o = output(e);
        CHECK(o.dop && !o.why && o.device_rate == rates[k] / 16 && o.format == (way ? AE_S24 : AE_S32), "dop %d, why 0x%x, %u Hz, format %d", o.dop, o.why,
            o.device_rate, o.format);
        UNTIL(ended(e));
        finish(e);
        size_t size = way == 1 ? 3 : 4, n;
        if (!(f = fopen(raw, "rb"))) { CHECK(false, "no %s", raw); return; }
        uint8_t *x = malloc(64 << 20), mark = 0;
        n = fread(x, 1, 64 << 20, f) / size / ch;
        fclose(f);
        tape = realloc(tape, tape_room = n * ch * 2);
        tape_n = 0;
        bool good = n > 0;
        for (size_t i = 0; i < n; i++) {
            const uint8_t *y = x + i * ch * size + (way == 0); // the lowest of the 24 bits
            good &= (y[2] == 0x05 || y[2] == 0xFA) && y[2] != mark;
            mark = y[2];
            for (uint32_t c = 0; c < ch; c++) good &= y[c * size + 2] == mark;
            for (uint32_t c = 0; c < ch; c++) tape[tape_n++] = y[c * size + 1];
            for (uint32_t c = 0; c < ch; c++) tape[tape_n++] = y[c * size];
        }
        free(x);
        uint64_t g = 0, h = 0;
        size_t from = silence(0, ch), j = follow(follow(from, ch, 1, &g, a), ch, 2, &h, b);
        CHECK(good, "way %d: a wrong mark", way);
        CHECK(g == a && h == b && j - from == a + b && silence(j, ch) == tape_n / ch,
            "way %d, %u Hz, %u channels: %llu of %u, %llu of %u, %zu silent", way, rates[k], ch,
            (unsigned long long)g, a, (unsigned long long)h, b, j - from - a - b);
    }
    ae_dop_test_way = 0;
    // After a pause of 10 s the card is closed. If another card has its name when playback resumes, that card gets PCM.
    static _Atomic int again;
    for (int other = 0; other < 2; other++) {
        ae_dop_test_card = "Maker Converter at usb-1";
        ae_player *p;
        ae_device *d;
        ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
        ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_ALSA, .name = "hw:CARD=dsd,DEV=0", .direct = 1, .dop = 1}, &d);
        atomic_store(&opens, 0);
        ae_player_set_current(p, track(0, 1, 2822400, 2, 352800 * 5), &(ae_track){.id = 1});
        ae_player_play(p);
        UNTIL(atomic_load(&opens) == 1);
        usleep(300000);
        ae_player_pause(p);
        usleep(9500000);
        CHECK(!remove(raw), "closed too early");
        usleep(1500000);
        if (other) ae_dop_test_card = "Maker Loudspeaker at usb-1";
        atomic_store(&again, atomic_load(&pcm_opens));
        ae_player_play(p);
        engine e = {p, d};
        ae_output o;
        UNTIL((o = output(e), other ? !o.dop && atomic_load(&pcm_opens) > again : o.dop && atomic_load(&opens) == 2));
        CHECK(other ? (o.why & AE_WHY_DSD_REFUSED) && !atomic_load(&is_dop) : !o.why, "other %d: why 0x%x", other, o.why);
        ae_player_state s;
        ae_player_get_state(p, &s);
        CHECK(s.position > 50000 && s.position < 400000, "goes on at %llu", (unsigned long long)s.position);
        finish(e);
    }
    // After a restart, the app says which card was allowed.
    for (int other = 0; other < 2; other++) {
        ae_dop_test_card = other ? "Maker Loudspeaker at usb-1" : "Maker Converter at usb-1";
        ae_player *p;
        ae_device *d;
        ae_player_create(&(ae_player_config){.format = AE_F32}, &p);
        atomic_store(&opens, 0);
        ae_device_open(p, &(ae_device_config){.backend = AE_BACKEND_ALSA, .name = "hw:CARD=dsd,DEV=0", .direct = 1, .dop = 1,
            .dop_card = "Maker Converter at usb-1"}, &d);
        ae_player_set_current(p, track(0, 1, 2822400, 2, 352800), &(ae_track){.id = 1});
        ae_player_play(p);
        engine e = {p, d};
        ae_output o;
        UNTIL((o = output(e), o.device_rate && o.dop == !other));
        CHECK(other ? (o.why & AE_WHY_DSD_REFUSED) && !atomic_load(&is_dop) : !o.why, "started anew, other %d: why 0x%x", other, o.why);
        finish(e);
    }
    ae_dop_test_card = NULL;
}

// While DoP plays, the output changes to a device without permission. That device must never be opened for DoP.
static void other_device(void) {
    engine e = start(true);
    ae_player_set_current(e.p, track(0, 1, 2822400, 2, 352800 * 60), &(ae_track){.id = 1});
    ae_player_play(e.p);
    for (int i = 0; i < 40; i++) {
        long heard = atomic_load(&bytes_heard);
        UNTIL(atomic_load(&bytes_heard) > heard + 2000);
        ae_device_close(e.d);
        int before = atomic_load(&opens);
        ae_device_open(e.p, &(ae_device_config){.backend = AE_BACKEND_NULL, .direct = i & 1, .latency = 0.02}, &e.d);
        if (i & 2) ae_player_dop(e.p, AE_DOP_ON); // even if the player wrongly believes that DoP is on
        ae_player_play(e.p);
        long pcm = atomic_load(&pcm_heard);
        UNTIL(atomic_load(&pcm_heard) > pcm + 1);
        CHECK(atomic_load(&opens) == before && !output(e).dop, "round %d: DoP where it is not allowed", i);
        ae_device_close(e.d);
        ae_device_open(e.p, &(ae_device_config){.backend = AE_BACKEND_NULL, .direct = 1, .latency = 0.02, .dop = 1}, &e.d);
        ae_player_play(e.p);
    }
    finish(e);
}

// Files that were not written to their end. In DSD the zeros there would be the highest voltage. They must become
// silence, as DSD and as PCM, and be reported.
static void holes(void) {
    enum { N = 100000, FROM = 60000 };
    static uint8_t a[N * 2], b[N * 2];
    static double x[N * 2];
    for (int kind = 0; kind < 3; kind++) for (uint32_t ch = 1; ch < 3; ch++) for (int ones = 0; ones < 2; ones++) for (int over = 0; over < 2; over++) {
        size_t n, got, at = 0;
        uint8_t *f = dsd_file(kind, 5, 2822400, ch, N, &n);
        size_t from = n - (size_t)(N - FROM) * ch + dice(5000);
        memset(f + from, ones ? 0xFF : 0, over ? n - from : 30000);
        ae_source *s;
        CHECK(ae_source_open_memory(f, n, &s) == AE_OK && ae_source_has_dsd(s), "open");
        while (at < N && ae_source_read_dsd(s, a + at * ch, 1 + dice(3000), &got) == AE_OK) at += got;
        CHECK(at == N && ae_source_damaged_frames(s) >= 30000 / ch - 4096 * (kind != 2), "%zu frames, %llu damaged", at,
            (unsigned long long)ae_source_damaged_frames(s));
        size_t wrong = 0, flat = 0, run = 0;
        for (size_t i = 0; i < N; i++) {
            wrong += a[i * ch] != dsd_byte(5, 0, i) && a[i * ch] != 0x69;
            run = (a[i * ch] == 0 || a[i * ch] == 0xFF) ? run + 1 : 0;
            if (run > flat) flat = run;
        }
        CHECK(!wrong && flat <= 16, "kind %d: %zu wrong, %zu in a row", kind, wrong, flat);
        for (int k = 0; k < 40; k++) { // the same bytes from any position, in any size
            uint64_t to = dice(N);
            CHECK(ae_source_seek(s, to) == AE_OK && ae_source_read_dsd(s, b, 1 + dice(5000), &got) == AE_OK && !memcmp(b, a + to * ch, got * ch),
                "at %u", (unsigned)to);
        }
        ae_source_close(s);
        CHECK(ae_source_open_memory(f, n, &s) == AE_OK, "open");
        at = 0;
        while (at < N && ae_source_read(s, x + at * ch, 4096, AE_F64, &got) == AE_OK) at += got;
        double before = 0, in = 0; // the test bytes are noise; nothing after them may be louder
        for (size_t i = 1000; i < (FROM - 4096) * ch; i++) before = fmax(before, fabs(x[i]));
        for (size_t i = FROM * ch; i < N * ch; i++) in = fmax(in, fabs(x[i]));
        double after = 0; // the hole lasts to the end: a fade of 10 ms from the start of its packet, then silence
        for (size_t i = (FROM + 5000 + 4096 + 3528) * ch; over && i < N * ch; i++) after = fmax(after, fabs(x[i]));
        CHECK(after == 0, "kind %d, %u channels: %g long after the end", kind, ch, after);
        CHECK(at == N && in <= before * 1.05 && ae_source_damaged_frames(s) > 5000,
            "kind %d, %u channels: %zu frames, %.3f after %.3f", kind, ch, at, in, before);
        ae_source_close(s);
        free(f);
    }
}

// Tests how a card is identified. For HDMI the name includes the screen, and is empty when no screen is connected. The
// two functions replace ALSA's.
int snd_card_get_index(const char *name);
int snd_card_get_index(const char *name) { return strcmp(name, "dsd") ? -1 : 7; }
int snd_card_get_longname(int card, char **out);
int snd_card_get_longname(int card, char **out) { return card == 7 && (*out = strdup("Maker Card at pci-1")) ? 0 : -1; }
static void put(const char *dir, const char *name, const char *text) {
    char path[4200];
    snprintf(path, sizeof path, "%s/card7/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); } else CHECK(0, "%s", path);
}
static void names(const char *dir) {
    char path[4200], cmd[4300], out[256];
    snprintf(path, sizeof path, "%s/cards", dir);
    snprintf(cmd, sizeof cmd, "mkdir -p '%s/card7/pcm0p' '%s/card7/pcm3p'", path, path);
    if (system(cmd)) CHECK(0, "%s", cmd);
    ae_test_cards = path;
    put(path, "pcm0p/info", "card: 7\nid: Analog\n");
    put(path, "pcm3p/info", "card: 7\nid: HDMI 0\n");
    put(path, "eld#2.0", "monitor_present\t\t0\neld_valid\t\t0\n");
    put(path, "eld#2.1", "monitor_present\t\t0\neld_valid\t\t0\n");
#define NAME(name, want) do { ae_alsa_card(NULL, name, true, out); CHECK(!strcmp(out, want), "%s is \"%s\"", name, out); } while (0)
    NAME("hw:CARD=dsd,DEV=0", "Maker Card at pci-1");
    NAME("hw:dsd,0", "Maker Card at pci-1");
    NAME("hw:CARD=dsd,DEV=3", "");
    NAME("hw:CARD=dsd,DEV=9", "");
    NAME("hw:CARD=other,DEV=0", "");
    put(path, "eld#2.1", "monitor_present\t\t1\neld_valid\t\t1\nmonitor_name\t\tRECEIVER X\nconnection_type\t\tHDMI\n");
    NAME("hw:CARD=dsd,DEV=3", "Maker Card at pci-1, 2.1 RECEIVER X");
    NAME("hw:CARD=dsd,DEV=0", "Maker Card at pci-1");
    ae_test_cards = "/proc/asound";
}

// After a card was lost, whatever has its name gets PCM, even if the player wrongly believes that DoP is on.
static void lost(void) {
    engine e = start(true);
    ae_player_set_current(e.p, track(0, 1, 2822400, 2, 352800 * 60), &(ae_track){.id = 1});
    ae_player_play(e.p);
    UNTIL(atomic_load(&bytes_heard) > 2000);
    ae_device_test_notify(e.d, 1);
    UNTIL(!output(e).dop);
    ae_player_dop(e.p, AE_DOP_ON);
    ae_player_play(e.p);
    UNTIL(atomic_load(&pcm_heard) > 1);
    CHECK(atomic_load(&opens) == 1 && !output(e).dop, "DoP after a loss");
    finish(e);
}

// As soon as a call makes DSD output wrong (volume, equaliser, pause), not one more byte of music is sent, even while
// the card is still open for DoP.
static void at_once(void) {
    static uint8_t x[2 * 1000];
    for (int what = 0; what < 4; what++) {
        ae_player *p;
        ae_player_create(&(ae_player_config){.format = AE_F64, .manual = 1}, &p);
        ae_player_dop(p, AE_DOP_ON);
        ae_player_set_current(p, track(0, 1, 2822400, 2, 90000), &(ae_track){.id = 1});
        ae_player_play(p);
        while (ae_player_pump(p)) {}
        CHECK(ae_player_accept_as(p, 352800, 2, 352800, 2, true) == AE_OK, "accept");
        while (ae_player_pump(p)) {}
        CHECK(ae_player_render_dsd(p, x, 1000, 2) == 1000, "no music");
        if (what == 0) ae_player_set_volume(p, 0.999);
        if (what == 1) ae_player_set_volume(p, 0);
        if (what == 2) ae_player_set_equaliser(p, (double[AE_EQ_BANDS]){1});
        if (what == 3) ae_player_pause(p);
        CHECK(ae_player_render_dsd(p, x, 1000, 2) == 0, "%d: music goes on", what);
        for (int i = 0; i < 2000; i++) if (x[i] != 0x69) { CHECK(0, "%d: no silence", what); break; }
        ae_player_destroy(p);
        forget();
    }
}

// The user skips back while the card is being opened for a track of another rate. It is opened again, and nothing is
// resampled.
static void skipped(void) {
    for (int dop = 0; dop < 2; dop++) {
        engine e = start(dop);
        ae_player_set_current(e.p, track(0, 1, 2822400, 2, 352800 * 9), &(ae_track){.id = 1});
        ae_player_play(e.p);
        UNTIL(output(e).device_rate == 352800 >> dop);
        skips_to = track(0, 3, 2822400, 2, 60000);
        skips = e.p;
        ae_player_set_current(e.p, track(0, 2, 5644800, 2, 705600), &(ae_track){.id = 2});
        ae_player_state s;
        UNTIL((ae_player_get_state(e.p, &s), s.track == 3 && s.position > 1000));
        ae_output o = output(e);
        CHECK(!skips && o.device_rate == 352800 >> dop && o.dop == dop && !(o.why & AE_WHY_RESAMPLED), "dop %d: %u Hz, why 0x%x", dop, o.device_rate, o.why);
        UNTIL(ended(e));
        finish(e);
    }
}

// Everything at once. on_samples checks what the card gets.
static void storm(void) {
    static const uint32_t rates[] = {2822400, 2822400, 5644800, 11289600};
    for (int round = 0; round < 12; round++) {
        engine e = start(true);
        for (int i = 0; i < 60; i++) {
            uint32_t what = dice(12);
            unsigned id = 1 + dice(200);
            double gains[AE_EQ_BANDS] = {1};
            if (what < 2) ae_player_set_current(e.p, track((int)dice(3), id, rates[dice(4)], 1 + dice(3), 1 + dice(90000)),
                &(ae_track){.id = id, .gain_db = dice(4) ? 0 : -3});
            else if (what < 4) ae_player_set_next(e.p, track((int)dice(3), id, rates[dice(4)], 2, 1 + dice(90000)), &(ae_track){.id = id});
            else if (what == 4) ae_player_seek(e.p, dice(90000));
            else if (what == 5) ae_player_pause(e.p);
            else if (what == 6) ae_player_set_volume(e.p, dice(3) ? 1 : 0.5);
            else if (what == 7) ae_player_set_equaliser(e.p, dice(3) ? NULL : gains);
            else if (what == 8) ae_player_set_crossfade(e.p, dice(3) ? 0 : 0.1);
            else if (what == 9 && round % 4 == 3) ae_device_test_notify(e.d, dice(2) ? 1 : 2);
            else ae_player_play(e.p);
            usleep(dice(3) ? dice(3000) : dice(120000));
        }
        ae_player_set_volume(e.p, 1); // back to a state in which DoP plays
        ae_player_set_equaliser(e.p, NULL);
        ae_player_set_crossfade(e.p, 0);
        ae_player_set_current(e.p, track(0, 1, 2822400, 2, 40001), &(ae_track){.id = 1});
        ae_player_play(e.p);
        ae_player_state s = {0};
        UNTIL((ae_player_get_state(e.p, &s), s.ended && s.track == 1));
        CHECK(s.position == 40001 && (round % 4 == 3 || output(e).dop || output(e).why == AE_WHY_NOTHING_PLAYING), "round %d: at %llu, why 0x%x", round,
            (unsigned long long)s.position, output(e).why);
        finish(e);
        if (round % 4 == 3) continue;
        size_t i = tape_n / 2 - 1; // this track is the last on the tape, and complete
        while (i > 0 && tape[i * 2] == 0x69) i--;
        uint64_t f = 0;
        follow(i > 40000 ? i - 40000 : 0, 2, 1, &f, 40001);
        CHECK(f == 40001, "round %d: the last track differs at frame %llu", round, (unsigned long long)f);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    ae_device_test_tap = on_samples;
    ae_device_test_opened = on_opened;
    packing();
    files();
    plain();
    changes();
    refused();
    other_device();
    holes();
    names(argv[1]);
    lost();
    at_once();
    skipped();
    storm();
    alsa(argv[1]);
    printf("dop: %d checks, %d failures\n", checks, failures);
    free(tape);
    return failures != 0;
}
