// Opens a library: from a snapshot with rows of this version or an older one, or rebuilt from the plain sections that
// every version can read. library_records.c explains how a library is saved.
#include "library_save.h"

// ---- Rows of older versions ----
// Every later version must open a library with its music, not only with what the user made. So when a row changes:
//   1. Keep the old struct here under its format number, like so_more_3, with a function that turns an old row into the
//      next form.
//   2. Add a line to steps_: the old format, its THE_LAYOUT, the table and the row size. Then raise FORMAT. A row goes
//      through all steps from its own format on.
//   3. For a new map or order, or a longer so_meta, make load_snapshot create what an old snapshot lacks. There are no
//      steps for other values of SO_ROWS or SO_SHARDS.
//   4. Run test_library_versions, then "test_library_versions write tests/libraries/v3" with the new code. Folders
//      there are never changed or removed.
// The next snapshot is written at once and has the new rows. The plain sections stay as they are: versions older than
// the library need them.
typedef struct so_more_3 {
    u32 size, stamp, record, mb, label, start, sort_title, lyrics, before, name_next, name_before;
    i16 track_gain, album_gain; u16 track_peak, album_peak;
    u32 file_length;
} so_more_3;
static void more_from_3(void *to, const void *from) { // picture was added; 0 means not known
    _Static_assert(offsetof(so_more, picture) == sizeof(so_more_3), "the rest is the same");
    memcpy(to, from, sizeof(so_more_3));
}
#define LARGEST_ROW 256u
static const struct so_step { u32 format, layout, table, size; void (*turn)(void *to, const void *from); } steps_[] = {
    { 3, 896788464, MORE, sizeof(so_more_3), more_from_3 },
};
static bool known_rows(const so_meta *m) {
    bool known = m->format == FORMAT && m->layout == THE_LAYOUT;
    for (u32 i = 0; i < SO_LEN(steps_); i++) known |= m->format == steps_[i].format && m->layout == steps_[i].layout;
    return known;
}
static const struct so_step *step_of(u32 format_, u32 t, u32 from) { // the first step for this table, from index from on
    for (u32 i = from; i < SO_LEN(steps_); i++) if (steps_[i].table == t && steps_[i].format >= format_) return &steps_[i];
    return NULL;
}
static bool load_old_rows(so_library *l, u32 t, u32 format_, const u8 *from, u32 count, so_piece *out) {
    const struct so_step *first = step_of(format_, t, 0);
    const u32 size = l->table[t].size;
    if (!so_piece_own(l, out, SO_ROWS * size)) return false;
    for (u32 i = 0; i < count; i++) {
        _Alignas(8) u8 row[2][LARGEST_ROW] = { { 0 } };
        u32 at = 0;
        memcpy(row[0], from + (size_t)i * first->size, first->size);
        for (const struct so_step *s = first; s; s = step_of(format_, t, (u32)(s - steps_) + 1), at ^= 1) {
            memset(row[!at], 0, LARGEST_ROW);
            s->turn(row[!at], row[at]);
        }
        memcpy(out->at + (size_t)i * size, row[at], size);
    }
    return true;
}

static bool load_table(so_library *l, u32 t, u32 rows, u32 row_size, u32 format_) {
    so_table *x = &l->table[t];
    const struct so_step *old = step_of(format_, t, 0);
    if (!rows || rows > 1u << 28 || row_size != (old ? old->size : x->size)) return false;
    for (u32 i = 0; i * SO_ROWS < rows; i++) {
        size_t size;
        u32 here = SO_MIN(rows - i * SO_ROWS, SO_ROWS);
        const u8 *at = so_store_section(l->store, SECTION(S_TABLE + t, i), &size);
        if (!at || size != (size_t)here * row_size) return false;
        if (!so_reserve(&x->piece, &x->room, (u64)i + 1)) { l->broken = true; return false; }
        x->piece[x->pieces++] = old ? (so_piece){ 0 } : (so_piece){ (u8 *)(uintptr_t)at, (u32)size, true };
        if (old && !load_old_rows(l, t, format_, at, here, &x->piece[i])) return false;
    }
    x->count = rows;
    for (u32 i = 0; i < x->size; i++) if (((const u8 *)so_row(x, 0))[i]) return false; // row 0 stands for "none"
    return true;
}

static bool load_texts(so_library *l, u32 chunks) {
    so_texts *x = &l->texts;
    if (!chunks || chunks > 65536) return false;
    if (!so_reserve(&x->chunk, &x->room, chunks)) { l->broken = true; return false; }
    while (x->chunks < chunks) {
        size_t size;
        const u8 *at = so_store_section(l->store, SECTION(S_TEXT, x->chunks), &size);
        if (!at || !size || at[size - 1] || (size + 65535) / 65536 > chunks - x->chunks) return false;
        for (size_t i = 0; i < size; i += 65536) x->chunk[x->chunks++] = (so_piece){ (u8 *)(uintptr_t)at + i, i ? 0 : (u32)size, true };
    }
    x->used = 65536; // full: the next text begins a new chunk, unless the last chunk is short
    so_piece *last = &x->chunk[chunks - 1];
    if (last->size && last->size < 65536) {
        u32 used = last->size;
        if (!so_piece_own(l, last, 65536)) return false;
        last->size = x->used = used;
    }
    return !((const char *)x->chunk[0].at)[0];
}

