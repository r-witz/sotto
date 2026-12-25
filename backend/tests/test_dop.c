// Tests DSD as DoP, from the player through the real engine to a simulated card. Every frame that the card gets must
// have the correct marker, and its content must be the file, bit for bit, or silence (0x69). This holds across joins,
// pause, skip, seek, a volume that is changed and restored, the end of the queue, and the loss of the output.
// The bytes of the test tracks encode the track and the position. This file includes player.c, so do not link that as
// well.
#include "test.h"
#include "../src/player.h"
#include <time.h>

static ae_result cards_open(void (*news)(void *user), void *user, ae_outputs **out);
static void cards_close(ae_outputs *o);
static ae_result cards_list(ae_outputs *o, ae_output_info *list, uint32_t room, uint32_t *count);
static ae_result card_open(ae_player *p, const ae_device_config *c, ae_device **out);
static void card_shut(ae_device *d);
#define ae_device_open card_open
#define ae_device_close card_shut
#define ae_outputs_open cards_open
#define ae_outputs_close cards_close
#define ae_outputs_list cards_list
#include "../src/player.c"
#undef ae_device_open
#undef ae_device_close

// Hooks of the engine when it is built for tests. Its silent device then acts as our card, which supports every rate,
// or only this one.
extern uint32_t ae_device_test_rate;
extern void (*ae_device_test_tap)(const void *samples, size_t frames, uint32_t rate, uint32_t channels);
extern void (*ae_device_test_opened)(uint32_t rate, uint32_t channels, ae_format format, int dop);
void ae_device_test_notify(ae_device *d, int type);
enum { STOPPED = 1 }; // a value of ma_device_notification_type

static void rest_ms(u32 ms) { nanosleep(&(struct timespec){ ms / 1000, ms % 1000 * 1000000l }, NULL); }
static u64 seed = 0x1234567;
static u32 rnd(u32 n) { u64 s = seed; s ^= s << 13; s ^= s >> 7; s ^= s << 17; seed = s; return (u32)((s >> 32) * n >> 32); }

// ================================================================================ the files

enum { SECOND = 352800, PCM = 7, DSD128 = 8, BLOCK = 4096 }; // SECOND: bytes per channel in a second of DSD64
static const u32 bytes_of[] = { 0, SECOND, SECOND - 3001, SECOND + 1000, 20 * SECOND, 20 * SECOND + 1, 20 * SECOND, 0, 20 * SECOND };

// Two bytes of both channels encode the number of the track and of the frame, mixed so well that they look like noise.
// One frame is enough to find the position.
static u32 mix(u32 x) { x ^= x >> 15; x *= 0x2c1b3c6dU; x ^= x >> 12; x *= 0x297a2d39U; return x ^ x >> 15; }
static u32 inverse(u32 a) { u32 x = a; for (int i = 0; i < 5; i++) x *= 2 - a * x; return x; }
static u32 unmix(u32 x)
{
    x ^= x >> 15 ^ x >> 30;
    x *= inverse(0x297a2d39U);
    x ^= x >> 12 ^ x >> 24;
    x *= inverse(0x2c1b3c6dU);
    return x ^ x >> 15 ^ x >> 30;
}
typedef struct pair { u8 left, right; } pair; // 8 bits of each channel, the oldest in the highest bit
static pair byte_of(u32 track, u32 n)
{
    u32 v = mix(track << 24 | n / 2);
    return n & 1 ? (pair){ (u8)(v >> 16), (u8)v } : (pair){ (u8)(v >> 24), (u8)(v >> 8) };
}
static bool equal(pair a, pair b) { return a.left == b.left && a.right == b.right; }
static u8 turned(u8 b) { u8 r = 0; for (int i = 0; i < 8; i++) r |= (u8)((b >> i & 1) << (7 - i)); return r; }

