// The orders of tracks, albums and artists, the lists that are made from them, and the rows of these lists.
#include "library_data.h"

// ---- Orders ----
// Equal ones follow what the files say, down to their path. Row numbers would not do: they depend on the order in which
// the files came, which is chance.
enum { TRACK_ARTIST = ORDERS, TRACK_YEAR }; // they follow from the orders of albums, so they are not kept

u32 so_start_of(so_str s, bool article) {
    u8 key[8] = { 0 };
    so_text_sort_key(s, article, key, sizeof key);
    return so_b32(key);
}
static int by_name(const so_library *l, u32 start_a, u32 start_b, u32 a, u32 b) {
    DIFFERS(start_a, start_b);
    if (a == b) return 0;
    u8 x[512], y[512];
    u32 n = so_text_sort_key(text_of(l, a), true, x, sizeof x), m = so_text_sort_key(text_of(l, b), true, y, sizeof y);
    int c = memcmp(x, y, SO_MIN(n, m));
    return c ? c : (n > m) - (n < m);
}
static u32 track_words(const so_library *l, u32 t) { return more(l, t)->sort_title ? more(l, t)->sort_title : track(l, t)->title; }
static u32 album_words(const so_album *a) { return a->sort_title ? a->sort_title : a->title; }
static u32 artist_words(const so_library *l, const so_artist *a) { return a->sort ? a->sort : name(l, a->name)->text; }

static int by_artist(const so_library *l, u32 a, u32 b) {
    if (a == b) return 0;
    const so_artist *x = artist(l, a), *y = artist(l, b);
    int c = by_name(l, x->start, y->start, artist_words(l, x), artist_words(l, y));
    if (c || (c = so_by_text(l, name(l, x->name)->text, name(l, y->name)->text))) return c;
    DIFFERS(x->sign, y->sign); // two artists of a server with the same name
    return 0;
}
static int by_title(const so_library *l, u32 a, u32 b) { // of tracks
    int c = by_name(l, more(l, a)->start, more(l, b)->start, track_words(l, a), track_words(l, b));
    if (c || (c = so_by_text(l, track(l, a)->artist, track(l, b)->artist))) return c;
    return so_by_text(l, track(l, a)->key, track(l, b)->key);
}

int so_compare(const so_library *l, u32 order, u32 a, u32 b) {
    int c;
    if (a == b) return 0;
    if (order <= TRACK_NAME || order >= ORDERS) {
        u32 p = part(l, track(l, a)->part)->album, q = part(l, track(l, b)->part)->album;
        if (order == TRACK_NAME) {
            if ((c = by_title(l, a, b))) return c;
        } else if (order == TRACK_ADDED) { // a track of an album is as old as the album, so that albums stay together
            bool x = so_is_loose(l, a), y = so_is_loose(l, b);
            u32 when_a = x ? track(l, a)->added : album(l, p)->added, when_b = y ? track(l, b)->added : album(l, q)->added;
            DIFFERS(when_b, when_a);
            DIFFERS(x, y);
            if (x ? (c = by_title(l, a, b)) : (c = so_compare(l, ALBUM_ADDED, p, q))) return c;
            if (!x) return so_compare_tracks(l, NULL, a, b);
        } else {
            if ((c = so_compare(l, order == TRACK_ARTIST ? ALBUM_ARTIST : ALBUM_YEAR, p, q))) return c;
            return so_compare_tracks(l, NULL, a, b);
        }
    } else if (order <= ALBUM_YEAR) {
        const so_album *x = album(l, a), *y = album(l, b);
        if (order == ALBUM_NAME) {
            if ((c = by_name(l, x->start, y->start, album_words(x), album_words(y))) || (c = by_artist(l, x->artist_id, y->artist_id))) return c;
            DIFFERS(x->year, y->year);
        } else {
            if (order == ALBUM_YEAR) DIFFERS(y->year, x->year);
            if (order != ALBUM_ARTIST) DIFFERS(y->added, x->added);
            DIFFERS(!x->artist_id, !y->artist_id); // albums of several artists last; the newest of an artist first
            if ((c = by_artist(l, x->artist_id, y->artist_id))) return c;
            DIFFERS(y->year, x->year);
            if ((c = by_name(l, x->start, y->start, album_words(x), album_words(y)))) return c;
        }
        if ((c = so_by_text(l, x->tie, y->tie))) return c;
    } else {
        const so_artist *x = artist(l, a), *y = artist(l, b);
        if (order == ARTIST_ADDED) DIFFERS(y->added, x->added);
        if (order == ARTIST_COUNT) DIFFERS(y->albums, x->albums);
        if ((c = by_artist(l, a, b))) return c;
    }
    DIFFERS(a, b);
    return 0;
}

// ---- Making a list ----
sotto_list *so_list_new(u32 kind, u32 count, bool mixed) { // one block, freed with so_free
    sotto_list *x = so_resize(NULL, 1, sizeof *x + (size_t)count * (mixed ? 5 : 4));
    if (!x) return NULL;
    u32 *ids = (u32 *)(void *)(x + 1);
    *x = (sotto_list){ .kind = kind, .count = 0, .ids = ids, .kinds = mixed ? (u8 *)(ids + count) : NULL };
    return x;
}
static inline void add(sotto_list *x, u32 id) { ((u32 *)(uintptr_t)x->ids)[x->count++] = id; }

