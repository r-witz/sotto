// Writes snapshots of a library, and the separate copy of what the user made. library_records.c explains how a library
// is saved.
#include "library_save.h"

// ---- Snapshot ----
// LAYOUT is one number made from the sizes and offsets of all fields in the rows. It changes when a row changes, and
// the assertion below then stops the build.
enum { COUNT_FROM = __COUNTER__ };
#define PLACE (2654435761u * (u32)(__COUNTER__ - COUNT_FROM) | 1u)
#define AT(type, field) + (u32)offsetof(type, field) * PLACE
#define OF(type) + (u32)sizeof(type) * PLACE
#define LAYOUT (0u \
    OF(so_track) AT(so_track, key) AT(so_track, title) AT(so_track, artist) AT(so_track, name) AT(so_track, part) AT(so_track, next) AT(so_track, credits) \
    AT(so_track, cover) AT(so_track, length) AT(so_track, added) AT(so_track, plays) AT(so_track, last) AT(so_track, genres) AT(so_track, year) \
    AT(so_track, number) AT(so_track, kbps) AT(so_track, format) AT(so_track, disc) AT(so_track, flags) AT(so_track, shown) \
    OF(so_more) AT(so_more, size) AT(so_more, stamp) AT(so_more, record) AT(so_more, mb) AT(so_more, label) AT(so_more, start) AT(so_more, sort_title) \
    AT(so_more, lyrics) AT(so_more, before) AT(so_more, name_next) AT(so_more, name_before) AT(so_more, track_gain) AT(so_more, album_gain) \
    AT(so_more, track_peak) AT(so_more, album_peak) AT(so_more, file_length) AT(so_more, picture) \
    OF(so_part) AT(so_part, set) AT(so_part, who) AT(so_part, artist) AT(so_part, title) AT(so_part, sort_title) AT(so_part, mb) AT(so_part, key) \
    AT(so_part, added) AT(so_part, album) AT(so_part, album_next) AT(so_part, set_next) AT(so_part, first) AT(so_part, last) AT(so_part, count) \
    AT(so_part, year) AT(so_part, codec) AT(so_part, flags) AT(so_part, in_row) \
    OF(so_set) AT(so_set, folder) AT(so_set, family) AT(so_set, first) AT(so_set, family_next) AT(so_set, folder_next) AT(so_set, live) \
    OF(so_family) AT(so_family, title) AT(so_family, first) AT(so_family, tracks) AT(so_family, dirty) \
    OF(so_folder) AT(so_folder, path) AT(so_folder, first) AT(so_folder, live) \
    OF(so_name) AT(so_name, text) AT(so_name, key) AT(so_name, artist) AT(so_name, artist_next) AT(so_name, sort) AT(so_name, first) AT(so_name, credits) \
    AT(so_name, count) \
    OF(so_credit) AT(so_credit, track) AT(so_credit, name) AT(so_credit, next) AT(so_credit, name_next) AT(so_credit, name_before) \
    OF(so_artist) AT(so_artist, folded) AT(so_artist, key) AT(so_artist, name) AT(so_artist, names) AT(so_artist, first) AT(so_artist, albums) \
    AT(so_artist, tracks) AT(so_artist, added) AT(so_artist, start) AT(so_artist, sort) AT(so_artist, genres) AT(so_artist, cover) AT(so_artist, into) \
    AT(so_artist, votes) AT(so_artist, flags) AT(so_artist, sign) \
    OF(so_album) AT(so_album, length) AT(so_album, title) AT(so_album, who) AT(so_album, artist) AT(so_album, genres) AT(so_album, label) \
    AT(so_album, sort_title) AT(so_album, cover) AT(so_album, start) AT(so_album, tracks) AT(so_album, added) AT(so_album, plays) AT(so_album, last) \
    AT(so_album, likes) AT(so_album, first) AT(so_album, artist_id) AT(so_album, artist_next) AT(so_album, artist_before) AT(so_album, family) \
    AT(so_album, into) AT(so_album, votes) AT(so_album, year) AT(so_album, discs) AT(so_album, kbps) AT(so_album, format) AT(so_album, families) \
    AT(so_album, flags) AT(so_album, tie) AT(so_album, sign) \
    OF(so_genres) AT(so_genres, text) AT(so_genres, first) AT(so_genres, families) \
    OF(so_format) AT(so_format, rate) AT(so_format, codec) AT(so_format, bits) AT(so_format, channels) AT(so_format, lossless) OF(so_meta) \
    + TABLES * 3u + MAPS * 5u + ORDERS * 7u + SO_ROWS * 11u + SO_SHARDS * 13u)
