// The player in manual mode, with a simulated clock and tracks whose every sample identifies the track and the frame.
// The input is a list of what users, servers and files do. After every step, what is shown, what is heard and what is
// counted must agree. tests/test_player.c runs this with random input too.
#include "../src/player.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define MUST(ok, ...) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok); \
    fprintf(stderr, " " __VA_ARGS__); fputc('\n', stderr); abort(); } } while (0)

enum { TRACKS = 40, LONG, LONG2, QUIET, LOUD, ALL_TRACKS, RATE = 48000, HEAD = 58 }; // after TRACKS: only for test_player.c
// What happens when a track is opened. CUT: reading fails in the middle. QUARTER: only a quarter was downloaded.
typedef enum { FINE, REFUSED, OFFLINE, GARBAGE, CUT, SLOW, QUARTER } how;

typedef struct world {
    double clock;
    so_player *p;
    how how[ALL_TRACKS];
    bool gone[ALL_TRACKS];    // forgotten and settled: nothing may be reported about it any more
    bool was_bad[ALL_TRACKS]; // opened while something was wrong with it
    u32 opens, not_yet, told[ALL_TRACKS], plays[ALL_TRACKS];
    u32 events, queues, saves;
    sotto_player seen;         // what an app knows from the last event
    double late, seen_late;    // time in which nobody asked for sound
    u32 fade;                  // frames of the crossfade: a track is counted when the next one begins
    u32 waits;                 // waiting for this many steps of 10 ms
    u32 tapes;                 // files that are open now
    bool ran_out;              // stopped by itself, and nobody did anything since
    u32 unused;                // for this many steps of 10 ms there was nothing to play
    u32 off;                   // for this many steps of 10 ms it has not played
    u32 order[700], ordered;   // the entries that were shown last. 0: the order may have changed
    u32 order_told;            // `queues` at that time
    bool hush;                 // the last frame was silence
    // A file that ends too early or comes too late may be on its way, so joins need not be exact.
    bool cuts;
    // A changed state was loaded: the ids, and what was heard before, may be anything.
    bool strange;
    bool deaf;                 // an event was lost because there was no memory
    // How often there was no memory. Each time the player may forget that a bad track was already reported.
    u32 short_of;
    // what is heard
    u32 track, frame;          // of the last exact sample, frames counted from 1; track 0: silence
    u64 heard[ALL_TRACKS];     // exact frames of each track that were not counted as a play yet
    u64 faded_before;          // `faded` when a track was last counted
    u32 rough;                 // frames that may still belong to a fade
    bool there[ALL_TRACKS], was_there[ALL_TRACKS]; // an external player plays it; was_there: it did at any time in this run
    struct deck *others;  // the ones that are open
    u32 since_there;           // for this many steps of 10 ms an external player has been playing
    bool plain;                // no volume, equaliser or crossfade, so samples must be exact
    u64 exact, silent, faded, joins;
} world;

unsigned long player_loads, player_steps, player_opens, player_joins;
unsigned long long player_exact;

static u32 frames_of(u32 track) // 0.1 to 1.5 s; 20 s; 10 minutes of silence; 5 s of the loudest possible noise
{
    return track <= TRACKS ? RATE / 10 * (1 + track * 7 % 15) : track == QUIET ? RATE * 600 : track == LOUD ? RATE * 5 : RATE * 20;
}
static u8 *wav[ALL_TRACKS];
static void make_wavs(void)
{
    if (wav[1]) return;
#ifndef SO_LONG_TRACKS
    enum { MADE = TRACKS + 1 };
#else
    enum { MADE = ALL_TRACKS };
#endif
    for (u32 t = 1; t < MADE; t++) {
        u32 n = frames_of(t), bytes = n * 8;
        u8 *w = calloc(HEAD + bytes, 1);
        const struct { u32 size, wave, fmt, head; u16 kind, channels; u32 rate, second; u16 frame, depth; } a =
            { HEAD - 8 + bytes, 0x45564157, 0x20746d66, 18, 3, 2, RATE, RATE * 8, 8, 32 }; // "WAVE", "fmt "
        memcpy(w, "RIFF", 4);
        memcpy(w + 4, &a, 32);
        memcpy(w + 38, "fact\4\0\0", 8);
        memcpy(w + 46, &n, 4);
        memcpy(w + 50, "data", 4);
        memcpy(w + 54, &bytes, 4);
        u32 noise = 1;
        for (u32 i = 0; i < n && t != QUIET; i++) {
            float f[2] = { (float)t / 1024, (float)(i + 1) / (1 << 20) };
            if (t == LOUD) for (int c = 0; c < 2; c++) { noise = noise * 1664525 + 1013904223; f[c] = noise >> 31 ? 1 : -1; }
            memcpy(w + HEAD + i * 8, f, 8);
        }
        wav[t] = w;
    }
}