typedef struct so_query { const so_library *l; u32 of, id, filter; so_str find; bool forgive; } so_query;

u32 so_decade(u32 year) { return year < 1000 || year > 2200 ? 0 : year < 1970 ? 1 : year / 10 * 10; }
bool so_album_shown(const so_library *l, u32 a) { return album(l, a)->flags & B_LISTED && (!l->saves_albums || album(l, a)->flags & B_LIKED); }
static bool album_of(const so_query *q, u32 b) { // is it of this genre or decade?
    const so_album *a = album(q->l, b);
    if (q->of == SOTTO_GENRE) return q->id - 1 < SO_FAMILIES && a->families >> (q->id - 1) & 1;
    if (q->of == SOTTO_DECADE) return q->id && so_decade(a->year) == q->id;
    return true;
}
static bool album_passes(const so_query *q, u32 b) {
    if (q->filter == SOTTO_FILTER_HERE && !(album(q->l, b)->flags & B_HERE)) return false;
    if (q->filter == SOTTO_FILTER_HIRES && !(album(q->l, b)->flags & B_HIRES)) return false;
    if (q->filter == SOTTO_FILTER_ALONE && !(album(q->l, b)->flags & B_LOOSE)) return false;
    return album_of(q, b);
}
static inline bool track_passes(const so_query *q, const so_track *x) {
    if (q->filter == SOTTO_FILTER_HERE) return (x->flags & (T_HERE | T_GONE)) == T_HERE;
    if (q->filter == SOTTO_FILTER_ALONE) return part(q->l, x->part)->flags & P_LOOSE;
    const so_format *f = q->filter == SOTTO_FILTER_HIRES ? format(q->l, x->format) : NULL;
    return !f || f->codec == SOTTO_CODEC_DSD || (f->bits > 16 && f->rate > 48000);
}
static bool artist_passes(const so_query *q, u32 a) {
    const so_library *l = q->l;
    bool any = !q->filter && q->of == SOTTO_EVERYTHING && !l->saves_albums;
    for (u32 b = artist(l, a)->first; b && !any; b = album(l, b)->artist_next)
        any = (album(l, b)->flags & B_LOOSE || so_album_shown(l, b)) && album_passes(q, b);
    return any;
}

// Does this row have the words? It looks at the same texts as the search index. Call so_match_begin first.
static bool has_words(const so_query *q, u32 what, u32 id) {
    const so_library *l = q->l;
    so_str words[SO_INDEX_FIELDS] = { SO_STR(""), SO_STR(""), SO_STR("") };
    if (what == SOTTO_GENRE || what == SOTTO_DECADE) words[0] = so_str_of(so_tile_name(what, id)); else so_index_words(l, what, id, words);
    return so_match(l->scratch, words);
}

typedef struct so_walk { const so_order *o; u32 run, at; } so_walk;
static inline u32 next_id(so_walk *w) {
    if (w->run == w->o->runs) return 0;
    u32 id = ((const u32 *)(const void *)w->o->run[w->run].ids.at)[w->at];
    if (++w->at == w->o->run[w->run].count) { w->run++; w->at = 0; }
    return id;
}

static void add_album(so_library *l, sotto_list *x, u32 a, u32 room) { x->count += so_album_order(l, a, (u32 *)(uintptr_t)x->ids + x->count, room - x->count); }

