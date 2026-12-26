// The player: hands the tracks of the queue to the audio engine, looks after the output and its settings, counts what
// was heard, and tells the app what happened. The order of play is in queue.c; decoding and output are in audio_*.c.
#include "player.h"
#include <math.h>
void ae_player_empty(ae_player *p); // from audio_in.h: closes its tracks, before ae_player_destroy

// How it works
//
// - The queue says what should be heard. sync() compares that with what the audio engine has, and changes the engine.
//   It is called after everything that happens, and nothing else hands tracks over, so only one function has to be
//   right, whatever came before.
// - A `load` is one track on its way to the engine: it waits for a thread (WAITS), is being opened (OPENS), is READY,
//   and is GIVEN to the engine. The current track has one, and so has the track after it.
// - work() finds one slow thing to do (open a track, open an output, list the outputs, mix), does it without the lock,
//   and stores the result. A few threads do nothing else and sleep until there is something to do. In manual mode
//   so_player_pump calls it.
// - A track that something else plays (so_elsewhere) is a load as well, but is never handed to the engine, which has
//   nothing loaded meanwhile. The functions that ask the engine also ask the so_elsewhere: position(), waits(),
//   sound(), catch_up().
// - The engine reports when a track is heard, so there is no polling: while music plays, these threads sleep from one
//   track to the next.
// - What the app must know is written down as notes under the lock, and delivered without it, in order, by one thread
//   at a time: tell().

enum { LOADS = 8, OPENERS = 3, THREADS = 4 }; // at most three opens at once, so that one thread is always free for the rest
enum { MOST_MISSES = 100 };       // stop after this many tracks in a row that cannot be played
#define CLOSE_AFTER 8000.0        // ms of pause before the output is closed, so that the sound card can sleep and other programs can use it
#define LATENCY 0.06              // s from the engine to the output while the app is visible: how late a press on next is heard
#define BURST 400.0               // ms: presses on next that follow each other faster than this belong together
#define SETTLE 200.0              // ms from the last of them until its track is opened. The track after it waits for BURST
#define AGAIN 50.0                // ms until open is called again for a track that is still loading
#define AGAIN_AHEAD 15000.0       // ms until the next track is tried again after a problem that may pass, such as no connection
#define SAVE_AFTER 3000.0         // ms from a change of the queue until it is saved
#define AGAIN_AFTER 4000.0        // ms: when more of the track was played, previous goes back to its start
#define COUNTS_AFTER 240000.0     // ms: a track counts as played when this much of it was heard, or half of it
#define NEVER 1e300
#define LEAVE_AFTER 500.0         // ms that so_player_free waits for a sound system that does not answer
#define LEAVE_SHUT 1500.0         // ms that it waits for an output to play what it has: 0.83 s at most, when the app was in the background

typedef enum { GONE, WAITS, OPENS, READY, GIVEN, FAILED, DROPPED } load_state; // DROPPED: its source must still be closed
typedef struct load {
    load_state state;
    bool stop;                    // atomic: env.open reads it while we write it
    bool broken;                  // reading it failed after it was opened
    bool theirs;                  // something else plays it, through in.elsewhere, until that is closed
    u64 serial;                   // its id in the engine. Serials rise: the next track's is higher than the current one's
    so_item item;
    i32 problem;
    double again_at;              // do not try to open it before this time
    so_sound_in in;
    ae_info info;
    u32 length;                   // ms, from the library
    double fading;                // ms: the longest crossfade set for its end, even if the next track was taken back since
    sotto_id album, album_before, album_after; // of the track and its neighbours; the neighbours are 0 with shuffle
} load;

typedef struct setting { // of one output
    const char *id, *name, *dop; // dop: the card for which DoP is allowed, or NULL
    float volume, db[SOTTO_EQ_BANDS];
    bool muted;
} setting;
typedef struct bad { sotto_id track; i32 problem; bool hopeless, told; } bad; // hopeless: do not try again. told: the app knows
enum { NOTE_PLAYED = 100, NOTE_SAVE };
typedef struct note { u32 type; sotto_id id; i32 problem; u32 heard, from_kind; sotto_id from; } note;

typedef struct seat { // of one thread
    so_player *p;
    so_thread thread;
    bool away;                    // in a call to the sound system, which may not answer for a minute
    bool left;                    // so_player_free did not wait for that call: the thread calls no callback any more, and helps to free the player
} seat;

struct so_player {
    so_player_env env;
    bool manual, silent, quit;
    // Never held while calling the app, opening, closing or mixing. The engine's own calls return at once, and those of
    // so_elsewhere have to.
    so_mutex lock;
    so_cond wake, all_told;
    seat seats[THREADS];
    u32 threads, away;            // away: how many seats are away
    u32 owners;                   // not 0: the player is closed, and this many threads still use it. The last one frees it

    so_queue q;
    ae_player *ae;
    load loads[LOADS], *cur, *next; // cur: of the current entry. next: only while cur is GIVEN
    u64 serial;
    u32 opening, shown;           // shown: the entry for which SOTTO_EVENT_TRACK was sent
    bool playing, sounding;       // playing: what the button shows. sounding: what the engine was last told
    bool ended;                   // the last track was heard to its end
    bool holds;                   // the engine has the source of cur or of an earlier track, or cur is played elsewhere
    // theirs: the last track given is played elsewhere, so no output is needed. theirs_on: what that was last told.
    bool theirs, theirs_on;
    // Where the track played elsewhere was last seen, to notice when somebody moves it there. Not known: we have just
    // moved it.
    struct { bool known, moves; double at, when; } theirs_was;
    bool resume;                  // an interruption such as a phone call stopped the music: play again afterwards
    bool waited;                  // whether so_player_get reported waiting when the app was last told
    // The sound was started or moved, and nothing of it is heard until the output has played its old buffer. Until then
    // position() stays at still_at. When it moves, the app is told once more; otherwise it would draw a position ahead
    // of the sound.
    bool still;
    double odd_since;             // since when we wait or are still. 0: it plays, or is paused
    double still_at;
    bool watched;                 // a thread is asleep until dry_at()
    bool skipping;                // the engine was sent to the end of the track before cur, and has not reached cur yet
    bool news, mixing, poke;      // news: there are events to read. mixing: a thread mixes. poke: the threads must look again
    so_mix mix;                   // the mix in progress, one step for each work()
    u32 queue_told;               // q.stamp when the app was last told that the queue changed
    double start;                 // ms: where cur begins once it is given
    double heard, mark, mark_at;  // heard: ms of cur really heard, up to position `mark`, which was read at `mark_at`
    u32 from_kind; sotto_id from;
    double pressed_at, close_at, save_at;
    double open_at, ahead_at;     // do not open cur before open_at, nor next before ahead_at
    bad *bads; u32 bad_count, bad_room; // tracks of this queue that could not be played
    u32 misses, miss_entry;       // tracks in a row that could not be played, and the first of them

    ae_device *device;
    const char *device_id;        // as asked for; "" for the system's choice
    const char *device_dop;
    bool device_direct, device_busy, shutting, resting;
    ae_outputs *outputs;
    ae_output_info *list; u32 list_count;
    bool list_old, listing, listed;
    so_pool *names;
    const char *chosen;
    setting *settings; u32 setting_count, setting_room, used; // [0] is for "" and always exists
    bool loud;                    // the engine has the volume and equaliser of settings[used]
    sotto_sound sound;

    note *notes; u32 note_count, note_room;
    u32 settling;                 // threads in so_player_settle
    u64 written, taken, told;     // how many notes since the start: written down, taken out to be delivered, delivered
    const void *teller;           // the thread that delivers notes, NULL for none
    double silent_at;             // manual and silent: the sound was thrown away up to here
};

static double now(const so_player *p) { return p->env.now ? p->env.now(p->env.user) : so_now(); }

// ---------------------------------------------------------------------------------------------------------------- telling the app

// Adds a note, unless the same one already waits to be delivered. Every NOTE_PLAYED counts, though.
static void write_note(so_player *p, note n)
{
    for (u32 i = 0; i < p->note_count; i++) {
        if (n.type == NOTE_PLAYED || (n.type == SOTTO_EVENT_TRACK ? p->notes[i].type != n.type : memcmp(&p->notes[i], &n, sizeof n) != 0)) continue;
        if (n.type != SOTTO_EVENT_TRACK) return;
        memmove(p->notes + i, p->notes + i + 1, (--p->note_count - i) * sizeof n); // only the last track is still true
        p->taken++;
        break;
    }
    if (so_reserve(&p->notes, &p->note_room, (u64)p->note_count + 1)) { p->notes[p->note_count++] = n; p->written++; }
}
static void say(so_player *p, u32 type, sotto_id id) { write_note(p, (note){ .type = type, .id = id }); }

static const void *this_thread(void) { static _Thread_local char here; return &here; } // only its address is used

// Delivers the first note. The lock is held on entry and on return, but not during the callback.
static void tell_one(so_player *p)
{
    note n = p->notes[0];
    memmove(p->notes, p->notes + 1, --p->note_count * sizeof n);
    p->taken++;
    so_unlock(&p->lock);
    if (n.type == NOTE_PLAYED) p->env.played(p->env.user, n.id, n.heard, n.from_kind, n.from);
    else if (n.type == NOTE_SAVE) p->env.save(p->env.user);
    else p->env.event(p->env.user, n.type, n.id, n.problem);
    so_lock(&p->lock);
}

// Delivers all notes. If another thread is doing that already, or this one further up its stack, that call delivers
// ours too.
static void tell(so_player *p)
{
    if (p->teller || !p->note_count) return;
    p->teller = this_thread();
    while (p->note_count) {
        tell_one(p);
        p->told = p->taken; // includes those that so_player_settle delivered in between
        if (p->settling) so_cond_all(&p->all_told);
    }
    p->teller = NULL;
}

// ---------------------------------------------------------------------------------------------------------------- position, and what was heard

static double to_ms(const ae_info *i, u64 frames) { return i->rate ? (double)frames * 1000 / i->rate : 0; }
static u64 to_frames(const ae_info *i, double ms) { return SO_MIN((u64)(ms * i->rate / 1000 + 0.5), i->frames); }
static double length_of(const load *l) // 0: not known
{
    bool open = l->state == READY || l->state == GIVEN;
    return open && l->info.frames != AE_UNKNOWN && (l->info.frames_exact || !l->length) ? to_ms(&l->info, l->info.frames) : l->length;
}