typedef struct tape { u32 track; how how; u32 *open; } tape; // open: how many there are
static i64 tape_read(void *user, u64 at, void *out, size_t size)
{
    tape *f = user;
    u64 whole = HEAD + (u64)frames_of(f->track) * 8;
    if (f->how == CUT && at + size > whole / 2) return -1;
    if (f->how == QUARTER) whole /= 4;
    if (at >= whole) return 0;
    size = (size_t)SO_MIN(size, whole - at);
    memcpy(out, wav[f->track] + at, size);
    return (i64)size;
}
static void tape_close(void *user) { __atomic_sub_fetch(((tape *)user)->open, 1, __ATOMIC_ACQ_REL); free(user); }

static i32 open_tape(sotto_id track, how h, u32 *open, ae_source **out)
{
    tape *f = malloc(sizeof *f);
    *f = (tape){ track, h, open };
    __atomic_add_fetch(open, 1, __ATOMIC_RELAXED);
    ae_io io = { .user = f, .read = tape_read, .size = (HEAD + (u64)frames_of(track) * 8) / (h == QUARTER ? 4 : 1), .close = tape_close };
    return ae_source_open_io(&io, out) == AE_OK ? SOTTO_OK : SOTTO_BAD_FILE;
}

// An external player, which plays a track by itself. It starts 30 ms after it is told to, and after each seek.
typedef struct deck { world *w; u32 track; how how; bool on, taken, told_waits, told_end; double at, since, volume; struct deck *next; } deck;
static double clock_of(const world *w) { return w->clock - w->late; } // it does not play in skipped time either
static double other_at(const deck *e)
{
    double end = frames_of(e->track) / 48.0, at = e->at + (e->on ? SO_MAX(0, clock_of(e->w) - e->since - 30) : 0);
    return SO_MIN(at, e->how == CUT ? end / 2 : end);
}
static void other_state(void *user, so_elsewhere_state *out)
{
    deck *e = user;
    double end = frames_of(e->track) / 48.0, at = other_at(e);
    bool bad = e->how == GARBAGE || (e->how == CUT && at >= end / 2);
    *out = (so_elsewhere_state){ .position = at, .length = (u32)end, .problem = bad ? SOTTO_SERVER : SOTTO_OK, .ended = !bad && at >= end,
        .waiting = e->on && clock_of(e->w) < e->since + 30, .taken = e->taken };
}
static void other_play(void *user, bool on)
{
    deck *e = user;
    MUST(on != e->on || e->taken, "told %d twice", on);
    e->at = other_at(e);
    e->on = on;
    e->taken = false;
    e->since = clock_of(e->w);
    for (deck *o = e->w->others; o && on; o = o->next) MUST(o == e || !o->on, "two play at once");
}
static void other_seek(void *user, u32 ms) { deck *e = user; e->at = ms; e->since = clock_of(e->w); }
static void other_volume(void *user, float volume) { MUST(volume >= 0 && volume <= 1); ((deck *)user)->volume = volume; }
static void other_close(void *user)
{
    deck *e = user, **at = &e->w->others;
    while (*at != e) { MUST(*at); at = &(*at)->next; }
    *at = e->next;
    e->w->tapes--;
    free(e);
}
static void open_other(world *w, u32 track, how h, so_sound_in *out)
{
    deck *e = calloc(1, sizeof *e);
    *e = (deck){ .w = w, .track = track, .how = h, .volume = -1, .next = w->others };
    w->others = e;
    w->tapes++;
    out->elsewhere = (so_elsewhere){ other_play, other_seek, other_volume, other_state, other_close, e };
}
static deck *other_on(world *w) { deck *e = w->others; while (e && !e->on) e = e->next; return e; }
static void others_tell(world *w) // reports what has changed with time
{
    bool news = false;
    for (deck *e = w->others; e; e = e->next) {
        so_elsewhere_state s;
        other_state(e, &s);
        news |= s.waiting != e->told_waits || (s.ended || s.problem) != e->told_end;
        e->told_waits = s.waiting;
        e->told_end = s.ended || s.problem;
    }
    if (news) so_player_news(w->p);
}

