// How a library is saved: records of every change, and snapshots of the rows as they lie in memory.
//
// library_records.c  writes records and applies them again
// library_save.c     writes snapshots, and the copy of what the user made
// library_open.c     reads both: rows of this version, rows of older ones, or a library rebuilt without them
//
// A record says what was done to which row numbers, so applying it again gives the same rows. The numbers of the record
// types and the order of their fields never change. New fields go at the end; they read as 0 or "" from older records.
#include "library_save.h"

// ---- Writing records ----
// The types of records about what the user did.
#define MINE (1u << R_PLAYED | 1u << R_LIST | 1u << R_PLAYLIST | 1u << R_NOTE | 1u << R_HOME | 1u << R_HERE | 1u << R_TWIN | 1u << R_MOVE \
    | 1u << R_WHEN)
static u8 *record_room(so_library *l, u64 more_) {
    if (!so_reserve(&l->record, &l->record_room, (u64)l->record_size + more_)) { l->record_failed = true; return NULL; }
    return l->record + l->record_size;
}
void so_record(so_library *l, u32 type) {
    l->record_size = 0;
    l->record_failed = false;
    l->record_type = l->replaying ? 0 : type;
}
void so_record_number(so_library *l, u64 v) {
    u8 *p = l->replaying ? NULL : record_room(l, 10);
    if (!p) return;
    for (; v >= 0x80; v >>= 7) { *p++ = (u8)(v | 0x80); l->record_size++; }
    *p = (u8)v;
    l->record_size++;
}
void so_record_text(so_library *l, so_str s) {
    so_record_number(l, s.size);
    u8 *p = l->replaying || !s.size ? NULL : record_room(l, s.size);
    if (!p) return;
    memcpy(p, s.at, s.size);
    l->record_size += s.size;
}
bool so_record_end(so_library *l) {
    u32 type = l->record_type;
    l->record_type = 0;
    if (!type) return true;
    if (l->broken || l->record_failed) return false;
    if (!l->marked) {
        u8 mark[10], n = 0;
        for (u64 v = l->number; v >= 0x80; v >>= 7) mark[n++] = (u8)(v | 0x80);
        mark[n] = (u8)(l->number >> 7 * n);
        if (so_store_add(l->store, R_MARK, mark, n + 1u)) return false;
        l->marked = true;
    }
    if (so_store_add(l->store, type, l->record, l->record_size)) return false;
    l->number++;
    if (MINE >> type & 1) { l->mine = l->number; l->made++; }
    return true;
}

u64 so_read_number(so_bytes *b) {
    u64 v = 0;
    for (u32 shift = 0; b->at < b->end && shift < 64; shift += 7) {
        u8 c = *b->at++;
        v |= (u64)(c & 0x7f) << shift;
        if (c < 0x80) break;
    }
    return v;
}
so_str so_read_text(so_bytes *b) {
    u64 size = so_read_number(b);
    so_str s = { (const char *)b->at, (u32)SO_MIN(size, (u64)(b->end - b->at)) };
    b->at += s.size;
    return s;
}

static inline u64 fold_sign(i64 v) { return (u64)v << 1 ^ (u64)(v >> 63); }
static inline i64 unfold_sign(u64 v) { return (i64)(v >> 1) ^ -(i64)(v & 1); }
static inline u32 bits_of(float f) { u32 v; memcpy(&v, &f, 4); return f != f ? 0x7fc00000 : v; }
static inline float float_of(u64 v) { u32 w = (u32)v; float f; memcpy(&f, &w, 4); return f; }

