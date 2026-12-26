// What the user changes: likes, playlists, pins, what was opened and played; and how to undo it.
//
// All of these are lists of entries. While a change can be undone, an entry it removed stays in its place, marked with
// the number of the change, and an entry it added carries that number too. Undoing only removes these marks. Everything
// done before and after therefore stays, and each entry comes back between its old neighbours.
#include "library_data.h"

enum { MOST_RECENT = 60 };
static const u32 most_of[L_FIRST] = { [L_RECENT] = MOST_RECENT, [L_SEARCHES] = 20 };

bool so_new_lists(so_library *l) {
    if (!so_reserve(&l->lists, &l->list_room, L_FIRST)) return false;
    memset(l->lists, 0, L_FIRST * sizeof *l->lists);
    for (u32 i = 0; i < L_FIRST; i++) l->lists[i].exists = true;
    l->list_count = L_FIRST;
    return true;
}
static bool is_playlist(const so_library *l, u32 p) {
    return (p == L_LIKED || p >= L_FIRST) && p < l->list_count && l->lists[p].exists && !l->lists[p].deleted;
}
static bool can_edit(const so_library *l, u32 p) { return p != L_LIKED && is_playlist(l, p) && l->lists[p].can_edit; }

u32 so_visible(const so_library *l, u32 kind, u32 id) {
    switch (kind) {
    case SOTTO_TRACK: return id < so_count(l, TRACKS) && track(l, id)->part ? id : 0;
    case SOTTO_ALBUM: return so_album_now(l, id);
    case SOTTO_ARTIST: return so_artist_now(l, id);
    case SOTTO_PLAYLIST: return is_playlist(l, id) ? id : 0;
    default: return 0;
    }
}

// ---- Entries ----
// The slot of the live entry with this index; count when there is none.
static u32 slot_of(const so_list *x, u32 live) {
    if (x->live == x->count) return SO_MIN(live, x->count);
    for (u32 i = 0; i < x->count; i++) if (!x->entry[i].dead && !live--) return i;
    return x->count;
}
static u32 find_entry(const so_library *l, u32 list, u32 kind, u32 id) { // its index among the live entries; UINT32_MAX: not in the list
    const so_list *x = &l->lists[list];
    bool as_is = kind == SOTTO_TRACK || kind == SOTTO_PLAYLIST;
    for (u32 i = 0, live = 0; i < x->count; i++) {
        const so_entry *e = &x->entry[i];
        if (e->dead) continue;
        if (e->kind == kind && (e->id == id || (!as_is && so_visible(l, kind, e->id) == id))) return live;
        live++;
    }
    return UINT32_MAX;
}

static void entry_changed(so_library *l, u32 list, const so_entry *e, bool in) { // updates the heart of a track or an album
    if (list == L_LIKED && e->id < so_count(l, TRACKS) && e->id) {
        so_track *t = track_edit(l, e->id);
        t->flags = (u8)(in ? t->flags | T_LIKED : t->flags & ~T_LIKED);
        if (so_there(l, e->id)) { so_album_changed(l, part(l, t->part)->album); so_index_weigh(l, e->id); }
    } else if (list == L_SAVED) {
        u32 a = so_album_now(l, e->id);
        if (!a) a = e->id < so_count(l, ALBUMS) ? e->id : 0;
        if (a) { so_album *b = album_edit(l, a); b->flags = (u16)(in ? b->flags | B_LIKED : b->flags & ~B_LIKED); l->epoch++; }
    }
}

bool so_can_be_in(const so_library *l, u64 list, u32 kind, u64 id) { // checks what was read from the disk
    if (!id || id > UINT32_MAX) return false;
    if (list == L_LIKED || list >= L_FIRST) return kind == SOTTO_TRACK && id < so_count(l, TRACKS);
    return kind == SOTTO_TRACK ? id < so_count(l, TRACKS) : kind == SOTTO_ALBUM ? id < so_count(l, ALBUMS) : kind == SOTTO_ARTIST ? id < so_count(l, ARTISTS)
        : true;
}

void so_splice(so_library *l, u32 list, u32 at, u32 remove, const u32 *ids, const u8 *kinds, u8 kind, u32 count, u32 change) {
    so_list *x = &l->lists[list];
    at = SO_MIN(at, x->live);
    if (count && !so_reserve(&x->entry, &x->room, (u64)x->count + count)) { l->broken = true; return; }
    u32 slot = slot_of(x, at), to = slot;
    for (u32 i = slot; i < x->count; i++) {
        so_entry *e = &x->entry[i];
        if (remove && !e->dead) {
            remove--;
            x->live--;
            entry_changed(l, list, e, false);
            if (!change) continue;
            e->dead = change;
        }
        x->entry[to++] = *e;
        if (!remove && to == i + 1) { to = x->count; break; }
    }
    x->count = to;
    slot = slot_of(x, at);
    if (count) memmove(x->entry + slot + count, x->entry + slot, (x->count - slot) * sizeof *x->entry);
    for (u32 i = 0; i < count; i++) {
        x->entry[slot + i] = (so_entry){ .id = ids[i], .born = change, .when = list == L_RECENT ? l->when : 0, .kind = kinds ? kinds[i] : kind };
        entry_changed(l, list, &x->entry[slot + i], true);
    }
    x->count += count;
    x->live += count;
    x->summed = false;
    if (list == L_RECENT && count) l->when = 0; // moving an entry removes it first, and the date is for what goes in
}

void so_move_entry(so_library *l, u32 list, u32 from, u32 to, u32 change) {
    so_entry e = l->lists[list].entry[slot_of(&l->lists[list], from)];
    so_splice(l, list, from, 1, NULL, NULL, 0, 0, change);
    so_splice(l, list, to, 0, &e.id, &e.kind, 0, 1, change);
}