enum { LAYOUT_NOW = LAYOUT & 0x7fffffff };
_Static_assert(LAYOUT_NOW == THE_LAYOUT, "rows changed: see \"Rows of older versions\", then set THE_LAYOUT to the new LAYOUT_NOW");

struct so_library_save {
    so_snapshot *snapshot;
    so_meta meta;
    so_piece *piece; u32 pieces, piece_room; // of the tables, one after the other, then the chunks of the texts
    so_map map[MAPS];
    so_order order[ORDERS];
    so_list *list; so_entry *entry; so_note *note; u32 notes; // copies
    u8 *lists, *notes_; u32 lists_size, notes_size; // list and note, written as records
    bool copy; u8 *mine; u32 mine_size, mine_room; // copy: this is for so_library_mine_write, which collects its bytes in mine
    u32 list_count;
    u64 bytes;
    i32 problem;
    u64 unused;
};

#ifdef SO_TEST
#define LEAST_UNUSED 16u
#else
#define LEAST_UNUSED (1u << 18)
#endif
bool so_library_broken(const so_library *l) { return l->broken; }
bool so_library_leave(so_library *l) { return so_store_leave(l->store); }
void so_library_break(so_library *l) { l->broken = true; }
// Yes when the journal has grown to a quarter of the snapshot, when an eighth of the snapshot is replaced texts (a new
// one leaves them out), or when many tracks came or went. These counts start at 0 again with each snapshot.
bool so_library_wants_save(const so_library *l) {
    return !l->saving && !l->broken && (l->save_soon || so_store_journal_bytes(l->store) > (1u << 18) + l->snapshot_bytes / 4
        || l->unused > LEAST_UNUSED + l->snapshot_bytes / 8 || l->redo > 5000 + so_count(l, TRACKS) / 8
        // The store left records out, or cannot continue its file: only a snapshot helps. After a failed one, wait a
        // minute.
        || ((l->only_here || so_store_problem(l->store)) && so_date() - l->failed >= 60));
}

static void free_save(so_library_save *w) {
    for (u32 i = 0; i < w->pieces; i++) so_piece_drop(&w->piece[i]);
    for (u32 m = 0; m < MAPS; m++) for (u32 i = 0; i < SO_SHARDS; i++) so_piece_drop(&w->map[m].shard[i]);
    for (u32 o = 0; o < ORDERS; o++) {
        for (u32 i = 0; i < w->order[o].runs; i++) so_piece_drop(&w->order[o].run[i].ids);
        so_free(w->order[o].run);
    }
    so_free(w->piece);
    so_free(w->list);
    so_free(w->entry);
    so_notes_free(w->note, w->notes);
    so_free(w->note);
    so_free(w->lists);
    so_free(w->notes_);
    so_free(w->mine);
    so_free(w);
}
static u8 *take_record(so_library *l, u32 *size) { // makes a section from what was written as a record
    u8 *copy = l->record_failed ? NULL : so_resize(NULL, l->record_size, 1);
    if (copy && l->record_size) memcpy(copy, l->record, l->record_size);
    *size = l->record_size;
    l->record_type = 0;
    return copy;
}