void so_encode(so_library *l, const so_track_in *t) {
    const so_str s[] = { t->key, t->title, t->artist, t->artists, t->album, t->album_artist, t->genre, t->label, t->sort_title, t->sort_artist, t->sort_album,
        t->sort_album_artist, t->album_key, t->artist_key, t->mb_track, t->mb_album, t->mb_album_artist, t->cover, t->lyrics };
    const u64 n[] = { (u64)t->lyrics_elsewhere | (u64)t->compilation << 1 | (u64)t->here << 2 | (u64)t->picture << 3, t->year, t->disc, t->discs,
        t->number, t->length_ms,
        t->format.codec, t->format.rate, t->format.bits, t->format.channels, t->format.kbps, t->format.lossless != 0,
        bits_of(t->track_gain), bits_of(t->track_peak), bits_of(t->album_gain), bits_of(t->album_peak), t->size, fold_sign(t->modified), fold_sign(t->added),
        (u64)((i64)t->plays + 1), fold_sign(t->last_played), (u64)((i64)t->liked + 1) };
    for (u32 i = 0; i < SO_LEN(s); i++) so_record_text(l, s[i]);
    for (u32 i = 0; i < SO_LEN(n); i++) so_record_number(l, n[i]);
}
void so_decode(so_bytes *b, so_track_in *t) {
    so_str *s[] = { &t->key, &t->title, &t->artist, &t->artists, &t->album, &t->album_artist, &t->genre, &t->label, &t->sort_title, &t->sort_artist,
        &t->sort_album,
        &t->sort_album_artist, &t->album_key, &t->artist_key, &t->mb_track, &t->mb_album, &t->mb_album_artist, &t->cover, &t->lyrics };
    *t = (so_track_in){ 0 };
    for (u32 i = 0; i < SO_LEN(s); i++) *s[i] = so_read_text(b);
    u64 flags = so_read_number(b);
    t->lyrics_elsewhere = flags & 1; t->compilation = flags >> 1 & 1; t->here = flags >> 2 & 1; t->picture = (u32)(flags >> 3);
    t->year = (u32)so_read_number(b); t->disc = (u32)so_read_number(b); t->discs = (u32)so_read_number(b); t->number = (u32)so_read_number(b);
    t->length_ms = (u32)so_read_number(b);
    t->format.codec = (u32)so_read_number(b); t->format.rate = (u32)so_read_number(b); t->format.bits = (u32)so_read_number(b);
    t->format.channels = (u32)so_read_number(b); t->format.kbps = (u32)so_read_number(b); t->format.lossless = so_read_number(b) != 0;
    t->track_gain = float_of(so_read_number(b)); t->track_peak = float_of(so_read_number(b));
    t->album_gain = float_of(so_read_number(b)); t->album_peak = float_of(so_read_number(b));
    t->size = so_read_number(b); t->modified = unfold_sign(so_read_number(b)); t->added = unfold_sign(so_read_number(b));
    u64 plays = so_read_number(b);
    t->plays = plays && plays <= INT32_MAX ? (i32)plays - 1 : -1;
    t->last_played = unfold_sign(so_read_number(b));
    u64 liked = so_read_number(b);
    t->liked = liked ? (liked > 1) : -1;
}

// Turns the rows of a track back into the data it came from: enough to put it into the same part again, and to
// recognise its file under another name.
void so_track_back(const so_library *l, u32 t, so_track_in *out, char names[SO_NAMES_ROOM]) {
    const so_track *x = track(l, t);
    const so_more *m = more(l, t);
    const so_part *p = part(l, x->part);
    const so_format *f = format(l, x->format);
    const float none = __builtin_nanf("");
    u32 n = 0;
    for (u32 c = x->credits, who = x->name; who; who = c ? credit(l, c)->name : 0, c = c ? credit(l, c)->next : 0) {
        so_str s = text_of(l, name(l, who)->text);
        if (s.size + 1 > SO_NAMES_ROOM - n) break;
        if (n) names[n++] = '\x1f';
        memcpy(names + n, s.at, s.size);
        n += s.size;
    }
    *out = (so_track_in){ .key = text_of(l, x->key), .title = text_of(l, x->title), .artist = text_of(l, x->artist), .artists = { names, n },
        .artist_key = text_of(l, name(l, x->name)->key), .album = text_of(l, p->title), .album_key = text_of(l, p->key), .mb_album = text_of(l, p->mb),
        .album_artist = p->flags & P_MANY ? SO_STR("Various Artists") : text_of(l, p->artist), .sort_album = text_of(l, p->sort_title),
        .genre = text_of(l, genres(l, x->genres)->text), .cover = text_of(l, x->cover), .compilation = p->flags & P_COMPILATION, .here = x->flags & T_HERE,
        .year = x->year, .disc = x->disc, .number = x->number, .length_ms = m->file_length, .size = m->size, .picture = m->picture, .added = x->added,
        .plays = (i32)SO_MIN(x->plays, (u32)INT32_MAX),
        .last_played = x->last, .liked = -1, .format = { f->codec, f->rate, f->bits, f->channels, x->kbps, f->lossless },
        .track_gain = none, .track_peak = none, .album_gain = none, .album_peak = none };
}