static const so_elsewhere *elsewhere(const so_player *p) // what plays the current track, if the engine does not
{
    return p->cur && p->cur->state == GIVEN && p->cur->in.elsewhere.state ? &p->cur->in.elsewhere : NULL;
}
static so_elsewhere_state look(const so_elsewhere *e) { so_elsewhere_state s = { 0 }; e->state(e->user, &s); return s; }

static u64 heard_now(const so_player *p) { ae_player_state s; ae_player_get_state(p->ae, &s); return s.track; }

// The engine has nothing loaded any more, or is already in the next track. While paused at the very end of a track this
// happens without an event. A seek would then move within the next track.
static bool has_left(const so_player *p) { return p->cur && p->cur->state == GIVEN && (!p->holds || (!p->cur->theirs && heard_now(p) > p->cur->serial)); }

static double position(so_player *p)
{
    if (!p->cur || p->cur->state != GIVEN) return p->start;
    if (p->ended) return length_of(p->cur);
    if (p->skipping) return p->start;
    if (elsewhere(p)) { double at = look(elsewhere(p)).position; return at > 0 ? at : 0; }
    ae_player_state s;
    ae_player_get_state(p->ae, &s);
    return s.track == p->cur->serial ? to_ms(&p->cur->info, s.position) : p->mark; // the engine has not reached cur yet, or has just left it
}

#define DEAF 500.0 // ms without sound until we report that we wait: the output does not play what it was given
static bool waits(const so_player *p) // for a track to open, for its data, or for the output
{
    if (!p->playing || p->ended) return false;
    if (elsewhere(p)) return look(elsewhere(p)).waiting;
    ae_player_state s;
    ae_player_get_state(p->ae, &s);
    return !p->cur || p->cur->state != GIVEN || p->skipping || s.track != p->cur->serial || s.waiting ||
        (p->still && p->odd_since && now(p) - p->odd_since > DEAF);
}

// What plays elsewhere can also be moved there. The part skipped was not heard, so no more counts than the time that
// has passed.
static double could_hear(const so_player *p, double ms) { return p->cur->theirs ? SO_MIN(ms, SO_MAX(0, now(p) - p->mark_at)) : ms; }

// Adds what was heard since the last call. Call it before anything that makes the position jump.
static void count_heard(so_player *p)
{
    double at = position(p);
    if (p->cur && p->cur->state == GIVEN && !p->ended && at > p->mark) p->heard += could_hear(p, at - p->mark);
    p->mark = at;
    p->mark_at = now(p);
}

// ---------------------------------------------------------------------------------------------------------------- what cannot be played

static bool can_get_better(i32 r) { return r == SOTTO_NO_CONNECTION || r == SOTTO_SERVER || r == SOTTO_SIGN_IN || r == SOTTO_NO_MEMORY; }
static bad *bad_of(so_player *p, sotto_id track)
{
    for (u32 i = 0; i < p->bad_count; i++) if (p->bads[i].track == track) return &p->bads[i];
    return NULL;
}
static void forgive(so_player *p, sotto_id track) { bad *b = bad_of(p, track); if (b) *b = p->bads[--p->bad_count]; }
static bad *remember_bad(so_player *p, sotto_id track, i32 problem, bool hopeless) // NULL without memory
{
    bad *b = bad_of(p, track);
    if (b || !so_reserve(&p->bads, &p->bad_room, (u64)p->bad_count + 1)) return b;
    p->bads[p->bad_count] = (bad){ track, problem, hopeless, false };
    return &p->bads[p->bad_count++];
}
static void complain(so_player *p, bad *b, sotto_id track, i32 problem) // tells the app, once for each track
{
    if (b && b->told) return;
    if (b) b->told = true;
    write_note(p, (note){ .type = SOTTO_EVENT_PROBLEM, .id = track, .problem = problem });
}

// Without a connection this goes through the whole queue, because a download may come late in it. That is quick, as
// opening then fails at once.
static bool too_many_misses(so_player *p, u32 entry, i32 problem)
{
    if (!p->misses++) p->miss_entry = entry;
    return p->misses >= (problem == SOTTO_NO_CONNECTION ? p->q.count : SO_MIN(p->q.count, (u32)MOST_MISSES));
}

// ---------------------------------------------------------------------------------------------------------------- loads

static load *new_load(so_player *p, so_item item)
{
    for (u32 i = 0; i < LOADS; i++) if (p->loads[i].state == GONE) {
        const bad *b = bad_of(p, item.track);
        bool failed = b && b->hopeless;
        p->loads[i] = (load){ .state = failed ? FAILED : WAITS, .problem = failed ? b->problem : SOTTO_OK, .item = item, .serial = ++p->serial };
        return &p->loads[i];
    }
    return NULL; // all of them hang in open: sync() tries again when one comes back
}

static void let_go(load *l) // closes what plays the track elsewhere
{
    so_elsewhere e = l->in.elsewhere;
    l->in.elsewhere = (so_elsewhere){ 0 };
    if (e.state) e.close(e.user);
}

static void drop(load *l)
{
    if (!l) return;
    if (l->theirs) { let_go(l); l->state = GONE; return; }
    if (l->state == OPENS) __atomic_store_n(&l->stop, true, __ATOMIC_RELEASE); // the thread that opens it does the rest
    else l->state = l->state == READY ? DROPPED : GONE;
}

// The gain for same_volume: all tracks equally loud, but an album played in order keeps the differences between its
// tracks.
static ae_track track_of(const so_player *p, const load *l)
{
    ae_track t = { .id = l->serial };
    if (!p->sound.same_volume) return t;
    bool album = l->album && (l->album == l->album_before || l->album == l->album_after);
    float gain = album ? l->in.gain_album : l->in.gain_track, peak = album ? l->in.peak_album : l->in.peak_track;
    if (isnan(gain)) { gain = album ? l->in.gain_track : l->in.gain_album; peak = album ? l->in.peak_track : l->in.peak_album; }
    if (isnan(gain)) return t;
    t.gain_db = SO_MAX(-30.0f, SO_MIN(30.0f, gain));
    t.peak = isnan(peak) ? 1 : pow(10, SO_MIN(peak, 20.0f) / 20); // the engine lowers the gain so that this does not clip
    return t;
}

static const char *dop_on(const so_player *p);
static bool is_dsd(const load *l) { return l && l->info.codec == AE_CODEC_DSD; }

// No crossfade to or from DSD that may go out as DoP: it would become PCM in the middle, as soon as the next track was
// loaded. None within an album. And none when the fade should already have begun: the engine would go to the next track
// at once, even while paused, and moving the slider back would then move within that track.
static void set_crossfade(so_player *p, double at)
{
    double length = length_of(p->cur), ms = SO_MIN(p->sound.crossfade, 30000u);
    bool album = p->next && p->next->album && p->next->album == p->cur->album && !p->q.shuffle, late = length && at + SO_MIN(ms, length / 2) + 100 > length;
    bool dsd = (is_dsd(p->cur) || is_dsd(p->next)) && dop_on(p);
    if (album || late || dsd) ms = 0;
    if (p->next) p->cur->fading = SO_MAX(p->cur->fading, ms);
    ae_player_set_crossfade(p->ae, ms / 1000);
}

static void set_loudness(so_player *p)
{
    const setting *s = &p->settings[p->used];
    double db[SOTTO_EQ_BANDS];
    for (int i = 0; i < SOTTO_EQ_BANDS; i++) db[i] = s->db[i];
    // The cube, as in PulseAudio, so that steps of the slider sound about equally large: 0.5 is -18 dB, 0.1 is -60 dB.
    // 1 changes nothing.
    ae_player_set_volume(p->ae, s->muted ? 0 : (double)s->volume * s->volume * s->volume);
    ae_player_set_equaliser(p->ae, db); // this also lowers everything by its largest boost
    if (elsewhere(p)) elsewhere(p)->volume(elsewhere(p)->user, s->muted ? 0 : s->volume);
    if (p->cur && p->cur->state == GIVEN && !p->skipping) set_crossfade(p, position(p));
    p->loud = true;
}

// ---------------------------------------------------------------------------------------------------------------- the current one and the next one

static void sound(so_player *p, bool on)
{
    const so_elsewhere *e = elsewhere(p);
    if (e && on != p->theirs_on) {
        p->theirs_on = on;
        if (on) { p->still = true; p->still_at = position(p); }
        e->play(e->user, on);
    }
    on = on && !e;
    if (on == p->sounding) return;
    p->sounding = on;
    if (on) { p->still = true; p->still_at = position(p); }
    if (on) ae_player_play(p->ae); else ae_player_pause(p->ae);
}

static void stop(so_player *p)
{
    if (p->playing) { say(p, SOTTO_EVENT_PLAYER, 0); say(p, NOTE_SAVE, 0); p->close_at = now(p) + CLOSE_AFTER; }
    p->playing = false;
    p->poke = true;
}

static void show(so_player *p, so_item x)
{
    say(p, p->shown == x.entry ? SOTTO_EVENT_PLAYER : SOTTO_EVENT_TRACK, p->shown == x.entry ? 0 : x.track);
    if (p->shown != x.entry) say(p, NOTE_SAVE, 0);
    p->shown = x.entry;
}

// The current track has ended or was left. Returns whether it counts as not playable: it broke almost at once.
static bool over(so_player *p, bool to_its_end)
{
    load *l = p->cur;
    if (!l) return false;
    double length = length_of(l);
    if (!to_its_end || p->ended) count_heard(p);
    else {
        // The engine goes on when the music ends, which can be long before the length it announced: half a download,
        // for example.
        double since = SO_MAX(0, now(p) - p->mark_at), left = SO_MAX(0, length - p->mark);
        bool known = l->info.frames_exact && !l->theirs, short_of = known && left - since - l->fading > 250 + length / 20;
        bool sure = since > 1000 || p->mark <= 0; // otherwise it was moved a moment ago, perhaps too late
        p->heard += l->broken || !length || short_of ? (known && !l->info.frames ? 0 : since) : known ? left : SO_MIN(left, since);
        if (!l->broken && known && ((short_of && sure) || !l->info.frames)) {
            l->broken = true;
            complain(p, remember_bad(p, l->item.track, SOTTO_BAD_FILE, false), l->item.track, SOTTO_BAD_FILE);
        }
    }
    double heard = p->heard;
    p->heard = 0;
    p->mark = position(p);
    if (heard > 0 && heard + 1 >= SO_MIN(length ? length / 2 : COUNTS_AFTER, COUNTS_AFTER))
        write_note(p, (note){ NOTE_PLAYED, l->item.track, 0, (u32)SO_MIN(heard, 4e9), p->from_kind, p->from });
    bool missed = l->broken && heard < 1000;
    if (!missed && heard > 0) p->misses = 0;
    return missed;
}