static bool copy_lists(const so_library *l, so_library_save *w) { // they are turned into records later, without the lock
    u64 all = 0, n = 0;
    for (u32 p = 0; p < l->list_count; p++) all += l->lists[p].live;
    if (all > UINT32_MAX || !(w->list = so_resize(NULL, l->list_count, sizeof *w->list)) || !(w->entry = so_resize(NULL, (u32)all, sizeof *w->entry))
        || !(w->note = so_resize(NULL, l->note_count, sizeof *w->note))) return false;
    memcpy(w->list, l->lists, l->list_count * sizeof *w->list);
    for (u32 p = 0; p < l->list_count; p++) {
        so_list *x = &w->list[p];
        if (x->live == x->count) { if (x->live) memcpy(w->entry + n, x->entry, x->live * sizeof *x->entry); }
        else for (u32 i = 0, k = 0; i < x->count; i++) if (!x->entry[i].dead) w->entry[n + k++] = x->entry[i];
        x->entry = w->entry + n;
        n += x->count = x->live;
    }
    w->list_count = l->list_count;
    for (; w->notes < l->note_count; w->notes++) {
        const so_note *from = &l->notes[w->notes];
        char *value = so_note_copy((so_str){ from->value, from->size });
        if (!value) return false;
        w->note[w->notes] = (so_note){ from->key, from->size, value };
    }
    return true;
}
static so_library_save *begin(so_library *l, bool copy) { // copy: only for what the user made
    if (l->before_group) l->before_group(l->changed_user);
    so_settle(l);
    so_library_save *w = l->broken ? NULL : so_alloc(1, sizeof *w);
    if (!w) return NULL;
    u32 pieces = l->texts.chunks;
    for (u32 t = 0; t < TABLES; t++) pieces += l->table[t].pieces;
    bool ok = so_reserve(&w->piece, &w->piece_room, pieces);
    w->meta = (so_meta){ .format = FORMAT, .derived = DERIVED, .chunks = l->texts.chunks, .free_credit = l->free_credit, .maps = MAPS, .orders = ORDERS,
        .saves_albums = l->saves_albums, .layout = THE_LAYOUT, .rebuilt = l->rebuilt,
        .number = l->number, .mine = l->mine, .copied = l->copied };
    w->copy = copy;
    w->unused = l->unused;
    memcpy(w->meta.section, l->section, 4);
    memcpy(w->meta.shown, l->shown, 4);
    for (u32 o = 0; o < ORDERS && ok && !copy; o++) {
        so_run *run = so_resize(NULL, l->order[o].runs, sizeof *run);
        if (!(ok = run)) break;
        if (l->order[o].runs) memcpy(run, l->order[o].run, l->order[o].runs * sizeof *run);
        w->order[o] = l->order[o];
        w->order[o].run = run;
        for (u32 i = 0; i < w->order[o].runs; i++) so_piece_share(&run[i].ids);
    }
    if (ok) {
        for (u32 t = 0; t < TABLES; t++) {
            w->meta.rows[t] = l->table[t].count;
            w->meta.row_size[t] = l->table[t].size;
            for (u32 i = 0; i < l->table[t].pieces; i++) { w->piece[w->pieces] = l->table[t].piece[i]; so_piece_share(&w->piece[w->pieces++]); }
        }
        for (u32 i = 0; i < l->texts.chunks; i++) { w->piece[w->pieces] = l->texts.chunk[i]; so_piece_share(&w->piece[w->pieces++]); }
        for (u32 m = 0; m < MAPS && !copy; m++) { w->map[m] = l->map[m]; for (u32 i = 0; i < SO_SHARDS; i++) so_piece_share(&w->map[m].shard[i]); }
        ok = copy_lists(l, w);
    }
    if (!ok || (!copy && so_store_begin(l->store, &w->snapshot))) { free_save(w); return NULL; }
    return w;
}
so_library_save *so_library_save_begin(so_library *l) {
#if defined(_WIN32)
    if (l->lost) so_store_release(l->store); // it was kept for so_library_mine_restore
#endif
    so_library_save *w = l->saving || l->broken ? NULL : begin(l, false);
    if (!w) return NULL;
    so_store_cut(w->snapshot);
    l->marked = false;
    l->save_soon = false;
    l->redo = 0;
    l->saving = w;
    return w;
}