static i32 env_open(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out)
{
    world *w = user;
    (void)stop;
    w->opens++;
    MUST(track >= 1 && track < ALL_TRACKS);
    how h = w->how[track];
    if (h == SLOW && w->not_yet++ % 4) { w->cuts = true; return SO_OPEN_NOT_YET; } // three times "not yet", and then it takes long
    if (h == SLOW) { w->clock += 700; w->late += 700; }
    else if (h != FINE) w->was_bad[track] = true;
    w->cuts |= h != FINE;
    if (h == REFUSED) return SOTTO_NOT_FOUND;
    if (h == OFFLINE) return SOTTO_NO_CONNECTION;
    if (w->there[track]) { w->was_there[track] = true; open_other(w, track, h, out); return SOTTO_OK; }
    static const u8 junk[5000] = { 'R', 'I', 'F', 'F', 1, 2, 3, 4 };
    out->gain_track = -6;
    if (track % 3) out->gain_album = track % 3 * 2.0f; // dB
    if (track < LOUD) out->peak_track = out->peak_album = -0.5f;
    if (h == GARBAGE) { ae_result r = ae_source_open_memory(junk, sizeof junk, &out->source); return r == AE_OK ? SOTTO_OK : SOTTO_BAD_FILE; }
    return open_tape(track, h, &w->tapes, &out->source);
}
static u32 env_length(void *user, sotto_id track) { (void)user; return frames_of(track) / 48; }
static sotto_id env_album(void *user, sotto_id track) { (void)user; return track / 4; }
static void env_groups(void *user, const u32 *t, u32 n, u32 *a, u32 *b) 
{
    (void)user;
    for (u32 i = 0; i < n; i++) { a[i] = t[i] / 8 + 1; b[i] = t[i] / 4 + 1; }
}
static double env_now(void *user) { return ((world *)user)->clock; }
static void env_save(void *user) { ((world *)user)->saves++; }
static void env_event(void *user, u32 type, sotto_id id, i32 problem)
{
    world *w = user;
    w->events++;
    w->queues += type == SOTTO_EVENT_QUEUE;
    MUST(id >= ALL_TRACKS || !w->gone[id]);
    if (w->events % 5 == 0) so_player_settle(w->p); // must not wait for itself
    if (type == SOTTO_EVENT_PLAYER || type == SOTTO_EVENT_TRACK) { // an app looks only when an event says so
        so_player_get(w->p, &w->seen);
        w->seen_late = w->late;
        w->deaf = false;
    }
    if (type != SOTTO_EVENT_PROBLEM) return;
    MUST(problem < 0);
    if (id) { MUST(id < ALL_TRACKS && w->was_bad[id]); w->told[id]++; }
}
static void env_played(void *user, sotto_id track, u32 heard, u32 kind, sotto_id from)
{
    world *w = user;
    (void)kind; (void)from;
    if (w->strange) return;
    MUST(track >= 1 && track < ALL_TRACKS);
    MUST(!w->gone[track]);
    w->plays[track]++;
    MUST(heard * 48.0 + 100 >= SO_MIN(frames_of(track) / 2.0, RATE * 240.0), "%u ms of %u", heard, frames_of(track) / 48);
    if (!w->plain || w->was_bad[track] || w->was_there[track]) return; // cannot be told apart by listening, or the length is unknown
    u64 most = w->heard[track] + w->faded - w->faded_before + 480 + w->fade + w->heard[track] / 100;
    MUST(heard * 48ull <= most, "track %u counted with %u ms, heard %f", track, heard, most / 48.0);
    w->heard[track] = 0;
    w->faded_before = w->faded;
}

