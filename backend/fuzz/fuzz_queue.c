// Sequences of operations on the queue, compared after each one with a slow, simple model of it. tests/test_queue.c
// runs this with random input; with libFuzzer it searches for new paths through the code.
#include "../src/queue.h"
#include "../include/sotto.h"
#include <stdio.h>
#include <stdlib.h>

#define MOST 160
typedef struct list { so_item x[MOST + 64]; u32 n; } list;
typedef struct state { list item, own; u32 current, repeat; bool shuffle; } state;       // everything that a user can see
typedef struct step { u32 number; state before, after; u32 kind, entry, at, low, high; bool shuffle; i32 side; } step; // kind: 1 added, 2 moved, 3 removed

unsigned long queue_steps, queue_mixes; // statistics

#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

static u32 at_of(const list *l, u32 entry) { u32 i = 0; while (i < l->n && l->x[i].entry != entry) i++; return i; }
static void put(list *l, u32 at, so_item x) { for (u32 i = l->n++; i > at; i--) l->x[i] = l->x[i - 1]; l->x[at] = x; }
static so_item cut(list *l, u32 at) { so_item x = l->x[at]; l->n--; for (u32 i = at; i < l->n; i++) l->x[i] = l->x[i + 1]; return x; }
static bool same(const list *a, const list *b) { return a->n == b->n && !memcmp(a->x, b->x, a->n * sizeof a->x[0]); }
static void show(const char *name, const state *s)
{
    fprintf(stderr, "%s: current %u repeat %u shuffle %d:", name, s->current, s->repeat, s->shuffle);
    for (u32 i = 0; i < s->item.n; i++) fprintf(stderr, " %u/%u", s->item.x[i].entry, s->item.x[i].track);
    for (u32 i = 0; s->shuffle && i < s->own.n; i++) fprintf(stderr, "%s%u", i ? " " : "\n   own: ", s->own.x[i].entry);
    fputc('\n', stderr);
}
static bool same_state(const state *a, const state *b)
{
    return same(&a->item, &b->item) && a->current == b->current && a->shuffle == b->shuffle && (!a->shuffle || same(&a->own, &b->own));
}

static u32 artist_of(u32 track) { return track % 11 == 10 ? 0 : track / 6 + 1; }
static u32 album_of(u32 track) { return track % 13 == 12 ? 0 : track % 5 == 0 ? 99 : track / 3 + 1; }
static void groups(void *user, const u32 *tracks, u32 count, u32 *artists, u32 *albums)
{
    (void)user;
    for (u32 i = 0; i < count; i++) { artists[i] = artist_of(tracks[i]); albums[i] = album_of(tracks[i]); }
}

// The fewest times that two neighbours can be the same, when `first` stands in front (or nothing: artist NONE).
static u32 group_of(u32 track, bool album) { u32 g = album ? album_of(track) : artist_of(track); return g ? g : 1000 + track; }
static u32 fewest(const so_item *x, u32 n, u32 first, bool album)
{
    i32 worst = 0;
    for (u32 i = 0; i < n; i++) {
        i32 k = 0;
        for (u32 j = 0; j < n; j++) k += group_of(x[j].track, album) == group_of(x[i].track, album);
        worst = SO_MAX(worst, 2 * k - (i32)n - (group_of(x[i].track, album) != first));
    }
    return (u32)worst;
}
static u32 repeats(const so_item *x, u32 n, bool album)
{
    u32 r = 0;
    for (u32 i = 1; i < n; i++) r += group_of(x[i].track, album) == group_of(x[i - 1].track, album);
    return r;
}
static bool one_artist(const so_item *x, u32 n)
{
    for (u32 i = 1; i < n; i++) if (group_of(x[i].track, false) != group_of(x[0].track, false)) return false;
    return true;
}

static int by_entry(const void *a, const void *b) { u32 x = ((const so_item *)a)->entry, y = ((const so_item *)b)->entry; return x < y ? -1 : x > y; }
static void check_same_set(const so_item *a, const so_item *b, u32 n)
{
    so_item x[MOST + 64], y[MOST + 64];
    if (!n) return;
    memcpy(x, a, n * sizeof *x); memcpy(y, b, n * sizeof *y);
    qsort(x, n, sizeof *x, by_entry); qsort(y, n, sizeof *y, by_entry);
    MUST(!memcmp(x, y, n * sizeof *x));
}