static const u8 table_of_map[MAPS] = { TABLES, TRACKS, PARTS, SETS, FAMILIES, FOLDERS, NAMES, ARTISTS, GENRES, FORMATS };
static inline bool text_right(const so_library *l, u32 t) { return t >> 16 < l->texts.chunks && (t & 0xffff) < l->texts.chunk[t >> 16].size; }
static bool load_map(so_library *l, u32 m) {
    size_t size, at = SO_SHARDS * 8;
    const u8 *all = so_store_section(l->store, SECTION(S_MAP + m, 0), &size);
    if (!all || size < at) return false;
    for (u32 i = 0; i < SO_SHARDS; i++) {
        u32 bytes = so_l32(all + i * 4), count = 0, limit = so_count(l, table_of_map[m] % TABLES);
        if (bytes % 8 || (bytes & (bytes - 1)) || bytes > size - at) return false;
        const u64 *slot = (const u64 *)(const void *)(all + at);
        for (u32 k = 0; k < bytes / 8; k++) if (slot[k]) {
            u32 row = (u32)slot[k];
            if (slot[k] >> 58 != i || !row || (m == MAP_TEXT ? !text_right(l, row) : row >= limit)) return false;
            count++;
        }
        if (count != so_l32(all + (SO_SHARDS + i) * 4) || (bytes && (u64)count * 32 > (u64)bytes * 3)) return false;
        l->map[m].count[i] = count;
        if (bytes) l->map[m].shard[i] = (so_piece){ (u8 *)(uintptr_t)all + at, bytes, true };
        at += bytes;
    }
    return true;
}

static bool load_order(so_library *l, u32 o) {
    size_t size;
    const u8 *at = so_store_section(l->store, SECTION(S_ORDER + o, 0), &size);
    u32 rows = so_count(l, o < ALBUM_ADDED ? TRACKS : o < ARTIST_NAME ? ALBUMS : ARTISTS), n = (u32)(size / 4);
    if (size % 4 || size / 4 >= rows || (size && !at)) return false;
    so_order *x = &l->order[o];
    u32 *in = so_alloc(rows / 32 + 1, 4);
    if (!in) { l->broken = true; return false; }
    bool right = true;
    for (u32 i = 0; i < n && right; i++) { // every id once, and only rows that exist
        u32 id = so_l32(at + (size_t)i * 4);
        right = id && id < rows && !(in[id / 32] >> id % 32 & 1)
            && (o < ALBUM_ADDED ? so_there(l, id) : o < ARTIST_NAME ? album(l, id)->tracks : artist(l, id)->tracks)
            && (o != TRACK_ADDED || (track(l, id)->part < so_count(l, PARTS) && so_is_loose(l, id))); // rows_right() has not run yet
        if (right) in[id / 32] |= 1u << id % 32;
    }
    so_free(in);
    if (!right) return false;
    for (u32 i = 0; i < n; i += SO_RUN / 4 * 3) { // leaves a little room in each run
        u32 here = SO_MIN(n - i, SO_RUN / 4 * 3);
        if (!so_reserve(&x->run, &x->room, (u64)x->runs + 1)) { l->broken = true; return false; }
        x->run[x->runs++] = (so_run){ { (u8 *)(uintptr_t)at + (size_t)i * 4, here * 4, true }, here };
    }
    x->count = n;
    return true;
}