static void world_new(world *w)
{
    make_wavs();
    memset(w, 0, sizeof *w);
    w->clock = 1000;
    w->plain = w->hush = true;
    so_player_env env = { w, env_open, env_length, env_album, env_event, env_played, env_save, env_groups, env_now };
    MUST(so_player_new(&env, true, false, &w->p) == SOTTO_OK);
    so_player_get(w->p, &w->seen);
}

// The user did something: what comes next may start anywhere, with a fade.
static void touched(world *w) { w->rough = 3000; w->waits = 0; w->ran_out = false; }

// Checks one frame of the output.
static void hear(world *w, float l, float r, bool calm)
{
    u32 end = w->track ? frames_of(w->track) : 0;
    if (l == 0 && r == 0) {
        w->silent++;
        w->hush = true;
        if (w->rough) w->rough--;
        MUST(!(end && w->plain && !w->rough && calm && !w->cuts) || w->frame == end, "silence after frame %u of %u of track %u", w->frame, end, w->track);
        w->track = 0;
        return;
    }
    if (!w->plain) return;
    bool sane = l > 0 && r > 0 && l < 1 && r < 1;
    u32 track = sane ? (u32)(l * 1024) : 0, frame = sane ? (u32)(r * (1 << 20)) : 0;
    if (w->hush) w->rough = SO_MAX(w->rough, 3000u); // a start after silence has a fade
    w->hush = false;
    bool now_rough = w->rough;
    if (w->rough) w->rough--;
    if (!sane || track != l * 1024 || frame != r * (1 << 20) || track >= ALL_TRACKS || frame > frames_of(track)) { // part of a fade
        // the next one was opened late, or all of them were broken and the music stops
        if (!now_rough && w->cuts) w->rough = 3000;
        else MUST(now_rough, "%g %g after frame %u of %u of track %u", l, r, w->frame, end, w->track);
        w->faded++;
        return;
    }
    if (w->track && !now_rough && (track != w->track || frame != w->frame + 1)) { // the next one, without a gap
        MUST(frame == 1 && (w->frame == end || w->cuts), "from frame %u of %u of track %u to frame %u of track %u", w->frame, end, w->track, frame, track);
        w->joins++;
    }
    w->track = track;
    w->frame = frame;
    w->exact++;
    w->heard[track]++;
}

// An app that looks only after an event must show the truth.
static void check_shown(world *w, const sotto_player *s)
{
    const sotto_player *a = &w->seen;
    if (w->deaf) return;
    MUST(a->playing == s->playing && a->waiting == s->waiting, "shown playing %d waiting %d, but %d %d", a->playing, a->waiting, s->playing, s->waiting);
    MUST(a->track == s->track && a->entry == s->entry, "shown track %u entry %u, but %u %u", a->track, a->entry, s->track, s->entry);
    MUST(a->repeat == s->repeat && a->shuffle == s->shuffle && a->volume == s->volume && a->muted == s->muted);
    double at = a->position + (a->playing && !a->waiting ? s->at - a->at - (w->late - w->seen_late) : 0);
    if (a->length && at > a->length) at = a->length; // the equaliser may ring on after the end
    MUST(fabs(at - s->position) < 45, "shown at %f, but %f", at, s->position);
}