static void look(const so_queue *q, state *s)
{
    MUST(q->count <= MOST + 40 && q->current <= q->count);
    s->item.n = q->count; if (q->count) memcpy(s->item.x, q->item, q->count * sizeof(so_item));
    s->own.n = q->shuffle ? q->count : 0; if (s->own.n) memcpy(s->own.x, q->own, q->count * sizeof(so_item));
    s->current = q->current; s->repeat = q->repeat; s->shuffle = q->shuffle;
}

// Mixing may rearrange the entries that are not decided yet, and nothing else. The model takes over the new order.
static void absorb(const so_queue *q, state *m, u32 decided)
{
    MUST(q->count == m->item.n);
    MUST(!decided || !memcmp(q->item, m->item.x, decided * sizeof(so_item)));
    check_same_set(q->item, m->item.x, m->item.n);
    if (q->count) memcpy(m->item.x, q->item, q->count * sizeof(so_item));
}

// Runs a mix that was taken, puts it back, and checks the result. memory: there was enough.
static bool finish(so_queue *q, state *m, so_mix *x, bool memory)
{
    bool round = x->round, fits = so_queue_mix_fits(q, x);
    u32 from = x->from, n = x->count, loose = q->loose;
    while (!so_mix_step(x, groups, NULL)) {}
    MUST(so_queue_mix_put(q, x) == fits && !x->item && !x->block);
    if (!fits) return false;
    queue_mixes++;
    if (round) {
        check_same_set(q->round, m->item.x, m->item.n);
        so_item last = m->item.x[m->item.n - 1];
        bool any = false, album = one_artist(m->item.x, m->item.n);
        for (u32 i = 0; i < m->item.n; i++) any |= m->item.x[i].track != last.track;
        MUST(q->round[0].entry != last.entry);
        if (memory && m->item.n > 2) {
            MUST(!any || q->round[0].track != last.track);
            MUST(repeats(q->round, m->item.n, album) <= fewest(m->item.x, m->item.n, UINT32_MAX, album) + 1);
        }
        return true;
    }
    MUST(from >= m->current && from + 1 == m->item.n - loose && q->loose == loose - (n - 1));
    absorb(q, m, from + 1);
    const so_item *a = q->item + from;
    bool album = one_artist(a, n);
    if (memory) MUST(repeats(a, n, album) == fewest(a + 1, n - 1, group_of(a->track, album), album));
    return true;
}

static bool next_is_open(const so_queue *q) { return so_queue_mix_wanted(q) && q->current + 1 + q->loose == q->count; }
static void mix(so_queue *q, state *m, bool memory, u32 few) // all, or until the next one is decided
{
    while (few ? next_is_open(q) : so_queue_mix_wanted(q)) {
        so_mix x;
        u32 decided = q->count - q->loose;
        bool ok = so_queue_mix_take(q, &x, few);
        absorb(q, m, decided);
        if (ok) { MUST(finish(q, m, &x, memory)); continue; }
        MUST(!memory);
        so_queue_mix(q, NULL, NULL);
        absorb(q, m, decided);
        MUST(!q->loose);
        if (so_queue_mix_wanted(q)) break; // then there is no next round, and this one is heard again
    }
}