// The rows that pass the filter and have the words, one bit for each. Going through the rows as they lie in memory
// takes a fraction of the time of looking at each in the order of a list. NULL: no memory.
static u32 *wanted_rows(so_library *l, const so_query *q, u32 what) {
    static const u8 table[] = { 0, TRACKS, ALBUMS, ARTISTS };
    u32 count = so_count(l, table[what]), *in = so_alloc(count / 32 + 1, 4);
    if (!in) return NULL;
    if (q->find.size) { // the index knows them, except for the rows it does not have yet
        u32 ready = so_index_rows(l, what, q->find, q->forgive, in, count);
        if (ready < count && so_match_begin(l->scratch, q->find, q->forgive)) for (u32 i = SO_MAX(ready, 1u); i < count; i++)
            if (has_words(q, what, i)) in[i / 32] |= 1u << i % 32;
    }
    if (what != SOTTO_TRACK || !q->filter) return in;
    bool here = q->filter == SOTTO_FILTER_HERE, alone = q->filter == SOTTO_FILTER_ALONE;
    _Static_assert(SO_ROWS % 32 == 0, "32 rows are always in one piece");
    for (u32 at = 0; at < count; at += 32) {
        const so_track *x = track(l, at);
        u32 bits = 0, n = SO_MIN(count - at, 32u);
        if (here) for (u32 i = 0; i < n; i++) bits |= (u32)((x[i].flags & (T_HERE | T_GONE)) == T_HERE) << i;
        else if (alone) for (u32 i = 0; i < n; i++) bits |= (u32)track_passes(q, x + i) << i;
        else for (u32 i = 0, last = UINT32_MAX, was = 0; i < n; i++) { // neighbours mostly have the same format
            if (x[i].format != last) { last = x[i].format; was = track_passes(q, x + i); }
            bits |= was << i;
        }
        in[at / 32] = q->find.size ? in[at / 32] & bits : bits;
    }
    return in;
}
#ifdef SO_TEST
#define FEW 20
#else
#define FEW 300 // this many rows are checked one by one in the time that the index takes for all
#endif
// Keeps only the rows of a list that pass the filter and have the words. Words with typing errors count when nothing
// matches without them.
static void keep_wanted(so_library *l, so_query *q, sotto_list *x) {
    u32 what = x->kind, n = x->count;
    if (!q->find.size && (what != SOTTO_TRACK || !q->filter)) return;
    if (q->find.size && !l->scratch && !(l->scratch = so_scratch_new())) { x->count = 0; return; }
    for (u32 round = 0; round < 2; round++) {
        q->forgive = round;
        u32 *in = n > FEW && what <= SOTTO_ARTIST ? wanted_rows(l, q, what) : NULL;
        x->count = 0;
        bool words = !in && q->find.size && so_match_begin(l->scratch, q->find, q->forgive);
        u32 found = 0, *ids = (u32 *)(uintptr_t)x->ids, first = n ? ids[0] : 0;
        for (u32 i = 0; in && i < n; i++) { // the index does not have the tracks that are gone
            u32 id = ids[i];
            ids[found] = id;
            found += (in[id / 32] >> id % 32 & 1) ||
                (what == SOTTO_TRACK && q->find.size && track(l, id)->flags & T_GONE && track_passes(q, track(l, id)) && has_words(q, what, id));
        }
        if (in && n && !found) ids[0] = first; // overwritten by rows that did not pass, but the next round needs it
        x->count = found;
        for (u32 i = 0; !in && i < n; i++) {
            u32 id = x->ids[i];
            if ((what != SOTTO_TRACK || track_passes(q, track(l, id))) && (!q->find.size || (words && has_words(q, what, id)))) add(x, id);
        }
        so_free(in);
        if (x->count || !q->find.size) return;
    }
}

// Copies those ids of an order whose bit is set. There is no branch for each id, because the processor could not
// predict it.
static u32 only_these(const so_order *o, const u32 *in, u32 *out, u32 room) {
    u32 n = 0;
    for (u32 r = 0; r < o->runs; r++) {
        const u32 *ids = (const u32 *)(const void *)o->run[r].ids.at;
        for (u32 i = 0; i < o->run[r].count && n < room; i++) { u32 id = ids[i]; out[n] = id; n += in[id / 32] >> id % 32 & 1; }
    }
    return n;
}

// All tracks in an order, or only those on albums of a genre or a decade.
static sotto_list *all_tracks(so_library *l, const so_query *q, u32 order) {
    u32 all = l->order[TRACK_NAME].count, soon[16] = { 0 }, at = 0;
    sotto_list *x = so_list_new(SOTTO_TRACK, all, false);
    if (!x) return NULL;
    so_walk w = { &l->order[order == TRACK_NAME ? TRACK_NAME : order == TRACK_ARTIST ? ALBUM_ARTIST : order == TRACK_YEAR ? ALBUM_YEAR : ALBUM_ADDED], 0, 0 };
    if (order == TRACK_NAME) {
        bool some = q->of == SOTTO_GENRE || q->of == SOTTO_DECADE;
        u32 *in = some ? so_alloc(so_count(l, TRACKS) / 32 + 1, 4) : NULL;
        for (u32 p = 1; in && p < so_count(l, PARTS); p++) if (part(l, p)->count && album_of(q, part(l, p)->album)) {
            const so_part *y = part(l, p);
            for (u32 t = y->first, left = y->count; left--; t = y->in_row ? t + 1 : track(l, t)->next) in[t / 32] |= 1u << t % 32;
        }
        if (!in) for (u32 t; (t = next_id(&w));) { if (!some || album_of(q, part(l, track(l, t)->part)->album)) add(x, t); }
        else x->count = only_these(w.o, in, (u32 *)(uintptr_t)x->ids, all);
        so_free(in);
        return x;
    }
    // By date, tracks without an album stand between the albums; in the other orders they are with those of their
    // artist or year.
    so_walk alone = { &l->order[TRACK_ADDED], 0, 0 };
    // In a damaged library a track may be here and also in an album that is not marked as loose, so the room is checked
    // each time.
    u32 one = order == TRACK_ADDED ? next_id(&alone) : 0;
    // The way from an album to its part and its tracks leads all over the memory, so what comes next is prefetched, in
    // three steps.
    for (u32 left = SO_LEN(soon); left; at++) {
        u32 a = soon[at % 16], b = soon[at % 16] = next_id(&w), p = soon[(at + 11) % 16], t = soon[(at + 6) % 16];
        if (!b) left--;
        __builtin_prefetch(album(l, b));
        if (p) __builtin_prefetch(part(l, album(l, p)->first));
        // The tracks are mostly in rows next to each other.
        if (t && !part(l, album(l, t)->first)->in_row && (t = part(l, album(l, t)->first)->first)) for (u32 k = 0; k < 16; k++)
            __builtin_prefetch(track(l, SO_MIN(t + k, so_count(l, TRACKS) - 1)));
        if (!a || (order == TRACK_ADDED && album(l, a)->flags & B_LOOSE)) continue;
        for (; one && track(l, one)->added > album(l, a)->added; one = next_id(&alone))
            if (x->count < all && album_of(q, part(l, track(l, one)->part)->album)) add(x, one);
        if (album_of(q, a)) add_album(l, x, a, all);
    }
    for (; one; one = next_id(&alone)) if (x->count < all && album_of(q, part(l, track(l, one)->part)->album)) add(x, one);
    return x;
}