// Checks that every number used as a row or text is valid, and that every chain ends where its owner says.
static bool rows_right(const so_library *l) {
    u32 n[TABLES], there = 0, alone = 0, named = 0, in_parts = 0, in_names = 0, in_albums = 0, credits = 0, in_credits = 0, steps;
    // of_: how many things have an owner. in_ and by_: how many the owners have.
    u32 of_sets = 0, in_sets = 0, in_families = 0, in_folders = 0, in_artists = 0, of_artists = 0, by_artists = 0, of_names = 0;
    for (u32 t = 0; t < TABLES; t++) n[t] = so_count(l, t);
    if (n[TRACKS] != n[MORE] || l->free_credit >= n[CREDITS]) return false;
#define TEXT(t) if (!text_right(l, t)) return false
#define IS(row, TABLE) if ((row) >= n[TABLE]) return false
#define CHAIN(first, next_of, ok) steps = 0; for (u32 i_ = (first); i_; i_ = (next_of), steps++) if (!(ok) || steps > (1u << 28)) return false
    for (u32 i = 1; i < n[TRACKS]; i++) {
        const so_track *t = track(l, i);
        const so_more *m = more(l, i);
        TEXT(t->key); TEXT(t->title); TEXT(t->artist); TEXT(t->cover); TEXT(m->label); TEXT(m->sort_title); TEXT(m->lyrics);
        IS(t->name, NAMES); IS(t->part, PARTS); IS(t->next, TRACKS); IS(t->credits, CREDITS); IS(t->genres, GENRES); IS(t->format, FORMATS);
        IS(m->before, TRACKS); IS(m->name_next, TRACKS); IS(m->name_before, TRACKS);
        if (t->disc >= DISCS) return false;
        if (!t->part || t->flags & T_GONE) continue;
        there++;
        alone += so_is_loose(l, i);
        named += t->name != 0;
        if (t->next && (track(l, t->next)->part != t->part || more(l, t->next)->before != i)) return false;
        if (m->name_next && (track(l, m->name_next)->name != t->name || more(l, m->name_next)->name_before != i)) return false;
    }
    for (u32 i = 1; i < n[PARTS]; i++) {
        const so_part *p = part(l, i);
        TEXT(p->artist); TEXT(p->title); TEXT(p->sort_title); TEXT(p->mb); TEXT(p->key);
        IS(p->set, SETS); IS(p->who, NAMES); IS(p->album, ALBUMS); IS(p->album_next, PARTS); IS(p->set_next, PARTS); IS(p->first, TRACKS); IS(p->last, TRACKS);
        if (!p->set && !p->album) return false;
        of_sets += p->set != 0;
        if (!p->first != !p->count || !p->first != !p->last || p->count > there) return false;
        if (p->first && (track(l, p->first)->part != i || more(l, p->first)->before || track(l, p->last)->next || track(l, p->last)->part != i)) return false;
        CHAIN(p->first, track(l, i_)->next, so_there(l, i_) && steps < p->count);
        if (steps != p->count) return false;
        in_parts += p->count;
        if (p->in_row > 1) return false;
        for (u32 k = 0, t = p->first; p->in_row && k < p->count; k++, t = track(l, t)->next) if (t != p->first + k) return false;
        if (p->set_next && part(l, p->set_next)->set != p->set) return false;
    }
    for (u32 i = 1; i < n[NAMES]; i++) {
        const so_name *m = name(l, i);
        TEXT(m->text); TEXT(m->key); TEXT(m->sort);
        IS(m->artist, ARTISTS); IS(m->artist_next, NAMES); IS(m->first, TRACKS); IS(m->credits, CREDITS);
        // A track counts for its artist, again for the artist of its album, and once for each credit.
        if (m->count > (u64)there * 2 + n[CREDITS]) return false;
        if (!m->artist || (m->first && (track(l, m->first)->name != i || more(l, m->first)->name_before))) return false;
        CHAIN(m->first, more(l, i_)->name_next, so_there(l, i_) && ++in_names <= named);
        CHAIN(m->credits, credit(l, i_)->name_next, i_ < n[CREDITS] && credit(l, i_)->name == i && so_there(l, credit(l, i_)->track)
            && ++in_credits < n[CREDITS]);
    }
    for (u32 i = 1; i < n[CREDITS]; i++) {
        const so_credit *c = credit(l, i);
        IS(c->track, TRACKS); IS(c->name, NAMES); IS(c->next, CREDITS); IS(c->name_next, CREDITS); IS(c->name_before, CREDITS);
        of_names += c->track && so_there(l, c->track);
        if (c->name_next && credit(l, c->name_next)->name_before != i) return false;
        if (c->name_before && credit(l, c->name_before)->name_next != i) return false;
    }
    for (u32 i = 1; i < n[TRACKS]; i++) {
        CHAIN(track(l, i)->credits, credit(l, i_)->next, credit(l, i_)->track == i && credit(l, i_)->name && ++credits < n[CREDITS]);
    }
    CHAIN(l->free_credit, credit(l, i_)->next, !credit(l, i_)->track && ++credits < n[CREDITS]);
    if (credits != n[CREDITS] - 1 || in_credits != of_names) return false;
    for (u32 i = 1; i < n[SETS]; i++) {
        const so_set *s = set(l, i);
        u32 live = 0;
        IS(s->folder, FOLDERS); IS(s->family, FAMILIES); IS(s->first, PARTS); IS(s->family_next, SETS); IS(s->folder_next, SETS);
        if (!s->folder || !s->family) return false;
        CHAIN(s->first, part(l, i_)->set_next, part(l, i_)->set == i && steps < n[PARTS]);
        in_sets += steps;
        for (u32 p = s->first; p; p = part(l, p)->set_next) live += part(l, p)->count > 0;
        if (live != s->live) return false;
    }
    for (u32 i = 1; i < n[FAMILIES]; i++) {
        u32 tracks = 0;
        TEXT(family(l, i)->title); IS(family(l, i)->first, SETS);
        CHAIN(family(l, i)->first, set(l, i_)->family_next, set(l, i_)->family == i && steps < n[SETS]);
        in_families += steps;
        for (u32 s = family(l, i)->first; s; s = set(l, s)->family_next) for (u32 p = set(l, s)->first; p; p = part(l, p)->set_next)
            tracks += part(l, p)->count;
        if (tracks != family(l, i)->tracks || family(l, i)->dirty) return false;
    }
    for (u32 i = 1; i < n[FOLDERS]; i++) {
        u32 live = 0;
        TEXT(folder(l, i)->path); IS(folder(l, i)->first, SETS);
        CHAIN(folder(l, i)->first, set(l, i_)->folder_next, set(l, i_)->folder == i && steps < n[SETS]);
        in_folders += steps;
        for (u32 s = folder(l, i)->first; s; s = set(l, s)->folder_next) live += set(l, s)->live > 0;
        if (live != folder(l, i)->live) return false;
    }
    for (u32 i = 1; i < n[ALBUMS]; i++) IS(album(l, i)->artist_next, ALBUMS);
    for (u32 i = 1; i < n[ARTISTS]; i++) {
        const so_artist *a = artist(l, i);
        if (a->tracks > (u64)there + n[CREDITS] || a->albums > n[ALBUMS]) return false;
        TEXT(a->folded); TEXT(a->key); TEXT(a->sort); TEXT(a->genres);
        IS(a->name, NAMES); IS(a->names, NAMES); IS(a->first, ALBUMS); IS(a->cover, TRACKS); IS(a->into, NAMES);
        CHAIN(a->names, name(l, i_)->artist_next, name(l, i_)->artist == i && steps < n[NAMES]);
        in_artists += steps;
        CHAIN(a->first, album(l, i_)->artist_next, album(l, i_)->artist_id == i && album(l, i_)->tracks && steps < n[ALBUMS]);
        by_artists += steps;
        if (a->first && album(l, a->first)->artist_before) return false;
        if (a->flags & A_DIRTY) return false;
    }
    for (u32 i = 1; i < n[ALBUMS]; i++) {
        const so_album *a = album(l, i);
        TEXT(a->title); TEXT(a->artist); TEXT(a->label); TEXT(a->sort_title); TEXT(a->tie);
        IS(a->who, NAMES); IS(a->genres, GENRES); IS(a->cover, TRACKS); IS(a->first, PARTS); IS(a->artist_id, ARTISTS); IS(a->artist_next, ALBUMS);
        IS(a->artist_before, ALBUMS); IS(a->family, FAMILIES); IS(a->into, PARTS); IS(a->format, FORMATS);
        if (a->artist_next && album(l, a->artist_next)->artist_before != i) return false;
        if (a->families >> SO_FAMILIES) return false;
        of_artists += a->tracks && a->artist_id;
        u32 tracks = 0;
        CHAIN(a->first, part(l, i_)->album_next, part(l, i_)->album == i && steps < n[PARTS] && (tracks += part(l, i_)->count) <= there);
        if (tracks != a->tracks) return false;
        in_albums += tracks;
        if (a->flags & B_DIRTY || a->tracks > there) return false;
    }
    for (u32 i = 1; i < n[GENRES]; i++) {
        TEXT(genres(l, i)->text);
        TEXT(genres(l, i)->first);
        if ((genres(l, i)->families & 0xffff) >> SO_FAMILIES || genres(l, i)->families >> 16 >> SO_FAMILIES) return false;
    }
    if (in_sets != of_sets || in_families != n[SETS] - 1 || in_folders != n[SETS] - 1 || in_artists != n[NAMES] - 1 || by_artists != of_artists) return false;
    return in_parts == there && in_albums == there && in_names == named && l->order[TRACK_ADDED].count == alone && l->order[TRACK_NAME].count == there;
}