static struct { u8 *at; size_t size; } made[DSD128 + 1];
static void make_dsf(u32 track) // the oldest bit is the lowest; blocks alternate between the channels; zeros after the end
{
    u32 n = bytes_of[track], blocks = (n + BLOCK - 1) / BLOCK;
    u64 data = (u64)blocks * 2 * BLOCK, size = 92 + data;
    struct __attribute__((packed)) {
        u32 a; u64 a_size, all, tags;
        u32 b; u64 b_size; u32 version, id, type, channels, rate, bits; u64 samples; u32 block, zero;
        u32 c; u64 c_size;
    } h = { so_l32("DSD "), 28, size, 0, so_l32("fmt "), 52, 1, 0, 2, 2, SECOND * 8 * (track == DSD128 ? 2 : 1), 1, (u64)n * 8, BLOCK, 0,
        so_l32("data"), 12 + data };
    _Static_assert(sizeof h == 92, "the head of a DSF");
    u8 *f = calloc(1, size), turn[256];
    for (u32 i = 0; i < 256; i++) turn[i] = turned((u8)i);
    memcpy(f, &h, sizeof h);
    for (u32 i = 0; i < n; i++) {
        pair x = byte_of(track, i);
        u8 *at = f + sizeof h + (size_t)(i / BLOCK) * 2 * BLOCK + i % BLOCK;
        at[0] = turn[x.left];
        at[BLOCK] = turn[x.right];
    }
    made[track].at = f;
    made[track].size = size;
}
static void make_wav(void) // 1 s of silence as PCM
{
    u32 data = 48000 * 4;
    struct __attribute__((packed)) { u32 a, size, b, c, c_size; u16 format, channels; u32 rate, a_second; u16 frame, bits; u32 d, d_size; } h = {
        so_l32("RIFF"), 36 + data, so_l32("WAVE"), so_l32("fmt "), 16, 1, 2, 48000, 192000, 4, 16, so_l32("data"), data };
    made[PCM].size = sizeof h + data;
    made[PCM].at = calloc(1, made[PCM].size);
    memcpy(made[PCM].at, &h, sizeof h);
}

// ================================================================================ the card, and what it receives

// A sound that begins here after `silent` bytes of silence. left, left_at: the track before it, and where that stopped.
typedef struct start { u32 track, at, silent, left, left_at; } start;
static struct {
    so_mutex lock;
    ae_device *device;
    bool dop, allowed;           // dop: the card is open for DoP; allowed: the player permitted it when it opened the device
    ae_format format;
    u32 rate, opens, dop_opens;
    u32 marker;                  // of the previous frame; 0: none since the card was opened
    u64 frames, music, pcm;      // DoP: frames in total, and bytes of tracks; pcm: frames of PCM
    double limit, loudest[3];    // the highest level this output may get, and the highest each one got: speaker, dac, phones
    u32 which;
    u32 wrong, most;             // most: the most frames in one call
    const char *why;             // the first error
    u32 track, at;               // the byte that must come next if the track continues
    bool sounds;
    u32 silent;                  // bytes of silence since the last sound
    pair unknown[6]; u32 unknown_count; // sounds whose position is not known yet
    start log[4096]; u32 count;
} card;
static void wrong(const char *why) { if (!card.wrong++) card.why = why; }

static void find_place(void)
{
    for (u32 odd = 0; odd < 2; odd++) {
        const pair *a = card.unknown + odd, *b = a + 1;
        u32 v = unmix((u32)a->left << 24 | (u32)b->left << 16 | (u32)a->right << 8 | b->right), track = v >> 24, at = (v & 0xffffff) * 2 - odd;
        bool ok = track && track < SO_LEN(bytes_of) && (v & 0xffffff || !odd) && at + 6 <= bytes_of[track];
        for (u32 i = 0; ok && i < 6; i++) ok = equal(card.unknown[i], byte_of(track, at + i));
        if (!ok) continue;
        if (card.count < SO_LEN(card.log)) card.log[card.count++] = (start){ track, at, card.silent, card.track, card.at };
        card.track = track;
        card.at = at + 6;
        card.music += 6;
        card.silent = 0;
        card.sounds = true;
        return;
    }
    wrong("bytes that are of no track");
}

static void hear(pair x)
{
    bool quiet = x.left == 0x69 && x.right == 0x69;
    if (!card.unknown_count && card.at < bytes_of[card.track] && equal(x, byte_of(card.track, card.at)) && (card.sounds || !quiet)) {
        card.at++; // continues where it was, perhaps after a pause
        card.music++;
        card.silent = 0;
        card.sounds = true;
    } else if (!card.unknown_count && quiet) {
        card.silent++;
        card.sounds = false;
    } else {
        card.unknown[card.unknown_count++] = x;
        if (card.unknown_count == SO_LEN(card.unknown)) { find_place(); card.unknown_count = 0; }
    }
}