// What follows the current entry is not decided yet.
static bool next_is_open(const so_player *p) { return so_queue_mix_wanted(&p->q) && p->q.current + 1 + p->q.loose == p->q.count; }

static bool step(so_player *p, bool pressed)
{
    if (next_is_open(p)) so_queue_mix(&p->q, NULL, NULL); // a plain shuffle; only when a round ends before the next one was mixed
    return so_queue_step(&p->q, pressed);
}

// What will follow by itself, without the tracks that are known not to play.
static bool coming(so_player *p, so_item *out)
{
    if (next_is_open(p)) return false; // after mixing
    if (p->q.repeat == SOTTO_REPEAT_ONE) return so_queue_next(&p->q, false, out);
    for (u32 k = 1; k <= MOST_MISSES && so_queue_peek(&p->q, k, out); k++) {
        const bad *b = bad_of(p, out->track);
        if (!b || !b->hopeless) return true;
    }
    return false;
}

// Makes the engine match the queue: see "How it works".
static void sync(so_player *p)
{
    p->poke = true;
    for (;;) {
        bool none = p->q.current == p->q.count;
        so_item want = none ? (so_item){ 0 } : p->q.item[p->q.current];
        if (p->cur ? p->cur->item.entry != want.entry : !none || p->shown || p->playing) {
            load *old = p->cur, *n = p->next;
            bool left = has_left(p);
            over(p, false);
            p->next = NULL;
            p->skipping = false;
            if (n && n->item.entry == want.entry && !(n->state == GIVEN && !(old && old->info.frames_exact))) { // music may follow a guessed length
                if (n->state == GIVEN) { // the engine has it, and goes on with it at once from the end of the old one
                    ae_player_set_crossfade(p->ae, 0);
                    if (!left) ae_player_seek(p->ae, old->info.frames);
                    p->skipping = true;
                } else n->again_at = 0; // try now, even if it could not be opened ahead
            } else {
                if (n && n->state == GIVEN) ae_player_set_next(p->ae, NULL, NULL);
                drop(n);
                n = none ? NULL : new_load(p, want);
            }
            drop(old);
            p->cur = n;
            p->start = p->mark = 0;
            p->mark_at = now(p);
            p->ended = false;
            show(p, want);
            if (none) stop(p);
        }
        if (!p->cur || p->cur->state != FAILED || !p->playing) break;
        sotto_id track = p->cur->item.track;
        i32 problem = p->cur->problem;
        bad *b = remember_bad(p, track, problem, !can_get_better(problem));
        if (problem != SOTTO_NO_CONNECTION || !p->misses) complain(p, b, track, problem); // a lost connection is reported once, not for each track
        if (too_many_misses(p, p->cur->item.entry, problem) || !step(p, true)) { // back to the first of them, so that play tries again from there
            so_queue_go(&p->q, p->miss_entry);
            p->misses = 0;
            stop(p);
        }
    }
    load *c = p->cur;
    if (c && c->state == READY) {
        double length = length_of(c);
        if (length && p->start > length) p->start = length; // the position was asked for before the length was known
        c->state = GIVEN;
        p->skipping = false; // still set if the queue ended before the engine reached its last track
        p->theirs = c->theirs;
        if (c->theirs) {
            const so_elsewhere *e = &c->in.elsewhere;
            const setting *s = &p->settings[p->used];
            if (p->holds) ae_player_set_current(p->ae, NULL, NULL);
            p->theirs_on = p->theirs_was.known = false;
            e->volume(e->user, s->muted ? 0 : s->volume);
            if (p->start > 0) e->seek(e->user, (u32)p->start);
        } else {
            ae_track t = track_of(p, c);
            set_crossfade(p, p->start);
            ae_player_set_current(p->ae, c->in.source, &t);
            if (p->start > 0) ae_player_seek(p->ae, to_frames(&c->info, p->start));
        }
        p->holds = true;
        p->still = true;
        p->still_at = p->mark = p->start;
        p->mark_at = now(p);
        say(p, SOTTO_EVENT_PLAYER, 0); // the length is known now
    }
    bool given = c && c->state == GIVEN;
    sound(p, given && p->playing && !p->ended);

    so_item want = { 0 };
    bool any = given && !p->ended && coming(p, &want);
    if (p->next && (!any || p->next->item.entry != want.entry)) {
        if (p->next->state == GIVEN) ae_player_set_next(p->ae, NULL, NULL);
        drop(p->next);
        p->next = NULL;
    }
    if (any && !p->next && p->playing) p->next = new_load(p, want);
    // A track played elsewhere waits until cur has ended: given now, it would take the place of cur.
    if (p->next && p->next->state == READY && !p->skipping && !p->next->theirs && !c->theirs) {
        ae_track t = track_of(p, p->next);
        set_crossfade(p, position(p));
        p->next->state = GIVEN;
        ae_player_set_next(p->ae, p->next->in.source, &t);
    }
    if (p->holds && (!given || p->ended)) { // do not keep files and connections open for nothing
        p->holds = false;
        ae_player_set_current(p->ae, NULL, NULL);
        if (given && c->theirs) let_go(c);
    }
}

// The engine has gone on to the next track by itself.
static void passed(so_player *p)
{
    load *n = p->next;
    bool missed = over(p, true), stop_now = missed && too_many_misses(p, p->cur->item.entry, SOTTO_BAD_FILE);
    for (u32 i = 0; i <= p->q.count && step(p, i); i++) {
        so_item x = p->q.item[p->q.current];
        if (x.entry == n->item.entry) break;
        bad *b = bad_of(p, x.track);
        if (b) complain(p, b, x.track, b->problem);
    }
    drop(p->cur);
    p->cur = n;
    p->next = NULL;
    p->start = p->mark = 0;
    p->mark_at = now(p);
    show(p, n->item);
    if (stop_now) { p->misses = 0; stop(p); }
}

// The engine has nothing more to play.
static void finished(so_player *p)
{
    bool missed = over(p, true);
    if ((missed && too_many_misses(p, p->cur->item.entry, SOTTO_BAD_FILE)) || !step(p, false)) {
        p->ended = true;
        p->misses = 0;
        stop(p);
        return;
    }
    drop(p->cur);
    p->cur = NULL; // also when the same entry comes again
}

static i32 problem_of(const load *l, ae_result r)
{
    switch (r) {
    case AE_ERR_IO: return l->in.remote ? SOTTO_NO_CONNECTION : SOTTO_NOT_FOUND;
    case AE_ERR_MEMORY: return SOTTO_NO_MEMORY;
    case AE_ERR_UNSUPPORTED: return SOTTO_NOT_SUPPORTED;
    default: return SOTTO_BAD_FILE;
    }
}

#define JUMP 40.0 // ms that the position shown may be off
// Tells the app when somebody has moved a track that is played elsewhere.
static void look_for_jump(so_player *p, const so_elsewhere_state *s)
{
    bool moves = p->theirs_on && !s->waiting;
    double t = now(p), wanted = p->theirs_was.at + (moves ? t - p->theirs_was.when : 0);
    if (p->theirs_was.known && moves == p->theirs_was.moves) { // otherwise the app is told for another reason
        if (fabs(s->position - wanted) <= JUMP) return;
        count_heard(p);
        say(p, SOTTO_EVENT_PLAYER, 0);
    }
    p->theirs_was.known = true;
    p->theirs_was.moves = moves;
    p->theirs_was.at = s->position;
    p->theirs_was.when = t;
}

static bool hear_elsewhere(so_player *p) // returns whether sync() has something to do
{
    if (!elsewhere(p) || p->ended) return false;
    load *c = p->cur;
    so_elsewhere_state s = look(elsewhere(p));
    if (s.length && s.length != c->length) { c->length = s.length; say(p, SOTTO_EVENT_PLAYER, 0); }
    if (s.problem) {
        c->broken = true;
        count_heard(p);
        complain(p, remember_bad(p, c->item.track, s.problem, false), c->item.track, s.problem);
    }
    if (s.problem || s.ended) { finished(p); return true; }
    if (!s.taken || !p->theirs_on) { look_for_jump(p, &s); return false; }
    count_heard(p);
    p->theirs_on = false; // it is paused already
    stop(p);
    return true;
}