static void forget_change(so_library *l, so_change *c) { // it can no longer be undone
    if (c->type == C_NONE) return;
    so_list *x = &l->lists[c->list];
    u32 to = 0;
    if (c->type == C_DELETE && x->deleted == c->number) {
        x->deleted = UINT32_MAX;
        so_free(x->entry);
        x->entry = NULL;
        x->count = x->live = x->room = 0;
    }
    for (u32 i = 0; i < x->count; i++) {
        so_entry *e = &x->entry[i];
        if (e->dead == c->number) continue;
        if (e->born == c->number) e->born = 0;
        x->entry[to++] = *e;
    }
    x->count = to;
    c->type = C_NONE;
}
static void forget_oldest(so_library *l, u32 change) { if (change) forget_change(l, &l->change[change % SO_CHANGES]); } // makes room for the new change
// If earlier records are lost, a row number alone means nothing, so the journal also says what it stands for. Tracks in
// the snapshot are known from there.
static void say_who(so_library *l, u32 kind, u32 id) {
    if (kind == SOTTO_TRACK && id >= l->saved_rows && track(l, id)->key) {
        so_str key = text_of(l, track(l, id)->key);
        u64 hash = so_hash(key.at, key.size, 0);
        so_record(l, R_WHO);
        so_record_number(l, kind);
        so_record_number(l, id);
        so_record_text(l, (so_str){ (const char *)&hash, 8 });
        so_record_end(l);
    }
    u32 now = kind == SOTTO_ALBUM || kind == SOTTO_ARTIST ? so_visible(l, kind, id) : 0;
    if (!now) return;
    u32 by = kind == SOTTO_ALBUM ? part(l, album(l, now)->first)->first : 0;
    if (by) say_who(l, SOTTO_TRACK, by);
    so_record(l, R_WHO);
    so_record_number(l, kind);
    so_record_number(l, id);
    if (kind == SOTTO_ALBUM) so_record_number(l, by);
    else { const so_name *n = name(l, artist(l, now)->name); so_record_text(l, text_of(l, n->text)); so_record_text(l, text_of(l, n->key)); }
    so_record_end(l); // no memory: the next record fails too
}
static bool record_splice(so_library *l, u32 list, u32 at, u32 remove, const u32 *ids, const u8 *kinds, u8 kind, u32 count) {
    if (l->broken) return false;
    for (u32 i = 0; i < count; i++) say_who(l, kinds ? kinds[i] : kind, ids[i]);
    so_record(l, R_LIST);
    so_record_number(l, list);
    so_record_number(l, at);
    so_record_number(l, remove);
    for (u32 i = 0; i < count; i++) so_record_number(l, (u64)ids[i] << 3 | (kinds ? kinds[i] : kind));
    return so_record_end(l);
}
// Reserves everything that a change needs before it is recorded. The change is then made completely or not at all, and
// the library stays usable.
static bool prepared(so_library *l) { bool ok = !l->broken; l->broken = false; return ok; } // call only when l->broken was false before
static bool ready(so_library *l, u32 list, u32 count, u32 track_, u32 album_) {
    if (l->broken || !so_reserve(&l->lists[list].entry, &l->lists[list].room, (u64)l->lists[list].count + count)
        || !so_reserve(&l->touched.at, &l->touched.room, (u64)l->touched.count + 2)
        || !so_reserve(&l->albums.at, &l->albums.room, (u64)l->albums.count + 1)) return false;
    if (track_) {
        track_edit(l, track_);
        more_edit(l, track_);
        if (so_there(l, track_)) album_ = part(l, track(l, track_)->part)->album;
    }
    if (album_) album_edit(l, album_);
    return prepared(l);
}
static bool splice(so_library *l, u32 list, u32 at, u32 remove, const u32 *ids, u8 kind, u32 count, u32 change) {
    const so_list *x = &l->lists[list];
    u32 id = count ? ids[0] : remove && at < x->live ? x->entry[slot_of(x, at)].id : 0; // hearts change one at a time
    if (!ready(l, list, count, list == L_LIKED ? id : 0, list == L_SAVED ? so_album_now(l, id) : 0)) return false;
    if (!record_splice(l, list, at, remove, ids, NULL, kind, count)) return false;
    forget_oldest(l, change);
    so_splice(l, list, at, remove, ids, NULL, kind, count, change);
    return true;
}
static bool move(so_library *l, u32 list, u32 from, u32 to, u32 change) {
    if (!ready(l, list, 1, 0, 0)) return false;
    so_record(l, R_MOVE);
    so_record_number(l, list);
    so_record_number(l, from);
    so_record_number(l, to);
    if (!so_record_end(l)) return false;
    forget_oldest(l, change);
    so_move_entry(l, list, from, to, change);
    return true;
}
static void touch(so_library *l, u32 kind, u32 id) { if (l->importing) so_push(l, &l->touched, kind << 28 | (id & 0xfffffff)); }
bool so_touched(const so_library *l, u32 since, u32 kind, u32 id) {
    for (u32 i = since; i < l->touched.count; i++)
        if (l->touched.at[i] >> 28 == kind && (l->touched.at[i] == (kind << 28 | id) || so_visible(l, kind, l->touched.at[i] & 0xfffffff) == id)) return true;
    return false;
}
static void tell(so_library *l, so_change_type type, u32 kind, u32 id) {
    if (type != SO_CHANGE_PLAYED) touch(l, kind, id);
    if (l->changed) l->changed(l->changed_user, type, kind, id);
}
static void tell_list(so_library *l, u32 list) { if (list >= L_FIRST) tell(l, SO_CHANGE_PLAYLIST_TRACKS, SOTTO_PLAYLIST, list); }

