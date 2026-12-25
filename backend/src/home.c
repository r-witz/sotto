// Chooses what the home page shows, the tiles of the search page, the most played tracks, and what is similar to an
// album or an artist. It only uses the library in memory: no network, no waiting.
//
//   Added      the newest albums. An album is as new as its first track, so one more track does not bring it back. When
//              many were added on one day, artists take turns, so that forty records of one band do not hide the other
//              five.
//   Unplayed   albums of which no track was played, sorted by how much their artist and their family of genres are
//              played, and by a chance that changes once a day: the page stays the same all day and is another one
//              tomorrow. It is empty before the first play, when everything is unplayed.
//   Forgotten  albums that were played several times, but not for long. How long depends on how far back the plays go:
//              a third of that, 14 to 90 days.
//   Playlists  those played last, then the newest.
//   Artists    those with the most music, for the first day, while there is nothing in Recent.
//
// No section shows what is pinned, and no album is shown while it plays, or twice when the library has two copies.
// Unplayed and Forgotten leave out what is in Added, and show one album of each artist before a second one; Added shows
// two before a third.
#include "library_data.h"
#include <math.h>

#define TILES 24
typedef struct so_tiles {
    u32 epoch, count[2];
    sotto_tile tile[2][TILES];       // genres: those with the most albums first; decades: the newest first
    u32 (*token)[4], tokens, room;   // for each row of GENRES, the hashes of its first four names
} so_tiles;

static sotto_id newest_year(void) { return (sotto_id)(1970 + so_date() / 31556952 + 1); }

// ---- The best of many ----
typedef struct so_best { u32 id; float score; } so_best;
typedef struct so_heap { so_best *at; u32 count, room, order; const so_library *l; } so_heap; // the worst in front; l: equal ones by this order, else by id
static bool worse(const so_heap *h, so_best a, so_best b) {
    return a.score != b.score ? a.score < b.score : h->l ? so_compare(h->l, h->order, a.id, b.id) > 0 : a.id > b.id;
}
static void sift(so_heap *h, u32 count, u32 i) {
    so_best *at = h->at;
    so_best x = at[i];
    for (u32 c; (c = i * 2 + 1) < count; i = c) {
        if (c + 1 < count && worse(h, at[c + 1], at[c])) c++;
        if (!worse(h, at[c], x)) break;
        at[i] = at[c];
    }
    at[i] = x;
}
static void offer(so_heap *h, u32 id, float score) {
    so_best x = { id, score };
    if (h->count < h->room) {
        u32 i = h->count++;
        for (; i && worse(h, x, h->at[(i - 1) / 2]); i = (i - 1) / 2) h->at[i] = h->at[(i - 1) / 2];
        h->at[i] = x;
    } else if (h->room && worse(h, h->at[0], x)) { h->at[0] = x; sift(h, h->count, 0); }
}
static void put_in_order(so_heap *h) { // the best in front
    for (u32 n = h->count; n > 1; n--) { so_best x = h->at[0]; h->at[0] = h->at[n - 1]; h->at[n - 1] = x; sift(h, n - 1, 0); }
}
static float chance(u32 sign, u32 seed) { return (float)(so_mix(sign, seed) >> 8) / 16777216.0f; } // 0 to 1