// Lets time pass and listens. calm: nothing else happens meanwhile, and all tracks are fine.
static void listen(world *w, u32 ms, bool calm)
{
    for (u32 t = 0; t < ms; t += 10) {
        float x[960];
        u32 was_opens = w->opens;
        sotto_player s;
        so_player_get(w->p, &s);
        bool played = s.playing;
        so_player_pump(w->p);
        so_player_pump(w->p);
        MUST(w->opens - was_opens <= 1300, "opened %u in one go", w->opens - was_opens);
        size_t n = so_player_render(w->p, x, 480);
        MUST(n <= 480);
        w->clock += 10;
        for (u32 i = 0; i < 480; i++) hear(w, x[i * 2], x[i * 2 + 1], calm);
        others_tell(w);
        so_player_pump(w->p);
        so_player_get(w->p, &s);
        // What is shown must be what is heard.
        if (w->plain && w->track && !w->rough && s.playing && !s.waiting && n == 480 && w->frame < frames_of(w->track)) {
            bool begins = w->cuts && s.position == 0; // the previous file ended too early just now
            MUST(begins || s.track == w->track, "shown %u, heard %u", s.track, w->track);
            MUST(begins || fabs(s.position - w->frame / 48.0) < 0.1, "shown at %f, heard at %f", s.position, w->frame / 48.0);
        }
        check_shown(w, &s);
        deck *there = other_on(w);
        MUST(!there || (s.playing && s.track == there->track && fabs(s.position - other_at(there)) < 0.1 && (float)there->volume == (s.muted ? 0 : s.volume)),
            "elsewhere: %u at %f", there->track, other_at(there));
        for (size_t i = 0; there && w->since_there > 5 && i < n * 2; i++) MUST(x[i] == 0, "sound while something else plays");
        w->since_there = there ? w->since_there + 1 : 0;
        w->waits = s.playing && s.waiting ? w->waits + 1 : 0;
        bool fine = !w->cuts;
        for (u32 i = 1; i < ALL_TRACKS; i++) fine &= w->how[i] == FINE || w->how[i] == SLOW;
        // No file stays open without a reason. At most: the one that fades out, the one that plays, and the next one.
        if (played && !s.playing && fine) w->ran_out = true;
        w->unused = !s.track || (w->ran_out && !s.playing) ? w->unused + 1 : 0;
        w->off = played || s.playing ? 0 : w->off + 1;
        for (size_t i = 0; w->off > 5 && i < n * 2; i++) MUST(x[i] == 0, "sound while it is stopped");
        MUST(w->tapes <= (w->unused < 100 ? 4 : 0), "%u sources are open, unused for %u ms", w->tapes, w->unused * 10);
        // perhaps while something else is heard
        MUST(!fine || w->waits < 80, "waits for %u ms, and all tracks are fine", w->waits * 10);
        MUST(s.position >= 0 && (!s.track || s.track >= ALL_TRACKS || s.position <= frames_of(s.track) / 48 + 1), "%f", s.position);
        MUST(n == 0 || s.track || w->rough, "sound without a track");
    }
}

// Whatever happened, pressing play must lead to music, or to a stop when nothing can be played.
static void not_stuck(world *w)
{
    sotto_player s;
    so_player_get(w->p, &s);
    if (!s.track) return;
    so_player_set_playing(w->p, true);
    touched(w);
    u64 before = w->exact + w->faded;
    sotto_player was;
    so_player_get(w->p, &was);
    for (u32 i = 0; i < 1000; i++) {
        listen(w, 10, false);
        so_player_get(w->p, &s);
        bool moved = s.entry != was.entry || s.position != was.position;
        if (!s.playing || (moved && (!w->plain || w->exact + w->faded > before || other_on(w)))) return;
    }
    MUST(false, "10 s of nothing: track %u entry %u waiting %d", s.track, s.entry, s.waiting);
}