// ---- A snapshot without unused texts ----
// Texts never move while the library is open, so replaced ones stay: new paths for 100,000 tracks leave 12 MB behind.
// When an eighth of the texts is unused, the snapshot is written from copies of the rows, with the texts still in use
// in new places. This runs without the lock.
static const struct { u32 table, at; } text_fields[] = {
#define TEXT_OF(TABLE, type, field) { TABLE, offsetof(type, field) }
    TEXT_OF(TRACKS, so_track, key), TEXT_OF(TRACKS, so_track, title), TEXT_OF(TRACKS, so_track, artist), TEXT_OF(TRACKS, so_track, cover),
    TEXT_OF(MORE, so_more, label), TEXT_OF(MORE, so_more, sort_title), TEXT_OF(MORE, so_more, lyrics),
    TEXT_OF(PARTS, so_part, artist), TEXT_OF(PARTS, so_part, title), TEXT_OF(PARTS, so_part, sort_title), TEXT_OF(PARTS, so_part, mb),
    TEXT_OF(PARTS, so_part, key),
    TEXT_OF(FAMILIES, so_family, title), TEXT_OF(FOLDERS, so_folder, path),
    TEXT_OF(NAMES, so_name, text), TEXT_OF(NAMES, so_name, key), TEXT_OF(NAMES, so_name, sort),
    TEXT_OF(ARTISTS, so_artist, folded), TEXT_OF(ARTISTS, so_artist, key), TEXT_OF(ARTISTS, so_artist, sort), TEXT_OF(ARTISTS, so_artist, genres),
    TEXT_OF(ALBUMS, so_album, title), TEXT_OF(ALBUMS, so_album, artist), TEXT_OF(ALBUMS, so_album, label), TEXT_OF(ALBUMS, so_album, sort_title),
    TEXT_OF(ALBUMS, so_album, tie),
    TEXT_OF(GENRES, so_genres, text), TEXT_OF(GENRES, so_genres, first),
#undef TEXT_OF
};
typedef struct so_places { u64 *slot; u32 count, room; } so_places; // text << 32 | its new place
static u64 *place_of(so_places *x, u32 t) { // NULL: no memory
    if ((x->count + 1ull) * 4 > x->room * 3ull) {
        u32 room = x->room ? x->room * 2 : 1024;
        u64 *to = x->room >> 30 ? NULL : so_alloc(room, 8);
        if (!to) return NULL;
        for (u32 i = 0; i < x->room; i++) if (x->slot[i]) {
            u32 j = so_mix((u32)(x->slot[i] >> 32), 3) & (room - 1);
            while (to[j]) j = (j + 1) & (room - 1);
            to[j] = x->slot[i];
        }
        so_free(x->slot);
        x->slot = to;
        x->room = room;
    }
    u32 j = so_mix(t, 3) & (x->room - 1);
    while (x->slot[j] && x->slot[j] >> 32 != t) j = (j + 1) & (x->room - 1);
    if (!x->slot[j]) { x->slot[j] = (u64)t << 32; x->count++; }
    return &x->slot[j];
}
static so_library *without_unused(const so_library_save *w) { // NULL: not worth it, or no memory
    const so_piece *table[TABLES], *chunk = w->piece;
    for (u32 t = 0; t < TABLES; t++) { table[t] = chunk; chunk += (w->meta.rows[t] + SO_ROWS - 1) / SO_ROWS; }
    u64 all = 0, used = 0;
    if (w->meta.chunks > 32768) return NULL; // one bit of each place is needed as a mark
    for (u32 i = 0; i < w->meta.chunks; i++) all += chunk[i].size;
    so_places places = { 0 };
    so_library *c = NULL;
    // Goes over all rows twice: first to find the texts in use, then to give them new places.
    for (u32 round = 0; round < 2; round++) {
        if (round) {
            if (all - used < SO_MAX(all / 8, LEAST_UNUSED) || !(c = so_alloc(1, sizeof *c))) goto no;
            so_text_begin(c);
        }
        for (u32 f = 0, end; f < SO_LEN(text_fields); f = end) {
            u32 t = text_fields[f].table, size = w->meta.row_size[t];
            for (end = f; end < SO_LEN(text_fields) && text_fields[end].table == t;) end++;
            for (u32 r = 0; r < w->meta.rows[t]; r++) {
                u8 *row = table[t][r / SO_ROWS].at + (size_t)(r % SO_ROWS) * size;
                if (round) {
                    if (r % SO_ROWS == 0) {
                        so_piece piece = { row, table[t][r / SO_ROWS].size, true };
                        if (!so_reserve(&c->table[t].piece, &c->table[t].room, (u64)c->table[t].pieces + 1)
                            || !so_piece_own(c, &piece, SO_ROWS * size)) goto no;
                        c->table[t].piece[c->table[t].pieces++] = piece;
                    }
                    row = c->table[t].piece[r / SO_ROWS].at + (size_t)(r % SO_ROWS) * size;
                }
                for (u32 k = f; k < end; k++) {
                    u32 text_, new_;
                    memcpy(&text_, row + text_fields[k].at, 4);
                    if (!text_) continue;
                    u64 *place = place_of(&places, text_);
                    if (!place) goto no;
                    so_str s = { (const char *)chunk[text_ >> 16].at + (text_ & 0xffff), 0 };
                    if (!round && !(*place & 1)) { *place |= 1; used += strlen(s.at) + 1; }
                    if (!round) continue;
                    if (!(new_ = (u32)*place >> 1)) {
                        s.size = (u32)strlen(s.at);
                        new_ = so_text_add(c, s);
                        if (!new_) goto no;
                        *place = (u64)text_ << 32 | new_ << 1;
                    }
                    memcpy(row + text_fields[k].at, &new_, 4);
                }
            }
        }
        if (!round) for (u32 i = 0; i < places.room; i++) places.slot[i] &= ~(u64)1;
    }
    for (u32 i = 0; i < SO_SHARDS; i++) for (u32 k = 0; k < w->map[MAP_TEXT].shard[i].size / 8; k++) {
        u64 v = ((const u64 *)(const void *)w->map[MAP_TEXT].shard[i].at)[k], *place = v ? place_of(&places, (u32)v) : NULL;
        if (place && (u32)*place) so_map_put(c, MAP_TEXT, (u32)(v >> 32), (u32)*place >> 1);
        if (v && !place) goto no;
    }
    for (u32 t = 0; t < TABLES; t++) c->table[t].size = w->meta.row_size[t];
    for (u32 i = 1; i < w->meta.rows[PARTS]; i++) so_map_put(c, MAP_PART, so_part_hash(part(c, i)), i);
    for (u32 i = 1; i < w->meta.rows[FAMILIES]; i++) so_map_put(c, MAP_FAMILY, so_mix(family(c, i)->title, 0), i);
    for (u32 i = 1; i < w->meta.rows[FOLDERS]; i++) so_map_put(c, MAP_FOLDER, so_mix(folder(c, i)->path, 0), i);
    for (u32 i = 1; i < w->meta.rows[NAMES]; i++) so_map_put(c, MAP_NAME, so_mix(name(c, i)->text, name(c, i)->key), i);
    for (u32 i = 1; i < w->meta.rows[GENRES]; i++) so_map_put(c, MAP_GENRES, so_mix(genres(c, i)->text, 0), i);
    for (u32 i = 1; i < w->meta.rows[ARTISTS]; i++) {
        const so_artist *a = artist(c, i);
        if (!a->folded && !a->key && !a->names) continue; // an empty row left from lost records. There can be very many
        so_map_put(c, MAP_ARTIST, so_mix(a->folded, 1), i);
        if (a->key) so_map_put(c, MAP_ARTIST, so_mix(a->key, 2), i);
    }
    if (c->broken) goto no;
    so_free(places.slot);
    return c;
no:
    so_free(places.slot);
    if (c) so_library_free_all(c);
    return NULL;
}