// ---- Choosing ----
static inline u32 *ids_of(sotto_list *x) { return (u32 *)(uintptr_t)x->ids; }
static bool in_list(const so_library *l, u32 list, u32 kind, u32 id) { // for short lists only
    for (u32 i = 0; i < l->lists[list].count; i++) {
        const so_entry *e = &l->lists[list].entry[i];
        if (!e->dead && e->kind == kind && so_visible(l, kind, e->id) == id) return true;
    }
    return false;
}
static bool same_words(const so_library *l, u32 a, u32 b) { return a == b || (!strcasecmp(text(l, a), text(l, b))); }
static bool same_album(const so_library *l, u32 a, u32 b) {
    return a == b || (album(l, a)->artist_id == album(l, b)->artist_id && album(l, a)->start == album(l, b)->start
        && same_words(l, album(l, a)->title, album(l, b)->title));
}
static bool taken(const so_library *l, const sotto_list *x, u32 a) {
    for (u32 i = 0; x && i < x->count; i++) if (same_album(l, x->ids[i], a)) return true;
    return false;
}
// Takes albums from the best to the worst: first at most each of one artist, then the others, if there is still room.
static void choose(const so_library *l, sotto_list *x, const so_best *from, u32 count, u32 limit, u32 each, const sotto_list *not_these) {
    for (u32 round = 0; round < 2 && x->count < limit; round++) for (u32 i = 0; i < count && x->count < limit; i++) {
        u32 a = from[i].id, same = 0;
        for (u32 k = 0; k < x->count && album(l, a)->artist_id; k++) same += album(l, x->ids[k])->artist_id == album(l, a)->artist_id;
        if ((!round && same >= each) || taken(l, x, a) || taken(l, not_these, a)) continue;
        ids_of(x)[x->count++] = a;
    }
}
static u32 right_limit(u32 limit, u32 usual) { return limit ? SO_MIN(limit, 200u) : usual; }

// ---- Home ----
typedef struct so_page { so_library *l; u32 limit, playing, day; i64 now; } so_page;
static bool on_page(const so_page *p, u32 a) {
    return album(p->l, a)->flags & B_LISTED && so_album_shown(p->l, a) && a != p->playing && !in_list(p->l, L_PINS, SOTTO_ALBUM, a);
}

static sotto_list *added(const so_page *p) {
    const so_library *l = p->l;
    const so_order *o = &l->order[ALBUM_ADDED];
    u32 room = p->limit * 8 + 64, n = 0;
    sotto_list *x = so_list_new(SOTTO_ALBUM, p->limit, false);
    so_best *from = so_alloc(room, sizeof *from);
    u32 start = 0;
    for (u32 r = 0; from && x && r < o->runs && n < room; r++) for (u32 i = 0; i < o->run[r].count && n < room; i++) {
        u32 a = ((const u32 *)(const void *)o->run[r].ids.at)[i], turn = 0;
        if (!on_page(p, a)) continue;
        if (n && album(l, from[start].id)->added - album(l, a)->added > 86400) start = n; // a day begins with its newest album
        // How many albums of this artist came before it on this day?
        for (u32 k = start, who = album(l, a)->artist_id; who && k < n; k++) turn += album(l, from[k].id)->artist_id == who;
        from[n++] = (so_best){ a, (float)turn };
    }
    // Sorts each day by turns; albums with the same turn keep their order. An insertion sort is enough: the list is
    // nearly in order, and days are short or by one artist.
    if (from && x) {
        start = 0;
        for (u32 i = 0; i < n; i++) {
            if (album(l, from[start].id)->added - album(l, from[i].id)->added > 86400) start = i;
            so_best b = from[i];
            u32 k = i;
            for (; k > start && from[k - 1].score > b.score; k--) from[k] = from[k - 1];
            from[k] = b;
        }
        choose(l, x, from, n, p->limit, 2, NULL);
    }
    so_free(from);
    return x;
}

static sotto_list *from_scores(const so_page *p, so_heap *h, sotto_list *not_these) {
    sotto_list *x = so_list_new(SOTTO_ALBUM, p->limit, false);
    put_in_order(h);
    if (x && h->at) choose(p->l, x, h->at, h->count, p->limit, 1, not_these);
    so_free(h->at);
    so_free(not_these);
    return x;
}
static so_heap heap_for(const so_library *l, u32 limit) { // of albums
    so_heap h = { so_alloc(limit * 6 + 64, sizeof(so_best)), 0, limit * 6 + 64, ALBUM_ARTIST, l };
    if (!h.at) h.room = 0;
    return h;
}