void so_set_member(so_library *l, u32 list, u32 kind, u32 id, bool in) {
    u32 at = find_entry(l, list, kind, id);
    if ((at != UINT32_MAX) == in) return;
    if (in) so_splice(l, list, l->lists[list].live, 0, &id, NULL, (u8)kind, 1, 0); else so_splice(l, list, at, 1, NULL, NULL, 0, 0, 0);
}
bool so_set_heart(so_library *l, u32 list, u32 kind, u32 id, bool in) {
    if (list == L_LIKED && !(track(l, id)->flags & T_LIKED) == !in) return false;
    u32 at = list == L_LIKED && in ? UINT32_MAX : find_entry(l, list, kind, id);
    return (at != UINT32_MAX) != in && splice(l, list, in ? l->lists[list].live : at, !in, &id, (u8)kind, in, 0);
}
bool so_replace_entries(so_library *l, u32 list, const u32 *ids, u32 count) {
    so_list *x = &l->lists[list];
    bool same = x->live == count;
    for (u32 i = 0, k = 0; i < x->count && same; i++) if (!x->entry[i].dead) same = x->entry[i].id == ids[k++];
    if (same) return false;
    if (!ready(l, list, count, 0, 0) || !record_splice(l, list, 0, x->live, ids, NULL, SOTTO_TRACK, count)) return false;
    // This also ends what could be undone in this list: an undo that brings nothing back should not report success.
    x->count = x->live = 0;
    for (u32 i = 0; i < SO_CHANGES; i++)
        if (l->change[i].list == list && (l->change[i].type == C_ENTRIES || l->change[i].type == C_MOVE)) l->change[i].type = C_NONE;
    so_splice(l, list, 0, 0, ids, NULL, SOTTO_TRACK, count, 0);
    x->summed = false;
    return true;
}
void so_replace_track(so_library *l, u32 from, u32 to) {
    so_votes_for(l, from, to);
    // For a heart, title is the track, which is reported when the change is undone.
    for (u32 i = 0; i < SO_CHANGES; i++)
        if (l->change[i].type == C_ENTRIES && l->change[i].list == L_LIKED && l->change[i].title == from) l->change[i].title = to;
    if (track(l, from)->plays || track(l, from)->last) {
        so_track *t = track_edit(l, to);
        t->plays += SO_MIN(track(l, from)->plays, UINT32_MAX - t->plays);
        t->last = SO_MAX(t->last, track(l, from)->last);
        track_edit(l, from)->plays = 0;
        if (so_there(l, to)) so_album_changed(l, part(l, t->part)->album);
    }
    for (u32 p = 0; p < l->list_count; p++) {
        so_list *x = &l->lists[p];
        if (p == L_LIKED && track(l, from)->flags & T_LIKED && track(l, to)->flags & T_LIKED) {
            so_splice(l, p, find_entry(l, p, SOTTO_TRACK, from), 1, NULL, NULL, 0, 0, 0);
            continue;
        }
        for (u32 i = 0; i < x->count; i++) if (x->entry[i].kind == SOTTO_TRACK && x->entry[i].id == from) {
            if (!x->entry[i].dead) entry_changed(l, p, &x->entry[i], false);
            x->entry[i].id = to;
            if (!x->entry[i].dead) entry_changed(l, p, &x->entry[i], true);
            x->summed = false;
        }
    }
}

// ---- Undo ----
static u32 next_change(so_library *l) { // the number of the next change
    if (l->changes == UINT32_MAX) l->changes = SO_CHANGES;
    return l->changes + 1;
}
static u32 changed(so_library *l, u32 type, u32 list, u32 title) {
    u32 number = ++l->changes;
    l->change[number % SO_CHANGES] = (so_change){ number, type, list, title };
    return number;
}

static bool undo_entries(so_library *l, const so_change *c) {
    u32 list = c->list, killer = 0;
    so_list *x = &l->lists[list];
    bool one_each = list < L_FIRST;
    if (x->deleted == UINT32_MAX) return false;
    if (list == L_PINS) { // is there room for the pins that come back?
        u32 pins = 0, seen[SOTTO_MOST_PINS + 1];
        for (u32 i = 0; i < x->count && pins <= SOTTO_MOST_PINS; i++) {
            const so_entry *e = &x->entry[i];
            if (e->born == c->number || (e->dead && (e->dead != c->number || c->type != C_ENTRIES))) continue;
            u32 one = so_visible(l, e->kind, e->id) * 8 + e->kind, k = 0;
            while (k < pins && seen[k] != one) k++;
            if (one >= 8 && k == pins) seen[pins++] = one; // two albums may have become one
        }
        if (pins > SOTTO_MOST_PINS) return false;
    }
    // If a later change moved an entry that this change added, the entry still goes, wherever it is now.
    for (bool more_ = c->type != C_MOVE; more_;) {
        more_ = false;
        for (u32 i = 0; i < x->count; i++) {
            const so_entry *e = &x->entry[i];
            if (e->born != c->number || !e->dead) continue;
            const so_change *by = &l->change[e->dead % SO_CHANGES];
            if (by->number == e->dead && by->type == C_MOVE)
                for (u32 k = 0; k < x->count; k++)
                    if (x->entry[k].born == e->dead && x->entry[k].kind == e->kind && x->entry[k].id == e->id) {
                        x->entry[k].born = c->number;
                        more_ = true;
                    }
        }
    }
    // Removes for good what the change added.
    for (u32 i = 0, live = 0; i < x->count;) {
        so_entry *e = &x->entry[i];
        if (e->born != c->number) { live += !e->dead; i++; continue; }
        if (e->dead) {
            // A later change removed or moved this entry. If this change was a move, that now applies to the entry in
            // the old place.
            killer = e->dead;
            memmove(e, e + 1, (--x->count - i) * sizeof *e);
            continue;
        }
        u32 run = 1; // of live entries that were added together
        while (i + run < x->count && x->entry[i + run].born == c->number && !x->entry[i + run].dead) run++;
        for (u32 k = 0; k < run; k++) x->entry[i + k].born = 0;
        if (!splice(l, list, live, run, NULL, 0, 0, 0)) return false;
    }
    // Brings back what the change removed.
    for (u32 i = 0, live = 0; i < x->count; i++) {
        so_entry *e = &x->entry[i];
        if (e->dead != c->number) { live += !e->dead; continue; }
        if (c->type == C_MOVE && killer) { e->dead = killer; continue; }
        if (one_each) { // it may have been added again since: then the old place counts
            u32 id = list == L_LIKED ? e->id : SO_MAX(so_visible(l, e->kind, e->id), e->kind == SOTTO_PLAYLIST ? e->id : 0),
                again = find_entry(l, list, e->kind, id ? id : e->id);
            if (again != UINT32_MAX) {
                u32 slot = slot_of(x, again);
                if (!splice(l, list, again, 1, NULL, 0, 0, 0)) return false;
                if (slot < i) { i--; live--; }
                e = &x->entry[i];
            }
        }
        u32 run = 1;
        while (!one_each && i + run < x->count && x->entry[i + run].dead == c->number) run++;
        if (!ready(l, list, 0, list == L_LIKED ? e->id : 0, list == L_SAVED ? so_album_now(l, e->id) : 0)) return false;
        for (u32 k = 0; k < run; k++) say_who(l, e[k].kind, e[k].id);
        so_record(l, R_LIST);
        so_record_number(l, list);
        so_record_number(l, live);
        so_record_number(l, 0);
        for (u32 k = 0; k < run; k++) so_record_number(l, (u64)e[k].id << 3 | e[k].kind);
        if (!so_record_end(l)) return false;
        for (u32 k = 0; k < run; k++) { e[k].dead = 0; entry_changed(l, list, &e[k], true); }
        x->live += run;
        live += run;
        i += run - 1;
    }
    x->summed = false;
    return true;
}

