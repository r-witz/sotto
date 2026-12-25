// The queue: order of play, shuffle, repeat, undo, and its saved form. It opens and plays nothing. The rules are in
// queue.h.
#include "queue.h"
#include "../include/sotto.h"

#define NONE UINT32_MAX

// ---------------------------------------------------------------------------------------------------------------- small tools

static u64 draw(u64 *state) // splitmix64
{
    u64 x = *state += 0x9e3779b97f4a7c15ull;
    x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ x >> 27) * 0x94d049bb133111ebull;
    return x ^ x >> 31;
}

static u32 below(u64 *state, u32 n) // 0 to n - 1, all equally likely (Lemire's method)
{
    u64 m = (u64)(u32)draw(state) * n;
    if ((u32)m < n) for (u32 bad = (0u - n) % n; (u32)m < bad;) m = (u64)(u32)draw(state) * n;
    return (u32)(m >> 32);
}

// A hash table that numbers its keys 0, 1, 2 ... in the order they first appear.
typedef struct table { u64 *key; u32 *value; u32 mask, count; } table;
static u32 table_room(u32 keys) { u32 room = 4; while (room / 2 < keys) room *= 2; return room; }
static bool table_new(table *t, u32 keys)
{
    u32 room = table_room(keys);
    t->mask = room - 1;
    t->count = 0;
    t->key = so_alloc(room, sizeof(u64) + sizeof(u32));
    t->value = t->key ? (u32 *)(t->key + room) : NULL;
    return t->key;
}
static u32 number(table *t, u64 key, bool add) // key: not 0. NONE: not there, and not added
{
    for (u32 i = (u32)(key * 0x9e3779b97f4a7c15ull >> 32) & t->mask;; i = (i + 1) & t->mask) {
        if (t->key[i] == key) return t->value[i];
        if (t->key[i]) continue;
        if (!add) return NONE;
        t->key[i] = key;
        return t->value[i] = t->count++;
    }
}

static u32 find(const so_item *a, u32 n, u32 entry)
{
    u32 i = 0;
    for (; n - i >= 32; i += 32) { // no early exit inside the block, so that the compiler can compare many at once
        u32 any = 0;
        for (u32 k = 0; k < 32; k++) any |= a[i + k].entry == entry;
        if (any) break;
    }
    while (i < n && a[i].entry != entry) i++;
    return i;
}

static void shift(so_item *a, u32 from, u32 to) // moves the item at `from` to index `to`
{
    so_item x = a[from];
    if (from < to) memmove(a + from, a + from + 1, (to - from) * sizeof *a);
    else memmove(a + to + 1, a + to, (from - to) * sizeof *a);
    a[to] = x;
}

// ---------------------------------------------------------------------------------------------------------------- changes and undo

struct so_change {
    u32 number;                   // 0: unused
    enum { ADDED, MOVED, REMOVED } type;
    bool shuffle;                 // whether shuffle was on
    i8 side;                      // of the current entry: -1 before it, 0 the current entry itself, 1 after it
    u32 low, high;                // ADDED: the first and last new entry. MOVED: low is the entry
    u32 count, at;                // count: REMOVED, how many. at: MOVED, its old index
    so_item *item, *own;          // REMOVED: in the order of play and, with shuffle, in the original one. One block
    u32 *item_at, *own_at;        // their old indices, ascending
};

static i8 side_of(const so_queue *q, u32 i) { return i < q->current ? -1 : i > q->current; }
static void drop_change(so_change *c) { so_free(c->item); *c = (so_change){ 0 }; }
static void drop_changes(so_queue *q) { for (u32 i = 0; q->undo && i < SO_UNDOS; i++) drop_change(&q->undo[i]); }
static so_change *new_change(so_queue *q)
{
    if (!q->undo && !(q->undo = so_alloc(SO_UNDOS, sizeof *q->undo))) return NULL;
    u32 number = q->last_change + 1 ? q->last_change + 1 : 1;
    so_change *c = &q->undo[number % SO_UNDOS];
    drop_change(c);
    c->number = q->last_change = number;
    c->shuffle = q->shuffle;
    return c;
}

// to_come: how many entries follow the current one. went: another entry has become the current one. touch: the entries
// or their order have changed.
static u32 to_come(const so_queue *q) { return q->current < q->count ? q->count - q->current - 1 : 0; }
static void went(so_queue *q) { q->loose = SO_MIN(q->loose, to_come(q)); }
static void touch(so_queue *q) { q->stamp++; if (q->loose) q->loose = to_come(q); so_free(q->round); q->round = NULL; }