static int compare_in(const so_library *l, const void *order, u32 a, u32 b) { return so_compare(l, *(const u32 *)order, a, b); }
// Sorts what was collected. When there is much of it, it is picked out of the whole order instead, which takes no
// comparisons.
static bool arrange(so_library *l, sotto_list *x, u32 order) {
    u32 *ids = (u32 *)(uintptr_t)x->ids, n = x->count;
    bool tracks = order <= TRACK_NAME || order >= ORDERS;
    if (n > 64 && (u64)n * 1000 > l->order[tracks ? TRACK_NAME : order].count) {
        const so_query everything = { .l = l };
        sotto_list *all = tracks && order != TRACK_NAME ? all_tracks(l, &everything, order) : NULL;
        u32 words = so_count(l, tracks ? TRACKS : order <= ALBUM_YEAR ? ALBUMS : ARTISTS) / 32 + 1, found = 0;
        bool once = true;
        u32 *in = so_alloc(words, 4), *to = in ? so_work(l, n) : NULL;
        for (u32 i = 0; to && i < n && once; i++) { once = !(in[ids[i] / 32] >> ids[i] % 32 & 1); in[ids[i] / 32] |= 1u << ids[i] % 32; }
        if (to && once && order < ORDERS && order != TRACK_ADDED) found = only_these(&l->order[order], in, to, n);
        else for (u32 i = 0; to && once && all && i < all->count && found < n; i++) { // without a branch that the processor cannot predict
            u32 id = all->ids[i];
            to[found] = id;
            found += in[id / 32] >> id % 32 & 1;
        }
        so_free(in);
        so_free(all);
        if (to && once && found == n) { memcpy(ids, to, (size_t)n * 4); return true; } // else: some are there twice, or gone
    }
    u32 *aside = so_work(l, n);
    if (aside) so_sort(l, &order, ids, n, aside, compare_in);
    return aside != NULL;
}

static sotto_list *own_albums(const so_library *l, u32 a) { // those with this album artist
    u32 n = 0;
    for (u32 b = artist(l, a)->first; b; b = album(l, b)->artist_next) n += so_album_shown(l, b);
    sotto_list *x = so_list_new(SOTTO_ALBUM, n, false);
    if (x) for (u32 b = artist(l, a)->first; b; b = album(l, b)->artist_next) if (so_album_shown(l, b)) add(x, b);
    return x;
}

// The tracks an artist is on: the artist's own albums, the newest first, then tracks without an album, then those on
// albums of others.
static sotto_list *tracks_of_artist(so_library *l, u32 a) {
    u32 room = artist(l, a)->tracks, n = 0;
    sotto_list *x = so_list_new(SOTTO_TRACK, room, false), *b = own_albums(l, a);
    if (b && b->count > 1) arrange(l, b, ALBUM_YEAR);
    for (u32 i = 0; x && b && i < b->count; i++) add_album(l, x, b->ids[i], room);
    so_free(b);
    if (!x) return NULL;
    u32 order = TRACK_YEAR, after_albums = x->count, *aside;
    for (u32 c = artist(l, a)->first; c; c = album(l, c)->artist_next) if (!so_album_shown(l, c)) add_album(l, x, c, room);
    n = x->count;
    if ((aside = so_work(l, n - after_albums))) so_sort(l, &order, (u32 *)(uintptr_t)x->ids + after_albums, n - after_albums, aside, compare_in);
    for (u32 m = artist(l, a)->names; m; m = name(l, m)->artist_next) for (u32 kind = 0; kind < 2; kind++)
        for (u32 e = kind ? name(l, m)->credits : name(l, m)->first; e && x->count < room; e = kind ? credit(l, e)->name_next : more(l, e)->name_next) {
            u32 t = kind ? credit(l, e)->track : e;
            if (album(l, part(l, track(l, t)->part)->album)->artist_id != a) add(x, t);
        }
    if ((aside = so_work(l, x->count - n))) so_sort(l, &order, (u32 *)(uintptr_t)x->ids + n, x->count - n, aside, compare_in);
    return x;
}