static sotto_list *unplayed(const so_page *p) {
    so_library *l = p->l;
    float family_plays[SO_FAMILIES] = { 0 }, all = 0;
    u32 count = so_count(l, ALBUMS), *plays = so_work(l, so_count(l, ARTISTS));
    if (!plays) return NULL;
    memset(plays, 0, so_count(l, ARTISTS) * 4);
    for (u32 a = 1; a < count; a++) {
        const so_album *b = album(l, a);
        if (!b->tracks) continue;
        u32 heard = SO_MIN(b->plays, 1000000u) + b->likes * 5;
        if (!heard) continue;
        if (b->artist_id) plays[b->artist_id] = SO_MIN(plays[b->artist_id] + heard, 1000000000u);
        all += (float)b->plays;
        for (u32 k = 0; k < SO_FAMILIES; k++) if (b->families >> k & 1) family_plays[k] += (float)heard;
    }
    float most = 0;
    for (u32 k = 0; k < SO_FAMILIES; k++) most = SO_MAX(most, family_plays[k]);
    if (all < 1) return so_list_new(SOTTO_ALBUM, 0, false);
    so_heap h = heap_for(l, p->limit);
    for (u32 a = 1; a < count; a++) {
        const so_album *b = album(l, a);
        if (b->plays || !(b->flags & B_LISTED) || !so_album_shown(l, a)) continue;
        float taste = 0, who = b->artist_id ? log2f(1 + (float)plays[b->artist_id]) / 8 : 0;
        for (u32 k = 0; k < SO_FAMILIES && most > 0; k++) if (b->families >> k & 1) taste = SO_MAX(taste, family_plays[k] / most);
        // Singles come after albums. Chance weighs as much as a favourite family of genres, so about a third of the
        // page is a surprise.
        float score = SO_MIN(who, 1.0f) + taste + chance(b->sign, p->day) * 1.2f - (b->tracks < 4 ? 0.5f : 0);
        if (h.count == h.room && score <= h.at[0].score) continue;
        if (on_page(p, a)) offer(&h, a, score);
    }
    return from_scores(p, &h, added(p));
}

static sotto_list *forgotten(const so_page *p) {
    so_library *l = p->l;
    u32 count = so_count(l, ALBUMS), first = UINT32_MAX;
    for (u32 a = 1; a < count; a++) if (album(l, a)->last && album(l, a)->tracks) first = SO_MIN(first, album(l, a)->last);
    i64 back = p->now - (i64)first, day = 86400;
    if (first == UINT32_MAX || back < 14 * day) return so_list_new(SOTTO_ALBUM, 0, false);
    i64 rest = SO_MIN(SO_MAX(back / 3, 14 * day), 90 * day);
    so_heap h = heap_for(l, p->limit);
    for (u32 a = 1; a < count; a++) {
        const so_album *b = album(l, a);
        if (!b->last || !(b->flags & B_LISTED) || p->now - (i64)b->last < rest || !so_album_shown(l, a)) continue;
        // "Several times" means as many plays as the album has tracks, but at least three, or ten plays. One song in
        // passing is nothing to come back to.
        if (b->plays < SO_MAX(b->tracks, 3) && b->plays < 10) continue;
        float often = (float)b->plays / (float)b->tracks,
            score = log2f(1 + often) + (b->likes || b->flags & B_LIKED ? 0.7f : 0) + SO_MIN((float)(p->now - (i64)b->last) / (float)rest,
                4.0f) * 0.25f + chance(b->sign, p->day);
        if (h.count == h.room && score <= h.at[0].score) continue;
        if (on_page(p, a)) offer(&h, a, score);
    }
    return from_scores(p, &h, added(p));
}

static sotto_list *playlists(const so_page *p) {
    so_library *l = p->l;
    sotto_list *x = so_list_new(SOTTO_PLAYLIST, p->limit, false);
    const so_list *r = &l->lists[L_RECENT];
    for (u32 round = 0; x && round < 2; round++) for (u32 i = round ? l->list_count : r->count; i-- > 0 && x->count < p->limit;) {
        u32 id = round ? i : r->entry[i].id, k = 0;
        if (round ? i < L_FIRST && i != L_LIKED : r->entry[i].dead || r->entry[i].kind != SOTTO_PLAYLIST) continue;
        if (!so_visible(l, SOTTO_PLAYLIST, id) || (id == L_LIKED && !l->lists[id].live) || in_list(l, L_PINS, SOTTO_PLAYLIST, id)) continue;
        while (k < x->count && x->ids[k] != id) k++;
        if (k == x->count) ids_of(x)[x->count++] = id;
    }
    return x;
}