static void read_notes(so_library *l, so_bytes b) {
    while (b.at < b.end) { so_str key = so_read_text(&b), value = so_read_text(&b); so_put_note(l, key, value); }
}
static bool load_snapshot(so_library *l, bool damaged, bool *again, bool *old) { // damaged: some sections are missing
    size_t size;
    so_meta m = { 0 };
    const void *meta = so_store_section(l->store, SECTION(S_META, 0), &size);
    if (!meta) return false;
    memcpy(&m, meta, SO_MIN(size, sizeof m));
    if (size != sizeof m || !known_rows(&m) || m.maps != MAPS || m.orders != ORDERS) return false;
    for (u32 t = 0; t < TABLES; t++) if (!load_table(l, t, m.rows[t], m.row_size[t], m.format)) return false;
    if (!load_texts(l, m.chunks)) return false;
    for (u32 i = 0; i < MAPS; i++) if (!load_map(l, i)) return false;
    for (u32 i = 0; i < ORDERS; i++) if (!load_order(l, i)) return false;
    l->free_credit = m.free_credit;
    if (!rows_right(l)) return false;
    for (u32 i = 0; i < 4; i++) { l->section[i] = m.section[i] & 3; l->shown[i] = m.shown[i] != 0; }
    *again = m.derived != DERIVED;
    *old = m.format != FORMAT;
    l->rebuilt = m.rebuilt;
    l->saved_rows = m.rows[TRACKS];
    l->number = m.number;
    l->mine = m.mine;
    l->copied = m.copied;
    const u8 *lists = so_store_section(l->store, SECTION(S_LISTS, 0), &size);
    if (lists) { so_bytes b = { lists, lists + size }; so_read_lists(l, &b); }
    const u8 *notes = so_store_section(l->store, SECTION(S_NOTES, 0), &size);
    if (notes) read_notes(l, (so_bytes){ notes, notes + size });
    // A library is more than its music. What the user made is in other sections too, and in the older file, but nobody
    // would look there if this returned true.
    return (lists && notes) || !damaged;
}