// ---- Applying records again ----
bool so_make_rows(so_library *l, u32 table, u32 count) {
    while (so_count(l, table) < count) if (!so_add_row(l, table) || (table == TRACKS && !so_add_row(l, MORE))) { l->broken = true; return false; }
    return true;
}
// Makes an empty row that waits for its track. The fields are merged, because one section may know what another one
// does not.
void so_put_old_row(so_library *l, u32 t, const so_old_row *x) {
    if (!t || !x->key || t > so_count(l, TRACKS) + MOST_AHEAD || !so_make_rows(l, TRACKS, t + 1) || track(l, t)->part) return;
    bool waits = so_waits(l, t);
    if (waits && so_waits_for(l, t) != x->key) return;
    so_track *a = track_edit(l, t);
    so_more *m = more_edit(l, t);
    if (!a->added) a->added = x->added;
    a->plays = SO_MAX(a->plays, x->plays);
    a->last = SO_MAX(a->last, x->last);
    if (x->length >> 2) { a->length = x->length >> 2; a->flags |= T_TIMED; }
    a->flags = (u8)(a->flags | (x->length & O_HERE ? T_HERE : 0) | (x->length & O_LIKED ? T_LIKED : 0));
    if (x->gain != INT16_MIN) { m->track_gain = x->gain; m->track_peak = x->peak; a->flags |= T_MEASURED; }
    m->size = (u32)x->key;
    m->stamp = (u32)(x->key >> 32);
    if (!m->record && x->album && x->album <= so_count(l, ALBUMS) + MOST_AHEAD && so_make_rows(l, ALBUMS, x->album + 1)) m->record = x->album;
    if (!waits) so_map_put(l, MAP_KEY, m->size, t);
}
// Call this when the record that moved this row to another file is lost. The row then waits for that file and keeps
// everything the user did with it.
void so_forget_key(so_library *l, u32 t, u64 now) {
    u32 p = track(l, t)->part, album_ = p ? part(l, p)->album : more(l, t)->record;
    so_str key = text_of(l, track(l, t)->key);
    if (so_waits(l, t) ? so_waits_for(l, t) == now : !p || !key.size || so_hash(key.at, key.size, 0) == now) return;
    if (so_there(l, t)) so_unlink(l, t);
    so_map_remove(l, MAP_KEY, p ? so_hash_of(key) : more(l, t)->size, t);
    so_track *a = track_edit(l, t);
    a->part = a->key = 0;
    a->flags &= (u8)~T_GONE;
    so_more *m = more_edit(l, t);
    m->size = m->stamp = 0;
    m->record = album_;
}
// While rebuilding: remembers which row a number in the next record stands for now.
void so_rename_in(so_library *l, u32 kind, u32 old, u32 now) {
    if ((old == now && !(kind & OVER)) || l->renamed.count >= 1u << 15) return;
    if (so_push(l, &l->renamed, kind << 28 | (old & 0xfffffff))) so_push(l, &l->renamed, now);
}
u32 so_renamed(const so_library *l, u32 kind, u32 id) { // the first entry for a number wins
    for (u32 i = 0; i + 1 < l->renamed.count; i += 2) if (l->renamed.at[i] == (kind << 28 | (id & 0xfffffff))) return l->renamed.at[i + 1];
    return id;
}
static void who_is(so_library *l, so_bytes *b) {
    u32 kind = (u32)so_read_number(b), id = (u32)so_read_number(b);
    if (kind == SOTTO_ARTIST) {
        so_str text_ = so_read_text(b), key = so_read_text(b);
        so_rename_in(l, kind, id, so_put_name(l, id, text_, key));
    } else if (kind == SOTTO_TRACK) {
        so_str hash = so_read_text(b);
        so_old_row row = { .gain = INT16_MIN };
        if (hash.size == 8) memcpy(&row.key, hash.at, 8);
        if (row.key && id && id < so_count(l, TRACKS) && l->recovering == 1) so_forget_key(l, id, row.key);
        so_put_old_row(l, id, &row);
    } else if (kind == SOTTO_ALBUM && id && id < so_count(l, ALBUMS) + MOST_AHEAD) {
        u64 t = so_read_number(b);
        if (!t || t >= so_count(l, TRACKS)) return;
        u32 p = track(l, (u32)t)->part, id_now;
        if (!so_make_rows(l, ALBUMS, id + 1)) return;
        if (so_waits(l, (u32)t) && !more(l, (u32)t)->record) {
            id_now = l->recovering == 1 ? so_album_row(l, id) : so_album_free(l, id);
            more_edit(l, (u32)t)->record = id_now;
        }
        if (!p) { so_rename_in(l, kind, id, more(l, (u32)t)->record); return; }
        if (!part(l, p)->album && (id_now = so_album_row(l, id))) so_assign(l, p, id_now);
        so_rename_in(l, kind, id, part(l, p)->album);
    }
}
static u32 row_in(const so_library *l, so_bytes *b, u32 table) { // 0: no such row
    u64 v = so_read_number(b);
    return v < so_count(l, table) ? (u32)v : 0;
}
static void again_track(so_library *l, so_bytes b) {
    u64 row = so_read_number(&b);
    u32 added = (u32)so_read_number(&b), hash = so_hash_of((so_str){ (const char *)b.at, (u32)(b.end - b.at) });
    so_track_in t;
    so_decode(&b, &t);
    if (!row || row > so_count(l, TRACKS) + MOST_AHEAD || !t.key.size || !so_make_rows(l, TRACKS, (u32)row)) return;
    u32 a = so_put_track(l, row < so_count(l, TRACKS) ? (u32)row : 0, &t, added);
    if (a) more_edit(l, a)->record = hash;
}
static void again_albums(so_library *l, u32 type, so_bytes b) {
    u32 a;
    while (b.at < b.end) {
        u64 p = so_read_number(&b), to = so_read_number(&b);
        if (type == R_ASSIGN) { a = row_in(l, &b, TRACKS); if (l->recovering) p = track(l, a)->part; } else if (l->recovering) break;
        a = p < so_count(l, PARTS) ? (u32)p : 0;
        if (!a || !part(l, a)->set || !to || to > so_count(l, ALBUMS) + MOST_AHEAD) continue;
        if (!so_make_rows(l, ALBUMS, (u32)to + 1)) return;
        if (l->recovering && part(l, a)->set && album(l, (u32)to)->flags & B_GUESS) continue; // it gets one when the albums are settled
        so_assign(l, a, (u32)to);
    }
}
static void again_list(so_library *l, so_bytes b) {
    u64 list = so_read_number(&b), at = so_read_number(&b), remove = so_read_number(&b);
    u32 n = 0, room = (u32)(b.end - b.at);
    u32 *ids = so_alloc(room, 4);
    u8 *kinds = so_alloc(room, 1);
    if (!ids || !kinds) l->broken = true; // rather do not open the library than lose these
    while (!l->broken && b.at < b.end) {
        u64 v = so_read_number(&b), id = v >> 3;
        u8 kind = (u8)(v & 7);
        if (l->renamed.count && id <= 0xfffffff) id = so_renamed(l, kind, (u32)id);
        if (!so_can_be_in(l, list, kind, id)) continue; // it was in a record that is lost
        ids[n] = (u32)id;
        kinds[n++] = kind;
    }
    if (!l->broken && list < l->list_count && at <= UINT32_MAX && remove <= UINT32_MAX) so_splice(l, (u32)list, (u32)at, (u32)remove, ids, kinds, 0, n, 0);
    so_free(ids);
    so_free(kinds);
    l->renamed.count = 0;
}
static void again_playlist(so_library *l, so_bytes b) {
    u64 list = so_read_number(&b), flags = so_read_number(&b);
    so_str title = so_read_text(&b), key = so_read_text(&b);
    if (list >= L_FIRST && list < l->list_count + MOST_AHEAD) so_set_playlist(l, (u32)list, flags & 1, flags >> 1 & 1, title, key);
}
static void again_home(so_library *l, so_bytes b) {
    for (u32 i = 0; i < 4; i++) l->section[i] = (u8)(so_read_number(&b) & 3);
    for (u32 i = 0; i < 4; i++) l->shown[i] = so_read_number(&b) != 0;
}
static void again_gain(so_library *l, so_bytes b) {
    u32 a = row_in(l, &b, TRACKS);
    if (!a) return;
    so_more *m = more_edit(l, a);
    m->track_gain = (i16)unfold_sign(so_read_number(&b));
    m->track_peak = (u16)so_read_number(&b);
    track_edit(l, a)->flags |= T_MEASURED;
}
static void again_here(so_library *l, so_bytes b) {
    u32 a = row_in(l, &b, TRACKS), c = so_read_number(&b) != 0;
    if (a && c && l->recovering && !so_there(l, a) && b.at < b.end) { // it can be played, even if nothing else is known about it yet
        so_track_in t;
        so_decode(&b, &t);
        if (t.key.size) so_put_track(l, a, &t, track(l, a)->added);
    }
    if (a) so_put_here(l, a, c);
}
static void again_album(so_library *l, so_bytes b) {
    u64 p = so_read_number(&b);
    u32 added = (u32)so_read_number(&b);
    u64 liked = so_read_number(&b);
    if (l->recovering) p = so_part_with_key(l, so_read_text(&b));
    if (!p || p >= so_count(l, PARTS)) return;
    u32 a = (u32)p;
    part_edit(l, a)->added = added;
    if (liked && part(l, a)->album) so_set_member(l, L_SAVED, SOTTO_ALBUM, part(l, a)->album, liked > 1);
    so_album_changed(l, part(l, a)->album);
}
static void do_again(so_library *l, u32 type, so_bytes b) {
    u32 a, c;
    switch (type) {
    case R_TRACK: again_track(l, b); break;
    case R_GONE: while (b.at < b.end) if (so_there(l, a = row_in(l, &b, TRACKS))) so_unlink(l, a); break;
    case R_BACK: while (b.at < b.end) if ((a = row_in(l, &b, TRACKS)) && track(l, a)->part && track(l, a)->flags & T_GONE) so_link(l, a); break;
    case R_ALBUMS: case R_ASSIGN: again_albums(l, type, b); break;
    case R_WHO: if (l->recovering) who_is(l, &b); break;
    case R_PLAYED: {
        a = row_in(l, &b, TRACKS);
        u32 when = (u32)so_read_number(&b);
        bool counts = so_read_number(&b);
        if (a) so_add_play(l, a, when, counts);
        break;
    }
    case R_WHEN: l->when = (u32)so_read_number(&b); break;
    case R_LIST: again_list(l, b); break;
    case R_MOVE: {
        u64 list = so_read_number(&b), from = so_read_number(&b), to = so_read_number(&b);
        if (list < l->list_count && from < l->lists[list].live && to < l->lists[list].live) so_move_entry(l, (u32)list, (u32)from, (u32)to, 0);
        break;
    }
    case R_PLAYLIST: again_playlist(l, b); break;
    case R_NOTE: { so_str key = so_read_text(&b), value = so_read_text(&b); so_put_note(l, key, value); break; }
    case R_HOME: again_home(l, b); break;
    case R_GAIN: again_gain(l, b); break;
    case R_HERE: again_here(l, b); break;
    case R_LENGTH: {
        a = row_in(l, &b, TRACKS);
        u64 ms = so_read_number(&b);
        if (a && ms && ms <= UINT32_MAX) so_put_length(l, a, (u32)ms);
        break;
    }
    case R_LYRICS: if ((a = row_in(l, &b, TRACKS))) so_put_lyrics(l, a, so_read_text(&b)); break;
    case R_TWIN: a = row_in(l, &b, TRACKS); c = row_in(l, &b, TRACKS); if (a && c && a != c) so_replace_track(l, a, c); break;
    case R_ALBUM: again_album(l, b); break;
    default: break; // a type from a later version
    }
}
void so_replay(void *user, u32 type, const void *bytes, u32 size) {
    so_library *l = user;
    so_bytes b = { bytes, (const u8 *)bytes + size };
    if (l->broken || l->foreign) return;
    if (type == R_MARK) {
        u64 number = so_read_number(&b);
        if (number > l->number) { l->hole = SO_MIN(l->hole, l->number); l->number = number; }
        return;
    }
    bool later = l->number++ >= l->from;
    if (type < 32 && MINE >> type & 1) l->mine = l->number;
    if (l->recovering < 2) { do_again(l, type, b); return; }
    // After a copy was restored the music is there already, so only what the user did after the copy is applied.
    if (!later || type >= 32 || !((MINE | 1u << R_WHO | 1u << R_ALBUM | 1u << R_TRACK) >> type & 1)) return;
    so_bytes all = b;
    u32 t = type == R_TRACK ? row_in(l, &b, TRACKS) : 0;
    if (!t) { do_again(l, type, all); return; }
    so_track_in in;
    so_read_number(&b);
    so_decode(&b, &in);
    if (!track(l, t)->part || !so_str_same(text_of(l, track(l, t)->key), in.key)) do_again(l, type, all); // the copy knows this track by another key
    else if (in.plays > 0) {
        track_edit(l, t)->plays = (u32)in.plays;
        track_edit(l, t)->last = SO_MAX(track(l, t)->last, (u32)SO_MIN(SO_MAX(in.last_played, 0), (i64)UINT32_MAX));
    }
}