static sotto_list *first_artists(const so_page *p) {
    const so_library *l = p->l;
    const so_list *r = &l->lists[L_RECENT];
    sotto_list *x = so_list_new(SOTTO_ARTIST, p->limit, false);
    const so_order *o = &l->order[ARTIST_COUNT];
    for (u32 i = 0; i < r->count; i++) if (!r->entry[i].dead && so_visible(l, r->entry[i].kind, r->entry[i].id)) return x;
    for (u32 k = 0; x && k < o->runs; k++) for (u32 i = 0; i < o->run[k].count && x->count < p->limit; i++) {
        u32 a = ((const u32 *)(const void *)o->run[k].ids.at)[i];
        if (!in_list(l, L_PINS, SOTTO_ARTIST, a)) ids_of(x)[x->count++] = a;
    }
    return x;
}

sotto_list *so_library_home(so_library *l, u32 section, u32 limit, sotto_id playing_album) {
    so_settle(l);
    so_page p = { l, right_limit(limit, 20), so_album_now(l, playing_album), 0, so_date() };
    p.day = (u32)(p.now / 86400);
    switch (section) {
    case SOTTO_HOME_ADDED: return added(&p);
    case SOTTO_HOME_PLAYLISTS: return playlists(&p);
    case SOTTO_HOME_UNPLAYED: return unplayed(&p);
    case SOTTO_HOME_FORGOTTEN: return forgotten(&p);
    case SOTTO_HOME_ARTISTS: return first_artists(&p);
    default: return so_list_new(SOTTO_ALBUM, 0, false);
    }
}

sotto_list *so_list_entries(so_library *l, u32 list, bool last_first, u32 limit) {
    const so_list *s = &l->lists[list];
    u32 room = SO_MIN(limit, s->live);
    sotto_list *x = so_list_new(SOTTO_NOTHING, room, true);
    for (u32 i = 0; x && i < s->count && x->count < room; i++) {
        const so_entry *e = &s->entry[last_first ? s->count - 1 - i : i];
        u32 id = e->dead ? 0 : so_visible(l, e->kind, e->id), k = 0;
        while (k < x->count && (x->ids[k] != id || x->kinds[k] != e->kind)) k++;
        if (!id || k < x->count) continue; // two albums that became one
        ((u8 *)(uintptr_t)x->kinds)[k] = e->kind;
        ids_of(x)[x->count++] = id;
    }
    return x;
}
sotto_list *so_library_pins(so_library *l) { so_settle(l); return so_list_entries(l, L_PINS, false, SOTTO_MOST_PINS); }
sotto_list *so_library_recent(so_library *l, u32 limit) {
    so_settle(l);
    sotto_list *x = so_list_entries(l, L_RECENT, true, 200);
    u32 n = 0;
    for (u32 i = 0; x && i < x->count && n < right_limit(limit, 20); i++) if (!in_list(l, L_PINS, x->kinds[i], x->ids[i])) {
        ((u8 *)(uintptr_t)x->kinds)[n] = x->kinds[i];
        ids_of(x)[n++] = x->ids[i];
    }
    if (x) x->count = n;
    return x;
}