static void put(so_library_save *w, u32 name_, const void *bytes, size_t size) {
    if (w->copy) { // collects the parts of KEPT, each with its size before it
        if (w->problem || name_ >> 24 != S_KEPT) return;
        if (size > UINT32_MAX - 64 || !so_reserve(&w->mine, &w->mine_room, (u64)w->mine_size + size + 4)) { w->problem = SOTTO_NO_MEMORY; return; }
        u32 n = (u32)size;
        memcpy(w->mine + w->mine_size, &n, 4);
        if (n) memcpy(w->mine + w->mine_size + 4, bytes, n);
        w->mine_size += n + 4;
        return;
    }
    if (!w->problem) w->problem = so_store_put(w->snapshot, name_, bytes, size);
    w->bytes += size;
}

// ---- The plain sections, which every version can read: see library_save.h ----
#define KEPT_PART (1u << 20)

typedef struct keeper {
    so_library_save *w;
    so_library *v;          // the rows as they were when the save began, read only. Its record buffer is used to build each entry
    u8 *at; u32 size, room, part;
    // A text is stored without the bytes at its start that are the same as in the track before.
    so_str before[TEXTS];
    char names[2][SO_NAMES_ROOM]; u32 turn;
} keeper;
static void keep_end(keeper *k, u32 type) {
    so_library *v = k->v;
    const u32 numbers[2] = { type, v->record_size };
    if (v->record_failed || !so_reserve(&k->at, &k->room, (u64)k->size + v->record_size + 10)) { k->w->problem = SOTTO_NO_MEMORY; return; }
    for (u32 i = 0; i < 2; i++) {
        u32 n = numbers[i];
        for (; n >= 0x80; n >>= 7) k->at[k->size++] = (u8)(n | 0x80);
        k->at[k->size++] = (u8)n;
    }
    if (v->record_size) memcpy(k->at + k->size, v->record, v->record_size);
    k->size += v->record_size;
}
static void keep_flush(keeper *k) { // each part can be read without the others
    put(k->w, SECTION(S_KEPT, k->part++), k->at, k->size);
    k->size = 0;
    memset(k->before, 0, sizeof k->before);
}
static void keep_track(keeper *k, u32 t) {
    so_library *v = k->v;
    const so_track *x = track(v, t);
    so_track_in in;
    so_track_back(v, t, &in, k->names[k->turn ^= 1]);
    const so_str s[TEXTS] = { in.key, in.title, in.artist, in.artists, in.album, in.album_artist, in.album_key, in.artist_key, in.mb_album, in.sort_album,
        in.genre, in.cover };
    const u32 flags = (so_there(v, t) ? F_THERE : 0) | (x->flags & T_HERE ? F_HERE : 0) | (x->flags & T_LIKED ? F_LIKED : 0)
        | (in.compilation ? F_COMPILATION : 0)
        | (in.format.lossless ? F_LOSSLESS : 0);
    const u32 n[] = { x->year, x->disc, x->number, in.length_ms, in.format.codec, in.format.rate, in.format.bits, in.format.channels, in.format.kbps,
        (u32)in.size, more(v, t)->mb, x->plays, x->last };
    so_record(v, 1);
    so_record_number(v, t);
    so_record_number(v, x->added);
    so_record_number(v, part(v, x->part)->album);
    so_record_number(v, flags);
    for (u32 i = 0; i < TEXTS; i++) {
        u32 same = 0, most = SO_MIN(s[i].size, k->before[i].size);
        while (same < most && s[i].at[same] == k->before[i].at[same]) same++;
        so_record_number(v, same);
        so_record_text(v, (so_str){ s[i].at + same, s[i].size - same });
        k->before[i] = s[i];
    }
    for (u32 i = 0; i < SO_LEN(n); i++) so_record_number(v, n[i]);
    keep_end(k, K_TRACK);
    if (k->size > KEPT_PART) keep_flush(k);
}
// Goes through the lists. Notes which tracks are in a list or on an album in a list, which artists are in one, and
// writes down the albums and artists whose place another one has taken.
static void look_at_lists(keeper *k, u32 *in, u32 *artists) {
    so_library *v = k->v;
    so_bytes b = { k->w->lists, k->w->lists + k->w->lists_size };
    u32 lists = (u32)so_read_number(&b);
    for (u32 p = 0; p < lists; p++) {
        so_read_number(&b);
        so_read_text(&b);
        so_read_text(&b);
        for (u64 left = so_read_number(&b); left && b.at < b.end; left--) {
            u64 e = so_read_number(&b);
            u32 kind = e & 7, id = (u32)(e >> 3), now = kind == SOTTO_ALBUM ? so_album_now(v, id) : kind == SOTTO_ARTIST ? so_artist_now(v, id) : 0;
            if (kind == SOTTO_TRACK) in[id / 32] |= 1u << id % 32;
            if (kind == SOTTO_ARTIST && now) artists[now / 32] |= 1u << now % 32;
            for (u32 q = kind == SOTTO_ALBUM ? album(v, now ? now : id)->first : 0; q; q = part(v, q)->album_next)
                in[part(v, q)->first / 32] |= 1u << part(v, q)->first % 32;
            if (!now || now == id) continue;
            so_record(v, 1);
            so_record_number(v, kind);
            so_record_number(v, id);
            so_record_number(v, now);
            keep_end(k, K_NOW);
        }
    }
}
static bool look_back(so_library_save *w, so_library *v) { // makes v the library as it was when the save began, read only
    u32 at = 0;
    for (u32 t = 0; t < TABLES; t++) {
        v->table[t] = (so_table){ .piece = w->piece + at, .pieces = (w->meta.rows[t] + SO_ROWS - 1) / SO_ROWS, .count = w->meta.rows[t],
            .size = w->meta.row_size[t] };
        at += v->table[t].pieces;
    }
    v->texts = (so_texts){ .chunk = w->piece + at, .chunks = w->pieces - at };
    v->lists = w->list;
    v->list_count = w->list_count;
    so_record(v, 1);
    so_write_lists(v);
    w->lists = take_record(v, &w->lists_size);
    so_record(v, 1);
    for (u32 i = 0; i < w->notes; i++) { so_record_text(v, text_of(v, w->note[i].key)); so_record_text(v, (so_str){ w->note[i].value, w->note[i].size }); }
    w->notes_ = take_record(v, &w->notes_size);
    if (!w->lists || !w->notes_) w->problem = SOTTO_NO_MEMORY;
    return !w->problem;
}
static so_old_row row_back(const so_library *v, u32 t) {
    const so_track *x = track(v, t);
    const so_more *m = more(v, t);
    bool waits = so_waits(v, t);
    if (!x->key && !waits) return (so_old_row){ 0 };
    return (so_old_row){ .key = waits ? so_waits_for(v, t) : so_hash(text(v, x->key), text_of(v, x->key).size, 0), .added = x->added,
        .album = waits ? m->record : part(v, x->part)->album, .plays = x->plays, .last = x->last,
        .length = (x->flags & T_TIMED ? x->length << 2 : 0) | (x->flags & T_HERE ? O_HERE : 0) | (x->flags & T_LIKED ? O_LIKED : 0),
        .gain = x->flags & T_MEASURED ? m->track_gain : INT16_MIN, .peak = m->track_peak };
}
static void put_plain(so_library_save *w, so_library *v) {
    keeper *k = so_alloc(1, sizeof *k);
    so_old_row *row = so_alloc(SO_ROWS, sizeof *row);
    u32 words = w->meta.rows[TRACKS] / 32 + 1, *in = so_alloc((size_t)words + w->meta.rows[ARTISTS] / 32 + 1, 4), *artists = in ? in + words : NULL;
    if (!k || !row || !in) { w->problem = SOTTO_NO_MEMORY; goto end; }
    k->w = w;
    k->v = v;
    u32 tracks = so_count(v, TRACKS);
    for (u32 i = 0; i < tracks && !w->problem && !w->copy; i += SO_ROWS) {
        u32 n = SO_MIN(tracks - i, SO_ROWS);
        for (u32 t = i; t < i + n; t++) row[t - i] = t ? row_back(v, t) : (so_old_row){ 1, tracks, so_count(v, ALBUMS), so_count(v, ARTISTS), 0, 0, 0, 0 };
        put(w, SECTION(S_ROWS, i / SO_ROWS), row, n * sizeof *row);
    }
    so_record(v, 1);
    so_record_number(v, tracks);
    so_record_number(v, so_count(v, ALBUMS));
    so_record_number(v, so_count(v, ARTISTS));
    so_record_number(v, w->meta.number);
    so_record_number(v, w->meta.mine);
    so_record_number(v, w->meta.copied);
    keep_end(k, K_COUNTS);
    so_record(v, 1);
    for (u32 i = 0; i < 4; i++) so_record_number(v, w->meta.section[i]);
    for (u32 i = 0; i < 4; i++) so_record_number(v, w->meta.shown[i]);
    keep_end(k, K_HOME);
    so_record(v, 1);
    if (w->lists_size && !(v->record_failed = !so_reserve(&v->record, &v->record_room, w->lists_size))) memcpy(v->record, w->lists,
        v->record_size = w->lists_size);
    keep_end(k, K_LISTS);
    so_record(v, 1);
    if (w->notes_size && !(v->record_failed = !so_reserve(&v->record, &v->record_room, w->notes_size))) memcpy(v->record, w->notes_,
        v->record_size = w->notes_size);
    keep_end(k, K_NOTES);
    look_at_lists(k, in, artists);
    for (u32 i = 1; i < so_count(v, NAMES); i++) if (!w->copy || artists[name(v, i)->artist / 32] >> name(v, i)->artist % 32 & 1) {
        so_record(v, 1);
        so_record_number(v, name(v, i)->artist);
        so_record_text(v, text_of(v, name(v, i)->text));
        so_record_text(v, text_of(v, name(v, i)->key));
        keep_end(k, K_ARTIST);
    }
    for (u32 t = 1; t < tracks && !w->problem; t++) {
        const so_track *x = track(v, t);
        bool made = in[t / 32] >> t % 32 & 1 || x->plays || x->last || x->flags & T_LIKED;
        if (x->part && (x->key || made) && (made || (x->flags & T_HERE && so_there(v, t) && part(v, x->part)->flags & P_SERVER))) keep_track(k, t);
        else if (so_waits(v, t) && (made || x->flags & T_HERE)) {
            so_old_row old = row_back(v, t);
            so_record(v, 1);
            so_record_number(v, t);
            so_record_text(v, (so_str){ (const char *)&old, sizeof old });
            keep_end(k, K_ROW);
        }
    }
    keep_flush(k);
    so_record(v, 1);
    for (u32 t = 1; t < tracks; t++) if (in[t / 32] >> t % 32 & 1 && (track(v, t)->key || so_waits(v, t))) {
        bool waits = so_waits(v, t);
        u64 hash = waits ? so_waits_for(v, t) : so_hash(text(v, track(v, t)->key), text_of(v, track(v, t)->key).size, 0);
        so_record_number(v, t);
        so_record_text(v, (so_str){ (const char *)&hash, 8 });
        so_record_number(v, waits ? more(v, t)->record : part(v, track(v, t)->part)->album);
    }
    if (v->record_failed) w->problem = SOTTO_NO_MEMORY;
    put(w, SECTION(S_LISTS, 1), v->record, v->record_size);
    so_record(v, 1);
    for (u32 i = 1; i < so_count(v, NAMES); i++) if (artists[name(v, i)->artist / 32] >> name(v, i)->artist % 32 & 1) {
        so_record_number(v, name(v, i)->artist);
        so_record_text(v, text_of(v, name(v, i)->text));
        so_record_text(v, text_of(v, name(v, i)->key));
    }
    if (v->record_failed) w->problem = SOTTO_NO_MEMORY;
    put(w, SECTION(S_LISTS, 2), v->record, v->record_size);
end:
    if (k) so_free(k->at);
    so_free(k);
    so_free(row);
    so_free(in);
}
i32 so_library_save_write(so_library_save *w) {
    u32 at = 0;
    so_library *v = so_alloc(1, sizeof *v), *less = without_unused(w);
    if (!v) w->problem = SOTTO_NO_MEMORY;
    else look_back(w, v);
    if (less) w->meta.chunks = less->texts.chunks;
    put(w, SECTION(S_META, 0), &w->meta, sizeof w->meta);
    for (u32 t = 0; t < TABLES; t++) for (u32 i = 0; i * SO_ROWS < w->meta.rows[t]; i++, at++)
        put(w, SECTION(S_TABLE + t, i), (less && less->table[t].pieces ? &less->table[t].piece[i] : &w->piece[at])->at,
            (size_t)SO_MIN(w->meta.rows[t] - i * SO_ROWS, SO_ROWS) * w->meta.row_size[t]);
    const so_piece *chunk = less ? less->texts.chunk : w->piece + at;
    for (u32 i = 0; i < w->meta.chunks; i++) if (chunk[i].size) put(w, SECTION(S_TEXT, i), chunk[i].at, chunk[i].size);
    // Each map and each order becomes a single section, to keep the number of sections small.
    for (u32 m = 0; m < MAPS && !w->problem; m++) {
        size_t size = 0, to = SO_SHARDS * 8;
        // The maps of keys, sets and formats do not depend on where texts are.
        const so_map *map = less && m != MAP_KEY && m != MAP_SET && m != MAP_FORMAT ? &less->map[m] : &w->map[m];
        for (u32 i = 0; i < SO_SHARDS; i++) size += map->shard[i].size;
        u8 *all = so_resize(NULL, to + size, 1);
        if (!all) { w->problem = SOTTO_NO_MEMORY; break; }
        for (u32 i = 0; i < SO_SHARDS; i++) {
            const so_piece *p = &map->shard[i];
            memcpy(all + i * 4, &p->size, 4);
            memcpy(all + (SO_SHARDS + i) * 4, &map->count[i], 4);
            if (p->size) memcpy(all + to, p->at, p->size);
            to += p->size;
        }
        put(w, SECTION(S_MAP + m, 0), all, to);
        so_free(all);
    }
    for (u32 o = 0; o < ORDERS && !w->problem; o++) {
        u32 *all = so_resize(NULL, w->order[o].count, 4), n = 0;
        if (!all) { w->problem = SOTTO_NO_MEMORY; break; }
        for (u32 i = 0; i < w->order[o].runs; i++) {
            memcpy(all + n, w->order[o].run[i].ids.at, (size_t)w->order[o].run[i].count * 4);
            n += w->order[o].run[i].count;
        }
        put(w, SECTION(S_ORDER + o, 0), all, (size_t)n * 4);
        so_free(all);
    }
    if (less) so_library_free_all(less);
    put(w, SECTION(S_LISTS, 0), w->lists, w->lists_size);
    put(w, SECTION(S_NOTES, 0), w->notes_, w->notes_size);
    if (!w->problem) put_plain(w, v);
    if (v) so_free(v->record);
    so_free(v);
    i32 problem = so_store_finish(w->snapshot, !w->problem);
    if (!w->problem) w->problem = problem;
    return w->problem;
}
void so_library_save_end(so_library *l, so_library_save *w) {
    if (!w) return;
    // After a failure, wait until as much has changed again, so that a full disk is not tried all the time.
    l->snapshot_bytes = w->problem ? so_store_journal_bytes(l->store) * 4 : w->bytes;
    if (w->problem) l->failed = so_date();
    else { l->saved_rows = w->meta.rows[TRACKS]; l->only_here = false; }
    l->unused -= SO_MIN(l->unused, w->unused);
    l->saving = NULL;
    free_save(w);
}