static bool record_playlist(so_library *l, u32 p, bool exists, bool can_edit_, so_str title, so_str key) {
    if (l->broken) return false;
    so_record(l, R_PLAYLIST);
    so_record_number(l, p);
    so_record_number(l, (u64)exists | (u64)can_edit_ << 1);
    so_record_text(l, title);
    so_record_text(l, key);
    return so_record_end(l);
}
static bool save_playlist(so_library *l, u32 p, bool exists, u32 title) {
    return record_playlist(l, p, exists, l->lists[p].can_edit, text_of(l, title), text_of(l, l->lists[p].key));
}

bool so_library_undo(so_library *l, u32 number) {
    so_change *c = &l->change[number % SO_CHANGES];
    if (!number || c->number != number || c->type == C_NONE || l->broken) return false;
    so_list *x = &l->lists[c->list];
    u32 list = c->list;
    if (c->type == C_TITLE) {
        // A later change of the title now follows the one before this.
        so_change *later = NULL;
        for (u32 n = number + 1; n <= l->changes && !later; n++) if (l->change[n % SO_CHANGES].type == C_TITLE && l->change[n % SO_CHANGES].list == list)
            later = &l->change[n % SO_CHANGES];
        if (later) later->title = c->title;
        else {
            if (!save_playlist(l, list, !x->deleted, c->title)) return false;
            x->title = c->title;
            so_index_playlist(l, list);
            if (!x->deleted) tell(l, SO_CHANGE_PLAYLIST_TITLE, SOTTO_PLAYLIST, list);
        }
    } else if (c->type == C_DELETE) {
        if (x->deleted != number || !save_playlist(l, list, true, x->title)) return false;
        x->deleted = 0;
        so_index_playlist(l, list);
        tell(l, SO_CHANGE_PLAYLIST_NEW, SOTTO_PLAYLIST, list);
    } else {
        // A server is told about each heart separately.
        u32 kind = list == L_LIKED ? SOTTO_TRACK : SOTTO_ALBUM, id = c->title;
        if (!undo_entries(l, c)) return false;
        if (list == L_LIKED || list == L_SAVED) tell(l, SO_CHANGE_LIKE, kind, id); else if (!x->deleted) tell_list(l, list);
    }
    c->type = C_NONE;
    return true;
}

// ---- Likes, pins, searches ----
static void take_all(so_library *l, u32 list, u32 kind, u32 id, u32 number) { // two albums that became one may both be in the list
    for (u32 at; kind != SOTTO_TRACK && (at = find_entry(l, list, kind, id)) != UINT32_MAX;) if (!splice(l, list, at, 1, NULL, 0, 0, number)) return;
}
u32 so_library_like(so_library *l, u32 kind, sotto_id id, bool liked) {
    u32 list = kind == SOTTO_TRACK ? L_LIKED : L_SAVED;
    so_settle(l);
    if ((kind != SOTTO_TRACK && !(kind == SOTTO_ALBUM && l->saves_albums)) || !(id = so_visible(l, kind, id))) return 0;
    if (kind == SOTTO_TRACK && !!(track(l, id)->flags & T_LIKED) == liked) return 0; // saves a search through the whole list
    u32 at = kind == SOTTO_TRACK && liked ? UINT32_MAX : find_entry(l, list, kind, id), number;
    if ((at != UINT32_MAX) == liked) return 0;
    number = next_change(l);
    if (!splice(l, list, liked ? l->lists[list].live : at, !liked, &id, (u8)kind, liked, number)) return 0;
    if (!liked) take_all(l, list, kind, id, number);
    changed(l, C_ENTRIES, list, id);
    tell(l, SO_CHANGE_LIKE, kind, id);
    return number;
}

u32 so_library_pin(so_library *l, u32 kind, sotto_id id, bool pinned) {
    so_settle(l);
    if ((kind != SOTTO_ALBUM && kind != SOTTO_ARTIST && kind != SOTTO_PLAYLIST) || !(id = so_visible(l, kind, id))) return 0;
    u32 at = find_entry(l, L_PINS, kind, id);
    if ((at != UINT32_MAX) == pinned) return 0;
    if (pinned) {
        sotto_list *there = so_library_pins(l); // only those that are shown count
        bool full = !there || there->count >= SOTTO_MOST_PINS;
        sotto_free_list(there);
        if (full) return 0;
    }
    u32 number = next_change(l);
    if (!splice(l, L_PINS, pinned ? l->lists[L_PINS].live : at, !pinned, &id, (u8)kind, pinned, number)) return 0;
    if (!pinned) take_all(l, L_PINS, kind, id, number);
    return changed(l, C_ENTRIES, L_PINS, 0);
}
// Turns an index among the entries that are shown into one among all live entries.
static u32 shown_entry(const so_library *l, u32 list, u32 index) {
    const so_list *x = &l->lists[list];
    for (u32 i = 0, live = 0; i < x->count; i++) if (!x->entry[i].dead) {
        u32 kind = x->entry[i].kind, id = so_visible(l, kind, x->entry[i].id);
        bool again = false; // two albums that became one are shown once
        for (u32 k = 0; k < i && id && !again; k++) again = !x->entry[k].dead && x->entry[k].kind == kind && so_visible(l, kind, x->entry[k].id) == id;
        if (id && !again && !index--) return live;
        live++;
    }
    return UINT32_MAX;
}
u32 so_library_move_pin(so_library *l, u32 from, u32 to) {
    so_settle(l);
    u32 a = shown_entry(l, L_PINS, from), b = shown_entry(l, L_PINS, to), number;
    if (a == b || a == UINT32_MAX || b == UINT32_MAX) return 0;
    number = next_change(l);
    return move(l, L_PINS, a, b, number) ? changed(l, C_MOVE, L_PINS, 0) : 0;
}