// ---- Tiles ----
const char *so_tile_name(u32 kind, u32 id) {
    static const char *const decades[TILES] = { "", "1970s", "1980s", "1990s", "2000s", "2010s", "2020s", "2030s", "2040s", "2050s", "2060s", "2070s", "2080s",
        "2090s", "2100s", "2110s", "2120s", "2130s", "2140s", "2150s", "2160s", "2170s", "2180s", "2190s" };
    return kind == SOTTO_GENRE ? so_family_name[id] : id < 1970 ? "" : decades[SO_MIN((id - 1960) / 10, TILES - 1u)];
}
static so_tiles *tiles_of(so_library *l) {
    if (!l->tiles && !(l->tiles = so_alloc(1, sizeof(so_tiles)))) return NULL;
    so_tiles *s = l->tiles;
    if (s->epoch == l->epoch + 1) return s;
    enum { BEST = 12 };
    so_best room[2][TILES][BEST];
    so_heap best[2][TILES];
    u32 count = so_count(l, ALBUMS), albums[2][TILES] = { { 0 } }, last = newest_year();
    for (u32 k = 0; k < 2; k++) for (u32 i = 0; i < TILES; i++) best[k][i] = (so_heap){ room[k][i], 0, BEST, ALBUM_ARTIST, l };
    for (u32 a = 1; a < count; a++) {
        const so_album *b = album(l, a);
        if (!(b->flags & B_LISTED) || !so_album_shown(l, a)) continue;
        // The cover comes from an album that is played and liked, preferably one of this family only. Plays count in
        // steps, so that the cover does not change at every play.
        u32 of = (u32)__builtin_popcount(b->families), often = b->plays / b->tracks;
        float liked = (float)(often ? 32 - __builtin_clz(often) : 0) + (b->likes || b->flags & B_LIKED ? 2 : 0) + chance(b->sign, 1);
        for (u32 f = b->families; f; f &= f - 1) {
            u32 k = (u32)__builtin_ctz(f);
            albums[0][k]++;
            if (b->cover) offer(&best[0][k], a, liked + (of == 1 ? 1.5f : 0));
        }
        u32 decade = so_decade(b->year), k = decade < 1970 ? 0 : (decade - 1960) / 10;
        if (!decade || b->year > last || k >= TILES) continue;
        albums[1][k]++;
        if (b->cover) offer(&best[1][k], a, liked);
    }
    memset(s->count, 0, sizeof s->count);
    for (u32 kind = 0; kind < 2; kind++) for (u32 i = 0; i < TILES; i++) {
        u32 k = kind ? TILES - 1 - i : i, at = s->count[kind];
        if (!albums[kind][k]) continue;
        while (!kind && at && s->tile[0][at - 1].albums < albums[0][k]) { s->tile[0][at] = s->tile[0][at - 1]; at--; }
        s->tile[kind][at] = (sotto_tile){ .kind = kind ? SOTTO_DECADE : SOTTO_GENRE, .id = kind ? (k ? 1960 + k * 10 : 1) : k + 1, .albums = albums[kind][k] };
        s->count[kind]++;
        put_in_order(&best[kind][k]);
    }
    // Each tile gets a different cover, and different artists when there are enough. The smallest tiles choose first,
    // because they have the least to choose from.
    u32 used[2 * TILES], n = 0;
    for (u32 kind = 0; kind < 2; kind++) for (u32 left = s->count[kind]; left--;) {
        sotto_tile *smallest = NULL;
        for (u32 i = 0; i < s->count[kind]; i++) if (!s->tile[kind][i].name && (!smallest || s->tile[kind][i].albums < smallest->albums))
            smallest = &s->tile[kind][i];
        u32 k = kind ? (smallest->id == 1 ? 0 : (smallest->id - 1960) / 10) : smallest->id - 1, take = 0;
        const so_heap *h = &best[kind][k];
        for (u32 round = 0; round < 3 && !take; round++) for (u32 i = 0; i < h->count && !take; i++) {
            bool other = true;
            for (u32 u = 0; u < n && round < 2; u++)
                other &= used[u] != h->at[i].id
                    && (round || !album(l, h->at[i].id)->artist_id || album(l, used[u])->artist_id != album(l, h->at[i].id)->artist_id);
            if (other) take = h->at[i].id;
        }
        if (take) used[n++] = take;
        smallest->cover = album(l, take)->cover;
        smallest->name = so_tile_name(smallest->kind, smallest->id);
    }
    s->epoch = l->epoch + 1;
    return s;
}
sotto_list *so_list_tiles(so_library *l, u32 kind) {
    const so_tiles *s = tiles_of(l);
    u32 k = kind == SOTTO_DECADE, n = s ? s->count[k] : 0;
    sotto_list *x = s ? so_list_new(kind, n, false) : NULL;
    for (u32 i = 0; x && i < n; i++) ids_of(x)[x->count++] = s->tile[k][i].id;
    return x;
}
u32 so_library_tiles(so_library *l, u32 kind, const sotto_id *ids, u32 count, sotto_tile *out) {
    so_settle(l);
    const so_tiles *s = tiles_of(l);
    u32 k = kind == SOTTO_DECADE, found = 0;
    for (u32 i = 0; i < count; i++) {
        out[i] = (sotto_tile){ .name = "" };
        for (u32 j = 0; s && (k || kind == SOTTO_GENRE) && j < s->count[k]; j++) if (s->tile[k][j].id == ids[i]) { out[i] = s->tile[k][j]; found++; }
    }
    return found;
}
void so_tiles_free(so_tiles *s) { if (s) so_free(s->token); so_free(s); }