// ---- Rebuilding from the plain sections ----
// over: the copy is applied to a library that already exists and may know other tracks. album: for each album of the
// copy, its row here. taken: a bit for each of these rows that is in use. details: only read what the waiting rows are,
// so that they can be shown while their files are missing.
typedef struct reader { char *room[TEXTS]; u32 size[TEXTS]; so_bytes lists, notes; bool over, details; u32 *album, albums, *taken; } reader;
#define LONGEST_TEXT 32768u
static void put_row(so_library *l, reader *r, u32 t, so_old_row *x) {
    if (r->details) return;
    if (!r->over) { so_put_old_row(l, t, x); return; }
    if (!t || !x->key || t > so_count(l, TRACKS) + MOST_AHEAD || !so_make_rows(l, TRACKS, t + 1)) return;
    if (x->album >= r->albums) x->album = 0;
    // The record with its other key is lost, or comes after the copy.
    if (track(l, t)->part || so_waits(l, t)) so_forget_key(l, t, x->key);
    u32 p = track(l, t)->part, here = p ? part(l, p)->album : so_waits(l, t) ? more(l, t)->record : 0, *now = &r->album[x->album];
    if (x->album && !*now) {
        *now = here && !(here < r->albums && r->taken[here / 32] >> here % 32 & 1) ? here : so_album_free(l, x->album);
        if (*now < r->albums) r->taken[*now / 32] |= 1u << *now % 32;
    }
    x->album = *now;
    if (p || so_waits(l, t)) { // the track is known: only take over what the user did with it
        so_track *a = track_edit(l, t);
        a->plays = x->plays;
        a->last = x->last;
        if (x->length & O_HERE) a->flags |= T_HERE;
        so_album *b = p && x->album && x->album != here ? album_edit(l, x->album) : NULL;
        if (b && !b->votes && !b->tracks) { b->into = p; b->votes = 1; } // the album will be where this track is
        if (b) so_home(l, p, x->album);
        if (!p && x->album && x->album < so_count(l, ALBUMS)) more_edit(l, t)->record = x->album;
    } else so_put_old_row(l, t, x);
}
static void old_track(so_library *l, reader *r, so_bytes b) {
    u32 t = (u32)so_read_number(&b), added = (u32)so_read_number(&b), album_ = (u32)so_read_number(&b), flags = (u32)so_read_number(&b);
    so_str s[TEXTS];
    for (u32 i = 0; i < TEXTS; i++) {
        u64 same = so_read_number(&b);
        so_str rest = so_read_text(&b);
        u32 n = (u32)SO_MIN(same, (u64)r->size[i]), more_ = SO_MIN(rest.size, LONGEST_TEXT - n);
        if (more_) memcpy(r->room[i] + n, rest.at, more_);
        r->size[i] = n + more_;
        const char *zero = r->size[i] ? memchr(r->room[i], 0, r->size[i]) : NULL;
        s[i] = (so_str){ r->room[i], zero ? (u32)(zero - r->room[i]) : r->size[i] };
    }
    u32 n[13];
    for (u32 i = 0; i < SO_LEN(n); i++) n[i] = (u32)so_read_number(&b);
    const float none = __builtin_nanf("");
    so_track_in in = { .key = s[0], .title = s[1], .artist = s[2], .artists = s[3], .album = s[4], .album_artist = s[5], .album_key = s[6], .artist_key = s[7],
        .mb_album = s[8], .sort_album = s[9], .genre = s[10], .cover = s[11], .compilation = flags & F_COMPILATION, .here = flags & F_HERE, .year = n[0],
        .disc = n[1],
        .number = n[2], .length_ms = n[3], .format = { n[4], n[5], n[6], n[7], n[8], (flags & F_LOSSLESS) != 0 }, .size = n[9], .plays = -1, .liked = -1,
        .track_gain = none, .track_peak = none, .album_gain = none, .album_peak = none };
    char none_[6] = { 1 };
    const bool nameless = !in.key.size; // another file has its key now; the track may still be found under a new one
    if (nameless) {
        for (u32 i = 0; i < 5; i++) none_[i + 1] = (char)(0x80 | (t >> 7 * i & 0x7f));
        in.key = (so_str){ none_, sizeof none_ };
    }
    so_old_row row = { .key = so_hash(in.key.at, in.key.size, 0), .added = added, .album = album_, .plays = n[11], .last = n[12],
        .length = (flags & F_HERE ? O_HERE : 0) | (flags & F_LIKED ? O_LIKED : 0), .gain = INT16_MIN };
    put_row(l, r, t, &row); // needed when the section with the rows is lost
    if (!t || t >= so_count(l, TRACKS) || !so_waits(l, t) || so_waits_for(l, t) != row.key || !so_put_track(l, t, &in, added)) return;
    more_edit(l, t)->mb = n[10];
    // The track counts as gone until its file is found, here or under another name. A track downloaded from a server is
    // there: it plays without the server.
    if (nameless || !(flags & F_THERE && flags & F_HERE && in.album_key.size)) so_unlink(l, t);
    if (nameless) { so_map_remove(l, MAP_KEY, so_hash_of(in.key), t); track_edit(l, t)->key = 0; }
}
static void read_part(so_library *l, reader *r, so_bytes all) {
    static const u8 table[3] = { TRACKS, ALBUMS, ARTISTS };
    memset(r->size, 0, sizeof r->size);
    while (all.at < all.end && !l->broken) {
        u64 type = so_read_number(&all);
        so_str record = so_read_text(&all);
        so_bytes b = { (const u8 *)record.at, (const u8 *)record.at + record.size };
        if (r->details && type != K_TRACK) continue;
        switch (type) {
        case K_COUNTS:
            for (u32 k = 0; k < 3; k++) { u64 n = so_read_number(&b); if (n <= so_count(l, table[k]) + MOST_AHEAD) so_make_rows(l, table[k], (u32)n); }
            if (r->over) break;
            l->number = so_read_number(&b);
            l->mine = so_read_number(&b);
            l->copied = so_read_number(&b);
            break;
        case K_HOME:
            for (u32 k = 0; k < 4; k++) l->section[k] = (u8)(so_read_number(&b) & 3);
            for (u32 k = 0; k < 4; k++) l->shown[k] = so_read_number(&b) != 0;
            break;
        case K_ARTIST: {
            u32 a = (u32)so_read_number(&b), now;
            so_str text_ = so_read_text(&b), key = so_read_text(&b);
            if ((now = so_put_name(l, a, text_, key)) && r->over) so_rename_in(l, SOTTO_ARTIST | OVER, a, now);
            break;
        }
        case K_TRACK: old_track(l, r, b); break;
        case K_ROW: {
            u32 t = (u32)so_read_number(&b);
            so_str row = so_read_text(&b);
            so_old_row x;
            if (row.size == sizeof x) { memcpy(&x, row.at, sizeof x); put_row(l, r, t, &x); }
            break;
        }
        case K_LISTS: r->lists = b; break;
        case K_NOTES: r->notes = b; break;
        case K_NOW: { u32 kind = (u32)so_read_number(&b) & 7, old = (u32)so_read_number(&b); so_rename_in(l, kind, old, (u32)so_read_number(&b)); break; }
        default: break;
        }
    }
}
static void read_kept(so_library *l, reader *r) {
    for (u32 i = 0, missing = 0; missing < 64 && !l->broken; i++) {
        size_t size;
        const u8 *at = so_store_section(l->store, SECTION(S_KEPT, i), &size);
        if (!at) { missing++; continue; }
        missing = 0;
        read_part(l, r, (so_bytes){ at, at + size });
    }
}
static void take_lists(so_library *l, reader *r) { // call when the rows are there
    read_notes(l, r->notes);
    if (r->lists.at < r->lists.end) {
        so_read_lists(l, &r->lists);
        for (u32 t = 1; t < so_count(l, TRACKS); t++) if (track(l, t)->flags & T_LIKED) track_edit(l, t)->flags &= (u8)~T_LIKED;
        const so_list *x = &l->lists[L_LIKED];
        for (u32 i = 0; i < x->count; i++) track_edit(l, x->entry[i].id)->flags |= T_LIKED;
    } else for (u32 t = 1; t < so_count(l, TRACKS); t++) if (track(l, t)->flags & T_LIKED) { // the order is lost
        track_edit(l, t)->flags &= (u8)~T_LIKED;
        so_splice(l, L_LIKED, UINT32_MAX, 0, &t, NULL, SOTTO_TRACK, 1, 0);
    }
    for (u32 p = 0; p < L_FIRST; p++) for (u32 i = 0; i < l->lists[p].count; i++) {
        so_entry *e = &l->lists[p].entry[i];
        if (e->kind != SOTTO_TRACK) e->id = so_renamed(l, e->kind, e->id); // the row that took its place
        if (r->over && e->kind == SOTTO_ARTIST) e->id = so_renamed(l, SOTTO_ARTIST | OVER, e->id); // and the row for that one here
        if (r->over && e->kind == SOTTO_ALBUM && e->id < r->albums && r->album[e->id]) e->id = r->album[e->id];
        if (p == L_SAVED && e->id < so_count(l, ALBUMS) && e->id) album_edit(l, e->id)->flags |= B_LIKED;
    }
    l->renamed.count = 0;
}
static reader *reader_new(so_library *l) {
    reader *r = so_alloc(1, sizeof *r);
    for (u32 i = 0; i < TEXTS && r; i++) if (!(r->room[i] = so_alloc(LONGEST_TEXT, 1))) l->broken = true;
    if (!r) l->broken = true;
    return r;
}
static void reader_free(reader *r) {
    for (u32 i = 0; i < TEXTS && r; i++) so_free(r->room[i]);
    if (r) { so_free(r->album); so_free(r->taken); }
    so_free(r);
}
static bool rebuild(so_library *l) { // false: none of these sections are there
    reader *r = reader_new(l);
    size_t size;
    const u8 *at;
    bool any = false;
    if (l->broken) goto end;
    for (u32 i = 0, missing = 0; missing < 64 && !l->broken; i++) {
        if (!(at = so_store_section(l->store, SECTION(S_ROWS, i), &size))) { missing++; continue; }
        missing = 0;
        any = true;
        for (u32 k = 0; k < SO_MIN(size / sizeof(so_old_row), SO_ROWS); k++) {
            so_old_row row;
            memcpy(&row, at + k * sizeof row, sizeof row);
            if (i || k) { so_put_old_row(l, i * SO_ROWS + k, &row); continue; }
            if (row.key != 1) break;
            if (row.added <= so_count(l, TRACKS) + MOST_AHEAD) so_make_rows(l, TRACKS, row.added);
            if (row.album <= so_count(l, ALBUMS) + MOST_AHEAD) so_make_rows(l, ALBUMS, row.album);
            if (row.plays <= so_count(l, ARTISTS) + MOST_AHEAD) so_make_rows(l, ARTISTS, row.plays);
        }
    }
    if ((at = so_store_section(l->store, SECTION(S_LISTS, 1), &size))) for (so_bytes b = { at, at + size }; b.at < b.end;) {
        u32 t = (u32)so_read_number(&b);
        so_str hash = so_read_text(&b);
        so_old_row row = { .gain = INT16_MIN };
        if (hash.size == 8) memcpy(&row.key, hash.at, 8);
        row.album = (u32)so_read_number(&b);
        so_put_old_row(l, t, &row);
    }
    read_kept(l, r);
    if ((at = so_store_section(l->store, SECTION(S_LISTS, 2), &size))) for (so_bytes b = { at, at + size }; b.at < b.end;) {
        u32 a = (u32)so_read_number(&b);
        so_str text_ = so_read_text(&b), key = so_read_text(&b);
        if (a < so_count(l, ARTISTS) + MOST_AHEAD && so_make_rows(l, ARTISTS, a + 1)) so_put_name(l, a, text_, key);
    }
    if ((at = so_store_section(l->store, SECTION(S_LISTS, 0), &size))) r->lists = (so_bytes){ at, at + size };
    if ((at = so_store_section(l->store, SECTION(S_NOTES, 0), &size))) r->notes = (so_bytes){ at, at + size };
    any |= r->lists.at || r->notes.at;
    take_lists(l, r);
end:
    reader_free(r);
    return any;
}