static double sample_of(const void *samples, size_t i, ae_format f)
{
    const u8 *b = samples;
    return f == AE_F32 ? (double)((const float *)samples)[i] : f == AE_S16 ? ((const i16 *)samples)[i] / 32768.0
        : f == AE_S24 ? (i32)((u32)b[i * 3] << 8 | (u32)b[i * 3 + 1] << 16 | (u32)b[i * 3 + 2] << 24) / 2147483648.0 : ((const i32 *)samples)[i] / 2147483648.0;
}
static void tap(const void *samples, size_t frames, uint32_t rate, uint32_t channels)
{
    so_lock(&card.lock);
    card.most = SO_MAX(card.most, (u32)frames);
    if (!card.dop) {
        card.pcm += frames;
        double most = 0;
        for (size_t i = 0; i < frames * channels; i++) most = SO_MAX(most, fabs(sample_of(samples, i, card.format)));
        card.loudest[card.which] = SO_MAX(card.loudest[card.which], most);
        if (most > card.limit) wrong("louder than this output is set to");
    }
    else if (channels != 2 || rate != card.rate || card.format != AE_S32) wrong("another rate, not two channels or not 32 bits");
    else for (size_t i = 0; i < frames; i++) {
        u32 left = so_l32((const u8 *)samples + i * 8), right = so_l32((const u8 *)samples + i * 8 + 4), marker = left >> 24;
        if ((left | right) & 0xff) wrong("something below the 24 bits");
        if (marker != right >> 24 || (marker != 0x05 && marker != 0xfa) || marker == card.marker) wrong("not the marker whose turn it is");
        card.marker = marker;
        card.frames++;
        hear((pair){ (u8)(left >> 16), (u8)(right >> 16) });
        hear((pair){ (u8)(left >> 8), (u8)(right >> 8) });
    }
    so_unlock(&card.lock);
}
static void opened(uint32_t rate, uint32_t channels, ae_format format, int dop)
{
    (void)channels;
    so_lock(&card.lock);
    if (dop && !card.allowed) wrong("open for DoP, and nobody allowed it");
    card.dop = dop;
    card.rate = rate;
    card.format = format;
    card.marker = card.unknown_count = 0;
    card.sounds = false;
    card.opens++;
    card.dop_opens += dop != 0;
    so_unlock(&card.lock);
}
static struct {
    u32 count;                                      // 2: the converter is connected
    bool phones, phones_default, busy;              // busy: another program holds the converter
    u32 rate;                                       // the only rate that the converter supports; 0: every rate
    double limit[3];                                // 0: none
    void (*changed)(void *user); void *user;
} cards;
static const char *const ids[] = { "speaker", "dac", "phones" };
#define SET(x, v) __atomic_store_n(&cards.x, v, __ATOMIC_SEQ_CST)
#define GET(x) __atomic_load_n(&cards.x, __ATOMIC_SEQ_CST)

static ae_result card_open(ae_player *p, const ae_device_config *c, ae_device **out)
{
    u32 which = 0;
    while (which < 3 && (!c->name || strcmp(c->name, ids[which]))) which++;
    so_lock(&card.lock);
    card.allowed = c->dop && c->direct && which == 1;
    if (c->dop && !card.allowed) wrong("the player allowed DoP for another output, or through the mixer");
    if (which == 3) wrong("an output without a name: the system may move it, with its volume");
    bool pretended = c->backend == AE_BACKEND_NULL; // any other backend could be heard
    if (!pretended) wrong("a real output was asked for");
    card.which = which % 3;
    card.limit = cards.limit[which % 3] > 0 ? cards.limit[which % 3] : 1e9;
    so_unlock(&card.lock);
    ae_device_test_rate = which == 1 ? GET(rate) : 0; // no other device is open here that could read it
    ae_result r = pretended && !(which == 1 && GET(busy)) ? ae_device_open(p, c, out) : AE_ERR_DEVICE;
    so_lock(&card.lock);
    card.device = r == AE_OK ? *out : NULL;
    so_unlock(&card.lock);
    return r;
}
static void card_shut(ae_device *d)
{
    so_lock(&card.lock);
    card.device = NULL;
    so_unlock(&card.lock);
    ae_device_close(d);
}
static void lose(void) // the notification of the system when the cable is pulled out
{
    so_lock(&card.lock);
    if (card.device) ae_device_test_notify(card.device, STOPPED);
    so_unlock(&card.lock);
}

static ae_result cards_open(void (*news)(void *user), void *user, ae_outputs **out)
{
    so_lock(&card.lock);
    cards.changed = news;
    cards.user = user;
    so_unlock(&card.lock);
    *out = (ae_outputs *)&cards;
    return AE_OK;
}
static void nobody(void *user) { (void)user; }
static void cards_close(ae_outputs *o) { (void)o; so_lock(&card.lock); cards.changed = nobody; so_unlock(&card.lock); }
static void cards_news(void) { so_lock(&card.lock); cards.changed(cards.user); so_unlock(&card.lock); }
static ae_result cards_list(ae_outputs *o, ae_output_info *list, uint32_t room, uint32_t *count)
{
    (void)o;
    bool second = GET(phones_default), there[] = { true, GET(count) == 2, GET(phones) };
    const ae_output_info all[] = {
        { .backend = AE_BACKEND_NULL, .id = "speaker", .name = "Speaker", .is_default = !second, .rate = 48000, .bits = 16 },
        { .backend = AE_BACKEND_NULL, .id = "dac", .name = "A converter", .can_direct = 1, .rate = 705600, .bits = 24, .about = "Its maker, port 1" },
        { .backend = AE_BACKEND_NULL, .id = "phones", .name = "Headphones", .is_default = second, .rate = 48000, .bits = 16 } };
    *count = 0;
    for (u32 i = 0; i < 3; i++) if (there[i]) { if (*count < room) list[*count] = all[i]; ++*count; }
    return AE_OK;
}
static void plug(bool in) { SET(count, in ? 2 : 1); cards_news(); }

