// The memory of a library: rows, texts, maps and orders. How they are laid out is described in library_data.h.
#include "library_data.h"

// ---- Pieces ----
void so_piece_drop(so_piece *p) {
    if (p->at && !p->mapped && !--*so_piece_users(p)) so_free(p->at - 16);
    *p = (so_piece){ 0 };
}
void so_piece_share(so_piece *p) { if (p->at && !p->mapped) ++*so_piece_users(p); }

bool so_piece_own(so_library *l, so_piece *p, u32 size) {
    if (p->at && !p->mapped && *so_piece_users(p) == 1 && p->size >= size) return true;
    size = SO_MAX(size, p->size);
    u8 *block = l->broken ? NULL : so_alloc((size_t)size + 16, 1);
    if (!block) { l->broken = true; return false; }
    if (p->size) memcpy(block + 16, p->at, p->size);
    so_piece_drop(p);
    *p = (so_piece){ block + 16, size, false };
    *so_piece_users(p) = 1;
    return true;
}

u32 so_add_row(so_library *l, u32 table) {
    so_table *t = &l->table[table];
    u32 block = t->count / SO_ROWS;
    if (block == t->pieces) {
        if (l->broken || t->count >= 1u << 28 || !so_reserve(&t->piece, &t->room, (u64)block + 1)) { l->broken = true; return 0; }
        t->piece[t->pieces++] = (so_piece){ 0 };
    }
    if (!so_piece_own(l, &t->piece[block], SO_ROWS * t->size)) {
        if (!t->piece[block].at) t->pieces--;
        return 0;
    }
    return t->count++;
}

bool so_push(so_library *l, so_u32s *v, u32 value) {
    if (!so_reserve(&v->at, &v->room, (u64)v->count + 1)) { l->broken = true; return false; }
    v->at[v->count++] = value;
    return true;
}
u32 *so_work(so_library *l, u64 count) {
    if (so_reserve(&l->work, &l->work_room, count)) return l->work;
    l->broken |= l->opening;
    return NULL;
}

void so_sort(const so_library *l, const void *with, u32 *ids, u32 count, u32 *aside, so_comparison compare) {
    for (u32 i = 0; i < count; i++) for (u32 j = i, id = ids[i]; ; j--) { // first sorts groups of eight by insertion, then merges them
        if (j % 8 == 0 || compare(l, with, ids[j - 1], id) <= 0) { ids[j] = id; break; }
        ids[j] = ids[j - 1];
    }
    for (u64 half = 8; half < count; half *= 2) for (u64 at = 0; at + half < count; at += half * 2) {
        u64 a = 0, b = at + half, end = SO_MIN(b + half, (u64)count), to = at;
        if (compare(l, with, ids[b - 1], ids[b]) <= 0) continue;
        memcpy(aside, ids + at, half * sizeof *ids);
        while (a < half) ids[to++] = b == end || compare(l, with, aside[a], ids[b]) <= 0 ? aside[a++] : ids[b++];
    }
}

// ---- Texts ----
#define CHUNK 65536u
u32 so_text_add(so_library *l, so_str s) {
    if (!s.size) return 0;
    so_texts *x = &l->texts;
    u64 need = (u64)s.size + 1;
    if (!x->chunks || need > CHUNK - x->used) {
        u32 more = (u32)((need + CHUNK - 1) / CHUNK);
        u8 *block = l->broken || x->chunks + more > CHUNK || !so_reserve(&x->chunk, &x->room, (u64)x->chunks + more) ? NULL
            : so_alloc((size_t)more * CHUNK + 16, 1);
        if (!block) { l->broken = true; return 0; }
        // A long text takes several chunks in a row. Only the first one owns the memory.
        for (u32 i = 0; i < more; i++) x->chunk[x->chunks + i] = (so_piece){ block + 16 + (size_t)i * CHUNK, 0, i > 0 };
        *so_piece_users(&x->chunk[x->chunks]) = 1;
        x->chunks += more;
        x->used = more > 1 ? CHUNK : 0;
        if (more > 1) {
            memcpy(block + 16, s.at, s.size);
            x->chunk[x->chunks - more].size = (u32)need;
            return (x->chunks - more) << 16;
        }
    }
    so_piece *p = &x->chunk[x->chunks - 1];
    u32 at = x->used;
    memcpy(p->at + at, s.at, s.size);
    p->at[at + s.size] = 0;
    p->size = x->used = at + (u32)need;
    return (x->chunks - 1) << 16 | at;
}