int LLVMFuzzerTestOneInput(const u8 *data, size_t size)
{
    const u8 *at = data, *end = data + size;
    #define BYTE() (at < end ? *at++ : 0)
    static state m, was;
    static step undo[SO_UNDOS * 2];
    memset(&m, 0, sizeof m);
    memset(undo, 0, sizeof undo);
    u32 last_change = 0, held_loose = 0;
    so_mix held = { 0 }; // a mix that runs while other things happen
    bool only_steps = false;
    so_queue q;
    so_queue_init(&q, BYTE());
    while (at < end) {
        u32 op = BYTE(), fail = 0;
        queue_steps++;
        if (op >= 0xe0) { fail = 1 + (op & 7); op = BYTE(); so_fail_alloc(fail); } // needs SO_TEST
        op %= 20;
        was = m;
        u32 number = 0;
        bool wants = false, reorders = false; // reorders: a change that has a number
        step now = { 0 };
        now.before = was;
        now.shuffle = m.shuffle;
        u32 tracks[64], count = 0;
        if (op <= 3 || op == 19) {
            u32 b = BYTE();
            count = op ? 1 + b % 12 : b == 255 ? 0 : 1 + b % 60;
            u32 t = BYTE(), by = b >> 5;
            for (u32 i = 0; i < count; i++) tracks[i] = 1 + (t + i * by) % 40;
        }
        if (op == 0) { // play
            u32 b = BYTE(), start = b & 64 ? SO_ANY : b % 64;
            bool shuffle = b >> 7, ok = so_queue_play(&q, tracks, count, start, shuffle);
            MUST(ok || fail);
            if (ok) {
                u32 first = q.last_entry - count + 1;
                m.item.n = count;
                for (u32 i = 0; i < count; i++) m.item.x[i] = (so_item){ first + i, tracks[i] };
                m.own = m.item;
                m.shuffle = shuffle && count;
                m.current = shuffle ? 0 : start < count ? start : 0;
                if (m.shuffle) {
                    u32 k = start < count ? start : q.item[0].entry - first;
                    so_item x = m.item.x[k]; m.item.x[k] = m.item.x[0]; m.item.x[0] = x;
                }
                for (u32 i = 0; i < SO_LEN(undo); i++) undo[i].number = 0;
            }
        } else if (op <= 3) { // add
            bool next = op != 3;
            wants = m.item.n + count <= MOST;
            if (wants) number = so_queue_add(&q, tracks, count, next);
            if (number) {
                bool none = m.current == m.item.n;
                u32 to = none || !next ? m.item.n : m.current + 1, own = none || !next ? m.item.n : at_of(&m.own, m.item.x[m.current].entry) + 1;
                now.kind = 1; now.high = q.last_entry; now.low = q.last_entry - count + 1;
                for (u32 i = 0; i < count; i++) {
                    so_item x = { now.low + i, tracks[i] };
                    put(&m.item, to + i, x);
                    if (m.shuffle) put(&m.own, own + i, x);
                }
            }
        } else if (op <= 5) { // remove
            u32 i = BYTE();
            u32 entry = i < m.item.n ? m.item.x[i].entry : i;
            i = at_of(&m.item, entry);
            wants = i < m.item.n;
            number = so_queue_remove(&q, entry);
            if (number) {
                MUST(wants);
                now.kind = 3; now.side = i > m.current ? 1 : i < m.current ? -1 : 0;
                cut(&m.item, i);
                if (m.shuffle) cut(&m.own, at_of(&m.own, entry));
                if (i < m.current) m.current--;
                else if (i == m.current && i == m.item.n && m.repeat == SOTTO_REPEAT_ALL) m.current = 0;
            }
        } else if (op <= 8) { // move
            u32 i = BYTE(), j = BYTE();
            u32 entry = i < m.item.n ? m.item.x[i].entry : i, before = j < m.item.n ? m.item.x[j].entry : j == 255 ? 0 : j == 254 ? 77777 : 0;
            i = at_of(&m.item, entry); j = before ? at_of(&m.item, before) : m.item.n;
            wants = i < m.item.n && !(before && j == m.item.n) && j != i && j != i + 1;
            number = so_queue_move(&q, entry, before);
            if (number) {
                u32 playing = m.current < m.item.n ? m.item.x[m.current].entry : 0;
                now.kind = 2; now.side = i > m.current ? 1 : i < m.current ? -1 : 0; now.at = i; now.entry = entry;
                so_item x = cut(&m.item, i);
                put(&m.item, before ? at_of(&m.item, before) : m.item.n, x);
                m.current = playing ? at_of(&m.item, playing) : m.item.n;
            }
        } else if (op == 9) { // clear
            wants = m.current + 1 < m.item.n;
            number = so_queue_clear(&q);
            if (number) {
                now.kind = 3; now.side = 1;
                while (m.item.n > m.current + 1) { so_item x = cut(&m.item, m.item.n - 1); if (m.shuffle) cut(&m.own, at_of(&m.own, x.entry)); }
            }
        } else if (op <= 12) { // undo: the last one, or an older one
            u32 back = op == 10 ? BYTE() % 40 : 0;
            step *u = back < last_change && last_change - back ? &undo[(last_change - back) % SO_LEN(undo)] : NULL;
            u32 which = last_change - back;
            bool valid = u && u->number == which && back < SO_UNDOS;
            if (valid && u->kind == 3 && m.item.n + u->before.item.n - u->after.item.n > MOST) { so_fail_alloc(0); continue; } // the model has no room
            bool ok = so_queue_undo(&q, which);
            MUST(!ok || valid);
            state seen;
            look(&q, &seen);
            if (ok) {
                // Nothing else was changed, so everything must be exactly as before.
                if (same_state(&m, &u->after) && u->kind != 1) {
                    if (u->kind == 3 && !u->side && m.current < m.item.n) seen.current = u->before.current; // but what plays goes on
                    if (!same_state(&seen, &u->before)) { show("now", &m); show("undone", &seen); show("before", &u->before); }
                    MUST(same_state(&seen, &u->before));
                    look(&q, &seen);
                }
                if (u->kind == 1) { // what was added is gone, and the rest is in its place
                    state e = m;
                    bool lost = false;
                    for (u32 i = 0; i < e.item.n;) {
                        if (e.item.x[i].entry < u->low || e.item.x[i].entry > u->high) { i++; continue; }
                        if (e.shuffle) cut(&e.own, at_of(&e.own, e.item.x[i].entry));
                        cut(&e.item, i);
                        if (i < e.current) e.current--; else if (i == e.current) lost = true;
                    }
                    if (lost && e.current == e.item.n && e.repeat == SOTTO_REPEAT_ALL) e.current = 0;
                    MUST(same_state(&seen, &e));
                // All entries of now, and what was removed. The others keep their order, and what was still to come is
                // still to come.
                } else {
                    static state e;
                    e = seen;
                    u32 playing = m.current < m.item.n ? m.item.x[m.current].entry : 0;
                    if (playing) MUST(seen.item.x[seen.current].entry == playing);
                    for (u32 i = 0; i < e.item.n;) {
                        u32 entry = e.item.x[i].entry;
                        bool known = at_of(&m.item, entry) < m.item.n;
                        if (known && !(u->kind == 2 && entry == u->entry)) { i++; continue; }
                        if (!known) MUST(at_of(&u->before.item, entry) < u->before.item.n);
                        if (playing && entry != playing && u->side && u->shuffle == m.shuffle) MUST((u->side > 0) == (at_of(&seen.item, entry) > seen.current));
                        cut(&e.item, i);
                    }
                    static list left;
                    left = m.item;
                    if (u->kind == 2) cut(&left, at_of(&left, u->entry));
                    MUST(same(&e.item, &left));
                    if (seen.shuffle) check_same_set(seen.item.x, seen.own.x, seen.item.n);
                }
                m = seen;
            }
            if (ok) u->number = 0;
        } else if (op == 13) { // shuffle
            bool on = BYTE() & 1, ok = so_queue_set_shuffle(&q, on);
            MUST(ok == (on != m.shuffle) || (fail && on && !ok));
            if (ok && on) { m.own = m.item; m.shuffle = true; }
            if (ok && !on) {
                m.current = m.current < m.item.n ? at_of(&m.own, m.item.x[m.current].entry) : m.item.n;
                m.item = m.own;
                m.shuffle = false;
            }
        } else if (op == 14) {
            q.repeat = m.repeat = BYTE() % 3;
        } else if (op <= 16) { // next, at the end of a track or pressed
            bool pressed = op == 15;
            mix(&q, &m, !fail, pressed ? 2 : 0);
            so_item next = { 0 };
            bool round = m.shuffle && q.round && m.current + 1 == m.item.n && m.repeat == SOTTO_REPEAT_ALL, any = so_queue_next(&q, pressed, &next);
            bool one = m.repeat == SOTTO_REPEAT_ONE && !pressed && m.current < m.item.n;
            MUST(any == (one || m.current + 1 < m.item.n || (m.repeat == SOTTO_REPEAT_ALL && m.current < m.item.n)));
            MUST(any == so_queue_step(&q, pressed));
            if (any && !one && ++m.current == m.item.n) {
                m.current = 0;
                if (round) memcpy(m.item.x, q.item, m.item.n * sizeof(so_item));
            }
            if (any) MUST(q.item[q.current].entry == next.entry);
        } else if (op == 17) {
            MUST(so_queue_back(&q) == (m.current > 0));
            if (m.current) m.current--;
        } else if (op == 18) {
            u32 b = BYTE();
            // Saved and loaded again. With a changed byte it is refused, or gives a consistent queue.
            if (b & 1) {
                mix(&q, &m, !fail, 0);
                u8 *bytes; size_t bytes_size;
                bool ok = so_queue_save(&q, &bytes, &bytes_size);
                MUST(ok || fail);
                so_queue other;
                so_queue_init(&other, 1);
                if (ok) {
                    if (b & 2 && bytes_size) { u32 where = BYTE(); bytes[where % bytes_size] ^= (u8)(1 + BYTE()); }
                    bool loaded = so_queue_load(&other, bytes, bytes_size);
                    if (!(b & 2)) {
                        MUST(loaded || fail);
                        if (loaded) {
                            MUST(other.count == q.count && other.current == q.current && other.repeat == q.repeat && other.shuffle == q.shuffle);
                            for (u32 i = 0; i < q.count; i++)
                                MUST(other.item[i].track == q.item[i].track && (!q.shuffle || other.own[i].track == q.own[i].track));
                        }
                    }
                    if (loaded) {
                        MUST(other.current <= other.count);
                        u64 sum = 0;
                        for (u32 i = 0; other.shuffle && i < other.count; i++) sum += (u64)other.item[i].entry - other.own[i].entry;
                        MUST(!sum);
                        so_queue_set_shuffle(&other, false);
                        so_queue_clear(&other);
                    }
                    so_free(bytes);
                }
                so_queue_free(&other);
            } else { // go to an entry
                u32 entry = b / 2 < m.item.n ? m.item.x[b / 2].entry : b;
                u32 i = at_of(&m.item, entry);
                MUST(so_queue_go(&q, entry) == (i < m.item.n));
                if (i < m.item.n) m.current = i;
            }
        } else { // forget tracks
            so_queue_forget(&q, tracks, count);
            bool lost = false;
            for (u32 i = 0; i < m.item.n;) {
                bool gone = false;
                for (u32 k = 0; k < count; k++) gone |= m.item.x[i].track == tracks[k];
                if (!gone) { i++; continue; }
                if (m.shuffle) cut(&m.own, at_of(&m.own, m.item.x[i].entry));
                cut(&m.item, i);
                if (i < m.current) m.current--; else if (i == m.current) lost = true;
            }
            if (lost && m.current == m.item.n && m.repeat == SOTTO_REPEAT_ALL) m.current = 0;
            for (u32 i = 0; i < SO_LEN(undo); i++) for (u32 k = 0; k < undo[i].before.item.n;) { // they do not come back
                bool gone = false;
                for (u32 t = 0; t < count; t++) gone |= undo[i].before.item.x[k].track == tracks[t];
                state *b = &undo[i].before;
                if (gone && b->shuffle) cut(&b->own, at_of(&b->own, b->item.x[k].entry));
                if (gone) cut(&b->item, k); else k++;
            }
        }
        reorders = op >= 1 && op <= 9;
        if (reorders) {
            MUST(!number || wants);
            MUST(number || !wants || fail);
            if (number) {
                MUST(number == last_change + 1);
                last_change = number;
                now.number = number;
                now.after = m;
                undo[number % SO_LEN(undo)] = now;
            }
        }
        so_fail_alloc(0);
        static state seen;
        look(&q, &seen);
        if (!same_state(&seen, &m)) { fprintf(stderr, "operation %u\n", op); show("before", &was); show("queue", &seen); show("model", &m); }
        MUST(same_state(&seen, &m) && seen.repeat == m.repeat);
        if (m.shuffle) check_same_set(m.item.x, m.own.x, m.item.n);
        MUST(!q.loose || (m.shuffle && m.current + 1 < m.item.n && q.loose < m.item.n - m.current));
        for (u32 k = 1; k <= 2 * m.item.n + 1; k++) {
            u64 i = m.current + k, n = m.item.n;
            so_item x, right = i < n ? m.item.x[i] : i < 2 * n ? (q.round ? q.round : m.item.x)[i - n] : (so_item){ 0 };
            bool any = so_queue_peek(&q, k, &x);
            MUST(any == (m.current < n && i < (q.loose ? n - q.loose : m.repeat == SOTTO_REPEAT_ALL ? 2 * n : n)));
            if (any) MUST(x.entry == right.entry && x.track == right.track);
        }
        only_steps &= op >= 14 && op <= 17;
        u32 b = BYTE();
        if (!(b & 1)) continue; // sometimes later
        u32 decided = q.count - q.loose;
        if (b < 128) mix(&q, &m, true, 0);
        else if (b & 2) mix(&q, &m, true, 1 + (b >> 2 & 15));
        else if (!held.item) {
            bool ok = so_queue_mix_take(&q, &held, b >> 2 & 15);
            MUST(ok == so_queue_mix_wanted(&q));
            absorb(&q, &m, decided);
            only_steps = ok && !held.round;
            held_loose = q.loose;
        } else if (!finish(&q, &m, &held, true)) MUST(!only_steps || q.loose != held_loose);
    }
    so_mix_drop(&held);
    so_queue_free(&q);
    return 0;
}