static void remember(so_library *l, u32 list, u32 kind, u32 id, u32 when) { // puts it at the end; each thing is in the list once
    if ((kind != SOTTO_ALBUM && kind != SOTTO_ARTIST && kind != SOTTO_PLAYLIST && (kind != SOTTO_TRACK || list != L_SEARCHES))
        || !(id = so_visible(l, kind, id))) return;
    u32 at = find_entry(l, list, kind, id), live = l->lists[list].live;
    if (when) {
        so_record(l, R_WHEN);
        so_record_number(l, when);
        if (!so_record_end(l)) return;
        l->when = when;
    }
    if (at != UINT32_MAX) { if (when || at + 1 < live) move(l, list, at, live - 1, 0); return; } // to its own place too, for the date
    if (splice(l, list, live, 0, &id, (u8)kind, 1, 0) && live >= most_of[list]) splice(l, list, 0, 1, NULL, 0, 0, 0);
}
void so_library_remember_search(so_library *l, u32 kind, sotto_id id) { so_settle(l); remember(l, L_SEARCHES, kind, id, 0); }
void so_library_played_from(so_library *l, u32 kind, sotto_id id, i64 when) {
    so_settle(l);
    remember(l, L_RECENT, kind, id, (u32)SO_MIN(SO_MAX(when, 0), (i64)UINT32_MAX));
    l->when = 0; // even without memory for the change
}
i64 so_library_last_from(const so_library *l, u32 kind, sotto_id id) {
    u32 when = 0;
    for (u32 i = 0; i < l->lists[L_RECENT].count; i++) { // two albums that became one may both be there
        const so_entry *e = &l->lists[L_RECENT].entry[i];
        if (!e->dead && e->kind == kind && e->when > when && so_visible(l, kind, e->id) == id) when = e->when;
    }
    return when;
}
// Until 26 December 2026 a date was lost when the same thing was played again. The tracks still know when they were heard
// last. That is taken as the date if it fits between those of the neighbours in the list; otherwise it stays unknown.
void so_find_dates(so_library *l) {
    const so_list *x = &l->lists[L_RECENT];
    struct { u32 id, last; } of[MOST_RECENT + 1];
    u32 n = SO_MIN(x->count, (u32)SO_LEN(of)), undated = 0;
    for (u32 i = 0; i < n; i++) {
        const so_entry *e = &x->entry[i];
        of[i].last = 0;
        of[i].id = e->dead || e->when ? 0 : so_visible(l, e->kind, e->id);
        undated += of[i].id != 0;
        if (of[i].id && e->kind == SOTTO_PLAYLIST)
            for (u32 k = 0; k < l->lists[of[i].id].count; k++) {
                const so_entry *t = &l->lists[of[i].id].entry[k];
                if (!t->dead) of[i].last = SO_MAX(of[i].last, track(l, t->id)->last);
            }
    }
    for (u32 t = 1; undated && t < so_count(l, TRACKS); t++) {
        u32 last = track(l, t)->last;
        if (!last || !so_there(l, t)) continue;
        u32 a = so_track_album(l, t), who = so_track_artist(l, t);
        for (u32 i = 0; i < n; i++)
            if (of[i].id && ((x->entry[i].kind == SOTTO_ALBUM && of[i].id == a) || (x->entry[i].kind == SOTTO_ARTIST && of[i].id == who)))
                of[i].last = SO_MAX(of[i].last, last);
    }
    u32 newer = UINT32_MAX;
    for (u32 i = n; undated && i-- > 0;) {
        so_entry *e = &x->entry[i];
        u32 older = 0;
        for (u32 k = i; k-- > 0 && !older;) older = x->entry[k].dead ? 0 : x->entry[k].when;
        if (of[i].id && of[i].last >= older && of[i].last <= newer) e->when = of[i].last;
        if (!e->dead && e->when) newer = e->when;
    }
}
u32 so_library_forget_search(so_library *l, u32 kind, sotto_id id) {
    so_settle(l);
    const so_list *x = &l->lists[L_SEARCHES];
    u32 at = kind == SOTTO_NOTHING ? 0 : find_entry(l, L_SEARCHES, kind, id), n = kind == SOTTO_NOTHING ? x->live : 1, number;
    if (at == UINT32_MAX || !n) return 0;
    number = next_change(l);
    if (!splice(l, L_SEARCHES, at, n, NULL, 0, 0, number)) return 0;
    if (kind != SOTTO_NOTHING && (id = so_visible(l, kind, id))) take_all(l, L_SEARCHES, kind, id, number);
    return changed(l, C_ENTRIES, L_SEARCHES, 0);
}