// Selects entries: a range, part of a range (bits), or all entries of some tracks.
typedef struct pick { u32 low, high; const u64 *bits; const u32 *tracks; u32 count; table *set; } pick;
static bool picked(const pick *p, so_item x)
{
    if (p->tracks) {
        if (p->set) return number(p->set, x.track, false) != NONE;
        for (u32 i = 0; i < p->count; i++) if (p->tracks[i] == x.track) return true;
        return false;
    }
    u32 i = x.entry - p->low;
    return x.entry >= p->low && x.entry <= p->high && (!p->bits || p->bits[i / 64] >> i % 64 & 1);
}

// Takes the picked items out and closes the gaps. Returns how many were taken. at: NULL, or the index each item had in
// the queue; it is lowered by the number of items taken before it.
static u32 sift(so_item *a, u32 *at, u32 n, const pick *p, so_item *taken, u32 *taken_at)
{
    bool one = !p->tracks && p->low == p->high;
    u32 kept = one ? find(a, n, p->low) : 0, m = 0;
    for (u32 i = kept; i < n; i++) {
        if (!picked(p, a[i])) {
            if (at) at[kept] = at[i] - m;
            a[kept++] = a[i];
            continue;
        }
        if (taken) { taken[m] = a[i]; taken_at[m] = i; }
        m++;
        if (one) { memmove(a + i, a + i + 1, (n - i - 1) * sizeof *a); break; }
    }
    return m;
}

// c: records what was taken, for undo. NULL: gone for good.
static void take(so_queue *q, const pick *p, so_change *c)
{
    u32 before = 0, n = q->count;
    bool lost = q->current < n && picked(p, q->item[q->current]);
    if (!p->tracks && p->low == p->high) before = find(q->item, n, p->low) < q->current;
    else for (u32 i = 0; i < q->current; i++) before += picked(p, q->item[i]);
    q->count -= sift(q->item, NULL, n, p, c ? c->item : NULL, c ? c->item_at : NULL);
    if (q->shuffle) sift(q->own, NULL, n, p, c ? c->own : NULL, c ? c->own_at : NULL);
    if (q->count == n) return;
    q->current -= before;
    if (lost && q->current == q->count && q->repeat == SOTTO_REPEAT_ALL) q->current = 0; // after the last entry comes the first
    touch(q);
}

static so_change *new_removal(so_queue *q, u32 count)
{
    u32 lists = q->shuffle ? 2 : 1;
    so_item *block = so_resize(NULL, (size_t)count * lists, sizeof(so_item) + sizeof(u32));
    so_change *c = block ? new_change(q) : NULL;
    if (!c) { so_free(block); return NULL; }
    c->type = REMOVED;
    c->count = count;
    c->item = block;
    c->item_at = (u32 *)(block + (size_t)count * lists);
    if (q->shuffle) { c->own = block + count; c->own_at = c->item_at + count; }
    return c;
}

u32 so_queue_remove(so_queue *q, u32 entry)
{
    u32 i = so_queue_find(q, entry);
    so_change *c = i < q->count ? new_removal(q, 1) : NULL;
    if (!c) return 0;
    c->side = side_of(q, i);
    take(q, &(pick){ .low = entry, .high = entry }, c);
    return c->number;
}

u32 so_queue_clear(so_queue *q)
{
    if (q->current + 1 >= q->count) return 0;
    const so_item *x = q->item + q->current + 1;
    u32 n = q->count - q->current - 1;
    pick p = { .low = NONE };
    for (u32 i = 0; i < n; i++) { p.low = SO_MIN(p.low, x[i].entry); p.high = SO_MAX(p.high, x[i].entry); }
    u64 *bits = so_alloc((p.high - p.low) / 64 + 1, sizeof *bits);
    so_change *c = bits ? new_removal(q, n) : NULL;
    if (!c) { so_free(bits); return 0; }
    for (u32 i = 0; i < n; i++) bits[(x[i].entry - p.low) / 64] |= 1ull << (x[i].entry - p.low) % 64;
    c->side = 1;
    p.bits = bits;
    take(q, &p, c);
    so_free(bits);
    return c->number;
}