// Gives the card sounds made here, correct or with one fault. It must report every fault, and nothing else.
static void test_card(void)
{
    enum { RIGHT, MARKER, SIDES, LOW, BIT, LOST_BYTE, LOST_FRAME, TWICE, ZEROS, TURNED, FAULTS };
    for (u32 fault = RIGHT; fault < FAULTS; fault++) for (u32 odd = 0; odd < 2; odd++) {
        card.allowed = true;
        opened(176400, 2, AE_S32, 1);
        u32 count = card.count, n = bytes_of[2] - 2000 + odd, marker = 0x05; // from the end of track 2 (an odd length) on into track 3
        card.track = 0;
        for (u32 i = 0; i < 3000; i++, marker ^= 0xff) {
            bool now = i == 700;
            pair x[2];
            for (u32 k = 0; k < 2; k++) {
                x[k] = i < 100 || (i >= 500 && i < 600) ? (pair){ 0x69, 0x69 } : n < bytes_of[2] ? byte_of(2, n) : byte_of(3, n - bytes_of[2]);
                n += i >= 100 && (i < 500 || i >= 600);
                n += now && fault == LOST_BYTE && !k;
            }
            if (now && fault == LOST_FRAME) n += 2;
            if (now && fault == TWICE) n -= 2;
            if (now && fault == BIT) x[1].right ^= 1;
            if (now && fault == ZEROS) x[0] = x[1] = (pair){ 0, 0 };
            if (now && fault == TURNED) x[0].left = turned(x[0].left);
            u32 other = now && fault == SIDES ? marker ^ 0xff : marker, low = now && fault == LOW;
            if (now && fault == MARKER) marker = other = marker ^ 0xff;
            u32 frame[2] = { marker << 24 | (u32)x[0].left << 16 | (u32)x[1].left << 8 | low, other << 24 | (u32)x[0].right << 16 | (u32)x[1].right << 8 };
            tap(frame, 1, 176400, 2);
        }
        u32 starts = card.count - count; // track 2, then track 3 right after it; a wrong position shows as one more start
        CHECK((starts == 2 && !card.wrong) == (fault == RIGHT), "fault %u: %u starts, %u wrong", fault, starts, card.wrong);
        card.wrong = 0;
    }
    memset(&card.log, 0, sizeof card.log);
    card.count = card.track = card.at = card.silent = card.opens = card.dop_opens = 0;
    card.frames = card.music = 0;
}

// ================================================================================ the app

static i32 app_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out)
{
    (void)user; (void)stop;
    return ae_source_open_memory(made[track].at, made[track].size, &out->source) == AE_OK ? SOTTO_OK : SOTTO_BAD_FILE;
}
static u32 app_length(void *user, sotto_id t) { (void)user; return t == PCM ? 1000 : (u32)(bytes_of[t] / 352.8 / (t == DSD128 ? 2 : 1)); }
static sotto_id app_album(void *user, sotto_id track) { (void)user; (void)track; return 0; }
static void app_event(void *user, u32 type, sotto_id id, i32 problem) { (void)user; (void)type; (void)id; (void)problem; }
static void app_played(void *user, sotto_id t, u32 heard, u32 kind, sotto_id from) { (void)user; (void)t; (void)heard; (void)kind; (void)from; }
static void app_save(void *user) { (void)user; }