void so_text_begin(so_library *l) { // the first text, number 0, is a single zero byte
    if (so_text_add(l, SO_STR("-")) || l->broken) return;
    l->texts.chunk[0].at[0] = 0;
    l->texts.chunk[0].size = l->texts.used = 1;
}

u32 so_text_known(const so_library *l, so_str s) {
    if (s.size) for (u32 at = 0, t, hash = so_hash_of(s); (t = so_map_next(&l->map[MAP_TEXT], hash, &at));) {
        const char *have = text(l, t);
        if (!strncmp(have, s.at, s.size) && !have[s.size]) return t;
    }
    return 0;
}
u32 so_text_intern(so_library *l, so_str s) {
    u32 t = so_text_known(l, s);
    if (t || !s.size) return t;
    t = so_text_add(l, s);
    if (t) so_map_put(l, MAP_TEXT, so_hash_of(s), t);
    return t;
}

// ---- Maps: open addressing, split into shards so that growing never takes long ----
u32 so_map_next(const so_map *m, u32 hash, u32 *at) {
    const so_piece *p = &m->shard[hash >> 26];
    const u64 *slot = (const u64 *)(const void *)p->at;
    u32 room = p->size / 8;
    while (*at < room) {
        u64 v = slot[(hash + (*at)++) & (room - 1)];
        if (!v) return 0;
        if (v >> 32 == hash) return (u32)v;
    }
    return 0;
}

bool so_map_put(so_library *l, u32 map, u32 hash, u32 row) {
    so_map *m = &l->map[map];
    so_piece *p = &m->shard[hash >> 26];
    u32 *count = &m->count[hash >> 26], room = p->size / 8;
    if ((u64)(*count + 1) * 4 > (u64)room * 3) {
        so_piece old = *p, bigger = { 0 };
        if (!so_piece_own(l, &bigger, SO_MAX(room * 2, 8u) * 8)) return false;
        room = bigger.size / 8;
        u64 *to = (u64 *)(void *)bigger.at;
        for (u32 i = 0; i < old.size / 8; i++) {
            u64 v = ((const u64 *)(const void *)old.at)[i];
            u32 j = (u32)(v >> 32) & (room - 1);
            if (!v) continue;
            while (to[j]) j = (j + 1) & (room - 1);
            to[j] = v;
        }
        so_piece_drop(p);
        *p = bigger;
    } else if (!so_piece_own(l, p, p->size)) return false;
    u64 *slot = (u64 *)(void *)p->at;
    u32 i = hash & (room - 1);
    while (slot[i]) i = (i + 1) & (room - 1);
    slot[i] = (u64)hash << 32 | row;
    ++*count;
    return true;
}

void so_map_remove(so_library *l, u32 map, u32 hash, u32 row) {
    so_map *m = &l->map[map];
    so_piece *p = &m->shard[hash >> 26];
    if (!p->size || !so_piece_own(l, p, p->size)) return;
    u64 *slot = (u64 *)(void *)p->at, value = (u64)hash << 32 | row;
    u32 mask = p->size / 8 - 1, i = hash & mask, steps = 0;
    for (; slot[i] != value; i = (i + 1) & mask) if (!slot[i] || steps++ > mask) return;
    for (u32 j = i;;) { // moves later entries back, so that no search ends too early
        j = (j + 1) & mask;
        if (!slot[j]) break;
        u32 home = (u32)(slot[j] >> 32) & mask;
        if (((j - home) & mask) >= ((j - i) & mask)) { slot[i] = slot[j]; i = j; }
    }
    slot[i] = 0;
    m->count[hash >> 26]--;
}

// ---- Orders ----
static inline u32 *ids_of(const so_run *r) { return (u32 *)(void *)r->ids.at; }