static sotto_list *list_tracks(so_library *l, const so_query *q, u32 sort) {
    sotto_list *x = NULL;
    u32 id = q->id;
    static const u8 order_of[] = { TRACK_ADDED, TRACK_ADDED, TRACK_NAME, TRACK_ARTIST, TRACK_YEAR, TRACK_ADDED };
    u32 order = order_of[sort];
    switch (q->of) {
    case SOTTO_TRACK: if ((x = so_list_new(SOTTO_TRACK, 1, false)) && so_visible(l, SOTTO_TRACK, id)) add(x, id); break;
    case SOTTO_ALBUM: id = so_album_now(l, id);
        if ((x = so_list_new(SOTTO_TRACK, album(l, id)->tracks, false)) && id) add_album(l, x, id, album(l, id)->tracks);
        break;
    case SOTTO_ARTIST: x = tracks_of_artist(l, so_artist_now(l, id)); break;
    case SOTTO_PLAYLIST: {
        if (!so_visible(l, SOTTO_PLAYLIST, id)) return so_list_new(SOTTO_TRACK, 0, false);
        const so_list *p = &l->lists[id];
        if (!(x = so_list_new(SOTTO_TRACK, p->live, false))) return NULL;
        for (u32 i = 0; i < p->count; i++) { const so_entry *e = &p->entry[id == L_LIKED ? p->count - 1 - i : i]; if (!e->dead) add(x, e->id); }
        break;
    }
    case SOTTO_EVERYTHING: case SOTTO_GENRE: case SOTTO_DECADE:
        x = all_tracks(l, q, order);
        sort = SOTTO_SORT_OWN;
        break;
    default: return so_list_new(SOTTO_TRACK, 0, false);
    }
    if (!x) return NULL;
    if (sort != SOTTO_SORT_OWN && x->count > 1) arrange(l, x, order);
    return x;
}