static so_player *p;
static sotto_player see(void) { sotto_player s; so_player_get(p, &s); return s; }
static u32 path(void)
{
    sotto_path x;
    so_player_path(p, &x);
    CHECK(x.exact == !(x.steps & ~(u32)SOTTO_PATH_DOP));
    return x.steps;
}
#define CARD(field) ({ so_lock(&card.lock); __typeof__(card.field) r = card.field; so_unlock(&card.lock); r; })
static start last(void) { so_lock(&card.lock); start r = card.count ? card.log[card.count - 1] : (start){ 0 }; so_unlock(&card.lock); return r; }
static void play(const sotto_id *t, u32 n) { so_player_play(p, t, n, 0, false, SOTTO_NOTHING, 0); }
#define PLAY(...) play((const sotto_id[]){ __VA_ARGS__ }, SO_LEN(((const sotto_id[]){ __VA_ARGS__ })))
static void state_now(int line) // prints the state after a failure
{
    sotto_player s = see();
    ae_output o;
    ae_player_get_output(p->ae, &o);
    u64 music = CARD(music), frames = CARD(frames), pcm = CARD(pcm);
    rest_ms(200);
    fprintf(stderr, "line %d: playing %d waiting %d track %u at %.0f; card: DoP %d, opened %u; path %x, why %x; in 200 ms %u DoP, %u bytes of tracks, %u PCM\n",
        line, s.playing, s.waiting, s.track, s.position, CARD(dop), CARD(opens), path(), o.why, (u32)(CARD(frames) - frames), (u32)(CARD(music) - music),
        (u32)(CARD(pcm) - pcm));
}
static struct { double ms; int line; } slowest; // the longest wait of SOON
#define SOON(ok) do { \
    unsigned long before = test_failures; \
    double from_ = so_now(); \
    for (int soon = 0; soon < 600 && !(ok); soon++) rest_ms(5); \
    if (so_now() - from_ > slowest.ms) { slowest.ms = so_now() - from_; slowest.line = __LINE__; } \
    CHECK(ok); \
    if (test_failures > before) state_now(__LINE__); } while (0) // within 3 s
static void fine(const char *where) { u32 n = CARD(wrong); CHECK(!n, "%s: %u times, first: %s", where, n, CARD(why)); }
static bool sounds(u32 more) // waits until this many more bytes of tracks reach the card
{
    u64 from = CARD(music);
    for (u32 i = 0; i < 600 && CARD(music) < from + more; i++) rest_ms(5);
    return CARD(music) >= from + more;
}

static void test_joins(void) // one track after the other; the second one ends in the middle of a frame
{
    u32 from = CARD(count);
    u64 music = CARD(music);
    PLAY(1, 2, 3);
    CHECK(sounds(1000));
    SOON(path() == SOTTO_PATH_DOP);
    sotto_path x;
    so_player_path(p, &x);
    CHECK(x.exact && x.rate == 176400 && x.bits >= 24 && x.channels == 2, "%u Hz, %u bits, %u channels", x.rate, x.bits, x.channels);
    for (u32 i = 0; i < 1000 && see().playing; i++) rest_ms(5);
    rest_ms(100);
    so_lock(&card.lock);
    CHECK(card.count == from + 3 && card.music - music == (u64)bytes_of[1] + bytes_of[2] + bytes_of[3], "%u starts, %llu bytes", card.count - from,
        (unsigned long long)(card.music - music));
    for (u32 i = 0; i < 3 && from + i < card.count; i++) {
        start s = card.log[from + i];
        bool joined = !i || (s.left == i && s.left_at == bytes_of[i] && !s.silent);
        CHECK(s.track == i + 1 && !s.at && joined, "track %u at %u, %u bytes of silence after track %u at %u", s.track, s.at, s.silent, s.left, s.left_at);
    }
    so_unlock(&card.lock);
    fine("joins");
}

static void test_moves(void)
{
    PLAY(4, 5, 6);
    CHECK(sounds(20000));
    u32 count = CARD(count);
    for (u32 i = 0; i < 5; i++) { // pause: silence with markers, then exactly the next byte
        so_player_set_playing(p, false);
        rest_ms(200);
        u64 music = CARD(music), frames = CARD(frames);
        rest_ms(150);
        CHECK(CARD(music) == music && CARD(frames) > frames, "%llu bytes in %llu frames of a pause", (unsigned long long)(CARD(music) - music),
            (unsigned long long)(CARD(frames) - frames));
        so_player_set_playing(p, true);
        CHECK(sounds(20000));
    }
    CHECK(CARD(count) == count, "%u jumps at five pauses", CARD(count) - count);
    fine("pause");
    so_player_next(p);
    SOON(CARD(count) == count + 1);
    CHECK(last().track == 5 && !last().at && last().left == 4 && last().left_at < bytes_of[4], "track %u at %u", last().track, last().at);
    CHECK(sounds(5000));
    for (u32 i = 0; i < 5; i++) {
        u32 ms = 1000 + rnd(15000);
        count = CARD(count);
        so_player_seek(p, ms);
        SOON(CARD(count) == count + 1);
        double off = last().at - ms * 352.8;
        CHECK(last().track == 5 && off >= -353 && off <= 353, "asked for %u ms, %f bytes off", ms, off);
        CHECK(sounds(5000));
    }
    SOON(path() == SOTTO_PATH_DOP);
    fine("skip and seek");
}