static void check_queue(world *w)
{
    sotto_player s;
    so_player_get(w->p, &s);
    sotto_queue *q = so_player_queue(w->p);
    if (!q) return;
    MUST(q->current <= q->count);
    // The order that was shown must stay until the app is told about a new one.
    MUST(w->queues != w->order_told || (q->count >= w->ordered && !memcmp(q->entries, w->order, w->ordered * sizeof(u32))), "another order, and not told");
    w->ordered = SO_MIN(q->count, (u32)SO_LEN(w->order));
    if (w->ordered) memcpy(w->order, q->entries, w->ordered * sizeof(u32));
    w->order_told = w->queues;
    if (q->current < q->count) MUST(q->tracks[q->current] == s.track && q->entries[q->current] == s.entry);
    else MUST(!s.track && !s.playing);
    so_free(q);
}

static void forget_unknown(world *w) // removes tracks that do not exist, as the library does
{
    w->strange = true;
    sotto_queue *q = so_player_queue(w->p);
    for (u32 i = 0; i < q->count; i++) if (!q->tracks[i] || q->tracks[i] > TRACKS) so_player_forget(w->p, &q->tracks[i], 1);
    so_free(q);
    so_player_settle(w->p);
    w->strange = false;
    w->plain = false; // any volume and equaliser are possible
}

// A state with a correct checksum and arbitrary content. What is accepted must be usable, and must stay the same when
// it is saved and loaded again.
static void load_bytes(const u8 *data, size_t size)
{
    static world w;
    world_new(&w);
    u8 *bytes = malloc(size + 8);
    memcpy(bytes, "SOP1", 4);
    if (size) memcpy(bytes + 8, data, size);
    u32 crc = so_crc32(0, bytes + 8, size);
    memcpy(bytes + 4, &crc, 4);
    if (so_player_load(w.p, bytes, size + 8) == SOTTO_OK) {
        player_loads++;
        u8 *a, *b;
        size_t na, nb;
        forget_unknown(&w);
        MUST(so_player_save(w.p, &a, &na) == SOTTO_OK && so_player_load(w.p, a, na) == SOTTO_OK && so_player_save(w.p, &b, &nb) == SOTTO_OK);
        MUST(na == nb && !memcmp(a, b, na));
        so_free(a);
        so_free(b);
        check_queue(&w);
        listen(&w, 100, false);
        not_stuck(&w);
    }
    MUST(so_player_load(w.p, data, size) != SOTTO_OK || (size > 8 && !memcmp(data, "SOP1", 4)));
    free(bytes);
    so_player_free(w.p);
}

static void all_closed(world *w) // with an empty queue all files must be closed soon, without anyone asking for sound
{
    for (u32 i = 0; i < 20 && w->tapes; i++) so_player_pump(w->p);
    MUST(!w->tapes, "%u sources are open", w->tapes);
}

static how how_of(u32 byte) { return byte >= 0xe0 ? QUARTER : byte % QUARTER; }