// Reads the events of the engine and the output.
static void catch_up(so_player *p)
{
    p->news = false;
    bool changed = hear_elsewhere(p);
    if (p->skipping && heard_now(p) == p->cur->serial) { // the engine has reached it. While paused, no event says so
        p->skipping = false;
        p->still = changed = true;
        p->still_at = p->start;
        if (p->start > 0) ae_player_seek(p->ae, to_frames(&p->cur->info, p->start));
    }
    for (ae_event e; ae_player_poll_event(p->ae, &e);) {
        load *c = p->cur && p->cur->state == GIVEN ? p->cur : NULL, *n = p->next && p->next->state == GIVEN ? p->next : NULL;
        bool of_next = n && e.track == n->serial, of_cur = c && e.track == c->serial;
        if (e.type == AE_EVENT_ERROR && (of_cur || of_next)) {
            load *l = of_cur ? c : n;
            l->broken = true;
            if (of_cur) { count_heard(p); say(p, SOTTO_EVENT_PLAYER, 0); } // the position jumps to the end
            i32 problem = problem_of(l, e.result);
            complain(p, remember_bad(p, l->item.track, problem, false), l->item.track, problem); // it did open: worth another try later
        } else if (of_next && (e.type == AE_EVENT_TRACK_STARTED || e.type == AE_EVENT_ENDED)) {
            passed(p);
            changed = true;
            c = p->cur;
            n = NULL;
            of_cur = true;
        } else if (e.type == AE_EVENT_TRACK_STARTED && c && !c->theirs && !of_cur && e.track > c->serial) {
            // A next track that was taken back too late: the current one is over.
            finished(p);
            changed = true;
            continue;
        }
        if (e.type == AE_EVENT_ENDED && of_cur && !n && !p->ended) {
            ae_player_state s;
            ae_player_get_state(p->ae, &s);
            if (!s.ended) continue; // there was a seek in between
            finished(p);
            changed = true;
        }
    }
    for (ae_device_event e; p->device && (e = ae_device_poll_event(p->device)) != AE_DEVICE_NOTHING;) {
        changed = true;
        // An output that is still open for a moment, and is not what is heard.
        if (p->theirs) p->sounding = p->sounding && e != AE_DEVICE_LOST && e != AE_DEVICE_INTERRUPTED;
        else if (e == AE_DEVICE_LOST || e == AE_DEVICE_INTERRUPTED) {
            p->resume = p->resume || (e == AE_DEVICE_INTERRUPTED && p->playing);
            p->sounding = false; // the engine has paused itself
            count_heard(p);
            stop(p);
            // The engine gives this device no more DoP, so it is opened anew if DoP is on.
            if (e == AE_DEVICE_LOST) p->device_dop = NULL;
        } else if (e == AE_DEVICE_AVAILABLE && p->resume) {
            p->resume = false;
            p->playing = true;
            say(p, SOTTO_EVENT_PLAYER, 0);
        }
        if (e == AE_DEVICE_LOST || e == AE_DEVICE_CHANGED) p->list_old = true;
    }
    if (p->device && ae_device_finished(p->device) && p->playing && !p->theirs) {
        count_heard(p);
        p->sounding = false;
        stop(p);
        p->close_at = 0;
        write_note(p, (note){ .type = SOTTO_EVENT_PROBLEM, .problem = SOTTO_NO_OUTPUT });
        changed = true;
    }
    if (changed) sync(p);
}

// ---------------------------------------------------------------------------------------------------------------- outputs

static const ae_output_info *info_of(const so_player *p, const char *id) // id "": the one the system chooses
{
    for (u32 i = 0; i < p->list_count; i++) if (*id ? !strcmp(p->list[i].id, id) : p->list[i].is_default) return &p->list[i];
    return NULL;
}
static const char *in_use(const so_player *p) { return *p->chosen && info_of(p, p->chosen) ? p->chosen : ""; }

static u32 setting_of(so_player *p, const char *id, const char *name) // 0 without memory
{
    for (u32 i = 0; i < p->setting_count; i++) if (!strcmp(p->settings[i].id, id)) return i;
    const char *a = so_pool_intern(p->names, so_str_of(id)), *b = so_pool_intern(p->names, so_str_of(name));
    if (!a || !b || !so_reserve(&p->settings, &p->setting_room, (u64)p->setting_count + 1)) return 0;
    p->settings[p->setting_count] = (setting){ .id = a, .name = b, .volume = 1 };
    return p->setting_count++;
}

// Volume and equaliser belong to the output that is heard, even if the system chose it.
static void use_setting(so_player *p)
{
    const ae_output_info *o = info_of(p, in_use(p));
    u32 used = o ? setting_of(p, o->id, o->name) : 0;
    if (used == p->used) return;
    p->used = used;
    p->loud = false;
    p->poke = true;
    say(p, SOTTO_EVENT_PLAYER, 0);
}

// The user has confirmed that this converter knows DoP. Any other would play it as noise, so everything known about it
// must match.
static bool dop_for(const setting *s, const ae_output_info *o)
{
    return s->dop && *o->about && !strcmp(s->id, o->id) && !strcmp(s->name, o->name) && !strcmp(s->dop, o->about);
}
static const char *dop_on(const so_player *p) // the card, or NULL
{
    const ae_output_info *o = info_of(p, in_use(p));
    const setting *s = &p->settings[p->used];
    return p->sound.direct && o && o->can_direct && dop_for(s, o) ? s->dop : NULL;
}

static void outputs_changed(void *user)
{
    so_player *p = user;
    so_lock(&p->lock);
    p->list_old = true;
    so_cond_signal(&p->wake);
    so_unlock(&p->lock);
}

// The sound system is called between these two, without the lock. A call may take minutes, and closing does not wait
// for it: see so_player_free.
static void go_away(so_player *p, seat *s) { s->away = true; p->away++; so_unlock(&p->lock); }
static bool come_back(so_player *p, seat *s) // false: so_player_free has left this thread behind
{
    so_lock(&p->lock);
    s->away = false;
    p->away--;
    if (p->quit) so_cond_all(&p->wake);
    return !s->left;
}

static bool list_outputs(so_player *p, seat *s)
{
    if (!p->list_old || p->listing) return false;
    p->listing = true;
    p->list_old = false;
    ae_outputs *o = p->outputs;
    go_away(p, s);
    ae_output_info *list = NULL;
    u32 count = 0;
    if (!o && ae_outputs_open(outputs_changed, p, &o) != AE_OK) o = NULL;
    bool ok = o;
    for (u32 room = 16; ok; room = count) {
        so_free(list);
        list = so_alloc(room, sizeof *list);
        ok = list && ae_outputs_list(o, list, room, &count) == AE_OK;
        if (count <= room) break;
    }
    bool here = come_back(p, s);
    p->outputs = o;
    if (!here) { so_free(list); return true; }
    p->listing = false;
    p->listed = true;
    if (!ok) { so_free(list); return true; } // keep the list from before: this does not mean that everything was unplugged
    bool same = count == p->list_count && (!count || !memcmp(list, p->list, count * sizeof *list));
    ae_output_info *old = p->list;
    p->list = list;
    p->list_count = count;
    so_free(old);
    if (!same) {
        say(p, SOTTO_EVENT_OUTPUTS, 0);
        // Unplugged while it plays: silence, rather than music from the loudspeakers for everybody.
        if (p->playing && !p->theirs && p->used && !info_of(p, p->settings[p->used].id)) { count_heard(p); stop(p); sync(p); }
        use_setting(p);
    }
    return true;
}

// PulseAudio moves a stream that was opened as "the default" to a new default at once, with the volume of the old one.
// It does not move a stream that was opened by name. So we open the default by its name, and open the new default when
// we are told of it.
#if defined(__linux__) && !defined(__ANDROID__)
#define DEFAULT_BY_NAME true
#else
#define DEFAULT_BY_NAME false
#endif

static void shut_output(so_player *p, seat *s)
{
    ae_device *d = p->device;
    p->device = NULL;
    p->device_busy = p->shutting = true;
    go_away(p, s);
    ae_device_close(d);
    come_back(p, s);
    p->device_busy = p->shutting = false;
}