// ---- The copy of what the user made ----
u64 so_library_mine_changes(const so_library *l) { return l->made; }
so_library_save *so_library_mine_begin(so_library *l) { return l->broken ? NULL : begin(l, true); }
i32 so_library_mine_write(so_library_save *w, u8 **bytes, size_t *size) {
    so_library *v = so_alloc(1, sizeof *v);
    so_copy head = { .magic = MAGIC, .version = 1, .number = w->meta.number, .mine = w->meta.mine };
    *bytes = NULL;
    *size = 0;
    if (!v || !so_reserve(&w->mine, &w->mine_room, 1 << 16)) { so_free(v); return w->problem = SOTTO_NO_MEMORY; }
    w->mine_size = sizeof head;
    if (look_back(w, v)) put_plain(w, v);
    so_free(v->record);
    so_free(v);
    if (w->problem) return w->problem;
    head.hash = hash_of_copy(&head, w->mine + sizeof head, w->mine_size - sizeof head);
    memcpy(w->mine, &head, sizeof head);
    *bytes = w->mine;
    *size = w->mine_size;
    w->mine = NULL;
    return SOTTO_OK;
}
void so_library_mine_end(so_library *l, so_library_save *w, bool written) {
    if (w && written && !w->problem) l->copied = SO_MAX(l->copied, w->meta.number);
    if (w) free_save(w);
}