// ---- Playlists ----
static so_str clean_title(const char *title, char *out, u32 room) {
    so_str s = so_str_of(title);
    return (so_str){ out, so_text_clean((so_str){ s.at, SO_MIN(s.size, 4096u) }, out, room) };
}
bool so_set_playlist(so_library *l, u32 p, bool exists, bool can_edit_, so_str title, so_str key) {
    if (p >= l->list_count) {
        if (!so_reserve(&l->lists, &l->list_room, (u64)p + 1)) { l->broken = true; return false; }
        memset(l->lists + l->list_count, 0, (p + 1 - l->list_count) * sizeof *l->lists);
        l->list_count = p + 1;
    }
    so_list *x = &l->lists[p];
    x->exists = true;
    x->deleted = exists ? 0 : UINT32_MAX;
    x->can_edit = can_edit_;
    x->title = so_text_intern(l, title);
    x->key = so_text_intern(l, key);
    so_index_playlist(l, p);
    return !l->broken;
}
sotto_id so_library_new_playlist(so_library *l, const char *title) {
    char room[1024];
    so_str t = clean_title(title, room, sizeof room);
    u32 p = l->list_count;
    if (l->broken || !so_reserve(&l->lists, &l->list_room, (u64)p + 1)) return 0;
    so_text_intern(l, t);
    if (!prepared(l) || !ready(l, L_PINS, 0, 0, 0)) return 0;
    if (!record_playlist(l, p, true, true, t, SO_STR("")) || !so_set_playlist(l, p, true, true, t, SO_STR(""))) return 0;
    tell(l, SO_CHANGE_PLAYLIST_NEW, SOTTO_PLAYLIST, p);
    return p;
}
u32 so_library_rename_playlist(so_library *l, sotto_id p, const char *title) {
    char room[1024];
    if (!can_edit(l, p)) return 0;
    so_str t = clean_title(title, room, sizeof room);
    u32 old = l->lists[p].title, now;
    if (l->broken || so_str_same(t, text_of(l, old))) return 0;
    now = so_text_intern(l, t);
    if (!prepared(l) || !now) return 0;
    if (!ready(l, p, 0, 0, 0) || !save_playlist(l, p, true, now)) return 0;
    forget_oldest(l, next_change(l));
    l->lists[p].title = now;
    so_index_playlist(l, p);
    tell(l, SO_CHANGE_PLAYLIST_TITLE, SOTTO_PLAYLIST, p);
    return changed(l, C_TITLE, p, old);
}
u32 so_library_delete_playlist(so_library *l, sotto_id p) {
    if (!can_edit(l, p) || !ready(l, p, 0, 0, 0) || !save_playlist(l, p, false, l->lists[p].title)) return 0;
    forget_oldest(l, next_change(l));
    tell(l, SO_CHANGE_PLAYLIST_GONE, SOTTO_PLAYLIST, p); // while its key can still be asked for
    l->lists[p].deleted = next_change(l);
    so_index_playlist(l, p);
    return changed(l, C_DELETE, p, 0);
}
bool so_library_playlist_over(const so_library *l, sotto_id p) { return p >= L_FIRST && p < l->list_count && l->lists[p].exists && l->lists[p].deleted; }
bool so_library_knows_track(so_library *l, so_str key) { return so_track_with_key(l, key) != 0; }
// Compares with what the file or server said last time, because the length we show may be one we measured.
u32 so_library_replaced(so_library *l, const so_track_in *t) {
    u32 id = so_track_with_key(l, t->key);
    if (!id || track(l, id)->flags & T_GONE) return 0;
    const so_format *a = format(l, track(l, id)->format);
    const sotto_format *b = &t->format;
    u32 was = more(l, id)->file_length, rate = track(l, id)->kbps, most = SO_MAX(rate, b->kbps);
    bool other = (a->codec && b->codec && a->codec != b->codec) || (rate && b->kbps && most - SO_MIN(rate, b->kbps) > most / 10)
        || (was && t->length_ms && SO_MAX(was, t->length_ms) - SO_MIN(was, t->length_ms) > 1000);
    return other ? id : 0;
}
void so_library_playlist_key(so_library *l, sotto_id p, so_str key) {
    if (p < L_FIRST || !is_playlist(l, p) || l->broken) return;
    u32 k = so_text_intern(l, key);
    if (!prepared(l) || !ready(l, p, 0, 0, 0) || !record_playlist(l, p, true, l->lists[p].can_edit, text_of(l, l->lists[p].title), key)) return;
    l->lists[p].key = k;
    touch(l, SOTTO_PLAYLIST, p);
}
u32 so_library_playlist_add(so_library *l, sotto_id p, u32 kind, sotto_id id) {
    if (p == L_LIKED) return kind == SOTTO_TRACK ? so_library_like(l, kind, id, true) : 0;
    if (!can_edit(l, p)) return 0;
    sotto_list *tracks = so_library_list(l, SOTTO_TRACK, kind, id, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    u32 number = tracks && tracks->count ? next_change(l) : 0;
    if (number) number = splice(l, p, l->lists[p].live, 0, tracks->ids, SOTTO_TRACK, tracks->count, number) ? changed(l, C_ENTRIES, p, 0) : 0;
    so_free(tracks);
    if (number) tell_list(l, p);
    return number;
}
u32 so_library_playlist_remove(so_library *l, sotto_id p, u32 index, u32 count) {
    if (p == L_LIKED) { // this list is shown in reverse, and each entry is a separate heart
        const so_list *x = &l->lists[p];
        return count == 1 && index < x->live ? so_library_like(l, SOTTO_TRACK, x->entry[slot_of(x, x->live - 1 - index)].id, false) : 0;
    }
    if (!can_edit(l, p) || index >= l->lists[p].live || !count) return 0;
    count = SO_MIN(count, l->lists[p].live - index);
    u32 number = next_change(l);
    if (!splice(l, p, index, count, NULL, 0, 0, number)) return 0;
    changed(l, C_ENTRIES, p, 0);
    tell_list(l, p);
    return number;
}
u32 so_library_playlist_move(so_library *l, sotto_id p, u32 from, u32 to) {
    if (!can_edit(l, p) || from == to || from >= l->lists[p].live || to >= l->lists[p].live) return 0;
    u32 number = next_change(l);
    if (!move(l, p, from, to, number)) return 0;
    changed(l, C_MOVE, p, 0);
    tell_list(l, p);
    return number;
}

u32 so_library_playlists(so_library *l, const sotto_id *ids, u32 count, sotto_playlist *out) {
    u32 found = 0;
    so_settle(l);
    for (u32 i = 0; i < count; i++) {
        out[i] = (sotto_playlist){ .title = "" };
        if (!is_playlist(l, ids[i])) continue;
        so_list *x = &l->lists[ids[i]];
        if (!x->summed || x->epoch != l->epoch) { // computed once after each change
            x->length = x->covers = 0;
            for (u32 k = 0; k < x->count; k++) {
                const so_entry *e = &x->entry[ids[i] == L_LIKED ? x->count - 1 - k : k];
                if (e->dead) continue;
                x->length += track(l, e->id)->length;
                u32 cover = x->covers < SO_LEN(x->cover) ? so_track_cover(l, e->id) : 0, c = 0;
                while (cover && c < x->covers && x->cover[c] != cover) c++;
                if (cover && c == x->covers) x->cover[x->covers++] = cover;
            }
            x->summed = true;
            x->epoch = l->epoch;
        }
        out[i] = (sotto_playlist){ .id = ids[i], .title = text(l, x->title), .tracks = x->live, .length = x->length, .covers = x->covers,
            .can_edit = ids[i] != L_LIKED && x->can_edit };
        memcpy(out[i].cover, x->cover, x->covers * sizeof(sotto_id));
        found++;
    }
    return found;
}

// ---- Plays, downloads, lyrics, notes ----
void so_add_play(so_library *l, u32 t, u32 when, bool counts) {
    so_track *x = track_edit(l, t);
    if (counts && x->plays < UINT32_MAX) x->plays++;
    x->last = SO_MAX(x->last, when);
    if (!so_there(l, t)) return;
    u32 a = part(l, x->part)->album;
    if (a && !(album(l, a)->flags & B_DIRTY)) { // updates the sums without looking at all tracks
        so_album *b = album_edit(l, a);
        b->plays += counts;
        b->last = SO_MAX(b->last, x->last);
    }
    so_index_weigh(l, t);
}
void so_library_played(so_library *l, sotto_id t, i64 when, bool counts) {
    if (!counts || !so_visible(l, SOTTO_TRACK, t) || !ready(l, L_LIKED, 0, t, 0)) return;
    u32 at = (u32)SO_MIN(SO_MAX(when, 0), (i64)UINT32_MAX);
    say_who(l, SOTTO_TRACK, t);
    so_record(l, R_PLAYED);
    so_record_number(l, t);
    so_record_number(l, at);
    so_record_number(l, counts);
    if (!so_record_end(l)) return;
    so_add_play(l, t, at, counts);
    tell(l, SO_CHANGE_PLAYED, SOTTO_TRACK, t);
}
void so_put_here(so_library *l, u32 t, bool here) {
    so_track *x = track_edit(l, t);
    x->flags = (u8)(here ? x->flags | T_HERE : x->flags & ~T_HERE);
    if (so_there(l, t)) so_album_changed(l, part(l, x->part)->album);
}
void so_library_set_here(so_library *l, sotto_id t, bool here) {
    if (!so_visible(l, SOTTO_TRACK, t) || !!(track(l, t)->flags & T_HERE) == here || !ready(l, L_LIKED, 0, t, 0)) return;
    so_record(l, R_HERE);
    so_record_number(l, t);
    so_record_number(l, here);
    // The track can now be played without the server, so the record has all of its data.
    if (here && so_there(l, t) && part(l, track(l, t)->part)->flags & P_SERVER) {
        char names[SO_NAMES_ROOM];
        so_track_in all;
        so_track_back(l, t, &all, names);
        so_encode(l, &all);
    }
    if (so_record_end(l)) so_put_here(l, t, here);
}
void so_put_length(so_library *l, u32 t, u32 ms) {
    so_track *x = track_edit(l, t);
    x->length = ms;
    x->flags |= T_TIMED;
    for (u32 p = 0; p < l->list_count; p++) l->lists[p].summed = false;
    if (so_there(l, t)) so_album_changed(l, part(l, x->part)->album);
}
void so_library_set_length(so_library *l, sotto_id t, u32 ms) {
    if (!ms || !so_visible(l, SOTTO_TRACK, t) || track(l, t)->length == ms || !ready(l, L_LIKED, 0, t, 0)) return;
    so_record(l, R_LENGTH);
    so_record_number(l, t);
    so_record_number(l, ms);
    if (so_record_end(l)) so_put_length(l, t, ms);
}
static void lyrics_are(so_library *l, u32 t, u32 at) {
    l->unused += text_of(l, more(l, t)->lyrics).size;
    more_edit(l, t)->lyrics = at;
    if (so_there(l, t)) so_index_track(l, t, true);
}
void so_put_lyrics(so_library *l, u32 t, so_str words) { lyrics_are(l, t, so_text_add(l, words)); }
void so_library_set_lyrics(so_library *l, sotto_id t, so_str words) {
    for (u32 i = 0; i < words.size; i++) if (!words.at[i]) words.size = i;
    if (!so_visible(l, SOTTO_TRACK, t) || l->broken || so_str_same(words, text_of(l, more(l, t)->lyrics))) return;
    u32 at = so_text_add(l, words);
    if (!prepared(l) || !ready(l, L_LIKED, 0, t, 0)) return;
    so_record(l, R_LYRICS);
    so_record_number(l, t);
    so_record_text(l, words);
    if (so_record_end(l)) lyrics_are(l, t, at);
}
const char *so_library_lyrics(so_library *l, sotto_id t, bool *elsewhere) {
    t = so_visible(l, SOTTO_TRACK, t);
    if (elsewhere) *elsewhere = track(l, t)->flags & T_LYRICS_ELSEWHERE;
    return more(l, t)->lyrics ? text(l, more(l, t)->lyrics) : NULL;
}

void so_library_set_gain(so_library *l, sotto_id t, float gain, float peak) {
    if (!so_visible(l, SOTTO_TRACK, t) || !(gain > -300 && gain < 300) || !ready(l, L_LIKED, 0, t, 0)) return;
    i32 g = (i32)(gain * 100 + (gain < 0 ? -0.5f : 0.5f));
    u32 p = peak >= 0 && peak < 3.99f ? (u32)(peak * 16384 + 0.5f) : UINT16_MAX;
    so_record(l, R_GAIN);
    so_record_number(l, t);
    so_record_number(l, (u32)(g < 0 ? -g * 2 - 1 : g * 2));
    so_record_number(l, p);
    if (!so_record_end(l)) return;
    more_edit(l, t)->track_gain = (i16)g;
    more_edit(l, t)->track_peak = (u16)p;
    track_edit(l, t)->flags |= T_MEASURED;
}

static u32 note_at(const so_library *l, u32 key) {
    u32 i = 0;
    while (i < l->note_count && l->notes[i].key != key) i++;
    return i;
}
void so_notes_free(so_note *n, u32 count) { for (u32 i = 0; n && i < count; i++) so_free(n[i].value); }
char *so_note_copy(so_str value) {
    char *v = so_resize(NULL, (size_t)value.size + 1, 1);
    if (v && value.size) memcpy(v, value.at, value.size);
    if (v) v[value.size] = 0;
    return v;
}
static void put_note(so_library *l, u32 key, char *value, u32 size) { // takes ownership of value
    u32 i = note_at(l, key);
    if (!key || !value || (i == l->note_count && !so_reserve(&l->notes, &l->note_room, (u64)i + 1))) { l->broken |= key != 0; so_free(value); return; }
    if (i < l->note_count) so_free(l->notes[i].value); else l->note_count++;
    l->notes[i] = (so_note){ key, size, value };
}
void so_put_note(so_library *l, so_str key, so_str value) { put_note(l, so_text_intern(l, key), so_note_copy(value), value.size); }
const char *so_library_note(so_library *l, const char *key) {
    u32 k = so_text_known(l, so_str_of(key)), i = k ? note_at(l, k) : l->note_count;
    return i < l->note_count ? l->notes[i].value : "";
}
void so_library_set_note(so_library *l, const char *key, const char *value) {
    if (!key || !*key || !strcmp(so_library_note(l, key), value ? value : "") || l->broken) return;
    so_str v = so_str_of(value);
    u32 k = so_text_intern(l, so_str_of(key));
    char *copy = so_note_copy(v);
    bool good = prepared(l) && copy && so_reserve(&l->notes, &l->note_room, (u64)l->note_count + 1);
    if (good) {
        so_record(l, R_NOTE);
        so_record_text(l, so_str_of(key));
        so_record_text(l, v);
        good = so_record_end(l);
    }
    if (good) put_note(l, k, copy, v.size); else so_free(copy);
}
void so_library_home_order(so_library *l, u8 section[4], u8 shown[4]) { memcpy(section, l->section, 4); memcpy(shown, l->shown, 4); }
void so_library_set_home_order(so_library *l, const u8 section[4], const u8 shown[4]) {
    u32 all = 0;
    for (u32 i = 0; i < 4; i++) all |= section[i] < 4 ? 1u << section[i] : 0;
    if (all != 15 || l->broken) return; // each section must appear exactly once
    so_record(l, R_HOME);
    for (u32 i = 0; i < 4; i++) so_record_number(l, section[i]);
    for (u32 i = 0; i < 4; i++) so_record_number(l, shown[i] != 0);
    if (!so_record_end(l)) return;
    for (u32 i = 0; i < 4; i++) { l->section[i] = section[i]; l->shown[i] = shown[i] != 0; }
}
void so_library_on_change(
    so_library *l, void (*changed_)(void *user, so_change_type type, u32 kind, sotto_id id), void (*before_group)(void *user), void *user) {
    l->changed = changed_;
    l->before_group = before_group;
    l->changed_user = user;
}

// ---- Lists in a snapshot: their number, then the flags, title, key and entries of each, then the dates in Recent ----
void so_write_lists(so_library *l) {
    so_record_number(l, l->list_count);
    for (u32 p = 0; p < l->list_count; p++) {
        const so_list *x = &l->lists[p];
        bool for_good = !x->exists || x->deleted == UINT32_MAX;
        so_record_number(l, (u64)x->exists | (u64)(x->deleted != 0) << 1 | (u64)x->can_edit << 2);
        so_record_text(l, text_of(l, x->title));
        so_record_text(l, text_of(l, x->key));
        so_record_number(l, for_good ? 0 : x->live);
        for (u32 i = 0; i < x->count && !for_good; i++) if (!x->entry[i].dead) so_record_number(l, (u64)x->entry[i].id << 3 | x->entry[i].kind);
    }
    for (u32 i = 0; i < l->lists[L_RECENT].count; i++) {
        const so_entry *e = &l->lists[L_RECENT].entry[i];
        if (e->dead || !e->when) continue;
        so_record_number(l, (u64)e->id << 3 | e->kind);
        so_record_number(l, e->when);
    }
}
void so_read_lists(so_library *l, so_bytes *b) {
    u64 count = so_read_number(b);
    for (u32 p = 0; p < count && b->at < b->end && !l->broken; p++) {
        u64 flags = so_read_number(b);
        so_str title = so_read_text(b), key = so_read_text(b);
        u64 live = so_read_number(b);
        if (p >= L_FIRST && !so_set_playlist(l, p, !(flags & 2), flags & 4, title, key)) return;
        so_list *x = &l->lists[p];
        if (p >= L_FIRST) x->exists = flags & 1;
        if (live > (u64)(b->end - b->at)) return;
        if (!so_reserve(&x->entry, &x->room, live)) { l->broken = true; return; }
        for (u32 i = 0; i < live; i++) {
            u64 v = so_read_number(b);
            so_entry e = { .id = (u32)(v >> 3), .kind = (u8)(v & 7) };
            if (!so_can_be_in(l, p, e.kind, v >> 3)) continue;
            x->entry[x->count++] = e;
        }
        x->live = x->count;
    }
    while (b->at < b->end) {
        u64 v = so_read_number(b), when = so_read_number(b);
        so_list *x = &l->lists[L_RECENT];
        for (u32 i = 0; i < x->count; i++) if (((u64)x->entry[i].id << 3 | x->entry[i].kind) == v) x->entry[i].when = (u32)when;
    }
}