static so_library *new_library(so_store *store, bool saves_albums) {
    static const u32 size[TABLES] = { sizeof(so_track), sizeof(so_more), sizeof(so_part), sizeof(so_set), sizeof(so_family), sizeof(so_folder),
        sizeof(so_name), sizeof(so_credit), sizeof(so_artist), sizeof(so_album), sizeof(so_genres), sizeof(so_format) };
    so_library *l = so_alloc(1, sizeof *l);
    if (!l) return NULL;
    l->store = store;
    l->saves_albums = saves_albums;
    l->opening = true;
    l->hole = UINT64_MAX;
    for (u32 t = 0; t < TABLES; t++) l->table[t].size = size[t];
    for (u32 i = 0; i < 4; i++) { l->section[i] = (u8)i; l->shown[i] = 1; }
    if (!so_new_lists(l)) l->broken = true;
    return l;
}
static void first_rows(so_library *l) { // creates row 0 of every table, and the empty text
    for (u32 t = 0; t < TABLES; t++) so_add_row(l, t);
    so_text_begin(l);
}

static void first_type(void *user, u32 type, const void *bytes, u32 size) { (void)bytes; (void)size; if (!*(u32 *)user) *(u32 *)user = type; }
// No snapshot yet, and the journal is ours: ours always begin with a mark.
static bool is_new(so_store *store, const so_store_report *r) {
    size_t size;
    u32 type = 0;
    if (r->snapshot_lost || so_store_section(store, SECTION(S_META, 0), &size)) return false;
    so_store_replay(store, first_type, &type);
    return !type || type == R_MARK || r->records_lost;
}
i32 so_library_open(const char *folder_, bool saves_albums, so_library **out, so_store_report *report) {
    so_store_report r = { 0 };
    so_store *store;
    *out = NULL;
    i32 problem = so_store_open(folder_, &store, &r);
    if (problem) return problem;
    so_library *l = new_library(store, saves_albums);
    bool again = false, old = false;
    // Uses the newest snapshot that can be read, otherwise the plain sections of the newest one. The store keeps an
    // unreadable snapshot instead of writing over it.
    for (bool first = true; l && (r.records_lost && !first ? true : !load_snapshot(l, r.sections_lost != 0, &again, &old)); first = false) {
        bool memory = l->broken;
        so_library_free_all(l);
        problem = memory ? SOTTO_NO_MEMORY : first && is_new(store, &r) ? SOTTO_NOT_FOUND : so_store_refuse(store, &r);
        if (problem && problem != SOTTO_NOT_FOUND) { so_store_close(store); return problem; }
        if (!(l = new_library(store, saves_albums))) break;
        if (!problem) continue;
        first_rows(l);
        l->replaying = true;
        l->recovering = 1;
        l->rebuilt = rebuild(l) || r.snapshot_lost;
        if (!l->rebuilt && !is_new(store, &r)) l->foreign = l->rebuilt = true; // the files belong to something else
        if (r.snapshot_lost) l->hole = 0; // some plain sections are missing too
        l->recovering = l->rebuilt; // otherwise there never was a snapshot, and the journal has everything
        r.snapshot_lost |= l->rebuilt;
        break;
    }
    if (l) {
        l->replaying = true;
        l->base = l->number;
        if (r.records_lost) l->recovering = 1; // numbers in later records may stand for rows that do not exist
        l->rebuilt |= r.records_lost != 0;
        problem = so_store_replay(store, so_replay, l);
        l->replaying = false;
        l->recovering = 0;
        if (again) so_rebuild(l);
        // While the music comes in, albums can be merged for a moment (see decide()). So before anything is guessed,
        // remember which album the records give to each part.
        for (u32 p = 1; l->rebuilt && p < so_count(l, PARTS); p++) if (part(l, p)->set && part(l, p)->album) so_home(l, p, part(l, p)->album);
        so_settle(l);
        if (!l->broken) so_find_dates(l);
        l->opening = false;
        l->save_soon = l->only_here = again || r.from_backup || r.snapshot_lost || r.records_lost;
        l->save_soon |= old;
        l->lost = r.from_backup || r.snapshot_lost || r.records_lost || r.unfinished || l->foreign || l->hole != UINT64_MAX || !l->number;
        l->made = l->mine > l->copied;
#if defined(_WIN32) // a mapped file cannot be replaced on Windows
        so_own_all(l);
        if (!l->lost) so_store_release(store);
#endif
    }
    // Open everything or nothing: what is missing now would be missing from the next snapshot too.
    if (!l || l->broken || (problem && problem != SOTTO_NOT_FOUND)) {
        if (!l || l->broken) problem = SOTTO_NO_MEMORY;
        if (l) so_library_free_all(l);
        so_store_close(store);
        return problem;
    }
    if (report) *report = r;
    *out = l;
    return SOTTO_OK;
}