// The albums or artists of some tracks, each once. An artist is only listed when one of the tracks passes the filter;
// that does not change the order of the others.
static sotto_list *owners(so_library *l, const so_query *q, u32 kind) {
    sotto_list *t = so_library_list(l, SOTTO_TRACK, q->of, q->id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    u32 count = t ? t->count : 0, room = count;
    if (kind == SOTTO_ARTIST) for (u32 i = 0; i < count; i++) for (u32 c = track(l, t->ids[i])->credits; c; c = credit(l, c)->next) room++;
    sotto_list *x = t ? so_list_new(kind, room, false) : NULL;
    u32 words = so_count(l, kind == SOTTO_ALBUM ? ALBUMS : ARTISTS) / 32 + 1, *in = x ? so_alloc(words * 2, 4) : NULL, *pass = in ? in + words : NULL;
    for (u32 i = 0; in && i < count; i++) {
        const so_track *s = track(l, t->ids[i]);
        u32 passes = kind == SOTTO_ALBUM || track_passes(q, s);
        for (u32 c = s->credits, o = kind == SOTTO_ALBUM ? so_album_now(l, part(l, s->part)->album) : so_track_artist(l, t->ids[i]); ; c = credit(l, c)->next) {
            if (o && !(in[o / 32] >> o % 32 & 1)) { in[o / 32] |= 1u << o % 32; add(x, o); }
            if (o) pass[o / 32] |= passes << o % 32;
            if (!c || kind == SOTTO_ALBUM) break;
            o = name(l, credit(l, c)->name)->artist;
        }
    }
    count = x ? x->count : 0;
    if (in) x->count = 0;
    for (u32 i = 0; in && i < count; i++) if (pass[x->ids[i] / 32] >> x->ids[i] % 32 & 1) add(x, x->ids[i]);
    if (x && !in) { so_free(x); x = NULL; }
    so_free(in);
    so_free(t);
    return x;
}

static sotto_list *list_albums(so_library *l, so_query *q, u32 sort) {
    static const u8 order_of[] = { 0, ALBUM_ADDED, ALBUM_NAME, ALBUM_ARTIST, ALBUM_YEAR, ALBUM_ADDED };
    sotto_list *x;
    u32 n = 0, id = q->id;
    if (q->of == SOTTO_EVERYTHING || q->of == SOTTO_GENRE || q->of == SOTTO_DECADE) {
        so_walk w = { &l->order[order_of[sort ? sort : SOTTO_SORT_ADDED]], 0, 0 };
        if (!(x = so_list_new(SOTTO_ALBUM, w.o->count, false))) return NULL;
        for (u32 a; (a = next_id(&w));) if (so_album_shown(l, a) && album_passes(q, a)) add(x, a);
        return x;
    }
    if (q->of == SOTTO_ARTIST) id = so_artist_now(l, id);
    x = q->of == SOTTO_ARTIST ? own_albums(l, id) : NULL;
    if (!x || !x->count) { so_free(x); x = owners(l, q, SOTTO_ALBUM); } // albums of others only when the artist has none
    if (!x) return NULL;
    if (x->count > 1) arrange(l, x, order_of[sort ? sort : SOTTO_SORT_YEAR]);
    n = x->count;
    x->count = 0;
    for (u32 i = 0; i < n; i++) if (so_album_shown(l, x->ids[i]) && album_passes(q, x->ids[i])) add(x, x->ids[i]);
    return x;
}

static sotto_list *list_artists(so_library *l, const so_query *q, u32 sort) {
    static const u8 order_of[] = { ARTIST_ADDED, ARTIST_ADDED, ARTIST_NAME, ARTIST_NAME, ARTIST_ADDED, ARTIST_COUNT };
    bool all = q->of == SOTTO_EVERYTHING || q->of == SOTTO_GENRE || q->of == SOTTO_DECADE;
    if (all) {
        so_walk w = { &l->order[order_of[sort]], 0, 0 };
        sotto_list *x = so_list_new(SOTTO_ARTIST, w.o->count, false);
        for (u32 a; x && (a = next_id(&w));) if (artist_passes(q, a)) add(x, a);
        return x;
    }
    sotto_list *x = owners(l, q, SOTTO_ARTIST);
    if (x && sort && x->count > 1) arrange(l, x, order_of[sort]);
    return x;
}

static int compare_playlists(const so_library *l, const void *none, u32 a, u32 b) {
    (void)none;
    DIFFERS(a != L_LIKED, b != L_LIKED);
    int c = by_name(l, 0, 0, l->lists[a].title, l->lists[b].title);
    return c ? c : (a > b) - (a < b);
}
static sotto_list *list_playlists(so_library *l, const so_query *q, u32 sort) {
    sotto_list *x = so_list_new(SOTTO_PLAYLIST, l->list_count, false);
    for (u32 i = L_LIKED; x && i < l->list_count; i++) {
        u32 p = (sort == SOTTO_SORT_ADDED || sort == SOTTO_SORT_OWN) && i >= L_FIRST ? L_FIRST + l->list_count - 1 - i : i; // the liked tracks stay in front
        if (!so_visible(l, SOTTO_PLAYLIST, p)) continue;
        bool in = q->of == SOTTO_EVERYTHING || (q->of == SOTTO_PLAYLIST && p == q->id);
        if (q->of == SOTTO_TRACK) for (u32 k = 0; k < l->lists[p].count && !in; k++) in = !l->lists[p].entry[k].dead && l->lists[p].entry[k].id == q->id;
        if (in) add(x, p);
    }
    if (x && (sort == SOTTO_SORT_NAME || sort == SOTTO_SORT_ARTIST) && x->count > 1) {
        u32 *aside = so_work(l, x->count);
        if (aside) so_sort(l, NULL, (u32 *)(uintptr_t)x->ids, x->count, aside, compare_playlists);
    }
    return x;
}

sotto_list *so_library_list(so_library *l, u32 what, u32 of, sotto_id id, u32 sort, u32 filter, const char *find) {
    so_settle(l);
    char words[256];
    so_query q = { l, of, id, filter, { words, so_text_clean(so_str_of(find), words, sizeof words) }, false };
    if (sort > SOTTO_SORT_COUNT) sort = SOTTO_SORT_OWN;
    sotto_list *x = what == SOTTO_TRACK ? list_tracks(l, &q, sort) : what == SOTTO_ALBUM ? list_albums(l, &q, sort)
        : what == SOTTO_ARTIST ? list_artists(l, &q, sort)
        : what == SOTTO_PLAYLIST ? list_playlists(l, &q, sort) : what == SOTTO_GENRE || what == SOTTO_DECADE ? so_list_tiles(l, what)
        : so_list_new(what, 0, false);
    if (x) keep_wanted(l, &q, x);
    return x;
}

u64 so_library_length_of(so_library *l, const sotto_id *tracks, u32 count) {
    u64 all = 0;
    for (u32 i = 0; i < count; i++) all += track(l, so_visible(l, SOTTO_TRACK, tracks[i]))->length;
    return all;
}

// ---- Marks for a fast scroll bar ----
static u32 letter_of(u32 start) { // see so_text_sort_key
    char room[4] = { (char)(start >> 24), (char)(start >> 16), (char)(start >> 8), (char)start };
    const char *p = room;
    if (start >> 24 < 'a' || start >> 24 == 0xff) return '#';
    u32 c = so_utf8_next(&p, room + 4);
    bool chinese = (c >= 0x3400 && c < 0xa000) || (c >= 0xf900 && c < 0xfb00) || c >= 0x20000;
    bool latin = c <= 'z', greek = c >= 0x3b1 && c <= 0x3c9, cyrillic = c >= 0x430 && c <= 0x44f;
    return chinese ? 0 : latin || greek || cyrillic ? c - 0x20 : c >= 0x450 && c <= 0x45f ? c - 0x50 : c >= 0x561 && c <= 0x586 /* Armenian */ ? c - 0x30 : c;
}
static u32 year_of(u32 date) { return date ? 1970 + (date / 86400 * 4 + 2) / 1461 : 0; }
static u32 mark_of(const so_library *l, u32 kind, u32 id, u32 sort) {
    bool named = sort == SOTTO_SORT_NAME || sort == SOTTO_SORT_ARTIST;
    if (kind == SOTTO_TRACK) {
        const so_album *a = album(l, part(l, track(l, id)->part)->album);
        if (sort == SOTTO_SORT_NAME) return letter_of(more(l, id)->start);
        if (sort == SOTTO_SORT_ARTIST) return a->artist_id ? letter_of(artist(l, a->artist_id)->start) : 0;
        return sort == SOTTO_SORT_YEAR ? a->year : year_of(so_is_loose(l, id) ? track(l, id)->added : a->added);
    }
    if (kind == SOTTO_ALBUM) {
        const so_album *a = album(l, id);
        if (sort == SOTTO_SORT_NAME) return letter_of(a->start);
        if (sort == SOTTO_SORT_ARTIST) return a->artist_id ? letter_of(artist(l, a->artist_id)->start) : 0;
        return sort == SOTTO_SORT_YEAR ? a->year : year_of(a->added);
    }
    if (kind == SOTTO_ARTIST) return named ? letter_of(artist(l, id)->start) : sort == SOTTO_SORT_COUNT ? artist(l, id)->albums : year_of(artist(l, id)->added);
    return named && id != L_LIKED ? letter_of(so_start_of(text_of(l, l->lists[id].title), true)) : 0;
}
u32 so_library_marks(so_library *l, u32 kind, const sotto_id *ids, u32 from, u32 to, u32 sort, sotto_mark *out, u32 found, u32 most) {
    so_settle(l);
    if (sort == SOTTO_SORT_OWN || sort > SOTTO_SORT_COUNT) return found;
    for (u32 i = from; i < to && found < most; i++) {
        u32 id = so_visible(l, kind, ids[i]), value = id ? mark_of(l, kind, id, sort) : 0;
        if (id && (!found || out[found - 1].value != value)) out[found++] = (sotto_mark){ i, value };
    }
    return found;
}

// ---- Rows ----
static inline sotto_format format_out(const so_library *l, u32 f, u32 kbps) {
    const so_format *x = format(l, f);
    return (sotto_format){ x->codec, x->rate, x->bits, x->channels, kbps, x->lossless };
}
u32 so_track_cover(const so_library *l, u32 t) { // that of its album, so that one picture serves all its tracks
    const so_album *a = album(l, part(l, track(l, t)->part)->album);
    return a->tracks && !(a->flags & B_LOOSE) ? a->cover : track(l, t)->cover ? t : 0;
}

u32 so_library_tracks(so_library *l, const sotto_id *ids, u32 count, sotto_track *out) {
    u32 found = 0;
    so_settle(l);
    for (u32 i = 0; i < count; i++) {
        u32 t = ids[i];
        if (t >= so_count(l, TRACKS) || !track(l, t)->part) { out[i] = (sotto_track){ .title = "", .artist_name = "", .album_title = "" }; continue; }
        const so_track *x = track(l, t);
        const so_part *p = part(l, x->part);
        const so_album *a = album(l, p->album);
        bool in = a->flags & B_LISTED;
        out[i] = (sotto_track){
            .id = t, .album = in ? p->album : so_album_now(l, p->album), .artist = name(l, x->name)->artist, .cover = in ? a->cover : so_track_cover(l, t),
            .title = text(l, x->title), .artist_name = text(l, x->artist), .album_title = text(l, in ? a->title : p->title), .length = x->length,
            .disc = x->disc, .number = x->number, .year = x->year, .plays = x->plays, .liked = x->flags & T_LIKED,
            .here = (x->flags & (T_HERE | T_GONE)) == T_HERE, .gone = (x->flags & T_GONE) != 0, .format = format_out(l, x->format, x->kbps)
        };
        found++;
    }
    return found;
}
void so_library_groups(so_library *l, const sotto_id *tracks, u32 count, u32 *artists, u32 *albums) {
    so_settle(l);
    for (u32 i = 0; i < count; i++) {
        if (i + 8 < count && tracks[i + 8] < so_count(l, TRACKS)) __builtin_prefetch(track(l, tracks[i + 8]));
        u32 t = tracks[i] < so_count(l, TRACKS) && track(l, tracks[i])->part ? tracks[i] : 0, a = part(l, track(l, t)->part)->album;
        artists[i] = so_track_artist(l, t);
        albums[i] = album(l, a)->flags & B_LISTED ? a : so_album_now(l, a);
    }
}
// Whether an album without an artist of its own is by several, or no file says who it is by.
static bool by_several(const so_library *l, u32 a) {
    for (u32 p = album(l, a)->first; p; p = part(l, p)->album_next) {
        const so_part *q = part(l, p);
        if (!q->count) continue;
        if (q->who || q->flags & P_MANY) return true;
        // From a server: the artist belongs to the album, so its tracks may still have others.
        if (q->flags & P_SERVER) for (u32 t = q->first, left = q->count; left--; t = track(l, t)->next) if (track(l, t)->name) return true;
    }
    return false;
}
u32 so_library_albums(so_library *l, const sotto_id *ids, u32 count, sotto_album *out) {
    u32 found = 0;
    so_settle(l);
    for (u32 i = 0; i < count; i++) {
        u32 a = so_album_now(l, ids[i]);
        if (!a) { out[i] = (sotto_album){ .title = "", .artist_name = "", .genre = "", .label = "" }; continue; }
        const so_album *x = album(l, a);
        out[i] = (sotto_album){
            .id = a, .artist = x->artist_id, .cover = x->cover, .title = text(l, x->title), .artist_name = text(l, x->artist),
            .genre = text(l, genres(l, x->genres)->first), .label = text(l, x->label), .year = x->year, .tracks = x->tracks, .discs = x->discs,
            .several_artists = !x->artist_id && by_several(l, a), .length = x->length,
            .added = x->added, .liked = (x->flags & B_LIKED) != 0, .here = (x->flags & B_HERE) != 0, .format = format_out(l, x->format, x->kbps)
        };
        found++;
    }
    return found;
}

// Sets the genres of an artist, such as "Slowcore, Americana": the three most common first genres of the albums, by the
// number of their tracks.
static void name_genres(so_library *l, u32 a) {
    u32 genre[64], tracks[64], n = 0;
    for (u32 b = artist(l, a)->first; b; b = album(l, b)->artist_next) {
        u32 g = genres(l, album(l, b)->genres)->first, i = 0;
        if (!g) continue;
        while (i < n && genre[i] != g) i++;
        if (i == SO_LEN(genre)) continue;
        if (i == n) { genre[n] = g; tracks[n++] = 0; }
        tracks[i] += album(l, b)->tracks;
    }
    char all[512];
    u32 size = 0;
    for (u32 k = 0; k < 3; k++) {
        u32 best = 0;
        for (u32 i = 1; i < n; i++) if (tracks[i] > tracks[best] || (tracks[i] == tracks[best] && so_by_text(l, genre[i], genre[best]) < 0)) best = i;
        if (!n || !tracks[best]) break;
        so_str s = text_of(l, genre[best]);
        tracks[best] = 0;
        if (size + s.size + 2 > sizeof all) break;
        if (size) { memcpy(all + size, ", ", 2); size += 2; }
        memcpy(all + size, s.at, s.size);
        size += s.size;
    }
    u32 t = so_text_intern(l, (so_str){ all, size });
    so_artist *x = artist_edit(l, a);
    x->genres = t;
    x->flags |= A_NAMED;
}
u32 so_library_artists(so_library *l, const sotto_id *ids, u32 count, sotto_artist *out) {
    u32 found = 0;
    so_settle(l);
    for (u32 i = 0; i < count; i++) {
        u32 a = so_artist_now(l, ids[i]);
        if (!a) { out[i] = (sotto_artist){ .name = "", .genres = "" }; continue; }
        if (!(artist(l, a)->flags & A_NAMED)) name_genres(l, a);
        const so_artist *x = artist(l, a);
        out[i] = (sotto_artist){ .id = a, .cover = x->cover, .name = text(l, name(l, x->name)->text), .genres = text(l, x->genres), .albums = x->albums,
            .tracks = x->tracks };
        found++;
    }
    return found;
}

// ---- For the other modules ----
const char *so_library_key(so_library *l, u32 kind, sotto_id id) {
    so_settle(l);
    if (!(id = so_visible(l, kind, id))) return "";
    switch (kind) {
    case SOTTO_TRACK: return text(l, track(l, id)->key);
    case SOTTO_ALBUM: return text(l, part(l, album(l, id)->first)->key);
    case SOTTO_ARTIST: return text(l, artist(l, id)->key);
    default: return text(l, l->lists[id].key);
    }
}
u32 so_part_with_key(const so_library *l, so_str key) {
    u32 k = so_text_known(l, key);
    if (k) for (u32 at = 0, p; (p = so_map_next(&l->map[MAP_PART], so_mix(k, 1), &at));) if (part(l, p)->key == k && part(l, p)->flags & P_SERVER) return p;
    return 0;
}
u32 so_track_with_key(const so_library *l, so_str key) {
    for (u32 at = 0, t; (t = so_map_next(&l->map[MAP_KEY], so_hash_of(key), &at));) if (so_str_same(text_of(l, track(l, t)->key), key)) return t;
    return 0;
}
u32 so_row_waiting(const so_library *l, so_str key) {
    u64 hash = so_hash(key.at, key.size, 0);
    u32 found = 0;
    for (u32 at = 0, t; (t = so_map_next(&l->map[MAP_KEY], (u32)hash, &at));) if (so_waits(l, t) && so_waits_for(l, t) == hash) {
        if (found) return 0;
        found = t;
    }
    return found;
}

bool so_library_cover(so_library *l, sotto_id cover, so_cover_from *out) {
    if (!so_visible(l, SOTTO_TRACK, cover) || !track(l, cover)->cover) return false;
    const so_track *t = track(l, cover);
    bool inside = t->flags & T_COVER_INSIDE;
    so_str key = text_of(l, inside ? t->key : t->cover);
    // The stamp of a file covers the picture inside it too: see scan.h.
    *out = (so_cover_from){ key.at, inside, so_hash(key.at, inside ? 0 : key.size, (u64)more(l, cover)->stamp << 32 | (inside ? more(l, cover)->size : 0)) };
    return true;
}

u32 so_library_covers_changed(so_library *l, sotto_id *out, u32 room) {
    u32 n = l->pictures.count;
    bool all = l->pictures_lost || n > room;
    if (n && !all) memcpy(out, l->pictures.at, n * sizeof *out);
    l->pictures.count = 0;
    l->pictures_lost = false;
    return all ? UINT32_MAX : n;
}

so_gain so_library_gain(so_library *l, sotto_id t) {
    const so_more *m = more(l, so_visible(l, SOTTO_TRACK, t));
    float none = __builtin_nanf("");
    if (!so_visible(l, SOTTO_TRACK, t)) return (so_gain){ none, none, none, none };
    return (so_gain){ m->track_gain == INT16_MIN ? none : m->track_gain / 100.0f, m->track_peak == UINT16_MAX ? none : m->track_peak / 16384.0f,
        m->album_gain == INT16_MIN ? none : m->album_gain / 100.0f, m->album_peak == UINT16_MAX ? none : m->album_peak / 16384.0f };
}