int LLVMFuzzerTestOneInput(const u8 *data, size_t size)
{
#ifdef SO_FUZZ_LOAD
    load_bytes(data, size);
    return 0;
#endif
    if (size && *data == 0xff) { load_bytes(data + 1, size - 1); return 0; }
    const u8 *at = data, *end = data + size;
    #define BYTE() (at < end ? *at++ : 0)
    static world w;
    world_new(&w);
    bool all_fine = true;
    u32 changes[4] = { 0 }, change = 0;
    static int trace = -1;
    if (trace < 0) trace = getenv("TRACE") != NULL;
    while (at < end) {
        u32 op = BYTE(), a = BYTE(), fail = 0;
        if (trace) {
            sotto_player s;
            so_player_get(w.p, &s);
            fprintf(stderr, "%.0f: op %u a %u | playing %d waiting %d entry %u track %u at %.1f, heard track %u frame %u\n", w.clock, op % 24, a, s.playing,
                s.waiting, s.entry, s.track, s.position, w.track, w.frame);
        }
        player_steps++;
        if (op >= 0xf0) { fail = 1 + (op & 15); op = BYTE(); so_fail_alloc(fail); w.deaf = true; w.short_of++; }
        sotto_queue *q = NULL;
        u32 kind = op % 24;
        if (fail || !kind || kind == 13) w.ordered = 0; // the event may be lost, or it comes later when a long queue is mixed
        u32 entry = 0, entry2 = 0, tracks[40], count = 1 + a % 12, number = 0;
        switch (op % 24) {
        case 0: case 1: {
            u32 b = BYTE();
            if (op & 32) count = 1;
            for (u32 i = 0; i < count; i++) { tracks[i] = 1 + (b + i * (a >> 5)) % TRACKS; w.gone[tracks[i]] = false; }
            if (op % 24) { number = so_player_add(w.p, tracks, count, op & 64); break; }
            memset(w.told, 0, sizeof w.told);
            // Without memory the old queue may play on, with a file that ends too early.
            if (!fail) w.cuts = false;
            if (a == 254) { // so many that they are mixed step by step
                static u32 many[700];
                for (u32 i = 0; i < SO_LEN(many); i++) many[i] = tracks[i % count];
                so_player_play(w.p, many, SO_LEN(many), b, true, SOTTO_ALBUM, 5);
            } else so_player_play(w.p, tracks, a == 255 ? 0 : count, a >> 4, op & 128, SOTTO_ALBUM, 5);
            touched(&w);
            if (a == 255) all_closed(&w);
            break;
        }
        case 2: case 3: case 4: case 5: // changes of the queue
            so_fail_alloc(0);
            q = so_player_queue(w.p);
            if (q && q->count) { entry = q->entries[a % q->count]; entry2 = BYTE() % (q->count + 1); entry2 = entry2 < q->count ? q->entries[entry2] : 0; }
            so_free(q);
            if (op % 24 == 2) number = so_player_remove(w.p, entry);
            else if (op % 24 == 3) number = so_player_move(w.p, entry, entry2);
            else if (op % 24 == 4) { so_player_go(w.p, entry); memset(w.told, 0, sizeof w.told); }
            else number = so_player_clear(w.p);
            touched(&w);
            break;
        case 6: so_player_undo(w.p, changes[a % 4]); touched(&w); break;
        case 7: case 8: for (u32 i = 0; i < 1 + a % 20u; i++) { so_player_next(w.p); w.clock += a >> 5 << 4; w.late += a >> 5 << 4; } touched(&w); break;
        case 9: so_player_previous(w.p); touched(&w); break;
        case 10: so_player_seek(w.p, a * 7); touched(&w); break;
        case 11: {
            sotto_player s;
            so_player_get(w.p, &s);
            so_player_set_playing(w.p, a & 1);
            if (!s.playing) memset(w.told, 0, sizeof w.told);
            touched(&w);
            break;
        }
        case 12: so_player_set_repeat(w.p, a % 4); break;
        case 13: so_player_set_shuffle(w.p, a & 1); break;
        case 14:
            for (u32 i = 0; i < count; i++) tracks[i] = 1 + (a * 3 + i) % TRACKS;
            so_player_forget(w.p, tracks, a & 1 ? count : 1);
            so_player_settle(w.p);
            for (u32 i = 0; i < (a & 1 ? count : 1); i++) { w.gone[tracks[i]] = !fail; w.told[tracks[i]] = 0; } // it may be reported again
            touched(&w);
            break;
        case 15: w.how[1 + a % TRACKS] = how_of(BYTE()); break;
        case 16: { how h = how_of(BYTE()); for (u32 i = 1; i <= TRACKS; i++) if (i % 8 <= a % 8) w.how[i] = h; break; }
        case 17: {
            u8 *bytes; size_t n;
            memset(w.gone, 0, sizeof w.gone); // the loaded state decides what is there
            if (so_player_save(w.p, &bytes, &n) != SOTTO_OK) { MUST(fail); break; }
            sotto_player s, t;
            so_player_get(w.p, &s);
            bool changed = a & 1;
            if (changed) {
                u32 where = BYTE() * 256u;
                where += BYTE();
                bytes[8 + where % (n - 8)] ^= (u8)(1 + BYTE() % 255);
                u32 crc = so_crc32(0, bytes + 8, n - 8);
                if (a & 2) memcpy(bytes + 4, &crc, 4);
            }
            i32 r = so_player_load(w.p, bytes, a & 4 && changed ? BYTE() % n : n);
            if (!changed) {
                MUST(r == SOTTO_OK || fail);
                so_player_get(w.p, &t);
                if (r == SOTTO_OK) MUST(s.track == t.track && !t.playing && s.repeat == t.repeat && s.shuffle == t.shuffle && s.from == t.from
                    && s.volume == t.volume);
            } else if (!(a & 2)) MUST(r != SOTTO_OK);
            // Tracks that do not exist are forgotten, as the library would do.
            if (r == SOTTO_OK && changed) {
                so_fail_alloc(0);
                forget_unknown(&w);
            }
            if (r == SOTTO_OK) memset(w.told, 0, sizeof w.told);
            free(bytes);
            touched(&w);
            break;
        }
        case 18: so_player_set_volume(w.p, a / 255.0f); so_player_set_muted(w.p, a & 1); w.plain = false; break;
        case 19: {
            float db[SOTTO_EQ_BANDS];
            for (int i = 0; i < SOTTO_EQ_BANDS; i++) db[i] = (float)(a * (i + 1) % 31) - 15;
            so_player_set_equaliser(w.p, db);
            so_player_equaliser(w.p, db);
            for (int i = 0; i < SOTTO_EQ_BANDS; i++) MUST(fabsf(db[i]) <= 12);
            w.plain = false;
            break;
        }
        case 20: {
            sotto_sound s = { .same_volume = a & 1, .crossfade = a & 2 ? a * 10 : 0, .direct = a & 4 };
            so_player_set_sound(w.p, &s);
            if (a & 3) w.plain = false;
            break;
        }
        case 21: {
            sotto_path path;
            sotto_output o;
            so_player_path(w.p, &path);
            MUST(!path.exact && path.steps); // there is no card here
            so_player_rest(w.p);
            MUST(so_player_output_count(w.p) >= 1 && so_player_output(w.p, a & 1 ? 0 : SOTTO_ANY, &o) == SOTTO_OK && o.in_use);
            break;
        }
        case 23: // only two of these values have a meaning of their own
            if (op == 215) { for (u32 i = 1; i <= TRACKS; i++) if (i % 8 <= a % 8) w.there[i] = a & 8; break; }
            // Somebody pauses it or seeks on another device.
            if (op == 239 && other_on(&w)) {
                deck *e = other_on(&w);
                e->at = other_at(e);
                e->since = clock_of(&w);
                if (a & 1) { e->taken = true; e->on = false; } else e->at = SO_MIN(e->at + a, frames_of(e->track) / 48.0);
                so_player_news(w.p);
                so_player_pump(w.p);
                touched(&w);
                break;
            }
            // fall through
        default: listen(&w, 10 * (1 + a), false); break;
        }
        so_fail_alloc(0);
        if (number) changes[change++ % 4] = number;
        all_fine = true;
        for (u32 i = 1; i <= TRACKS; i++) {
            all_fine &= w.how[i] == FINE || w.how[i] == SLOW;
            MUST(w.told[i] <= 1 + w.short_of, "track %u told %u times", i, w.told[i]);
        }
        if (!all_fine) touched(&w);
        if (a & 1) check_queue(&w);
        if (BYTE() & 1) listen(&w, 100, all_fine);
    }
    // Afterwards everything must be right again: quiet music, exact when nothing changes it.
    touched(&w);
    not_stuck(&w);
    for (u32 i = 1; i <= TRACKS; i++) w.how[i] = FINE;
    listen(&w, 100, false);
    not_stuck(&w);
    listen(&w, 300, false);
    if (w.plain) { w.rough = 0; listen(&w, 1000, true); }
    so_player_play(w.p, NULL, 0, 0, false, SOTTO_NOTHING, 0);
    touched(&w);
    all_closed(&w);
    listen(&w, 100, false);
    player_opens += w.opens;
    player_joins += w.joins;
    player_exact += w.exact;
    so_player_free(w.p);
    return 0;
}