static void test_volume(void) // no DoP while the volume is not 1, and DoP again when it is
{
    PLAY(4, 5);
    CHECK(sounds(20000));
    for (u32 way = 0; way < 3; way++) {
        u32 opens = CARD(dop_opens), step = way == 1 ? SOTTO_PATH_EQUALISER : SOTTO_PATH_VOLUME;
        if (way == 0) so_player_set_volume(p, 0.3f);
        if (way == 1) so_player_set_equaliser(p, (const float[SOTTO_EQ_BANDS]){ 3 });
        if (way == 2) so_player_set_muted(p, true);
        u64 music = CARD(music), pcm = CARD(pcm);
        SOON(!CARD(dop) && CARD(pcm) > pcm + 5000);
        CHECK(CARD(music) - music <= 2 * (u64)CARD(most), "%llu bytes of DoP after the change", (unsigned long long)(CARD(music) - music));
        SOON(path() == (SOTTO_PATH_FROM_DSD | step));
        so_player_set_volume(p, 1);
        so_player_set_muted(p, false);
        so_player_set_equaliser(p, (const float[SOTTO_EQ_BANDS]){ 0 });
        SOON(CARD(dop) && CARD(dop_opens) == opens + 1);
        CHECK(sounds(5000));
        start s = last();
        CHECK(s.track == 4 && s.at >= s.left_at && s.at < s.left_at + 3 * SECOND, "left at %u, goes on at %u", s.left_at, s.at);
        SOON(path() == SOTTO_PATH_DOP);
        fine("volume");
    }
}

static void test_outputs(void)
{
    // PCM between DSD tracks, and DSD of another rate. The card is reopened each time, and every track is complete.
    u32 from = CARD(count);
    u64 pcm = CARD(pcm), music = CARD(music);
    PLAY(1, PCM, 3, DSD128);
    for (u32 i = 0; i < 2000 && CARD(count) < from + 3; i++) rest_ms(5);
    CHECK(CARD(count) == from + 3 && last().track == DSD128 && !last().at && CARD(rate) == 352800, "%u starts, track %u at %u", CARD(count) - from,
        last().track, last().at);
    CHECK(CARD(pcm) >= pcm + 48000 && CARD(music) - music >= (u64)bytes_of[1] + bytes_of[3], "%llu frames of PCM, %llu bytes",
        (unsigned long long)(CARD(pcm) - pcm), (unsigned long long)(CARD(music) - music));
    CHECK(sounds(5000));
    fine("other rates");

    // A card that does not support the rate.
    so_player_use_output(p, "");
    SOON(!CARD(dop));
    SET(rate, 48000);
    PLAY(4, 5);
    so_player_use_output(p, "dac");
    SOON((path() & (SOTTO_PATH_FROM_DSD | SOTTO_PATH_DSD_REFUSED)) == (SOTTO_PATH_FROM_DSD | SOTTO_PATH_DSD_REFUSED));
    pcm = CARD(pcm);
    SOON(CARD(pcm) > pcm + 5000 && !CARD(dop));
    so_player_use_output(p, "");
    SOON(see().playing && path() & SOTTO_PATH_FROM_DSD && !(path() & SOTTO_PATH_DSD_REFUSED));
    SET(rate, 0);
    so_player_use_output(p, "dac");
    CHECK(sounds(5000));
    SOON(path() == SOTTO_PATH_DOP);

    // The converter is lost while it plays: the other output gets PCM. When the converter is back, it gets DoP again.
    for (u32 i = 0; i < 2; i++) {
        lose();
        if (i) plug(false); // the second time it is only a loose contact
        SOON(!see().playing);
        u32 dops = CARD(dop_opens);
        so_player_set_playing(p, true);
        pcm = CARD(pcm);
        if (i) {
            SOON(see().playing && CARD(pcm) > pcm + 5000);
            CHECK(CARD(dop_opens) == dops && !CARD(dop));
            plug(true);
        }
        SOON(CARD(dop) && CARD(dop_opens) == dops + 1);
        CHECK(sounds(5000));
        SOON(path() == SOTTO_PATH_DOP);
        fine("lost and found");
    }

    // Play is pressed at the very moment at which the converter is lost.
    for (u32 i = 0; i < 20; i++) {
        u32 dops = CARD(dop_opens);
        lose();
        while (see().playing) {}
        so_player_set_playing(p, true);
        SOON(CARD(dop) && CARD(dop_opens) == dops + 1 && path() == SOTTO_PATH_DOP);
        CHECK(sounds(2000));
    }
    fine("lost and played again at once");

    // DoP is turned off while it plays, and on again. While it is off, the crossfade setting applies again.
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_CONVERT) == SOTTO_OK);
    SOON(!CARD(dop) && path() == (SOTTO_PATH_FROM_DSD | SOTTO_PATH_CROSSFADE));
    so_player_set_sound(p, &(sotto_sound){ .direct = 1 });
    SOON(!CARD(dop) && path() == SOTTO_PATH_FROM_DSD);
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_DOP) == SOTTO_OK);
    CHECK(sounds(5000));
    fine("turned off and on");
}