// Finds the run where id is or belongs, and the place in that run.
static u32 place(const so_library *l, u32 order, u32 id, u32 *at) {
    const so_order *o = &l->order[order];
    u32 low = 0, high = o->runs;
    while (high - low > 1) {
        u32 middle = (low + high) / 2;
        if (so_compare(l, order, ids_of(&o->run[middle])[0], id) <= 0) low = middle; else high = middle;
    }
    u32 run = low;
    if (run >= o->runs) { *at = 0; return run; }
    const u32 *ids = ids_of(&o->run[run]);
    for (low = 0, high = o->run[run].count; low < high;) {
        u32 middle = (low + high) / 2;
        if (so_compare(l, order, ids[middle], id) < 0) low = middle + 1; else high = middle;
    }
    *at = low;
    return run;
}

static bool add_run(so_library *l, so_order *o, u32 at) {
    so_piece p = { 0 };
    if (!so_reserve(&o->run, &o->room, (u64)o->runs + 1)) { l->broken = true; return false; }
    if (!so_piece_own(l, &p, SO_RUN * 4)) return false;
    memmove(o->run + at + 1, o->run + at, (o->runs - at) * sizeof *o->run);
    o->run[at] = (so_run){ p, 0 };
    o->runs++;
    return true;
}

void so_order_put(so_library *l, u32 order, u32 id) {
    so_order *o = &l->order[order];
    u32 at, run = place(l, order, id, &at);
    if (run == o->runs && !add_run(l, o, run)) return;
    if (o->run[run].count >= SO_RUN) {
        // At either end a new run begins, so that ids arriving in order fill their runs. In the middle, the run is
        // split in two.
        if (run + 1 == o->runs && at == SO_RUN) { if (!add_run(l, o, ++run)) return; at = 0; }
        else if (!run && !at) { if (!add_run(l, o, 0)) return; }
        else {
            if (!add_run(l, o, run + 1) || !so_piece_own(l, &o->run[run].ids, SO_RUN * 4)) return;
            so_run *a = &o->run[run], *b = a + 1;
            b->count = a->count / 2;
            a->count -= b->count;
            memcpy(b->ids.at, ids_of(a) + a->count, b->count * 4);
            if (at > a->count) { at -= a->count; run++; }
        }
    }
    so_run *r = &o->run[run];
    if (!so_piece_own(l, &r->ids, SO_RUN * 4)) return;
    memmove(ids_of(r) + at + 1, ids_of(r) + at, (r->count - at) * 4);
    ids_of(r)[at] = id;
    r->count++;
    o->count++;
}

void so_order_remove(so_library *l, u32 order, u32 id) {
    so_order *o = &l->order[order];
    u32 at, run = place(l, order, id, &at);
    if (run == o->runs) return;
    // Only possible if the order in the snapshot was wrong: search everywhere.
    if (at >= o->run[run].count || ids_of(&o->run[run])[at] != id) {
        for (run = 0; run < o->runs; run++) {
            for (at = 0; at < o->run[run].count && ids_of(&o->run[run])[at] != id;) at++;
            if (at < o->run[run].count) break;
        }
        if (run == o->runs) return;
    }
    so_run *r = &o->run[run];
    if (!so_piece_own(l, &r->ids, SO_RUN * 4)) return;
    memmove(ids_of(r) + at, ids_of(r) + at + 1, (--r->count - at) * 4);
    o->count--;
    if (r->count) return;
    so_piece_drop(&r->ids);
    memmove(r, r + 1, (--o->runs - run) * sizeof *r);
}