bool so_library_rebuilt(const so_library *l) { return l->rebuilt; }
bool so_library_lost(const so_library *l) { return l->lost; }

static bool nothing_made(const so_library *l) {
    for (u32 p = 0; p < l->list_count; p++) if (l->lists[p].live || (p >= L_FIRST && l->lists[p].exists)) return false;
    return true;
}
static void read_copy(so_library *l, reader *r, const u8 *bytes, size_t size) {
    for (so_bytes all = { bytes + sizeof(so_copy), bytes + size }; all.end - all.at >= 4;) {
        u32 n;
        memcpy(&n, all.at, 4);
        all.at += 4;
        n = (u32)SO_MIN((size_t)n, (size_t)(all.end - all.at));
        read_part(l, r, (so_bytes){ all.at, all.at + n });
        all.at += n;
    }
}
// Restores everything the user made to its state at the last record in the copy, then applies the later records again.
i32 so_library_mine_restore(so_library *l, const u8 *bytes, size_t size) {
    so_copy head;
    if (size < sizeof head) return SOTTO_BAD_ARGUMENT;
    memcpy(&head, bytes, sizeof head);
    if (head.magic != MAGIC || head.version != 1 || head.hash != hash_of_copy(&head, bytes + sizeof head, size - sizeof head)) return SOTTO_BAD_ARGUMENT;
    if (l->broken) return SOTTO_NO_MEMORY;
    bool details = head.number <= l->hole && head.number <= l->number;  // the library has everything that is in the copy
    details |= head.number < l->base && !nothing_made(l);               // or the library is newer than the copy
    if (details && !l->rebuilt) return SOTTO_OK;
    reader *r = reader_new(l);
    if (r) { r->over = true; r->details = details; r->albums = so_count(l, ALBUMS) + (1u << 20); }
    if (!r || !(r->album = so_alloc(r->albums, 4)) || !(r->taken = so_alloc(r->albums / 32 + 1, 4))) l->broken = true;
    if (l->broken) { reader_free(r); return SOTTO_NO_MEMORY; }
    l->only_here = l->opening = true;
    if (details) {
        read_copy(l, r, bytes, size);
        reader_free(r);
        so_settle(l);
        l->opening = false;
        return l->broken ? SOTTO_NO_MEMORY : SOTTO_OK;
    }
    l->replaying = true;
    l->recovering = 2;
    for (u32 p = 0; p < l->list_count; p++) {
        so_list *x = &l->lists[p];
        x->count = x->live = 0;
        x->summed = false;
        if (p >= L_FIRST) { x->exists = false; x->deleted = UINT32_MAX; }
    }
    for (u32 t = 1; t < so_count(l, TRACKS); t++) {
        const so_track *x = track(l, t);
        bool fetched = x->flags & T_HERE && part(l, x->part)->flags & P_SERVER;
        if (!x->plays && !x->last && !(x->flags & T_LIKED) && !fetched) continue;
        so_track *a = track_edit(l, t);
        a->plays = a->last = 0;
        a->flags &= (u8)~(T_LIKED | (fetched ? T_HERE : 0));
    }
    for (u32 a = 1; a < so_count(l, ALBUMS); a++) if (album(l, a)->flags & B_LIKED) album_edit(l, a)->flags &= (u16)~B_LIKED;
    so_notes_free(l->notes, l->note_count);
    l->note_count = 0;
    read_copy(l, r, bytes, size);
    take_lists(l, r);
    reader_free(r);
    if (head.number < l->number) { // more was done after the copy was made
        l->from = head.number;
        l->number = l->base;
        so_store_replay(l->store, so_replay, l);
        l->from = 0;
    }
    l->number = SO_MAX(l->number, head.number);
    l->mine = SO_MAX(l->mine, head.mine);
    l->hole = UINT64_MAX;
    l->replaying = false;
    l->recovering = 0;
    l->renamed.count = 0;
    so_rebuild(l);
    so_settle(l);
    l->opening = false;
    l->rebuilt = l->save_soon = true;
    l->marked = false;
#if defined(_WIN32)
    so_store_release(l->store);
#endif
    return l->broken ? SOTTO_NO_MEMORY : SOTTO_OK;
}
void so_library_group(so_library *l) {
    if (l->before_group) l->before_group(l->changed_user);
    so_store_group(l->store);
    l->marked = false;
}
i32 so_library_write(so_library *l, bool sync) { return so_store_write(l->store, sync); }
i32 so_library_commit(so_library *l, bool sync) { so_library_group(l); return so_library_write(l, sync); }

void so_library_close(so_library *l) {
    if (!l) return;
    so_library_commit(l, false);
    // A long journal is left for the next start, so that closing is quick.
    if (!l->broken && !l->saving && (l->only_here || so_store_problem(l->store))) {
        so_library_save *w = so_library_save_begin(l);
        if (w) { so_library_save_write(w); so_library_save_end(l, w); }
    }
    so_store *store = l->store; // the texts may be in its snapshot, so it is closed last
    so_library_free_all(l);
    so_store_close(store);
}