// Random steps in quick succession. What the card gets must be correct at every moment. from: the seed; 0 gives other
// steps each time.
static void test_random(u32 seconds, u64 from)
{
    static const sotto_id all[] = { 1, 2, 3, 4, 5, 6, PCM, DSD128 };
    so_player_set_repeat(p, SOTTO_REPEAT_ALL);
    double end = so_now() + seconds * 1000;
    u32 steps = 0;
    if (!from) from = (u64)so_now() * 0x9e3779b97f4a7c15 | 1;
    seed = from;
    for (; so_now() < end; steps++) {
        u32 a = rnd(1000);
        switch (rnd(12)) {
        case 0: so_player_play(p, all, SO_LEN(all), a % SO_LEN(all), a & 1, SOTTO_NOTHING, 0); break;
        case 1: case 2: so_player_next(p); break;
        case 3: so_player_previous(p); break;
        case 4: case 5: so_player_seek(p, a * 5); break;
        case 6: so_player_set_volume(p, a & 1 ? 1 : 0.5f); break;
        case 7: so_player_set_playing(p, a & 3); break;
        case 8: so_player_set_dsd(p, "dac", a % 4 != 0); break;
        case 9: so_player_use_output(p, a % 4 ? "dac" : ""); break;
        case 10: so_player_set_sound(p, &(sotto_sound){ .direct = a % 5 != 0, .crossfade = a & 1 ? 300 : 0 }); break;
        default: rest_ms(a); break;
        }
        rest_ms(a % (rnd(4) ? 20 : 400));
    }
    fine("random");
    so_player_set_sound(p, &(sotto_sound){ .direct = 1 });
    so_player_use_output(p, "dac");
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_DOP) == SOTTO_OK);
    so_player_set_volume(p, 1);
    PLAY(4, 5);
    double asked = so_now();
    SOON(path() == SOTTO_PATH_DOP && last().track == 4);
    CHECK(sounds(20000), "%.0f ms after play", so_now() - asked);
    fine("after all that");
    printf("dop: %u random steps from %llx\n", steps, (unsigned long long)from);
}