void so_queue_forget(so_queue *q, const u32 *tracks, u32 count)
{
    if (!count) return;
    table set = { 0 };
    pick p = { .tracks = tracks, .count = count };
    if (count > 4 && count <= SO_QUEUE_MOST && table_new(&set, count)) p.set = &set; // without memory it only takes longer
    if (p.set) for (u32 i = 0; i < count; i++) if (tracks[i]) number(&set, tracks[i], true);
    take(q, &p, NULL);
    for (u32 i = 0; q->undo && i < SO_UNDOS; i++) {
        so_change *c = &q->undo[i];
        if (c->type != REMOVED) continue;
        u32 gone = sift(c->item, c->item_at, c->count, &p, NULL, NULL);
        if (c->own) sift(c->own, c->own_at, c->count, &p, NULL, NULL);
        c->count -= gone;
        if (!c->count) drop_change(c);
    }
    so_free(set.key);
}

u32 so_queue_add(so_queue *q, const u32 *tracks, u32 count, bool next)
{
    u64 need = (u64)q->count + count;
    if (!count || need > SO_QUEUE_MOST || count > NONE - 1 - q->last_entry) return 0;
    if (!so_reserve(&q->item, &q->room, need) || (q->shuffle && !so_reserve(&q->own, &q->own_room, need))) return 0;
    so_change *c = new_change(q);
    if (!c) return 0;
    c->type = ADDED;
    c->low = q->last_entry + 1;
    c->high = q->last_entry += count;
    bool none = q->current == q->count;
    for (int own = 0; own <= q->shuffle; own++) {
        so_item *a = own ? q->own : q->item;
        u32 at = !next || none ? q->count : own ? find(a, q->count, q->item[q->current].entry) + 1 : q->current + 1;
        memmove(a + at + count, a + at, (q->count - at) * sizeof *a);
        for (u32 i = 0; i < count; i++) a[at + i] = (so_item){ c->low + i, tracks[i] };
    }
    q->count += count; // without a current entry, `current` is now the index of the first new one
    touch(q);
    return c->number;
}

static void move(so_queue *q, u32 from, u32 to)
{
    shift(q->item, from, to);
    if (from == q->current) q->current = to;
    else { q->current -= from < q->current; q->current += to <= q->current; }
    touch(q);
}

u32 so_queue_move(so_queue *q, u32 entry, u32 before)
{
    u32 from = so_queue_find(q, entry), to = before ? so_queue_find(q, before) : q->count;
    if (from == q->count || (before && to == q->count)) return 0;
    to -= from < to;
    so_change *c = from != to ? new_change(q) : NULL;
    if (!c) return 0;
    c->type = MOVED;
    c->low = entry;
    c->at = from;
    c->side = side_of(q, from);
    move(q, from, to);
    return c->number;
}

// Inserts m items so that they end up at the ascending indices at[]. These are first adjusted to the range low to high,
// in case the list has changed since.
static void put_back(so_item *a, u32 n, const so_item *x, u32 *at, u32 m, u32 low, u32 high)
{
    for (u32 i = 0; i < m; i++) at[i] = SO_MIN(SO_MAX(at[i], low + i), SO_MIN(high, n) + i);
    for (u32 i = 1; i < m; i++) at[i] = SO_MAX(at[i], at[i - 1] + 1);
    for (u32 to = n + m, from = n; m; ) {
        to--;
        if (at[m - 1] == to) a[to] = x[--m];
        else a[to] = a[--from];
    }
}