// ---- Most played ----
static bool same_song(const so_library *l, u32 a, u32 b) { // such as one on the album and one on the greatest hits
    const so_track *x = track(l, a), *y = track(l, b);
    return x->name == y->name && more(l, a)->start == more(l, b)->start && (x->length > y->length ? x->length - y->length : y->length - x->length) <= 5000
        && same_words(l, x->title, y->title);
}
// The tracks that were played or liked, the most first, then the others in the order of the list. Equal ones keep that
// order too.
sotto_list *so_library_most_played(so_library *l, sotto_id artist_id, u32 limit) {
    so_settle(l);
    limit = right_limit(limit, 5);
    sotto_list *all = NULL, *x = so_list_new(SOTTO_TRACK, limit, false);
    // There is room for copies of a song on other albums. For all music, the rows are read as they lie in memory; for
    // an artist, in the order of the list.
    so_heap h = { so_alloc(limit * 3 + 16, sizeof(so_best)), 0, limit * 3 + 16, TRACK_ADDED, artist_id ? NULL : l };
    if (artist_id) all = so_library_list(l, SOTTO_TRACK, SOTTO_ARTIST, artist_id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    if (!x || !h.at || (artist_id && !all)) { so_free(x); x = NULL; goto end; }
    for (u32 i = artist_id ? 0 : 1; i < (artist_id ? all->count : so_count(l, TRACKS)); i++) {
        const so_track *t = track(l, artist_id ? all->ids[i] : i);
        // Up to 8 million plays, a float can still hold the half that a like adds.
        if (t->part && !(t->flags & T_GONE) && (t->plays || t->flags & T_LIKED))
            offer(&h, i, (float)SO_MIN(t->plays, 8000000u) + (t->flags & T_LIKED ? 0.5f : 0));
    }
    put_in_order(&h);
    bool full = h.count == h.room;
    for (u32 round = 0; round < 2 && x->count < limit; round++) {
        if (round && (full || (!all && !(all = so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_ADDED, SOTTO_FILTER_NONE, ""))))) break;
        for (u32 i = 0, tried = 0; i < (round ? all->count : h.count) && x->count < limit && tried < h.room; i++) {
            u32 t = round ? all->ids[i] : artist_id ? all->ids[h.at[i].id] : h.at[i].id, k = 0;
            if (round && (track(l, t)->plays || track(l, t)->flags & T_LIKED)) continue;
            tried += round;
            while (k < x->count && !same_song(l, x->ids[k], t)) k++;
            if (k == x->count) ids_of(x)[x->count++] = t;
        }
    }
end:
    so_free(h.at);
    so_free(all);
    return x;
}