// The volume, equaliser and DoP permission in force belong to the output of in_use(). So either that one is open, or
// none.
static bool look_after_output(so_player *p, seat *s)
{
    if (p->device_busy) return false;
    const char *id = in_use(p);
    const ae_output_info *o = info_of(p, id);
    bool direct = p->sound.direct && o && o->can_direct, wanted = p->playing && p->cur && !p->theirs;
    const char *dop = dop_on(p);
    if (o && (direct || DEFAULT_BY_NAME)) id = o->id;
    bool wrong = p->device && (strcmp(p->device_id, id) || p->device_direct != direct || p->device_dop != dop || ae_device_finished(p->device));
    bool shut = p->device && (wrong || p->theirs || (!wanted && now(p) >= p->close_at)); // the program that plays elsewhere may need it
    if (!p->loud && !shut) set_loudness(p);
    if (p->manual || (!shut && (p->device || !wanted || !p->listed))) return false;
    ae_device_config c = { .backend = p->silent ? AE_BACKEND_NULL : o ? o->backend : AE_BACKEND_SYSTEM, .direct = direct, .dop = dop != NULL, .dop_card = dop,
        .latency = LATENCY };
    if (shut) { shut_output(p, s); return true; }
    p->device_busy = true;
    p->device_id = so_pool_intern(p->names, so_str_of(id));
    p->device_direct = direct;
    p->device_dop = dop;
    if (!p->device_id) p->device_id = "";
    if (*p->device_id) c.name = p->device_id; // texts in the pool never move
    bool rest = p->resting;
    go_away(p, s);
    ae_device *d = NULL;
    ae_result r = ae_device_open(p->ae, &c, &d);
    // Another program has it: use the same one through the mixer.
    if (r != AE_OK && c.direct) { c.direct = c.dop = 0; r = ae_device_open(p->ae, &c, &d); }
    if (r == AE_OK && rest) ae_device_rest(d, 1);
    bool here = come_back(p, s);
    p->device_busy = false;
    p->device = r == AE_OK ? d : NULL;
    if (!here) return true;
    if (p->device && p->resting != rest) ae_device_rest(d, p->resting); // changed in the meantime
    say(p, SOTTO_EVENT_OUTPUTS, 0);
    if (r != AE_OK && p->playing && !p->theirs) {
        stop(p);
        sync(p);
        write_note(p, (note){ .type = SOTTO_EVENT_PROBLEM, .problem = SOTTO_NO_OUTPUT });
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------- work

// When this load may be opened, NEVER if it need not or cannot be.
static double opens_at(const so_player *p, const load *l)
{
    return l && l->state == WAITS && p->opening < OPENERS ? SO_MAX(l->again_at, l == p->cur ? p->open_at : p->ahead_at) : NEVER;
}

static void close_source(so_player *p, ae_source *s) // the lock is held on entry and on return
{
    so_unlock(&p->lock);
    ae_source_close(s);
    so_lock(&p->lock);
}

static bool open_one(so_player *p)
{
    double t = now(p);
    load *l = opens_at(p, p->cur) <= t ? p->cur : opens_at(p, p->next) <= t ? p->next : NULL;
    if (!l) return false;
    sotto_id track = l->item.track, before = 0, after = 0;
    if (!p->q.shuffle) {
        u32 i = so_queue_find(&p->q, l->item.entry);
        if (i && i < p->q.count) before = p->q.item[i - 1].track;
        if (i + 1 < p->q.count) after = p->q.item[i + 1].track;
    }
    l->state = OPENS;
    p->opening++;
    so_unlock(&p->lock);
    void *user = p->env.user;
    u32 length = p->env.length(user, track);
    sotto_id album = p->env.album(user, track), album_before = before ? p->env.album(user, before) : 0, album_after = after ? p->env.album(user, after) : 0;
    so_sound_in in = { .gain_track = NAN, .gain_album = NAN, .peak_track = NAN, .peak_album = NAN };
    i32 r = p->env.open(user, track, &l->stop, &in);
    ae_info info = { 0 };
    if (r == SOTTO_OK && in.source) ae_source_info(in.source, &info);
    else if (r == SOTTO_OK && !in.elsewhere.state) r = SOTTO_BAD_FILE;
    so_lock(&p->lock);
    p->opening--;
    if (l->stop) l->state = GONE;
    else if (r == SO_OPEN_NOT_YET || (l == p->next && can_get_better(r))) {
        l->state = WAITS;
        l->again_at = now(p) + (r == SO_OPEN_NOT_YET ? AGAIN : AGAIN_AHEAD);
    } else {
        l->in = in;
        l->info = info;
        l->length = length;
        l->album = album;
        l->album_before = album_before;
        l->album_after = album_after;
        l->problem = r;
        l->theirs = r == SOTTO_OK && !in.source;
        l->state = r == SOTTO_OK ? READY : FAILED;
        if (l == p->next && r != SOTTO_OK) remember_bad(p, track, r, true); // the app is told when its turn comes
        r = SOTTO_NOT_FOUND;
    }
    sync(p);
    if (r == SOTTO_OK && in.source) close_source(p, in.source); // nobody wants it any more
    else if (r == SOTTO_OK) in.elsewhere.close(in.elsewhere.user);
    return true;
}

// Mixes until all of the order is decided, or with FEW only what comes next, which costs next to nothing. The lock is
// held on entry and on return, but not in between. It does the work at once, and does not wait for the thread that may
// already be mixing.
#define FEW 64
static void decide(so_player *p, u32 few)
{
    for (so_mix m; few ? next_is_open(p) : so_queue_mix_wanted(&p->q);) {
        if (!so_queue_mix_take(&p->q, &m, few)) { so_queue_mix(&p->q, NULL, NULL); break; }
        so_unlock(&p->lock);
        while (!so_mix_step(&m, p->env.groups, p->env.user)) {}
        so_lock(&p->lock);
        so_queue_mix_put(&p->q, &m);
    }
}

static bool mix_on(so_player *p) // one step. Returns whether there was one to do
{
    if (p->mixing) return false;
    if (p->mix.item && !so_queue_mix_fits(&p->q, &p->mix)) so_mix_drop(&p->mix);
    if (!so_queue_mix_wanted(&p->q)) return false;
    if (p->mix.item || so_queue_mix_take(&p->q, &p->mix, 0)) {
        p->mixing = true;
        so_unlock(&p->lock);
        bool done = so_mix_step(&p->mix, p->env.groups, p->env.user);
        so_lock(&p->lock);
        p->mixing = false;
        if (!done) return true;
        so_queue_mix_put(&p->q, &p->mix);
    } else so_queue_mix(&p->q, NULL, NULL); // no memory: a plain shuffle
    sync(p);
    return true;
}

// Does one thing, or returns false if there is nothing to do now. The lock is held on entry and on return. s: NULL in
// manual mode.
static bool work(so_player *p, seat *s)
{
    if (p->news) { catch_up(p); return true; }
    if (!p->manual && !p->silent && list_outputs(p, s)) return true;
    if (look_after_output(p, s) || open_one(p)) return true;
    if (mix_on(p)) return true;
    for (u32 i = 0; i < LOADS; i++) if (p->loads[i].state == DROPPED) {
        ae_source *source = p->loads[i].in.source;
        p->loads[i].state = GONE;
        close_source(p, source);
        return true;
    }
    if (now(p) >= p->save_at) { p->save_at = NEVER; say(p, NOTE_SAVE, 0); return true; }
    return false;
}

static bool given(const so_player *p) { return p->cur && p->cur->state == GIVEN; }
static void look_around(so_player *p) // tells the app what no event reports
{
    if (p->queue_told != p->q.stamp && !p->q.loose) { p->queue_told = p->q.stamp; say(p, SOTTO_EVENT_QUEUE, 0); } // when all of the order is decided
    bool moves = p->still && p->playing && given(p) && !p->skipping && position(p) != p->still_at;
    if (moves) p->still = false;
    bool now_waits = waits(p);
    if (moves && now_waits) { p->still = true; moves = false; } // no sound yet, only another position
    if (moves || now_waits != p->waited) say(p, SOTTO_EVENT_PLAYER, 0);
    p->waited = now_waits;
    bool odd = p->playing && (p->still || now_waits);
    p->odd_since = !odd ? 0 : p->odd_since ? p->odd_since : now(p);
}

// When everything decoded so far will have been heard. If no more has come by then, we wait, and the engine does not
// report that. NEVER: the whole track is decoded, or nothing is being heard now.
static double dry_at(const so_player *p)
{
    if (!p->playing || !given(p) || p->cur->theirs || p->odd_since) return NEVER;
    ae_player_state s;
    ae_player_get_state(p->ae, &s);
    return s.ready < 0 ? NEVER : now(p) + s.ready * 1000 + 20;
}
static double next_time(const so_player *p) // when work() has something to do without being woken
{
    double t = p->save_at;
    // Look again until the track is heard, which the engine does not report either; less and less often.
    if (p->playing && given(p) && !p->cur->theirs && p->odd_since)
        t = SO_MIN(t, now(p) + SO_MAX(5, SO_MIN((now(p) - p->odd_since) / 8, 250)));
    if (p->device && !p->playing && !p->theirs) t = SO_MIN(t, p->close_at);
    return SO_MIN(t, SO_MIN(opens_at(p, p->cur), opens_at(p, p->next)));
}

static void end_turn(so_player *p) // tells the app, and wakes the threads if they must look again
{
    look_around(p);
    tell(p);
    if (p->poke) { p->poke = false; so_cond_all(&p->wake); }
}

static void leave_it(so_player *p);
static void run(void *arg)
{
    seat *s = arg;
    so_player *p = s->p;
    so_lock(&p->lock);
    while (!p->quit) {
        bool worked = work(p, s);
        if (s->left) break;
        end_turn(p);
        if (worked || p->quit) continue;
        double t = next_time(p), dry = p->watched ? NEVER : dry_at(p); // one thread is enough to watch dry_at()
        bool watches = dry < t;
        if (watches) { p->watched = true; t = dry; }
        so_cond_wait(&p->wake, &p->lock, t >= NEVER ? -1 : (i64)SO_MAX(0, SO_MIN(ceil(t - now(p)), 1e9)));
        if (watches) p->watched = false;
    }
    if (p->device && (!p->owners || s->left)) shut_output(p, s);
    if (s->left) leave_it(p);
    else so_unlock(&p->lock);
}

static void engine_changed(void *user) // from a thread of the engine, or from ae_player_pump
{
    so_player *p = user;
    so_lock(&p->lock);
    p->news = true;
    so_cond_signal(&p->wake);
    so_unlock(&p->lock);
}

void so_player_news(so_player *p) { engine_changed(p); }

static void enter(so_player *p) { so_lock(&p->lock); catch_up(p); }
static void leave(so_player *p) { end_turn(p); so_unlock(&p->lock); }

// ---------------------------------------------------------------------------------------------------------------- creating and closing

i32 so_player_new(const so_player_env *env, bool manual, bool silent, so_player **out)
{
    *out = NULL;
    so_player *p = so_alloc(1, sizeof *p);
    if (!p) return SOTTO_NO_MEMORY;
    p->env = *env;
    p->manual = manual;
    p->silent = silent;
    so_mutex_init(&p->lock);
    so_cond_init(&p->wake);
    so_cond_init(&p->all_told);
    u64 seed = 1;
    if (!env->now) so_random(&seed, sizeof seed); // tests with their own clock get the same order each time
    so_queue_init(&p->q, seed);
    p->save_at = NEVER;
    p->pressed_at = -NEVER;
    p->chosen = p->device_id = "";
    p->list_old = true;
    p->listed = manual || silent;
    p->names = so_pool_new();
    if (p->names) setting_of(p, "", "");
    ae_player_config c = { .format = AE_F32, .rate = manual ? 48000 : 0, .channels = manual ? 2 : 0, .manual = manual, .changed = engine_changed, .user = p };
    if (!p->setting_count || ae_player_create(&c, &p->ae) != AE_OK) { so_player_free(p); return SOTTO_NO_MEMORY; }
    for (; !manual && p->threads < THREADS; p->threads++) {
        seat *s = &p->seats[p->threads];
        s->p = p;
        if (!so_thread_start(&s->thread, run, s, "sotto player", SO_PRIORITY_NORMAL)) break;
    }
    if (!manual && p->threads < THREADS) { so_player_free(p); return SOTTO_NO_MEMORY; }
    *out = p;
    return SOTTO_OK;
}

static void leave_it(so_player *p) // the lock is held on entry. The last one to leave frees the player
{
    bool last = !--p->owners;
    so_unlock(&p->lock);
    if (!last) return;
    if (p->device) ae_device_close(p->device);
    ae_outputs_close(p->outputs);
    ae_player_destroy(p->ae);
    so_mix_drop(&p->mix);
    so_queue_free(&p->q);
    so_pool_free(p->names);
    so_free(p->list); so_free(p->settings); so_free(p->bads); so_free(p->notes);
    so_cond_free(&p->wake);
    so_cond_free(&p->all_told);
    so_mutex_free(&p->lock);
    so_free(p);
}

// Everything that belongs to the app, tracks and callbacks, is let go of before this returns. Only the output, the
// engine and the player itself may stay behind, with a thread that waits for the sound system. A PulseAudio server that
// is there but does not answer keeps it waiting for 30 s or more.
void so_player_free(so_player *p)
{
    if (!p) return;
    double start = so_now();
    so_lock(&p->lock);
    p->quit = true;
    for (u32 i = 0; i < LOADS; i++) if (p->loads[i].state == OPENS) drop(&p->loads[i]);
    so_cond_all(&p->wake);
    while (p->away || p->device) { // the first thread that is free closes the output
        double t = start + (p->device || p->shutting ? LEAVE_SHUT : LEAVE_AFTER) - so_now();
        if (t <= 0) break;
        so_cond_wait(&p->wake, &p->lock, (i64)ceil(t));
    }
    p->owners = p->away + 1;
    for (u32 i = 0; i < p->threads; i++) p->seats[i].left = p->seats[i].away;
    so_unlock(&p->lock);
    for (u32 i = 0; i < p->threads; i++) if (p->seats[i].left) so_thread_leave(&p->seats[i].thread); else so_thread_join(&p->seats[i].thread);
    if (p->ae) ae_player_empty(p->ae);
    for (u32 i = 0; i < LOADS; i++) if (p->loads[i].theirs) let_go(&p->loads[i]);
        else if (p->loads[i].state == READY || p->loads[i].state == DROPPED) ae_source_close(p->loads[i].in.source);
    so_lock(&p->lock);
    leave_it(p);
}

i32 so_player_pump(so_player *p)
{
    if (!p->manual) return -1;
    enter(p);
    for (int i = 0; i < 64 && work(p, NULL) && !p->mix.item; i++) {} // one step of mixing is enough for one turn
    double t = now(p);
    if (!p->sounding) p->silent_at = t;
    leave(p);
    bool more = false;
    for (int i = 0; i < 16; i++) { // at most a third of a second of music for each turn
        more = ae_player_pump(p->ae);
        for (float dump[512]; p->silent && p->silent_at + 256 / 48.0 <= t; p->silent_at += 256 / 48.0) if (!ae_player_render(p->ae, dump, 256)) break;
        if (!more) break;
    }
    double idle = ae_player_idle(p->ae);
    enter(p);
    more |= p->news || p->note_count || p->mix.item;
    t = SO_MIN(SO_MIN(next_time(p), dry_at(p)), idle < 0 ? NEVER : now(p) + idle * 1000);
    if (p->silent && p->sounding) t = SO_MIN(t, now(p) + 100);
    t -= now(p);
    leave(p);
    return more ? 0 : t > 1e9 ? -1 : (i32)SO_MAX(1, ceil(t));
}

size_t so_player_render(so_player *p, float *out, size_t frames) { return ae_player_render(p->ae, out, frames); }

// From audio_in.h: whether the last rendering gave the end of a sound that was cut, although it counted no frames.
bool ae_player_rang(ae_player *p);
size_t so_player_render_at(so_player *p, float *out, size_t frames, double delay, double rate)
{
    size_t n = ae_player_render(p->ae, out, frames);
    if (n == frames || ae_player_rang(p->ae)) ae_player_set_latency(p->ae, delay);
    // The frames after the music are silence, so what is reported is when the last of the music is heard.
    else if (n) ae_player_set_latency(p->ae, delay - (double)(frames - n) / rate);
    return n;
}

// ---------------------------------------------------------------------------------------------------------------- what the app calls

static void queue_changed(so_player *p)
{
    p->save_at = SO_MIN(p->save_at, now(p) + SAVE_AFTER);
    say(p, SOTTO_EVENT_PLAYER, 0); // can_next and can_previous may have changed
    sync(p);
}

static void decide_few(so_player *p) // so that the first tracks do not wait for the whole mix
{
    if (p->q.loose) { decide(p, FEW); sync(p); }
}

// The user did something, and the result should be heard soon.
static void awake(so_player *p)
{
    if (p->resting && p->device) ae_device_rest(p->device, 0);
    p->resting = false;
}

// After a press on next or previous. When many follow quickly, only the last track is opened.
static void pressed(so_player *p)
{
    double t = now(p);
    p->open_at = t - p->pressed_at < BURST ? t + SETTLE : 0;
    p->ahead_at = t + BURST;
    p->pressed_at = t;
    p->misses = 0;
    awake(p);
    sync(p);
}

static void go_to(so_player *p, double ms)
{
    if (!p->cur) return;
    count_heard(p);
    double length = length_of(p->cur);
    p->start = p->mark = length && ms > length ? length : ms;
    p->ended = false;
    if (has_left(p)) { // back into a track that the engine has left: open it again
        so_item item = p->cur->item;
        drop(p->cur);
        drop(p->next);
        p->next = NULL;
        p->cur = new_load(p, item);
    }
    if (p->next && p->next->state == GIVEN) set_crossfade(p, p->start);
    p->theirs_was.known = false;
    if (elsewhere(p)) elsewhere(p)->seek(elsewhere(p)->user, (u32)p->start);
    else if (given(p) && !p->skipping) ae_player_seek(p->ae, to_frames(&p->cur->info, p->start));
    p->still = true;
    p->still_at = p->start;
    awake(p);
    say(p, SOTTO_EVENT_PLAYER, 0);
    sync(p);
}

static bool same(const so_player *p) { return p->cur && p->q.current < p->q.count && p->cur->item.entry == p->q.item[p->q.current].entry; }

bool so_player_play(so_player *p, const sotto_id *tracks, u32 count, u32 start, bool shuffle, u32 from, sotto_id from_id)
{
    enter(p);
    bool ok = so_queue_play(&p->q, tracks, count, start, shuffle);
    if (ok) {
        over(p, false); // counted for where the old track came from
        p->bad_count = p->misses = 0;
        p->from_kind = from;
        p->from = from_id;
        if (count) p->playing = true; // with an empty queue, sync() stops it
        p->resume = false;
        p->open_at = p->ahead_at = 0;
        p->ended = false;
        awake(p);
        say(p, SOTTO_EVENT_PLAYER, 0);
        queue_changed(p);
        decide_few(p);
    }
    leave(p);
    return ok;
}

u32 so_player_add(so_player *p, const sotto_id *tracks, u32 count, bool next)
{
    enter(p);
    decide(p, 0);
    u32 change = so_queue_add(&p->q, tracks, count, next);
    if (change) queue_changed(p);
    leave(p);
    return change;
}

void so_player_forget(so_player *p, const sotto_id *tracks, u32 count)
{
    enter(p);
    decide(p, 0);
    u32 before = p->q.count;
    so_queue_forget(&p->q, tracks, count);
    if (p->q.count != before) queue_changed(p);
    if (p->bad_count) for (u32 i = 0; i < count; i++) forgive(p, tracks[i]); // the id may be given to another track
    if (!p->q.count) p->from_kind = p->from = 0;
    leave(p);
}

void so_player_settle(so_player *p)
{
    enter(p);
    tell(p);
    u64 due = p->written;
    if (p->teller == this_thread()) while (p->taken < due) tell_one(p); // called from a callback, which cannot end before we return
    else {
        p->settling++;
        while (p->told < due) so_cond_wait(&p->all_told, &p->lock, -1);
        p->settling--;
    }
    leave(p);
}

void so_player_set_playing(so_player *p, bool playing)
{
    enter(p);
    awake(p);
    p->resume = false;
    if (!playing) { count_heard(p); stop(p); }
    else if (p->q.count && !p->playing) {
        if (p->q.current == p->q.count) so_queue_go(&p->q, p->q.item[0].entry);
        if (p->ended) {
            decide(p, FEW);
            if (p->ended && (!step(p, true) || same(p))) go_to(p, 0); // the last track once more, or what was added since
        }
        if (p->cur && p->cur->state == FAILED) { // the user wants to try again
            p->bad_count = 0;
            p->cur->state = WAITS;
        }
        p->misses = 0;
        p->open_at = 0;
        p->playing = true;
        p->mark_at = now(p);
        say(p, SOTTO_EVENT_PLAYER, 0);
    }
    sync(p);
    leave(p);
}

void so_player_next(so_player *p)
{
    enter(p);
    decide(p, FEW);
    if (step(p, true)) {
        if (same(p)) { over(p, false); go_to(p, 0); } // the only track, with repeat
        pressed(p);
    } else if (p->cur) { // the end of the queue
        over(p, false);
        p->ended = true;
        stop(p);
        say(p, SOTTO_EVENT_PLAYER, 0);
        sync(p);
    }
    leave(p);
}

void so_player_previous(so_player *p)
{
    enter(p);
    if (position(p) <= AGAIN_AFTER && so_queue_back(&p->q)) pressed(p);
    else go_to(p, 0);
    leave(p);
}

void so_player_seek(so_player *p, u32 ms) { enter(p); go_to(p, ms); leave(p); }

void so_player_set_repeat(so_player *p, u32 repeat)
{
    enter(p);
    if (repeat <= SOTTO_REPEAT_ONE && repeat != p->q.repeat) { p->q.repeat = repeat; say(p, SOTTO_EVENT_PLAYER, 0); queue_changed(p); }
    leave(p);
}

void so_player_set_shuffle(so_player *p, bool shuffle)
{
    enter(p);
    if (so_queue_set_shuffle(&p->q, shuffle)) { say(p, SOTTO_EVENT_PLAYER, 0); queue_changed(p); decide_few(p); }
    leave(p);
}

void so_player_get(so_player *p, sotto_player *out)
{
    memset(out, 0, sizeof *out);
    enter(p);
    const so_queue *q = &p->q;
    const setting *s = &p->settings[p->used];
    bool any = q->current < q->count;
    out->playing = p->playing;
    if (any) { out->track = q->item[q->current].track; out->entry = q->item[q->current].entry; }
    out->waiting = waits(p);
    out->position = position(p);
    out->at = now(p);
    double length = p->cur ? length_of(p->cur) : 0;
    out->volume = s->volume;
    out->muted = s->muted;
    out->repeat = q->repeat;
    out->shuffle = q->shuffle;
    out->can_next = any && (q->current + 1 < q->count || q->repeat == SOTTO_REPEAT_ALL);
    out->can_previous = any;
    out->from_kind = p->from_kind;
    out->from = p->from;
    leave(p);
    out->length = length > 0 ? (u32)SO_MIN(length + 0.5, 4e9) : out->track ? p->env.length(p->env.user, out->track) : 0;
    if (out->length && out->position > out->length) out->position = out->length;
}

sotto_queue *so_player_queue(so_player *p)
{
    enter(p);
    const so_queue *q = &p->q;
    u32 n = q->count - q->loose; // only what is decided, which never changes by itself
    sotto_queue *out = so_resize(NULL, sizeof *out + (size_t)n * 2 * sizeof(u32), 1);
    if (out) {
        u32 *tracks = (u32 *)(out + 1), *entries = tracks + n;
        for (u32 i = 0; i < n; i++) { tracks[i] = q->item[i].track; entries[i] = q->item[i].entry; }
        *out = (sotto_queue){ n, q->current, tracks, entries };
    }
    leave(p);
    return out;
}

void so_player_go(so_player *p, u32 entry)
{
    enter(p);
    u32 i = so_queue_find(&p->q, entry);
    if (i < p->q.count) {
        forgive(p, p->q.item[i].track);
        if (p->shown == entry) { go_to(p, 0); if (p->cur && p->cur->state == FAILED) p->cur->state = WAITS; }
        so_queue_go(&p->q, entry);
        p->playing = true;
        p->resume = false;
        p->misses = 0;
        p->open_at = 0;
        awake(p);
        say(p, SOTTO_EVENT_PLAYER, 0);
        sync(p);
        decide_few(p);
    }
    leave(p);
}

static u32 changed(so_player *p, u32 change) { if (change) queue_changed(p); leave(p); return change; }
u32 so_player_remove(so_player *p, u32 entry) { enter(p); decide(p, 0); return changed(p, so_queue_remove(&p->q, entry)); }
u32 so_player_move(so_player *p, u32 entry, u32 before) { enter(p); decide(p, 0); return changed(p, so_queue_move(&p->q, entry, before)); }
u32 so_player_clear(so_player *p) { enter(p); decide(p, 0); return changed(p, so_queue_clear(&p->q)); }
bool so_player_undo(so_player *p, u32 change) { enter(p); decide(p, 0); return changed(p, so_queue_undo(&p->q, change)); }

// ---- Sound ----

u32 so_player_output_count(so_player *p)
{
    enter(p);
    u32 n = 1 + p->list_count + (*p->chosen && !info_of(p, p->chosen));
    leave(p);
    return n;
}

// PulseAudio and PipeWire have ids such as alsa_output.usb-Maker_Model-00.analog-stereo and bluez_output.00_11_22_33_44_55.1.
// Cards of ALSA have "USB Audio" or "HDMI 0" in their names.
static u32 output_type(const char *id, const char *name)
{
    static const struct { const char *in_id, *in_name; u32 type; } sign[] = { { "bluez_", NULL, SOTTO_OUTPUT_BLUETOOTH }, { ".hdmi-", "HDMI", SOTTO_OUTPUT_SCREEN },
        { NULL, "DisplayPort", SOTTO_OUTPUT_SCREEN }, { "alsa_output.usb-", "USB", SOTTO_OUTPUT_USB }, { "alsa_output.", NULL, SOTTO_OUTPUT_BUILT_IN },
        { "hw:", NULL, SOTTO_OUTPUT_BUILT_IN } };
    for (u32 i = 0; i < SO_LEN(sign); i++)
        if ((sign[i].in_id && strstr(id, sign[i].in_id)) || (sign[i].in_name && strstr(name, sign[i].in_name))) return sign[i].type;
    return SOTTO_OUTPUT_OTHER;
}

i32 so_player_output(so_player *p, u32 index, sotto_output *out)
{
    enter(p);
    if (index == SOTTO_ANY) { // the one in use
        const char *used = in_use(p);
        index = 0;
        for (u32 i = 0; *used && i < p->list_count; i++) if (!strcmp(p->list[i].id, used)) index = i + 1;
    }
    const ae_output_info *o = index && index <= p->list_count ? &p->list[index - 1] : index ? NULL : info_of(p, "");
    bool gone = index == p->list_count + 1 && *p->chosen && !info_of(p, p->chosen), ok = index <= p->list_count || gone;
    *out = (sotto_output){ .id = "", .name = "" };
    if (gone) {
        const setting *s = &p->settings[setting_of(p, p->chosen, "")];
        out->id = p->chosen;
        out->name = s->name;
        out->type = output_type(out->id, out->name);
    } else if (ok) {
        const char *id = index ? so_pool_intern(p->names, so_str_of(o->id)) : "", *name = o ? so_pool_intern(p->names, so_str_of(o->name)) : "";
        ok = id && name;
        *out = (sotto_output){ .id = id ? id : "", .name = name ? name : "", .present = 1, .in_use = id && !strcmp(id, in_use(p)) };
        if (o) { out->is_default = o->is_default; out->can_direct = o->can_direct; out->rate = o->rate; out->bits = o->bits; out->type = output_type(o->id, o->name); }
    }
    leave(p);
    return ok ? SOTTO_OK : SOTTO_NOT_FOUND;
}

i32 so_player_use_output(so_player *p, const char *id)
{
    enter(p);
    const ae_output_info *o = *id ? info_of(p, id) : NULL;
    const char *chosen = so_pool_intern(p->names, so_str_of(id));
    i32 r = !chosen ? SOTTO_NO_MEMORY : *id && !o ? SOTTO_NOT_FOUND : SOTTO_OK;
    if (r == SOTTO_OK && strcmp(chosen, p->chosen)) {
        p->chosen = chosen;
        if (o) setting_of(p, id, o->name);
        use_setting(p);
        say(p, SOTTO_EVENT_OUTPUTS, 0);
        say(p, NOTE_SAVE, 0);
        p->poke = true;
    }
    leave(p);
    return r;
}

static void setting_changed(so_player *p)
{
    if (p->loud) set_loudness(p); // otherwise look_after_output() does it once the old output is closed
    awake(p);
    p->poke = true;
    p->save_at = SO_MIN(p->save_at, now(p) + SAVE_AFTER);
    say(p, SOTTO_EVENT_PLAYER, 0);
    leave(p);
}
void so_player_set_volume(so_player *p, float volume)
{
    enter(p);
    p->settings[p->used].volume = volume > 0 ? SO_MIN(volume, 1) : 0; // NaN becomes 0
    setting_changed(p);
}
void so_player_set_muted(so_player *p, bool muted) { enter(p); p->settings[p->used].muted = muted; setting_changed(p); }
void so_player_equaliser(so_player *p, float db[SOTTO_EQ_BANDS]) { enter(p); memcpy(db, p->settings[p->used].db, sizeof p->settings->db); leave(p); }
static float in_range(float db) { return db >= -12 ? SO_MIN(db, 12) : db < -12 ? -12 : 0; }
void so_player_set_equaliser(so_player *p, const float db[SOTTO_EQ_BANDS])
{
    enter(p);
    for (int i = 0; i < SOTTO_EQ_BANDS; i++) p->settings[p->used].db[i] = in_range(db[i]);
    setting_changed(p);
}

void so_player_set_sound(so_player *p, const sotto_sound *sound)
{
    enter(p);
    p->sound = *sound;
    load *both[] = { p->cur, p->next };
    for (int i = 0; i < 2; i++)
        if (both[i] && both[i]->state == GIVEN && !both[i]->theirs) {
            ae_track t = track_of(p, both[i]);
            ae_player_set_gain(p->ae, &t);
        }
    if (p->next && p->next->state == GIVEN) set_crossfade(p, position(p));
    p->poke = true;
    leave(p);
}

i32 so_player_set_dsd(so_player *p, const char *output, u32 how)
{
    enter(p);
    const ae_output_info *o = info_of(p, output);
    i32 r = how > SOTTO_DSD_DOP ? SOTTO_BAD_ARGUMENT : !how ? SOTTO_OK : p->manual ? SOTTO_NOT_SUPPORTED : !o ? SOTTO_NOT_FOUND
        : !o->can_direct || !*o->about ? SOTTO_NOT_SUPPORTED : SOTTO_OK;
    const char *name = r == SOTTO_OK && how ? so_pool_intern(p->names, so_str_of(o->name)) : NULL;
    const char *about = name ? so_pool_intern(p->names, so_str_of(o->about)) : NULL;
    u32 at = about ? setting_of(p, o->id, name) : 0;
    if (r == SOTTO_OK && how && !at) r = SOTTO_NO_MEMORY;
    if (r == SOTTO_OK) {
        if (at) { p->settings[at].dop = about; p->settings[at].name = name; }
        else for (u32 i = 0; i < p->setting_count; i++) if (!strcmp(p->settings[i].id, o ? o->id : output)) p->settings[i].dop = NULL; // even if unplugged
        p->loud = false; // the crossfade may change: see set_crossfade()
        p->poke = true;
        say(p, SOTTO_EVENT_OUTPUTS, 0);
        say(p, NOTE_SAVE, 0);
    }
    leave(p);
    return r;
}

u32 so_player_dsd(so_player *p, const char *output)
{
    enter(p);
    const ae_output_info *o = info_of(p, output);
    bool dop = false;
    for (u32 i = 0; i < p->setting_count; i++) {
        const setting *s = &p->settings[i];
        if (!strcmp(s->id, o ? o->id : output)) dop = o ? dop_for(s, o) : s->dop != NULL;
    }
    leave(p);
    return dop ? SOTTO_DSD_DOP : SOTTO_DSD_CONVERT;
}

// What happened to the samples on their way. 0 or SOTTO_PATH_DOP: nothing, and that is proven. card_bits: how many bits
// the output says it takes; 0: it does not say.
static u32 steps_of(const ae_output *o, bool converted, u32 card_bits)
{
    static const struct { u32 why, step; } same[] = {
        { AE_WHY_LOSSY_SOURCE, SOTTO_PATH_LOSSY }, { AE_WHY_VOLUME, SOTTO_PATH_VOLUME }, { AE_WHY_TRACK_GAIN, SOTTO_PATH_SAME_VOLUME },
        { AE_WHY_EQUALISER, SOTTO_PATH_EQUALISER }, { AE_WHY_CROSSFADE, SOTTO_PATH_CROSSFADE }, { AE_WHY_RESAMPLED, SOTTO_PATH_RESAMPLED },
        { AE_WHY_CHANNELS, SOTTO_PATH_CHANNELS }, { AE_WHY_NARROW_FORMAT, SOTTO_PATH_FEWER_BITS }, { AE_WHY_SHARED_DEVICE, SOTTO_PATH_MIXER },
        { AE_WHY_DAMAGED | AE_WHY_UNDERRUN, SOTTO_PATH_DAMAGED }, { AE_WHY_DSD_CONVERTED, SOTTO_PATH_FROM_DSD },
        { AE_WHY_DSD_REFUSED | AE_WHY_DSD_FILE, SOTTO_PATH_DSD_REFUSED } };
    u32 steps = converted ? SOTTO_PATH_CONVERTED : 0, why = o->why;
    if (why & AE_WHY_DSD_CONVERTED) why &= ~(u32)AE_WHY_LOSSY_SOURCE; // the file itself has lost nothing
    for (u32 i = 0; i < SO_LEN(same); i++) if (why & same[i].why) steps |= same[i].step;
    u32 bits = o->dop ? 24 : o->source.bits;
    bool proven = !o->why && o->exclusive && o->device_rate && o->device_format != AE_FORMAT_NONE && card_bits && card_bits >= bits;
    return (steps || proven ? steps : SOTTO_PATH_NOT_KNOWN) | (o->dop ? SOTTO_PATH_DOP : 0);
}

void so_player_path(so_player *p, sotto_path *out)
{
    *out = (sotto_path){ .steps = SOTTO_PATH_NOT_KNOWN };
    enter(p);
    if (p->cur && p->cur->state == GIVEN && p->cur->theirs) out->file = p->cur->in.format; // nothing more is known
    else if (p->cur && p->cur->state == GIVEN) {
        ae_output o;
        ae_player_get_output(p->ae, &o);
        out->file = p->cur->in.format;
        out->rate = o.device_rate ? o.device_rate : o.rate;
        out->channels = o.device_channels ? o.device_channels : o.channels;
        out->bits = o.format == AE_S16 ? 16 : o.format == AE_S24 ? 24 : o.format == AE_F64 ? 64 : 32;
        const ae_output_info *used = info_of(p, in_use(p));
        // Otherwise the report is about another track, or no output was open yet.
        if (o.rate && heard_now(p) == p->cur->serial) out->steps = steps_of(&o, p->cur->in.converted, used ? used->bits : 0);
        // The engine calls DSD in a WavPack file WavPack.
        if (o.rate && p->cur->in.format.codec == SOTTO_CODEC_DSD && !p->cur->in.converted && !o.dop)
            out->steps = (out->steps & ~(u32)SOTTO_PATH_NOT_KNOWN) | SOTTO_PATH_FROM_DSD;
        out->exact = !(out->steps & ~(u32)SOTTO_PATH_DOP);
    }
    leave(p);
}

void so_player_rest(so_player *p)
{
    enter(p);
    p->resting = true;
    if (p->device) ae_device_rest(p->device, 1);
    say(p, NOTE_SAVE, 0);
    leave(p);
}

// ---------------------------------------------------------------------------------------------------------------- saving and loading
// The saved form: "SOP1", the CRC of the rest, the chosen output, the outputs with their volume, mute and equaliser,
// the position in the current track in ms, how many ms of it were heard, where it came from, and the queue.

typedef struct writer { u8 *at; u32 size, room; bool failed; } writer;
static void put_bytes(writer *w, const void *bytes, size_t n)
{
    if (w->failed || !so_reserve(&w->at, &w->room, (u64)w->size + n)) { w->failed = true; return; }
    if (n) memcpy(w->at + w->size, bytes, n);
    w->size += (u32)n;
}
static void put_number(writer *w, u32 v) { u8 b[5]; put_bytes(w, b, (size_t)(so_varint_put(b, v) - b)); }
static void put_texts(writer *w, const char *a, const char *b) // writes both as one text
{
    size_t first = strlen(a), second = strlen(b);
    put_number(w, (u32)(first + second));
    put_bytes(w, a, first);
    put_bytes(w, b, second);
}
static void put_text(writer *w, const char *text) { put_texts(w, "", text); }
// Permission for DoP is saved as an entry of its own, with this in front of the id, and the card in place of the name.
#define DOP_FOR "dop "
static void put_float(writer *w, float f) { u32 v; memcpy(&v, &f, 4); put_bytes(w, &v, 4); }

i32 so_player_save(so_player *p, u8 **out, size_t *size)
{
    writer w = { 0 };
    enter(p);
    decide(p, 0);
    count_heard(p);
    put_bytes(&w, "SOP1----", 8);
    put_text(&w, p->chosen);
    u32 dops = 0;
    for (u32 i = 0; i < p->setting_count; i++) dops += p->settings[i].dop != NULL;
    put_number(&w, p->setting_count + dops);
    for (u32 dop = 0; dop < 2; dop++) for (u32 i = 0; i < p->setting_count; i++) {
        const setting *s = &p->settings[i], none = { .volume = 1 }, *from = dop ? &none : s;
        if (dop && !s->dop) continue;
        put_texts(&w, dop ? DOP_FOR : "", s->id);
        put_text(&w, dop ? s->dop : s->name);
        put_number(&w, from->muted);
        put_float(&w, from->volume);
        for (int k = 0; k < SOTTO_EQ_BANDS; k++) put_float(&w, from->db[k]);
    }
    put_number(&w, p->ended ? 0 : (u32)SO_MIN(position(p), 4e9));
    put_number(&w, (u32)SO_MIN(p->heard, 4e9));
    put_number(&w, p->from_kind);
    put_number(&w, p->from);
    so_queue q = p->q; // a copy, so that a long queue is packed without the lock
    size_t bytes = (size_t)q.count * sizeof *q.item;
    q.item = so_resize(NULL, bytes, 1);
    q.own = q.shuffle ? so_resize(NULL, bytes, 1) : NULL;
    bool ok = q.item && (!q.shuffle || q.own);
    if (ok && bytes) memcpy(q.item, p->q.item, bytes);
    if (ok && bytes && q.own) memcpy(q.own, p->q.own, bytes);
    leave(p);
    u8 *queue = NULL;
    size_t queue_size = 0;
    ok = ok && so_queue_save(&q, &queue, &queue_size);
    if (ok) put_bytes(&w, queue, queue_size);
    so_free(queue); so_free(q.item); so_free(q.own);
    if (!ok || w.failed) { so_free(w.at); return SOTTO_NO_MEMORY; }
    u32 crc = so_crc32(0, w.at + 8, w.size - 8);
    memcpy(w.at + 4, &crc, 4);
    *out = w.at;
    *size = w.size;
    return SOTTO_OK;
}

static bool get_text(const u8 **at, const u8 *end, so_str *out)
{
    u32 n;
    if (!so_varint_get(at, end, &n) || n > (size_t)(end - *at)) return false;
    *out = (so_str){ (const char *)*at, n };
    *at += n;
    return !memchr(out->at, 0, n);
}
static bool get_float(const u8 **at, const u8 *end, float low, float high, float *out)
{
    if (end - *at < 4) return false;
    memcpy(out, *at, 4);
    *at += 4;
    return *out >= low && *out <= high;
}

i32 so_player_load(so_player *p, const void *bytes, size_t size)
{
    const u8 *at = bytes, *end = at + size;
    if (size < 8 || memcmp(at, "SOP1", 4) || so_crc32(0, at + 8, size - 8) != so_l32(at + 4)) return SOTTO_BAD_FILE;
    at += 8;
    so_str chosen;
    u32 count, muted, start, heard, from_kind, from;
    if (!get_text(&at, end, &chosen) || !so_varint_get(&at, end, &count) || count > size) return SOTTO_BAD_FILE;
    enter(p);
    setting *settings = NULL;
    u32 room = 0, n = 0;
    bool ok = count > 0 && so_reserve(&settings, &room, count);
    for (u32 i = 0; ok && i < count; i++) {
        setting *s = &settings[n];
        so_str id, name;
        *s = (setting){ 0 };
        ok = get_text(&at, end, &id) && get_text(&at, end, &name) && so_varint_get(&at, end, &muted) && get_float(&at, end, 0, 1, &s->volume)
            && (n || !id.size);
        for (int k = 0; ok && k < SOTTO_EQ_BANDS; k++) ok = get_float(&at, end, -12, 12, &s->db[k]);
        if (ok) { s->id = so_pool_intern(p->names, id); s->name = so_pool_intern(p->names, name); s->muted = muted; }
        ok = ok && s->id && s->name;
        if (ok && !strncmp(s->id, DOP_FOR, strlen(DOP_FOR))) {
            for (u32 k = 1; k < n; k++) if (!strcmp(settings[k].id, s->id + strlen(DOP_FOR))) settings[k].dop = *s->name ? s->name : NULL;
        } else n++;
    }
    const char *id = ok ? so_pool_intern(p->names, chosen) : NULL;
    ok = id && so_varint_get(&at, end, &start) && so_varint_get(&at, end, &heard) && so_varint_get(&at, end, &from_kind) && so_varint_get(&at, end, &from)
        && so_queue_load(&p->q, at, (size_t)(end - at));
    if (!ok) { so_free(settings); leave(p); return SOTTO_BAD_FILE; }
    so_free(p->settings);
    p->settings = settings;
    p->setting_count = n;
    p->setting_room = room;
    p->chosen = id;
    p->used = 0;
    p->loud = false;
    use_setting(p);
    drop(p->cur); // entries have new numbers: the same number is now another track
    drop(p->next);
    p->cur = p->next = NULL;
    p->shown = 0;
    p->playing = p->resume = false;
    p->bad_count = p->misses = 0;
    sync(p);
    if (p->cur) p->start = p->mark = start;
    p->heard = heard;
    p->from_kind = from_kind;
    p->from = from;
    say(p, SOTTO_EVENT_PLAYER, 0);
    say(p, SOTTO_EVENT_OUTPUTS, 0);
    sotto_id track = p->cur ? p->cur->item.track : 0;
    leave(p);
    // The length is needed to know what half of the track is, even if the track is left before it is open.
    u32 length = track && heard ? p->env.length(p->env.user, track) : 0;
    enter(p);
    if (p->cur && p->cur->item.track == track && !p->cur->length) p->cur->length = length;
    leave(p);
    return SOTTO_OK;
}

void so_player_unheard(so_player *p) { enter(p); p->heard = 0; leave(p); }