bool so_queue_undo(so_queue *q, u32 change)
{
    so_change *c = q->undo && change ? &q->undo[change % SO_UNDOS] : NULL;
    if (!c || c->number != change) return false;
    bool none = q->current == q->count, done = true;
    u32 low = none ? q->count : q->current + 1;
    if (c->type == ADDED) {
        u32 n = q->count;
        take(q, &(pick){ .low = c->low, .high = c->high }, NULL);
        done = q->count < n;
    } else if (c->type == MOVED) {
        u32 from = so_queue_find(q, c->low);
        done = from < q->count;
        if (done && c->shuffle == q->shuffle) {
            u32 to = SO_MIN(c->at, q->count - 1);
            if (from != q->current && c->side > 0) to = SO_MAX(to, SO_MIN(low, q->count) - (from < q->current));
            if (from != q->current && c->side < 0) to = SO_MIN(to, q->current - (from < q->current));
            move(q, from, to);
        } else if (done && q->shuffle) shift(q->own, find(q->own, q->count, c->low), SO_MIN(c->at, q->count - 1));
    } else {
        u64 need = (u64)q->count + c->count;
        if (need > SO_QUEUE_MOST || !so_reserve(&q->item, &q->room, need) || (q->shuffle && !so_reserve(&q->own, &q->own_room, need))) return false;
        if (q->shuffle) put_back(q->own, q->count, c->own ? c->own : c->item, c->own ? c->own_at : c->item_at, c->count, 0, q->count);
        bool own = !q->shuffle && c->own;
        u32 *at = own ? c->own_at : c->item_at;
        put_back(q->item, q->count, own ? c->own : c->item, at, c->count, c->side > 0 ? low : 0, c->side < 0 ? q->current : q->count);
        q->count += c->count;
        if (none && c->side >= 0) q->current = at[0]; // nothing was current: the restored entry becomes it
        else if (at[0] <= q->current) q->current += c->count; // only possible for entries that were not to come
        touch(q);
    }
    drop_change(c);
    return done;
}

// ---------------------------------------------------------------------------------------------------------------- play

void so_queue_init(so_queue *q, u64 seed) { *q = (so_queue){ .seed = seed }; }
void so_queue_free(so_queue *q)
{
    drop_changes(q);
    so_free(q->item); so_free(q->own); so_free(q->round); so_free(q->undo);
    *q = (so_queue){ 0 };
}

// Replaces the contents and drops all undo steps. own: the original order, NULL without shuffle.
static void replace(so_queue *q, so_item *item, so_item *own, u32 count, u32 current)
{
    drop_changes(q);
    so_free(q->item); so_free(q->own);
    q->item = item;
    q->own = own;
    q->count = q->room = count;
    q->own_room = own ? count : 0;
    q->current = current;
    q->shuffle = own;
    q->loose = 0;
    touch(q);
}

bool so_queue_play(so_queue *q, const u32 *tracks, u32 count, u32 start, bool shuffle)
{
    if (count > SO_QUEUE_MOST) return false;
    if (!count) { replace(q, NULL, NULL, 0, 0); return true; }
    so_item *item = so_resize(NULL, count, sizeof *item), *own = shuffle ? so_resize(NULL, count, sizeof *own) : NULL;
    if (!item || (shuffle && !own)) { so_free(item); so_free(own); return false; }
    if (start >= count) start = shuffle ? below(&q->seed, count) : 0;
    u32 first = q->last_entry > NONE / 2 ? 1 : q->last_entry + 1;
    for (u32 i = 0; i < count; i++) item[i] = (so_item){ first + i, tracks[i] };
    q->last_entry = first + count - 1;
    if (shuffle) { memcpy(own, item, count * sizeof *own); item[0] = own[start]; item[start] = own[0]; }
    replace(q, item, own, count, shuffle ? 0 : start);
    if (shuffle && count > 2) q->loose = count - 1;
    return true;
}

bool so_queue_set_shuffle(so_queue *q, bool on)
{
    if (on == q->shuffle) return false;
    if (on) {
        so_item *own = so_resize(NULL, SO_MAX(q->room, 1), sizeof *own);
        if (!own) return false;
        if (q->count) memcpy(own, q->item, q->count * sizeof *own);
        q->own = own;
        q->own_room = SO_MAX(q->room, 1);
        if (to_come(q) > 1) q->loose = to_come(q);
    } else {
        if (q->current < q->count) q->current = find(q->own, q->count, q->item[q->current].entry);
        so_free(q->item);
        q->item = q->own;
        q->room = q->own_room;
        q->own = NULL;
        q->own_room = 0;
        q->loose = 0;
    }
    q->shuffle = on;
    touch(q);
    return true;
}

u32 so_queue_find(const so_queue *q, u32 entry) { return find(q->item, q->count, entry); }

bool so_queue_peek(const so_queue *q, u32 steps, so_item *out)
{
    u64 i = (u64)q->current + steps;
    if (q->current == q->count || (q->loose && i >= q->count - q->loose)) return false;
    if (i >= 2 * (u64)q->count || (i >= q->count && q->repeat != SOTTO_REPEAT_ALL)) return false;
    *out = i < q->count ? q->item[i] : (q->round ? q->round : q->item)[i - q->count];
    return true;
}