// When an artist with thousands of albums is renamed, removing and adding each album would take a tenth of a second
// with the lock held. The order of these albums among themselves does not depend on the name, so they are merged with
// the others in one pass.
bool so_order_ready(so_library *l, u32 order, u32 moving) {
    u32 count = l->order[order].count;
    return (u64)moving * 200 >= count && so_work(l, (u64)count * 2);
}
// How many of ids come before id. Tries growing steps first, then searches between the last two.
static u32 before(const so_library *l, u32 order, const u32 *ids, u32 count, u32 id) {
    u32 low = 0, high = 1;
    while (high <= count && so_compare(l, order, ids[high - 1], id) < 0) { low = high; high *= 2; }
    for (high = SO_MIN(high - 1, count); low < high;) {
        u32 middle = (low + high) / 2;
        if (so_compare(l, order, ids[middle], id) < 0) low = middle + 1; else high = middle;
    }
    return low;
}
void so_order_again(so_library *l, u32 order, u32 artist_) {
    so_order *o = &l->order[order];
    u32 *others = so_work(l, (u64)o->count * 2), *own = others + o->count, n = 0, m = 0, run = 0, at = 0;
    if (!others) return; // cannot happen: so_order_ready() has reserved this memory
    for (u32 r = 0; r < o->runs; r++) {
        if (!so_piece_own(l, &o->run[r].ids, SO_RUN * 4)) return;
        for (u32 i = 0; i < o->run[r].count; i++) {
            u32 id = ids_of(&o->run[r])[i];
            if (album(l, id)->artist_id == artist_) own[m++] = id; else others[n++] = id;
        }
    }
    for (bool mine = false; n + m; mine = !mine) { // takes turns: copies as many of one kind as come before the next one of the other kind
        u32 **from = mine ? &own : &others, *left = mine ? &m : &n;
        u32 next = mine ? n ? *others : 0 : m ? *own : 0, some = next ? before(l, order, *from, *left, next) : *left;
        if (mine && !some) some = 1; // only possible if the order in the snapshot was wrong
        for (u32 i = 0; i < some; i++) {
            while (at == o->run[run].count) { run++; at = 0; }
            ids_of(&o->run[run])[at++] = (*from)[i];
        }
        *from += some;
        *left -= some;
    }
}

// For systems that cannot replace a mapped file (Windows): copies everything after opening, so that the map can be
// released.
void so_own_all(so_library *l) {
    for (u32 t = 0; t < TABLES; t++) for (u32 i = 0; i < l->table[t].pieces; i++) so_piece_own(l, &l->table[t].piece[i], SO_ROWS * l->table[t].size);
    for (u32 m = 0; m < MAPS; m++) for (u32 i = 0; i < SO_SHARDS; i++) if (l->map[m].shard[i].size)
        so_piece_own(l, &l->map[m].shard[i], l->map[m].shard[i].size);
    for (u32 o = 0; o < ORDERS; o++) for (u32 i = 0; i < l->order[o].runs; i++) so_piece_own(l, &l->order[o].run[i].ids, SO_RUN * 4);
    for (u32 i = 0; i < l->texts.chunks; i++) if (l->texts.chunk[i].size) {
        so_piece *p = &l->texts.chunk[i];
        u32 size = p->size;
        if (!so_piece_own(l, p, CHUNK)) return;
        p->size = size;
        for (u32 k = 1; (u64)k * CHUNK < size; k++) p[k].at = p->at + (size_t)k * CHUNK; // the other chunks of a long text
    }
}

// ---- Freeing ----
void so_library_free_all(so_library *l) {
    for (u32 t = 0; t < TABLES; t++) {
        for (u32 i = 0; i < l->table[t].pieces; i++) so_piece_drop(&l->table[t].piece[i]);
        so_free(l->table[t].piece);
    }
    for (u32 m = 0; m < MAPS; m++) for (u32 i = 0; i < SO_SHARDS; i++) so_piece_drop(&l->map[m].shard[i]);
    for (u32 o = 0; o < ORDERS; o++) {
        for (u32 i = 0; i < l->order[o].runs; i++) so_piece_drop(&l->order[o].run[i].ids);
        so_free(l->order[o].run);
    }
    for (u32 i = 0; i < l->texts.chunks; i++) so_piece_drop(&l->texts.chunk[i]);
    so_free(l->texts.chunk);
    for (u32 i = 0; i < l->list_count; i++) so_free(l->lists[i].entry);
    for (u32 i = 0; i < SO_LEN(l->index); i++) so_index_free(l->index[i]);
    so_lines_free(l->lines);
    so_scratch_free(l->scratch);
    so_tiles_free(l->tiles);
    so_free(l->lists);
    so_notes_free(l->notes, l->note_count);
    so_free(l->notes);
    so_free(l->record);
    so_free(l->work);
    so_free(l->families.at);
    so_free(l->albums.at);
    so_free(l->artists.at);
    so_free(l->touched.at);
    so_free(l->renamed.at);
    so_free(l->homes.at);
    so_free(l->pictures.at);
    so_free(l);
}