// ---- Similar albums and artists ----
// Two albums are similar when they share names of genres. A name counts more the fewer albums have it: "Slowcore" says
// much, "Rock" little. The family of genres and the years count too; for albums also the label, and for artists the
// tracks they made together.
static bool tokens_for(so_library *l, so_tiles *s) {
    u32 count = so_count(l, GENRES);
    if (!so_reserve(&s->token, &s->room, count)) return false;
    for (; s->tokens < count; s->tokens++) {
        so_str g = text_of(l, genres(l, s->tokens)->text);
        u32 *to = s->token[s->tokens], n = 0;
        memset(to, 0, sizeof *s->token);
        for (u32 i = 0; i < g.size && n < 4;) {
            char room[SO_FOLD_ROOM(200)];
            u32 end = i;
            while (end < g.size && !strchr("\x1f;/,|", g.at[end])) end++;
            u32 size = so_text_fold((so_str){ g.at + i, SO_MIN(end - i, 200u) }, room, sizeof room, NULL);
            if (size) to[n++] = so_hash_of((so_str){ room, size }) | 1;
            i = end + 1;
        }
    }
    return true;
}
// For each row of GENRES, how similar it is to the wanted names, 0 to about 1. The result lies in the memory of
// so_work, so it must be read before that is used again.
static float *likeness(so_library *l, const u32 *wanted, const float *weight, u32 wants) {
    so_tiles *s = l->tiles ? l->tiles : tiles_of(l);
    u32 count = so_count(l, GENRES), albums = 1;
    if (!s || !tokens_for(l, s)) return NULL;
    u32 *work = so_work(l, (u64)count * 2);
    if (!work) return NULL;
    float *like = (float *)(void *)(work + count), rare[64];
    memset(work, 0, (size_t)count * 8);
    for (u32 a = 1; a < so_count(l, ALBUMS); a++) if (album(l, a)->tracks) { work[album(l, a)->genres]++; albums++; }
    float whole = 0;
    for (u32 w = 0; w < wants; w++) {
        u32 with = 0;
        for (u32 g = 1; g < count; g++) for (u32 k = 0; k < 4; k++) if (s->token[g][k] == wanted[w]) { with += work[g]; break; }
        rare[w] = weight[w] * log2f((float)(albums + 2) / (float)(with + 1));
        whole += rare[w];
    }
    if (whole <= 0) return like;
    for (u32 g = 1; g < count; g++) {
        u32 names = 0;
        for (u32 k = 0; k < 4 && s->token[g][k]; k++, names++) for (u32 w = 0; w < wants; w++) if (s->token[g][k] == wanted[w]) like[g] += rare[w];
        like[g] /= whole * (0.7f + 0.3f * (float)names); // an album with many genres is a little like everything
    }
    return like;
}
static float near_in_time(u32 a, u32 b) { return a && b ? 1 / (1 + (float)(a > b ? a - b : b - a) / 6) : 0.2f; }

static sotto_list *similar_albums(so_library *l, u32 id, u32 limit) {
    const so_album *me = album(l, id);
    so_tiles *s = tiles_of(l);
    sotto_list *x = so_list_new(SOTTO_ALBUM, limit, false);
    if (!s || !x || !tokens_for(l, s)) { so_free(x); return NULL; }
    if (!me->genres && !me->families) return x;
    const float one[4] = { 1, 0.8f, 0.6f, 0.5f };
    u32 wants = 0;
    while (wants < 4 && s->token[me->genres][wants]) wants++;
    const float *like = likeness(l, s->token[me->genres], one, wants);
    so_heap h = heap_for(l, limit);
    for (u32 a = 1; like && a < so_count(l, ALBUMS); a++) {
        const so_album *b = album(l, a);
        if (!(b->flags & B_LISTED) || a == id || (me->artist_id && b->artist_id == me->artist_id) || !so_album_shown(l, a)) continue;
        float score = like[b->genres] + (b->families & me->families ? 0.25f : 0);
        if (score <= 0) continue;
        score += 0.35f * near_in_time(me->year, b->year) + (b->label && b->label == me->label ? 0.2f : 0) + (b->plays || b->likes ? 0.05f
            : 0) + chance(b->sign, me->sign) * 0.05f;
        offer(&h, a, score);
    }
    put_in_order(&h);
    if (h.at) choose(l, x, h.at, h.count, limit, 1, NULL);
    so_free(h.at);
    return x;
}