bool so_queue_next(const so_queue *q, bool pressed, so_item *out) { return so_queue_peek(q, pressed || q->repeat != SOTTO_REPEAT_ONE, out); }

bool so_queue_step(so_queue *q, bool pressed)
{
    so_item next;
    if (!so_queue_next(q, pressed, &next)) return false;
    if (!pressed && q->repeat == SOTTO_REPEAT_ONE) return true;
    if (++q->current == q->count) {
        q->current = 0;
        if (q->round) { memcpy(q->item, q->round, q->count * sizeof *q->item); touch(q); }
    }
    went(q);
    return true;
}

bool so_queue_back(so_queue *q)
{
    if (!q->current) return false;
    q->current--;
    went(q);
    return true;
}

bool so_queue_go(so_queue *q, u32 entry)
{
    u32 i = so_queue_find(q, entry);
    if (i == q->count) return false;
    q->current = i;
    went(q);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------- mixing

// Reorders order[] so that the k tracks of a group lie about n / k places apart. Track i of k goes to (i + a + b) / k
// of a circle, where a is random for the group, and b, half as large, is random for each track. Every track is equally
// likely in every place. The old order decides which track of a group comes first and which of two tracks for the same
// place, so a random order stays random.
typedef struct group { u32 step, next, shift; } group; // step: 2^32 / k
static void spread(const u32 *key, u32 groups, u32 *order, u32 n, group *g, u32 *place, u32 *start, u32 *spare, u64 *random)
{
    for (u32 i = 0; i < groups; i++) g[i] = (group){ .shift = (u32)draw(random) };
    for (u32 i = 0; i < n; i++) g[key[i]].step++;
    for (u32 i = 0; i < groups; i++) g[i].step = UINT32_MAX / g[i].step;
    memset(start, 0, ((size_t)n + 1) * sizeof *start);
    for (u32 i = 0; i < n; i++) {
        group *k = &g[key[order[i]]];
        u32 at = k->next++ * k->step + (u32)(((u64)(k->shift >> 1) + (draw(random) >> 34)) * k->step >> 31); // of 2^32. An overflow goes round the circle
        place[i] = (u32)((u64)at * n >> 32);
        start[place[i] + 1]++;
    }
    for (u32 i = 0; i < n; i++) start[i + 1] += start[i];
    for (u32 i = 0; i < n; i++) spare[start[place[i]]++] = order[i];
    memcpy(order, spare, n * sizeof *order);
}

typedef struct ring {
    const u32 *artist, *album; // of each node
    u32 *next;                 // the node after each node, on the ring or in the waiting list
    u32 first, last, same;     // the waiting list. From first to same, all are by one artist
    u32 size, waiting;
    bool loose;                // albums no longer matter, only artists
} ring;
static bool clash(const ring *r, u32 a, u32 b) { return r->artist[a] == r->artist[b] || (!r->loose && r->album[a] == r->album[b]); }
static bool fits(const ring *r, u32 x, u32 p, u32 q) { return x != NONE && !clash(r, x, p) && !clash(r, x, q); }
static u32 other(ring *r) // the first waiting node by another artist than r->first, or NONE
{
    if (r->first == NONE) return NONE;
    while (r->next[r->same] != NONE && r->artist[r->next[r->same]] == r->artist[r->first]) r->same = r->next[r->same];
    return r->next[r->same];
}
static void wait(ring *r, u32 x)
{
    if (r->first == NONE) r->first = r->same = x; else r->next[r->last] = x;
    r->last = x;
    r->next[x] = NONE;
    r->waiting++;
    r->size--;
}
static void put_after(ring *r, u32 p, u32 x) // x: the first waiting node, or other()
{
    if (x == r->first) {
        r->first = r->next[x];
        if (r->same == x) r->same = r->first;
    } else {
        r->next[r->same] = r->next[x];
        if (r->last == x) r->last = r->same;
    }
    r->next[x] = r->next[p];
    r->next[p] = x;
    r->waiting--;
    r->size++;
}

static u32 fill(ring *r, u32 p, u32 q) // puts r->first or other() between p and q if one of them fits. NONE: neither does
{
    if (!r->waiting) return NONE;
    u32 a = r->first, b = other(r), x = fits(r, a, p, q) ? a : fits(r, b, p, q) ? b : NONE;
    if (x != NONE) put_after(r, p, x);
    return x;
}

// Goes round the ring, takes out every track that clashes with the one before it, and puts it back at the next place
// where it clashes with neither neighbour. Taking a track out never brings clashing ones together, so what is left is
// valid. If an artist has a of the L tracks on the ring, at least L - 2a places are free for that artist. So tracks can
// only be left over from an artist who has more than half of everything, or from two with half each, and then a pair of
// them fits together.
// Returns the best place to cut the ring, between two tracks of an artist left over, or NONE. mend does not know which
// track will be the first: if it did, the others would not be equally likely everywhere.
static u32 mend(ring *r, u32 n, u64 *random)
{
    r->first = r->last = r->same = NONE;
    r->size = n;
    r->waiting = 0;
    r->loose = false;
    for (u32 i = 0; i < n; i++) r->next[i] = i + 1 < n ? i + 1 : 0;
    u32 p = 0, before = 0;
    for (u32 q; (q = r->next[p]);) {
        if (clash(r, p, q)) { r->next[p] = r->next[q]; wait(r, q); continue; }
        u32 x = fill(r, p, q);
        before = x == NONE ? p : x;
        p = q;
    }
    if (p && r->artist[p] == r->artist[0]) { r->next[before] = 0; wait(r, p); p = before; } // the one before is by another artist
    for (u32 idle = 0; r->waiting; p = r->next[p]) {
        u32 q = r->next[p], a = r->first, b = other(r);
        if (fill(r, p, q) != NONE) { idle = 0; p = r->next[p]; continue; }
        if (idle++ < r->size) continue;
        if (!r->loose) { r->loose = true; idle = 0; }
        else if (b == NONE) break;
        else if (r->artist[q] == r->artist[a]) { put_after(r, p, b); put_after(r, p, a); idle = 0; } // gives p a b q
    }
    if (!r->waiting) return NONE;
    // Only one artist is left over and already has every second place. Deal the remaining tracks out evenly.
    u32 a = r->artist[r->first], size = r->size;
    u64 rest = r->waiting, dealt = 0;
    for (u32 i = below(random, size); i; i--) p = r->next[p];
    while (r->artist[r->next[p]] != a) p = r->next[p];
    u32 cut = r->next[p];
    for (u64 i = 1; i <= size; i++) {
        u32 q = r->next[p];
        for (; dealt < (i * rest + size - 1) / size; dealt++) put_after(r, p, r->first);
        p = q;
    }
    return cut;
}

static void plain(so_item *a, u32 n, bool round, u64 *random) // a plain shuffle, which needs no memory
{
    u32 from = round ? 0 : 1;
    so_item last = a[n - 1], x;
    for (u32 i = n - 1; i > from; i--) { u32 k = from + below(random, i - from + 1); x = a[i]; a[i] = a[k]; a[k] = x; }
    if (round && a[0].entry == last.entry) { u32 k = 1 + below(random, n - 1); x = a[0]; a[0] = a[k]; a[k] = x; }
}

enum { ASK, ARTISTS, ALBUMS, SHUFFLE, SPREAD_ALBUMS, SPREAD_ARTISTS, NEIGHBOURS, MEND, WRITE }; // ASK takes several steps
#define ASK_AT_ONCE 4096
bool so_mix_step(so_mix *m, so_groups groups, void *user)
{
    u32 n = m->count, room = table_room(n);
    if (!m->block) {
        if (n > 2 && groups) m->block = so_resize(NULL, (size_t)n * 10 + 1 + (size_t)room * 3, sizeof(u32));
        if (!m->block) { plain(m->item, n, m->round, &m->random); return true; }
    }
    table t = { .key = (u64 *)m->block, .value = m->block + (size_t)room * 2, .mask = room - 1 };
    u32 *order = t.value + room, *artist = order + n, *album = artist + n, *spare = album + n, *place = spare + n, *start = place + n, *next = start + n + 1;
    group *g = (group *)(next + n);
    u32 *of = start, *on = place; // from NEIGHBOURS on: artist and album of order[i]
    switch (m->stage++) {
    case ASK: {
        u32 at = m->at, k = SO_MIN(n - at, ASK_AT_ONCE);
        for (u32 i = at; i < at + k; i++) { spare[i] = m->item[i].track; order[i] = i; artist[i] = album[i] = 0; }
        groups(user, spare + at, k, artist + at, album + at);
        if ((m->at += k) < n) m->stage = ASK;
        break;
    }
    case ARTISTS: case ALBUMS: { // small numbers. A track without artist or album gets one of its own
        bool albums = m->stage > ALBUMS;
        u32 *id = albums ? album : artist;
        memset(t.key, 0, room * sizeof *t.key);
        for (u32 i = 0; i < n; i++) id[i] = number(&t, id[i] ? id[i] : 1ull << 32 | spare[i], true);
        m->kinds[albums] = t.count;
        // All by one artist: spread the albums instead.
        if (albums && m->kinds[0] == 1) { memcpy(artist, album, n * sizeof *artist); m->kinds[0] = t.count; }
        break;
    }
    case SHUFFLE:
        for (u32 i = n - 1; i; i--) { u32 k = below(&m->random, i + 1), x = order[i]; order[i] = order[k]; order[k] = x; }
        break;
    case SPREAD_ALBUMS: spread(album, m->kinds[1], order, n, g, place, start, spare, &m->random); break;
    case SPREAD_ARTISTS: spread(artist, m->kinds[0], order, n, g, place, start, spare, &m->random); break;
    case NEIGHBOURS:
        for (u32 i = 0; i < n; i++) { of[i] = artist[order[i]]; on[i] = album[order[i]]; if (!m->round && !order[i]) m->first = i; }
        break;
    case MEND: {
        ring r = { .artist = of, .album = on, .next = next };
        m->cut = NONE;
        if (m->kinds[0] > 1) m->cut = mend(&r, n, &m->random);
        else for (u32 i = 0; i < n; i++) next[i] = i + 1 < n ? i + 1 : 0;
        break;
    }
    default: {
        u32 first = m->first, cut = m->cut;
        if (!m->round && cut != NONE && of[cut] == of[first]) { // two by one artist would meet: swap them
            order[first] = order[cut];
            order[cut] = 0;
            first = cut;
        }
        if (m->round) { // cut anywhere, but what was heard last must not come first
            first = cut != NONE ? cut : below(&m->random, n);
            u32 track = m->item[n - 1].track, by = m->kinds[0] > 1 ? artist[n - 1] : NONE, i = 0;
            for (; i < n && (of[first] == by || m->item[order[first]].track == track); i++) first = next[first];
            for (; i >= n && i < 2 * n && order[first] == n - 1; i++) first = next[first];
        }
        so_item *out = (so_item *)m->block; // the table is no longer needed
        for (u32 i = 0; i < n; i++, first = next[first]) out[i] = m->item[order[first]];
        memcpy(m->item, out, n * sizeof *out);
        return true;
    }
    }
    return false;
}

bool so_queue_mix_wanted(const so_queue *q)
{
    return q->loose || (q->shuffle && q->repeat == SOTTO_REPEAT_ALL && q->count > 1 && q->current + 1 == q->count && !q->round);
}

bool so_queue_mix_take(so_queue *q, so_mix *m, u32 few)
{
    if (!so_queue_mix_wanted(q)) return false;
    u32 from = q->loose ? q->count - q->loose - 1 : 0, n = q->count - from; // the last decided entry is the first of the mix and stays there
    // Seeded with a drawn number, not with the state itself: otherwise the next mix would use nearly the same random
    // numbers.
    u64 state = q->seed;
    *m = (so_mix){ .from = from, .stamp = q->stamp, .random = draw(&state), .round = !q->loose };
    if (few && q->loose / 8 > few) {
        n = 1 + few;
        so_item *a = q->item + from, x;
        for (u32 i = 1; i < n; i++) { u32 k = i + below(&m->random, q->loose + 1 - i); x = a[i]; a[i] = a[k]; a[k] = x; }
    }
    m->count = n;
    m->item = so_resize(NULL, n, sizeof *m->item);
    if (m->item) memcpy(m->item, q->item + from, n * sizeof *m->item);
    return m->item;
}

bool so_queue_mix_fits(const so_queue *q, const so_mix *m)
{
    return m->stamp == q->stamp && so_queue_mix_wanted(q) && m->round == !q->loose && (m->round || m->from == q->count - q->loose - 1);
}

void so_mix_drop(so_mix *m) { so_free(m->item); so_free(m->block); *m = (so_mix){ 0 }; }

bool so_queue_mix_put(so_queue *q, so_mix *m)
{
    bool ok = so_queue_mix_fits(q, m);
    if (ok) {
        if (m->round) { q->round = m->item; m->item = NULL; }
        else { memcpy(q->item + m->from, m->item, m->count * sizeof *m->item); q->loose -= m->count - 1; }
        draw(&q->seed);
    }
    so_mix_drop(m);
    return ok;
}

void so_queue_mix(so_queue *q, so_groups groups, void *user)
{
    so_mix m;
    if (so_queue_mix_take(q, &m, 0)) { while (!so_mix_step(&m, groups, user)) {} so_queue_mix_put(q, &m); }
    else if (q->loose) { plain(q->item + q->count - q->loose - 1, q->loose + 1, false, &q->seed); q->loose = 0; }
}

// ---------------------------------------------------------------------------------------------------------------- saving and loading

u8 *so_varint_put(u8 *to, u32 v) { for (; v > 127; v >>= 7) *to++ = (u8)(v | 128); *to++ = (u8)v; return to; }
bool so_varint_get(const u8 **at, const u8 *end, u32 *v)
{
    u64 x = 0;
    for (int shift = 0; shift < 35 && *at < end; shift += 7) {
        u8 b = *(*at)++;
        x |= (u64)(b & 127) << shift;
        if (b < 128) { *v = (u32)x; return x <= UINT32_MAX; }
    }
    return false;
}

// The saved form, all as varints: count, current, repeat, shuffle; then the tracks in their original order, each as the
// difference to the one before; then, with shuffle, the index in the original order of each entry in the order of play.
bool so_queue_save(const so_queue *q, u8 **out, size_t *size)
{
    const so_item *own = q->shuffle ? q->own : q->item;
    table t = { 0 };
    u8 *block = so_resize(NULL, (size_t)q->count * 10 + 20, 1), *to = block;
    if (!block || (q->shuffle && !table_new(&t, q->count))) { so_free(block); return false; }
    to = so_varint_put(to, q->count);
    to = so_varint_put(to, q->current);
    to = so_varint_put(to, q->repeat);
    to = so_varint_put(to, q->shuffle);
    for (u32 i = 0, last = 0; i < q->count; last = own[i++].track) {
        u32 step = own[i].track - last;
        to = so_varint_put(to, step << 1 ^ (0 - (step >> 31))); // zigzag, so that small steps back are small numbers too
    }
    if (q->shuffle) {
        for (u32 i = 0; i < q->count; i++) number(&t, own[i].entry, true);
        for (u32 i = 0; i < q->count; i++) to = so_varint_put(to, number(&t, q->item[i].entry, false));
    }
    so_free(t.key);
    *out = block;
    *size = (size_t)(to - block);
    return true;
}

bool so_queue_load(so_queue *q, const u8 *bytes, size_t size)
{
    const u8 *at = bytes, *end = bytes + size;
    u32 count, current, repeat, shuffle, v;
    if (!so_varint_get(&at, end, &count) || !so_varint_get(&at, end, &current) || !so_varint_get(&at, end, &repeat)
        || !so_varint_get(&at, end, &shuffle)) return false;
    if (count > (size_t)(end - at) || count > SO_QUEUE_MOST || current > count || repeat > SOTTO_REPEAT_ONE || shuffle > 1) return false;
    so_item *own = so_resize(NULL, SO_MAX(count, 1), sizeof *own), *item = shuffle ? so_alloc(SO_MAX(count, 1), sizeof *item) : NULL;
    u64 *seen = shuffle ? so_alloc(count / 64 + 1, sizeof *seen) : NULL;
    bool ok = own && (!shuffle || (item && seen));
    for (u32 i = 0, track = 0; ok && i < count; i++) {
        ok = so_varint_get(&at, end, &v) && (track += v >> 1 ^ (0 - (v & 1))) != 0;
        own[i] = (so_item){ i + 1, track };
    }
    for (u32 i = 0; ok && shuffle && i < count; i++) {
        ok = so_varint_get(&at, end, &v) && v < count && !(seen[v / 64] >> v % 64 & 1);
        if (ok) { item[i] = own[v]; seen[v / 64] |= 1ull << v % 64; }
    }
    so_free(seen);
    if (!ok || at != end) { so_free(own); so_free(item); return false; }
    replace(q, shuffle ? item : own, shuffle ? own : NULL, count, current);
    q->room = SO_MAX(count, 1);
    q->own_room = shuffle ? q->room : 0;
    q->last_entry = count;
    q->repeat = repeat;
    return true;
}