// The converter is at volume 1, the speaker at 0.1 and the headphones are muted. Whatever happens to the outputs, none
// may get anything louder than its setting, from the first sample on, and only the converter may get DoP.
static so_player_env env;
static void again(void) // closes the app and starts it again with the saved state
{
    u8 *bytes;
    size_t size;
    CHECK(so_player_save(p, &bytes, &size) == SOTTO_OK);
    so_player_free(p);
    CHECK(so_player_new(&env, false, false, &p) == SOTTO_OK && so_player_load(p, bytes, size) == SOTTO_OK);
    so_player_set_sound(p, &(sotto_sound){ .direct = 1 }); // the app stores this setting itself
    so_free(bytes);
}
static bool seen(const char *id) // it is present in the list of the player
{
    sotto_output o;
    for (u32 i = 0; so_player_output(p, i, &o) == SOTTO_OK; i++) if (!strcmp(o.id, id)) return o.present;
    return false;
}
static void test_ears(u32 seconds)
{
    SET(phones, true);
    so_player_set_sound(p, &(sotto_sound){ .direct = 1 });
    SET(phones_default, true);
    plug(true);
    SOON(seen("dac") && seen("phones"));
    CHECK(so_player_use_output(p, "phones") == SOTTO_OK);
    so_player_set_muted(p, true);
    CHECK(so_player_use_output(p, "speaker") == SOTTO_OK);
    so_player_set_volume(p, 0.1f);
    so_player_use_output(p, "dac");
    so_player_set_volume(p, 1);
    CHECK(so_player_set_dsd(p, "dac", SOTTO_DSD_CONVERT) == SOTTO_OK);
    PLAY(4, 5);
    SOON(!CARD(dop) && see().playing && CARD(which) == 1 && path() == SOTTO_PATH_FROM_DSD);
    so_lock(&card.lock);
    cards.limit[0] = 0.001 * 2.5; // the noise reaches 1.2, and after a jump the old sound fades out under the new one
    cards.limit[2] = 1e-9;
    memset(card.loudest, 0, sizeof card.loudest);
    so_unlock(&card.lock);

    // One after the other: the converter is held by another program, right away and at the start; free; unplugged;
    // back; another default output.
    for (u32 round = 0; round < 4; round++) {
        SET(phones_default, round & 1);
        cards_news();
        CHECK(so_player_set_dsd(p, "dac", round >> 1) == SOTTO_OK);
        so_player_use_output(p, "");
        so_player_set_playing(p, true);
        SOON(CARD(which) == (round & 1 ? 2 : 0) && see().playing);
        u64 pcm = CARD(pcm);
        SOON(CARD(pcm) > pcm + 20000); // it is open and stays open
        SET(busy, true);
        u32 opens = CARD(opens);
        so_player_use_output(p, "dac");
        SOON(!see().playing);
        again();
        so_player_set_playing(p, true);
        SOON(seen("dac") && !see().playing);
        CHECK(CARD(opens) == opens, "%u opened while the chosen one is held", CARD(opens) - opens);
        SET(busy, false);
        so_player_set_playing(p, true);
        SOON(see().playing && CARD(which) == 1 && CARD(opens) > opens);
        if (round < 2) SOON(CARD(loudest[1]) > 0.3); else CHECK(sounds(2000));
        plug(false);
        SOON(!see().playing);
        so_player_set_playing(p, true);
        SOON(see().playing && CARD(which) == (round & 1 ? 2 : 0));
        plug(true);
        SOON(see().playing && CARD(which) == 1);
        plug(false);
        again();
        so_player_set_playing(p, true);
        SOON(see().playing && CARD(which) == (round & 1 ? 2 : 0));
        SET(phones_default, !(round & 1));
        plug(false);
        SOON(see().playing && CARD(which) == (round & 1 ? 0 : 2));
        plug(true);
        SOON(seen("dac"));
        fine("each output at its own volume");
    }
    u32 steps = 0;
    for (double end = so_now() + seconds * 1000; so_now() < end; steps++) {
        u32 a = rnd(1000);
        switch (rnd(12)) {
        case 0: plug(a & 1); break;
        case 1: SET(phones_default, a & 1); cards_news(); break;
        case 2: case 3: so_player_use_output(p, a % 3 ? "dac" : ""); break;
        case 4: SET(busy, a & 1); break;
        case 5: so_player_set_sound(p, &(sotto_sound){ .direct = a & 1, .crossfade = a & 2 ? 300 : 0 }); break;
        case 6: so_player_set_dsd(p, "dac", a & 1); break;
        case 7: if (a & 1) so_player_next(p); else so_player_seek(p, a * 5); break;
        case 8: lose(); break;
        case 9: if (!(a & 7)) again(); break;
        default: rest_ms(a % 200); break;
        }
        if (rnd(3)) so_player_set_playing(p, true);
        rest_ms(rnd(4) ? a % 20 : a % 300);
    }
    fine("outputs in a hurry");
    double speaker = CARD(loudest[0]), dac = CARD(loudest[1]), phones = CARD(loudest[2]);
    CHECK(speaker > 0.0003 && dac > 0.3 && phones == 0, "%f %f %f", speaker, dac, phones);
    printf("dop: %u steps with the outputs; loudest: speaker %.4f, converter %.3f, muted headphones %g\n", steps, speaker, dac, phones);
}

int main(int argc, char **argv) // arguments: seconds of random steps, and their seed to repeat a run
{
    CHECK(unmix(mix(0x05abcdef)) == 0x05abcdef);
    for (u32 t = 1; t <= DSD128; t++) if (t == PCM) make_wav(); else make_dsf(t);
    so_mutex_init(&card.lock);
    cards.count = 2;
    test_card();
    ae_device_test_tap = tap;
    ae_device_test_opened = opened;
    env = (so_player_env){ NULL, app_open, app_length, app_album, app_event, app_played, app_save, NULL, NULL };
    if (so_player_new(&env, false, false, &p) != SOTTO_OK) return 1;
    SOON(so_player_output_count(p) == 3);
    CHECK(so_player_use_output(p, "dac") == SOTTO_OK && so_player_set_dsd(p, "dac", SOTTO_DSD_DOP) == SOTTO_OK);
    so_player_set_sound(p, &(sotto_sound){ .direct = 1, .crossfade = 2000 }); // no crossfade to or from DSD
    test_joins();
    test_moves();
    test_volume();
    test_outputs();
    test_random(argc > 1 ? (u32)atoi(argv[1]) : 10, argc > 2 ? strtoull(argv[2], NULL, 16) : 0);
    test_ears(argc > 1 ? (u32)atoi(argv[1]) : 10);
    so_player_free(p);
    fine("closing");
    printf("dop: the longest wait for a change was %.0f ms, in line %d\n", slowest.ms, slowest.line);
    printf("dop: %llu frames of DoP, %llu bytes of tracks, card opened %u times, %u of them for DoP\n", (unsigned long long)card.frames,
        (unsigned long long)card.music, card.opens, card.dop_opens);
    for (u32 t = 1; t <= DSD128; t++) free(made[t].at);
    return test_end("dop");
}