static sotto_list *similar_artists(so_library *l, u32 id, u32 limit) {
    so_tiles *s = tiles_of(l);
    u32 count = so_count(l, ARTISTS), wanted[64], wants = 0, families = 0, years = 0, with_year = 0;
    float weight[64];
    sotto_list *x = so_list_new(SOTTO_ARTIST, limit, false);
    float *score = so_alloc(count, sizeof *score), *time = so_alloc(count, sizeof *time);
    so_heap h = { so_alloc(limit, sizeof(so_best)), 0, limit, ARTIST_NAME, l };
    if (!s || !x || !score || !time || !h.at || !tokens_for(l, s)) { so_free(x); x = NULL; goto end; }
    for (u32 b = artist(l, id)->first; b; b = album(l, b)->artist_next) {
        families |= album(l, b)->families;
        if (album(l, b)->year) { years += album(l, b)->year; with_year++; }
        for (u32 k = 0; k < 4 && s->token[album(l, b)->genres][k]; k++) {
            static const float place[4] = { 60, 46, 38, 32 }; // whole numbers, and names in one order: the sums are the same whatever came first
            u32 t = s->token[album(l, b)->genres][k], i = 0;
            while (i < wants && wanted[i] < t) i++;
            if (i == wants || wanted[i] != t) {
                if (wants == SO_LEN(wanted)) continue;
                memmove(wanted + i + 1, wanted + i, (wants - i) * sizeof *wanted);
                memmove(weight + i + 1, weight + i, (wants++ - i) * sizeof *weight);
                wanted[i] = t;
                weight[i] = 0;
            }
            weight[i] += place[k];
        }
    }
    years = with_year ? years / with_year : 0;
    const float *like = likeness(l, wanted, weight, wants);
    if (!like) { so_free(x); x = NULL; goto end; }
    for (u32 b = 1; b < so_count(l, ALBUMS); b++) { // of each artist, the best album counts
        const so_album *c = album(l, b);
        if (!c->tracks || !c->artist_id || c->artist_id == id) continue;
        float v = like[c->genres] + (c->families & families ? 0.25f : 0);
        if (v <= 0) continue;
        score[c->artist_id] = SO_MAX(score[c->artist_id], v);
        time[c->artist_id] = SO_MAX(time[c->artist_id], near_in_time(years, c->year));
    }
    for (u32 a = 1; a < count; a++) if (score[a] > 0) score[a] += 0.35f * time[a];
    // Artists who are on the same tracks. One track counts little; many tracks count up to as much as the same genres.
    u32 looked = 0;
    for (u32 m = artist(l, id)->names; m; m = name(l, m)->artist_next) for (u32 kind = 0; kind < 2; kind++)
        for (u32 e = kind ? name(l, m)->credits : name(l, m)->first; e && looked < 50000; looked++) {
            u32 t = kind ? credit(l, e)->track : e;
            if (so_there(l, t)) {
                u32 other = so_track_artist(l, t);
                if (other != id) score[other] += SO_MAX(0.3f - score[other] * 0.1f, 0.02f);
                for (u32 c = track(l, t)->credits; c; c = credit(l, c)->next) if ((other = name(l, credit(l, c)->name)->artist) != id)
                    score[other] += SO_MAX(0.3f - score[other] * 0.1f, 0.02f);
            }
            e = kind ? credit(l, e)->name_next : more(l, e)->name_next;
        }
    for (u32 a = 1; a < count; a++) if (score[a] > 0 && artist(l, a)->flags & A_LISTED)
        offer(&h, a, score[a] + chance(artist(l, a)->sign, artist(l, id)->sign) * 0.05f);
    put_in_order(&h);
    for (u32 i = 0; i < h.count; i++) ids_of(x)[x->count++] = h.at[i].id;
end:
    so_free(score);
    so_free(time);
    so_free(h.at);
    return x;
}

sotto_list *so_library_similar(so_library *l, u32 kind, sotto_id id, u32 limit) {
    so_settle(l);
    limit = right_limit(limit, 12);
    id = so_visible(l, kind, id);
    if (kind == SOTTO_ALBUM && id) return similar_albums(l, id, limit);
    if (kind == SOTTO_ARTIST && id) return similar_artists(l, id, limit);
    return so_list_new(kind, 0, false);
}
