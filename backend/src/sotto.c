// Opening and closing, events, settings, saving, undo, changes of source and the core thread. For locks and threads see
// sotto_in.h.
//
// Closing has a fixed order, as each part points into the next one:
//   1. the player lets go of every source, which closes every ae_io
//   2. so_streams_close, on the core thread or after it has ended; the so_wanted blocks may only be freed after this
//   3. so_server_free, so_net_free, so_curl_free
// One place is closed in the same order when the source changes. Every ae_io holds its place (refs), so close_old waits
// for the player. Signing in again to a server that is open keeps the server and gives it the new token.
#include "sotto_in.h"
#include <stdio.h>

char *so_join(const char *a, const char *b) {
    size_t n = strlen(a), m = b ? strlen(b) + 1 : 0;
    char *t = so_alloc(n + m + 1, 1);
    if (!t) return NULL;
    memcpy(t, a, n);
    if (b) { t[n] = '/'; memcpy(t + n + 1, b, m - 1); }
    return t;
}

// ---- The lock and the events ----
void so_enter(sotto *s) { so_lock(&s->next); so_lock(&s->lock); so_unlock(&s->next); }
void so_leave(sotto *s) {
    bool wake = s->wake_due;
    s->wake_due = false;
    so_unlock(&s->lock);
    if (wake && s->host.wake) s->host.wake(s->host.user);
}

// Adds an event unless the same one is waiting already. There are at most SO_EVENTS_EACH of one type; the next one
// replaces them all by one with id 0. So the table is never full.
// The host is woken by the first event after it has read all earlier ones. `woken` only changes with the lock held, so
// no event can slip in unseen between the two.
void so_emit(sotto *s, u32 type, u32 kind, sotto_id id, i32 problem) {
    u32 same = 0;
    // Pins, recent and sections show the names and sizes of playlists.
    if (type == SOTTO_EVENT_PLAYLISTS) so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0);
    if (type == SOTTO_EVENT_SOURCE) { // all others are about the source before
        u32 kept = 0;
        for (u32 i = 0; i < s->event_count; i++) {
            sotto_event e = s->events[i];
            if (e.type == SOTTO_EVENT_SIGN_IN || e.type == SOTTO_EVENT_OUTPUTS || (e.type == SOTTO_EVENT_PROBLEM && e.kind == SOTTO_NOTHING))
                s->events[kept++] = e;
        }
        s->event_count = kept;
    }
    for (u32 i = 0; i < s->event_count; i++) {
        sotto_event *e = &s->events[i];
        if ((u32)e->type != type) continue;
        if (type == SOTTO_EVENT_TRACK) { e->id = id; return; }
        if ((e->kind == kind && e->id == id && e->problem == problem) || (!e->id && type != SOTTO_EVENT_PROBLEM)) return;
        same++;
    }
    if (same == SO_EVENTS_EACH) {
        u32 kept = 0;
        // So many problems with tracks say enough. But a full disk must be told, so it takes the place of one of them.
        if (type == SOTTO_EVENT_PROBLEM) {
            for (u32 i = 0; i < s->event_count && kind == SOTTO_NOTHING; i++)
                if ((u32)s->events[i].type == type && s->events[i].kind != SOTTO_NOTHING) {
                    s->events[i] = (sotto_event){ (i32)type, problem, kind, id };
                    return;
                }
            return;
        }
        for (u32 i = 0; i < s->event_count; i++) if ((u32)s->events[i].type != type) s->events[kept++] = s->events[i];
        s->event_count = kept;
        kind = 0;
        id = 0;
    }
    s->events[s->event_count++] = (sotto_event){ (i32)type, problem, kind, id };
    if (!s->woken) s->woken = s->wake_due = true;
}

SOTTO_API int32_t sotto_next_event(sotto *s, sotto_event *out) {
    so_enter(s);
    bool any = s->event_count != 0;
    if (any) {
        *out = s->events[0];
        memmove(s->events, s->events + 1, --s->event_count * sizeof *s->events);
        if (out->type == SOTTO_EVENT_SOURCE && (s->old || s->dead)) {
            for (so_place *p = s->old; p; p = p->next) p->read = true;
            for (so_dead *d = s->dead; d; d = d->next) d->read = true;
            so_poke(s, DO_CLOSE);
        }
    } else {
        *out = (sotto_event){ 0 };
        s->woken = false;
    }
    so_leave(s);
    return any;
}

void so_poke(sotto *s, u32 todo) {
    s->todo |= todo;
    so_cond_signal(&s->more);
}
void so_tell(sotto *s, i32 problem) {
    if (problem) s->to_tell = problem;
    if (problem) so_poke(s, DO_LOOK);
}

// ---- Settings: what belongs to the app and not to one source ----
// The first letter of a key is its group:
//   a  notes of the app                      s  our own settings
//   f  folders                               x  folders that were removed, until a scan has removed their tracks
//   k  downloads that are not finished       w  what waits for a server (the library has it too)
//   h  sources that have music               o  folders of signed-out accounts that are not deleted yet
//   d  removed downloads whose files are still here, until that can no longer be undone
enum { RECORD_SET = 1, RECORD_DELETE = 2, SECTION_SETTINGS = 0x53455453 };

so_link *so_table_at(const so_table *t, u64 hash) {
    so_link *l = t->slots ? t->slots[hash & t->mask] : NULL;
    while (l && l->hash != hash) l = l->same;
    return l;
}
bool so_table_add(so_table *t, so_link *l) {
    if (!t->slots || t->count > t->mask) {
        u32 size = t->slots ? (t->mask + 1) * 2 : 64;
        so_link **slots = so_alloc(size, sizeof *slots);
        if (!slots && !t->slots) return false; // without larger slots the table still works, only slower
        for (u32 i = 0; slots && t->slots && i <= t->mask; i++) for (so_link *n; (n = t->slots[i]);) {
            t->slots[i] = n->same;
            n->same = slots[n->hash & (size - 1)];
            slots[n->hash & (size - 1)] = n;
        }
        if (slots) { so_free(t->slots); t->slots = slots; t->mask = size - 1; }
    }
    l->same = t->slots[l->hash & t->mask];
    t->slots[l->hash & t->mask] = l;
    t->count++;
    return true;
}
static void table_remove(so_table *t, so_link *l) {
    so_link **at = &t->slots[l->hash & t->mask];
    while (*at != l) at = &(*at)->same;
    *at = l->same;
    t->count--;
}
void so_table_free(so_table *t) { so_free(t->slots); *t = (so_table){ 0 }; }

static u64 hash_of(char group, const char *key) { return so_hash(key, strlen(key), (u8)group); }
static so_setting *setting_at(sotto *s, char group, const char *key) {
    so_link *l = so_table_at(&s->settings_by_key, hash_of(group, key));
    while (l && (((so_setting *)l)->key[0] != group || strcmp(((so_setting *)l)->key + 1, key))) l = l->same;
    return (so_setting *)l;
}
static void free_setting(so_setting *t) { if (!t->pooled) so_free(t->value); so_free(t); }
const char *so_get_setting(sotto *s, char group, const char *key, u32 *size) {
    const so_setting *t = setting_at(s, group, key);
    if (size) *size = t ? t->size : 0;
    return t ? t->value : NULL;
}
// key begins with its group. false: no memory.
static bool put_setting(sotto *s, const char *key, const void *value, u32 size) {
    so_setting *t = setting_at(s, key[0], key + 1);
    if (!value) {
        if (!t) return true;
        s->setting_bytes -= strlen(t->key) + t->size;
        table_remove(&s->settings_by_key, &t->link);
        if (t->before) t->before->next = t->next; else s->settings = t->next;
        if (t->next) t->next->before = t->before; else s->last_setting = t->before;
        free_setting(t);
        return true;
    }
    bool pooled = key[0] == 'a'; // the app may still use the old value, so it is never freed
    char *copy = pooled ? (char *)so_pool_intern(s->pool, (so_str){ value, size }) : so_alloc((size_t)size + 1, 1);
    if (!copy) return false;
    if (!pooled && size) memcpy(copy, value, size);
    if (!t) {
        const char *name = so_pool_intern(s->pool, so_str_of(key));
        if ((t = name ? so_alloc(1, sizeof *t) : NULL)) *t = (so_setting){ .link.hash = hash_of(key[0], key + 1), .key = name, .before = s->last_setting };
        if (!t || !so_table_add(&s->settings_by_key, &t->link)) { so_free(t); if (!pooled) so_free(copy); return false; }
        if (t->before) t->before->next = t; else s->settings = t;
        s->last_setting = t;
        s->setting_bytes += strlen(name);
    } else if (!t->pooled) so_free(t->value);
    s->setting_bytes += size;
    s->setting_bytes -= t->size;
    t->value = copy;
    t->size = size;
    t->pooled = pooled;
    return true;
}
static void read_record(void *user, u32 type, const void *bytes, u32 size) {
    const char *key = bytes, *end = size ? memchr(key, 0, size) : NULL;
    if (!end || end == key) return;
    u32 n = (u32)(end - key) + 1;
    if (type == RECORD_SET) put_setting(user, key, key + n, size - n);
    else if (type == RECORD_DELETE) put_setting(user, key, NULL, 0);
}
static bool write_record(so_line *line, const char *key, const void *value, u32 size) {
    so_line_str(line, (so_str){ key, (u32)strlen(key) + 1 }); // with the zero at its end
    so_line_str(line, (so_str){ value, size });
    return !line->bad;
}
// One bad sector must not cost the user their folders and sign-ins, so most settings are in a second file as well. What
// changes all the time is not.
static bool is_copied(const char *key) { return key && key[0] != 'k' && key[0] != 'd' && strcmp(key, "splayer") && strcmp(key, "splayer of"); }
// Both files hold a number that is raised with each change of a copied setting. It tells which of the two is newer. 0:
// there is no number yet, or it cannot be right.
static u64 as_number(const void *value, u32 size) { u64 n = value && size == 8 ? so_l64(value) : 0; return n >> 48 ? 0 : n; }
static u64 number_here(sotto *s) { u32 size = 0; const char *v = so_get_setting(s, 's', "number", &size); return as_number(v, size); }
bool so_set_setting(sotto *s, char group, const char *key, const void *value, u32 size) {
    const so_setting *t = setting_at(s, group, key);
    if (t ? value && t->size == size && !memcmp(t->value, value, size) : !value) return true;
    bool new = !t;
    so_line name = { 0 }, record = { 0 };
    so_line_str(&name, (so_str){ &group, 1 });
    so_line_add(&name, key);
    char *full = so_line_take(&name);
    bool ok = full && write_record(&record, full, value ? value : "", value ? size : 0) && put_setting(s, full, value, size);
    bool counts = is_copied(full) && strcmp(full, "snumber");
    s->copy_due |= counts;
    if (ok && so_store_add(s->store, value ? RECORD_SET : RECORD_DELETE, record.at, record.size)) {
        ok = false;
        if (new) put_setting(s, full, NULL, 0); // undoes it; deleting needs no memory
    }
    so_free(full);
    so_free(record.at);
    so_changed_something(s);
    if (!ok) so_tell(s, SOTTO_NO_MEMORY);
    if (counts) { u64 n = number_here(s) + 1; so_set_setting(s, 's', "number", &n, 8); } // in the same group of the journal
    return ok;
}

static void put_record(so_line *all, const so_setting *t) {
    u32 size = (u32)strlen(t->key) + 1 + t->size;
    so_line_str(all, (so_str){ (const char *)&size, 4 });
    write_record(all, t->key, t->value, t->size);
}
// Writes a new snapshot when the journal is much larger than what it holds.
static void compact(sotto *s) {
    so_snapshot *n = NULL;
    so_line all = { 0 };
    so_enter(s);
    // After SOTTO_NO_MEMORY a change is missing in the journal, and only a snapshot has everything. The same is true
    // after a snapshot that failed at its very end: until there is a new one, the store takes nothing. That looks like
    // a full disk, so a snapshot is tried when a problem is still there a minute later.
    i32 problem = so_store_problem(s->store);
    bool large = !problem && (s->compact_soon || so_store_journal_bytes(s->store) > 65536 + 4 * s->setting_bytes);
    s->compact_soon = false;
    if ((large || problem == SOTTO_NO_MEMORY || (problem && s->commits_failed > 1)) && !so_store_begin(s->store, &n)) {
        for (const so_setting *t = s->settings; t; t = t->next) put_record(&all, t);
        so_store_cut(n);
    }
    so_leave(s);
    if (n) so_store_finish(n, !all.bad && !so_store_put(n, SECTION_SETTINGS, all.at, all.size));
    so_free(all.at);
}

static void copy_record(void *user, u32 type, const void *bytes, u32 size) {
    const char *key = bytes, *end = size ? memchr(key, 0, size) : NULL;
    (void)type;
    if (end && end != key) so_set_setting(user, key[0], key + 1, end + 1, size - (u32)(end - key) - 1);
}
static void read_settings(void *user, const u8 *p, size_t size, void (*record)(void *user, u32 type, const void *bytes, u32 size)) {
    for (size_t at = 0; p && size - at >= 4;) {
        u32 n = so_l32(p + at);
        at += 4;
        if (n > size - at) break;
        record(user, RECORD_SET, p + at, n);
        at += n;
    }
}
// Writes the second file: a hash of the rest, then the records as in the section of the store. Called with `writing`,
// after the store was written.
static void save_copy(sotto *s) {
    so_line all = { 0 };
    u64 hash = 0;
    so_enter(s);
    bool due = s->copy_due;
    s->copy_due = false;
    so_line_str(&all, (so_str){ (const char *)&hash, 8 });
    for (const so_setting *t = s->settings; due && t; t = t->next) if (is_copied(t->key)) put_record(&all, t);
    so_leave(s);
    char *path = due && !all.bad ? so_join(s->data_folder, "settings") : NULL;
    if (path) {
        hash = so_hash(all.at + 8, all.size - 8, 0);
        memcpy(all.at, &hash, 8);
    }
    if (due && (!path || so_file_save(path, all.at, all.size))) { so_enter(s); s->copy_due = true; so_leave(s); } // try again with the next save
    so_free(path);
    so_free(all.at);
}
typedef struct comparing { sotto *s; u32 same, all; u64 number; } comparing;
static void compare_record(void *user, u32 type, const void *bytes, u32 size) {
    comparing *c = user;
    const char *key = bytes, *end = size ? memchr(key, 0, size) : NULL;
    const so_setting *t = end && end != key ? setting_at(c->s, key[0], key + 1) : NULL;
    (void)type;
    if (end && !strcmp(key, "snumber")) c->number = as_number(end + 1, size - (u32)(end - key) - 1);
    c->all++;
    c->same += t && t->size == size - (u32)(end - key) - 1 && !memcmp(t->value, end + 1, t->size);
}
// Reads the second file, and returns whether it is whole and says the same as the store. It is older than the store
// when the disk was full at the end. It is newer when the store has lost its end, which leaves no trace. Then the
// second file replaces the settings; so it does when the store is known to have lost something.
static bool read_copy(sotto *s, bool lost) {
    u8 *all = NULL;
    size_t size = 0;
    char *path = so_join(s->data_folder, "settings");
    bool ok = path && !so_file_load(path, SO_STORE_MOST_RECORD, &all, &size) && size >= 8 && so_l64(all) == so_hash(all + 8, size - 8, 0);
    comparing c = { s, 0, 0, 0 };
    if (ok) read_settings(&c, all + 8, size - 8, compare_record);
    if (ok && (lost || c.number > number_here(s))) { // through the journal, so that the store has them again
        for (so_setting *t = s->settings, *next; t; t = next) { next = t->next; if (is_copied(t->key)) so_set_setting(s, t->key[0], t->key + 1, NULL, 0); }
        read_settings(s, all + 8, size - 8, copy_record);
    } else if (ok) {
        u32 here = 0;
        for (const so_setting *t = s->settings; t; t = t->next) here += is_copied(t->key);
        ok = c.same == here && c.all == here;
    }
    so_free(path);
    so_free(all);
    return ok;
}
static i32 open_settings(sotto *s) {
    char *folder = so_join(s->data_folder, "app");
    so_store_report report;
    i32 r = folder ? so_store_open(folder, &s->store, &report) : SOTTO_NO_MEMORY;
    so_free(folder);
    if (r) return r;
    size_t size = 0;
    const void *p = so_store_section(s->store, SECTION_SETTINGS, &size);
    read_settings(s, p, size, read_record);
    r = so_store_replay(s->store, read_record, s);
    so_store_release(s->store);
    bool lost = report.snapshot_lost || report.sections_lost || report.records_lost;
    bool copy = r || read_copy(s, lost || !s->settings);
    so_tell(s, lost ? SOTTO_BAD_FILE : SOTTO_OK);
    s->copy_due |= lost || (!copy && s->settings);
    s->compact_soon = lost || report.from_backup;
    if (s->compact_soon || s->copy_due) so_changed_something(s);
    return r;
}

SOTTO_API const char *sotto_get_note(sotto *s, const char *key) {
    so_enter(s);
    const char *v = so_get_setting(s, 'a', key ? key : "", NULL);
    so_leave(s);
    return v ? v : "";
}
SOTTO_API void sotto_set_note(sotto *s, const char *key, const char *value) {
    if (!key) return;
    so_enter(s);
    so_set_setting(s, 'a', key, value, value ? so_str_of(value).size : 0);
    so_leave(s);
}

// ---- Saving ----
void so_save_soon(sotto *s) {
    if (s->commit_at) return;
    s->commit_at = so_now() + 300; // so that several changes are written together
    so_poke(s, DO_LOOK);
}
void so_changed_something(sotto *s) {
    s->changed = true;
    if (s->commits_failed && s->commit_at > so_now() + 300) s->commit_at = 0; // the next try is not due for a minute, but the user must hear now
    so_save_soon(s);
}
static void save_player(sotto *s) {
    u8 *bytes = NULL;
    size_t size = 0;
    so_lock(&s->order); // the queue and the name of its source must match
    if (so_player_save(s->player, &bytes, &size) || size > SO_STORE_MOST_RECORD / 2) { so_unlock(&s->order); so_free(bytes); return; }
    so_enter(s);
    bool changed = s->changed;
    so_set_setting(s, 's', "player", bytes, (u32)size);
    so_set_setting(s, 's', "player of", s->place->folder, (u32)strlen(s->place->folder));
    s->changed = changed; // the place in the queue is saved by itself, again and again
    so_leave(s);
    so_unlock(&s->order);
    so_free(bytes);
}
// Writes all changes made until now; only the caller waits for the disk. Called with `writing`. Returns the problem of
// the library, if any.
static i32 commit(sotto *s, so_place *p, bool sync) {
    so_enter(s);
    so_library_group(p->library);
    so_store_group(s->store);
    s->commit_at = 0;
    bool tell = s->changed || !s->commits_failed;
    s->changed = false;
    so_leave(s);
    // The library goes first, so that the queue finds its tracks. When the library cannot be written the settings still
    // are: so_forget_lost mends the queue at the next start.
    i32 r = so_library_write(p->library, sync), r2 = so_store_write(s->store, sync);
    save_copy(s);
    so_enter(s);
    if (!r && !r2) {
        bool again = s->commits_failed != 0;
        s->commits_failed = 0;
        so_leave(s);
        if (again) so_place_room(p);
        return r;
    }
    s->commits_failed++;
    if (tell) so_emit(s, SOTTO_EVENT_PROBLEM, SOTTO_NOTHING, 0, r ? r : r2);
    so_make_room(s);
    // The disk may be full: everything stays in memory, and is tried again in a minute, or soon if more has changed since.
    if (!s->changed) s->commit_at = so_now() + 60000;
    so_leave(s);
    return r;
}
void so_save_settings(sotto *s) { // the settings are on the disk when this returns, unless the disk takes nothing
    so_lock(&s->writing);
    so_enter(s);
    so_place *p = so_hold(s);
    so_library_group(p->library);
    so_store_group(s->store);
    so_leave(s);
    so_library_write(p->library, true); // first, as in commit. Problems are reported by the next save, which is due anyway
    so_store_write(s->store, true);
    save_copy(s);
    so_unlock(&s->writing);
    so_drop(p);
}
#define MINE_EVERY 180000.0 // ms
static void save(sotto *s) {
    so_lock(&s->writing);
    so_enter(s);
    so_place *p = so_hold(s);
    so_leave(s);
    commit(s, p, false);
    so_enter(s);
    so_library_save *w = p->save_soon || so_library_wants_save(p->library) ? so_library_save_begin(p->library) : NULL;
    if (w) p->save_soon = false;
    so_leave(s);
    if (w) {
        so_library_save_write(w);
        so_enter(s);
        so_library_save_end(p->library, w);
        so_leave(s);
    }
    compact(s);
    if (so_now() - p->copied_at > MINE_EVERY) so_save_mine(p);
    so_unlock(&s->writing);
    so_drop(p);
}

// Changes must be saved together with what the server has not been told of them. Otherwise, if the app were killed now,
// a like would be on the disk that the server never hears of. The next sync would then remove it, and a new playlist
// would stay on this device only.
static void tell_first(sotto *s) {
    so_enter(s);
    so_place *p = so_hold(s);
    so_leave(s);
    if (p->server && s->manual) { so_send_changes(s, p); so_save_waiting(s, p); }
    else if (p->server) { // only the core thread may do this. It can be busy, but not for long
        double end = so_now() + 500;
        so_enter(s);
        u32 before = s->rests;
        so_poke(s, DO_CHANGES | DO_WAITING | DO_REST);
        for (double now; s->rests == before && (now = so_now()) < end;) so_cond_wait(&s->rested, &s->lock, (i64)(end - now) + 1);
        so_leave(s);
    }
    so_drop(p);
}
SOTTO_API void sotto_rest(sotto *s) {
    tell_first(s);
    so_player_rest(s->player);
    save_player(s);
    so_lock(&s->writing);
    so_enter(s);
    so_place *p = so_hold(s);
    so_leave(s);
    commit(s, p, true);
    so_save_mine(p);
    so_unlock(&s->writing);
    so_enter(s);
    so_poke(s, DO_LOOK); // the core thread still sleeps until the old commit_at
    so_leave(s);
    so_drop(p);
    so_pictures_rest(s->pictures);
}

// ---- Undo: the library, the player and downloads share one numbering ----
u32 so_undo_number(sotto *s, u8 what, u32 inner, u32 kind, sotto_id id) {
    if (!inner) return 0;
    if (!++s->undo_count) s->undo_count = 1;
    u32 i = s->undo_count % SO_UNDO;
    if (s->undo[i].number && s->undo[i].what == UNDO_DOWNLOAD) so_poke(s, DO_DELETE);
    s->undo[i].until = what == UNDO_DOWNLOAD ? so_now() + so_removal_lasts : 0;
    if (s->undo[i].until && (!s->undo_at || s->undo[i].until < s->undo_at)) { s->undo_at = s->undo[i].until; so_poke(s, DO_LOOK); }
    s->undo[i].number = s->undo_count;
    s->undo[i].inner = inner;
    s->undo[i].what = what;
    s->undo[i].kind = kind;
    s->undo[i].id = id;
    return s->undo_count;
}
void so_make_room(sotto *s) {
    for (u32 i = 0; i < SO_UNDO; i++) if (s->undo[i].number && s->undo[i].until) { s->undo[i].until = s->undo_at = so_now(); so_poke(s, DO_LOOK); }
}
SOTTO_API int32_t sotto_undo(sotto *s, uint32_t change) {
    so_lock(&s->order);
    so_enter(s);
    u32 i = change % SO_UNDO, inner = s->undo[i].inner, kind = s->undo[i].kind;
    u8 what = change && s->undo[i].number == change ? s->undo[i].what : 0;
    sotto_id id = s->undo[i].id;
    bool done = false;
    if (what) s->undo[i].number = 0;
    if (what == UNDO_LIBRARY && (done = so_library_undo(s->place->library, inner))) {
        so_emit(s, SOTTO_EVENT_LIKES, SOTTO_NOTHING, 0, 0);
        so_emit(s, SOTTO_EVENT_PLAYLISTS, SOTTO_NOTHING, 0, 0);
        so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0);
        so_changed_something(s);
    }
    so_leave(s);
    if (what == UNDO_PLAYER) done = so_player_undo(s->player, inner);
    if (what == UNDO_DOWNLOAD) done = so_keep_again(s, inner, kind, id);
    so_unlock(&s->order);
    return done ? SOTTO_OK : SOTTO_NOT_FOUND;
}

// Tells the streams whether the connection is metered. They wake the core thread, so they cannot be told while holding
// the lock. Hence the loop: it ends when they were told the value that still holds.
void so_settle_metered(sotto *s, so_place *p) {
    for (bool same = !p->streams; !same;) {
        so_enter(s);
        bool metered = s->metered;
        so_leave(s);
        so_streams_metered(p->streams, metered);
        so_enter(s);
        same = metered == s->metered;
        so_leave(s);
    }
}
so_place *so_hold(sotto *s) { s->place->refs++; return s->place; }
void so_drop(so_place *p) {
    if (!p) return;
    sotto *s = p->home;
    so_enter(s);
    if (!--p->refs && (p != s->place || s->dead)) so_poke(s, DO_CLOSE);
    so_leave(s);
}

static void switch_source(sotto *s) {
    so_enter(s);
    u32 type = s->want_type;
    bool wanted = s->want_switch;
    s->want_switch = false;
    so_place *before = s->place, *place = NULL;
    so_leave(s);
    if (!wanted) return;
    i32 r = so_place_open(s, type, &place); // may return a place that was left a moment ago
    if (r) {
        so_enter(s);
        if (!s->want_switch) s->want_type = before->type; // so that it can be asked for again
        so_emit(s, SOTTO_EVENT_PROBLEM, SOTTO_NOTHING, 0, r);
        so_leave(s);
        return;
    }
    if (place == before) { // signed in again to the same account, which may have been signed out a moment ago
        char is[] = { (char)('0' + type) };
        so_enter(s);
        so_set_setting(s, 's', "source", is, 1);
        so_leave(s);
        return;
    }
    save_player(s);
    so_lock(&s->order);
    so_player_play(s->player, NULL, 0, 0, false, SOTTO_NOTHING, 0);
    so_player_settle(s->player); // what was heard counts for the old library: the new one uses the same ids for other tracks
    so_pictures_drop(s->pictures); // before the app hears of the change, as it may then ask for new pictures at once
    so_enter(s);
    so_place **at = &s->old;
    while (*at && *at != place) at = &(*at)->next;
    if (*at) *at = place->next;
    place->read = false;
    before->next = s->old;
    s->old = before;
    s->place = place;
    s->heard = 0;
    memset(s->undo, 0, sizeof s->undo);
    s->scan_state = s->scan_before = (sotto_scan_state){ 0 };
    so_library_group(before->library);
    so_set_setting(s, 's', "source", (char[]){ (char)('0' + type) }, 1);
    so_emit(s, SOTTO_EVENT_SOURCE, SOTTO_NOTHING, 0, 0);
    s->scan_wanted = true;
    s->rescan_at = 0;
    so_poke(s, DO_SCAN);
    so_leave(s);
    so_unlock(&s->order);
    so_delete_removed(before, true);
    if (before->server) so_place_leave(before);
    so_settle_metered(s, place);
    so_lock(&s->writing);
    r = so_library_write(before->library, false); // only this thread closes the place, and closing tries again
    so_unlock(&s->writing);
    so_enter(s);
    so_tell(s, r);
    so_leave(s);
}
static void free_dead(sotto *s, bool all) {
    for (;;) {
        so_enter(s);
        so_dead **at = &s->dead, *d;
        while (*at && !(*at)->read && !all) at = &(*at)->next;
        bool used = s->place && s->place->refs && !all; // whoever holds a place may still use a text of its old library
        for (so_place *p = s->old; p && !all; p = p->next) used |= p->refs != 0;
        if ((d = used ? NULL : *at)) *at = d->next;
        so_leave(s);
        if (!d) return;
        so_library_close(d->library);
        so_free(d);
    }
}
static void close_old(sotto *s) {
    free_dead(s, false);
    for (;;) {
        so_enter(s);
        so_place **at = &s->old, *p = NULL;
        while (*at && ((*at)->refs || !(*at)->read)) at = &(*at)->next;
        if ((p = *at)) *at = p->next;
        so_leave(s);
        if (!p) return;
        so_place_close(p);
    }
}

// ---- The core ----
static void index_some(sotto *s) { // fills the search index of a library that was just opened, in slices
    double end = so_now() + 5;
    bool more = true;
    while (more && so_now() < end) {
        so_enter(s);
        more = so_library_work(s->place->library);
        so_leave(s);
    }
    if (more) { so_enter(s); so_poke(s, DO_INDEX); so_leave(s); }
}
static i32 until(double now, double at, i32 wait) { // the shorter of two waits, in ms. at 0: never; wait -1: for ever
    double ms = at > now ? SO_MIN(at - now + 1, 1e9) : 0;
    return at && (wait < 0 || ms < wait) ? (i32)ms : wait;
}
i32 so_turn(sotto *s) {
    so_enter(s);
    u32 todo = s->todo;
    s->todo = 0;
    double now = so_now();
    bool due = s->commit_at && now >= s->commit_at;
    if (s->to_tell) so_emit(s, SOTTO_EVENT_PROBLEM, SOTTO_NOTHING, 0, s->to_tell);
    s->to_tell = SOTTO_OK;
    if (s->rescan_at && now >= s->rescan_at) { s->rescan_at = 0; s->scan_wanted = true; todo |= DO_SCAN; }
    if (s->undo_at && now >= s->undo_at) {
        s->undo_at = 0;
        for (u32 i = 0; i < SO_UNDO; i++) {
            if (!s->undo[i].number || !s->undo[i].until) continue;
            if (now >= s->undo[i].until) { s->undo[i].number = 0; todo |= DO_DELETE; }
            else if (!s->undo_at || s->undo[i].until < s->undo_at) s->undo_at = s->undo[i].until;
        }
    }
    so_leave(s);
    if (todo & DO_SWITCH) switch_source(s);
    if (todo & (DO_SCAN | DO_SCAN_OVER | DO_SWITCH)) so_scan_turn(s, todo);
    so_server_turn(s, todo);
    if (todo & DO_REST) { so_enter(s); s->rests++; so_cond_all(&s->rested); so_leave(s); }
    if (todo & DO_MEASURE) so_measure_turn(s);
    if (todo & DO_SAVE_PLAYER) save_player(s);
    if (due) save(s);
    if (todo & DO_CLOSE) close_old(s);
    if (todo & (DO_SWITCH | DO_CLOSE)) so_tidy(s);
    if (todo & (DO_INDEX | DO_SWITCH)) index_some(s);
    i32 wait = s->net ? so_net_turn(s->net) : -1;
    so_mend_turn(s);
    so_enter(s);
    now = so_now();
    if (so_mend_waits(s)) wait = until(now, SO_MAX(s->mend_at, 1), wait);
    wait = until(now, s->sign_out_until, until(now, s->undo_at, until(now, s->rescan_at, until(now, s->commit_at, wait))));
    if (s->todo) wait = 0;
    so_leave(s);
    return wait;
}
static void run_core(void *user) {
    sotto *s = user;
    for (bool quit = false; !quit;) {
        i32 wait = so_turn(s);
        so_enter(s);
        if (!s->todo && !s->quit) so_cond_wait(&s->more, &s->lock, wait); // waking up for nothing does no harm
        quit = s->quit;
        so_leave(s);
    }
}
SOTTO_API int32_t sotto_pump(sotto *s, int32_t budget) {
    if (!s->manual) return -1;
    double end = so_now() + SO_MAX(budget, 0);
    for (;;) {
        // Sound first, then what waits for an answer, then pictures, then the scan.
        i32 wait = so_player_pump(s->player), core = so_turn(s);
        if (wait < 0 || (core >= 0 && core < wait)) wait = core;
        bool more = so_pictures_step(s->pictures);
        if (!more && s->scan) more = so_scan_step(s->scan);
        so_enter(s);
        if (more || s->todo) wait = 0; // the last step of a scan leaves something to do
        so_leave(s);
        if (wait || so_now() >= end) return wait;
    }
}

// ---- Opening and closing ----
static void picture_ready(void *user, sotto_id cover) { sotto *s = user; so_enter(s); so_emit(s, SOTTO_EVENT_PICTURE, SOTTO_NOTHING, cover, 0); so_leave(s); }
static void picture_fetch(void *user, const so_picture_ask *ask, u32 side) {
    sotto *s = user;
    so_fetch *f = so_alloc(1, sizeof *f);
    char *from = so_join(ask->from, NULL);
    if (!f || !from) {
        so_free(f);
        so_free(from);
        so_pictures_give(s->pictures, ask->key, side, SOTTO_NO_MEMORY, NULL, 0);
        return;
    }
    *f = (so_fetch){ .home = s, .key = ask->key, .source = ask->source, .side = side, .from = from };
    so_enter(s);
    f->next = s->fetches; // the picture asked for last comes first
    s->fetches = f;
    so_poke(s, DO_FETCH);
    so_leave(s);
}

static void close_all(sotto *s) {
    if (s->player) so_player_set_playing(s->player, false); // the sound fades out while the rest is saved
    if (s->core_runs) {
        so_enter(s);
        s->quit = true;
        so_poke(s, 0);
        so_leave(s);
        so_thread_join(&s->core);
    }
    if (s->scan) {
        so_enter(s);
        so_flag(&s->scan_stopped, true);
        so_leave(s);
        so_scan_stop(s->scan);
        while (s->manual && so_scan_step(s->scan)) {}
        s->scan_wanted = false;
        // so_scan_free waits for the threads of the scan, so after it the scan makes no more calls.
        so_scan *scan = s->scan;
        so_place *p = s->scan_place;
        s->scan = NULL;
        so_scan_free(scan);
        so_helper_stop(s);
        so_drop(p); // this takes the lock, as the player still opens tracks
    }
    so_measure_end(s);
    if (s->player && s->place) {
        if (s->want_switch) { so_player_play(s->player, NULL, 0, 0, false, SOTTO_NOTHING, 0); so_player_settle(s->player); }
        save_player(s);
        so_lock(&s->writing);
        if (!s->place->forget) { commit(s, s->place, true); so_save_mine(s->place); }
        so_unlock(&s->writing);
    }
    so_player_free(s->player);
    so_pictures_free(s->pictures);
    s->pictures = NULL;
    so_sign_in_stop(s);
    if (s->place && s->sign_out) so_sign_out_turn(s, true); // it was asked for a moment ago and must still be done
    if (s->place && s->want_switch) { char type = (char)('0' + s->want_type); so_enter(s); so_set_setting(s, 's', "source", &type, 1); so_leave(s); }
    if (s->place) { s->place->next = s->old; s->old = s->place; } // so that all places are closed in the same way
    for (so_place *p; (p = s->old);) { s->old = p->next; s->place = NULL; so_place_close(p); }
    free_dead(s, true);
    if (s->net) so_net_free(s->net); // requests that still run are not answered any more
    so_fetch *asked[] = { s->fetches, s->fetching };
    for (u32 i = 0; i < SO_LEN(asked); i++) for (so_fetch *f; (f = asked[i]);) { asked[i] = f->next; so_free(f->from); so_free(f); }
#if defined(SO_CURL)
    if (s->curl) so_curl_free(s->curl);
#endif
    if (s->cache) so_cache_close(s->cache);
    if (s->store) { save_copy(s); so_store_close(s->store); }
    for (so_setting *t; (t = s->settings);) { s->settings = t->next; free_setting(t); }
    so_table_free(&s->settings_by_key);
    so_pool_free(s->pool);
    so_free(s->data_folder);
    so_free(s->cache_folder);
    so_free(s->device_name);
    so_cond_free(&s->more);
    so_cond_free(&s->rested);
    so_cond_free(&s->measure_wake);
    so_mutex_free(&s->lock);
    so_mutex_free(&s->next);
    so_cond_free(&s->job_more);
    so_cond_free(&s->job_done);
    so_mutex_free(&s->job_lock);
    so_mutex_free(&s->writing);
    so_mutex_free(&s->order);
    so_free(s);
}
SOTTO_API void sotto_close(sotto *s) { if (s) close_all(s); }

// The queue and the library are in two files. After a crash or a full disk one may be older than the other, and the
// queue may name tracks that the library does not know.
void so_forget_lost(sotto *s) {
    sotto_queue *q = so_player_queue(s->player);
    u32 lost = 0;
    so_enter(s);
    for (u32 i = 0; q && i < q->count; i++) {
        sotto_track t;
        // The block is ours, so writing to it is fine.
        if (!so_library_tracks(s->place->library, &q->tracks[i], 1, &t)) ((sotto_id *)q->tracks)[lost++] = q->tracks[i];
    }
    so_leave(s);
    if (lost) so_player_forget(s->player, q->tracks, lost);
    sotto_free_queue(q);
}

static i32 open_all(sotto *s) {
    i32 r = open_settings(s);
    if (r) return r;
    if (!(s->device_id = so_get_setting(s, 's', "device", NULL))) {
        u8 random[8];
        char id[20];
        so_random(random, sizeof random);
        snprintf(id, sizeof id, "%016llx", (unsigned long long)so_l64(random));
        so_set_setting(s, 's', "device", id, 16);
    }
    if (!(s->device_id = so_pool_intern(s->pool, so_str_of(so_get_setting(s, 's', "device", NULL))))) return SOTTO_NO_MEMORY;
    const char *sound = so_get_setting(s, 's', "sound", NULL);
    s->sound.same_volume = 1;
    if (sound) sscanf(sound, "%d %u %u %u %d", &s->sound.same_volume, &s->sound.crossfade, &s->sound.quality, &s->sound.quality_mobile, &s->sound.direct);

    char *folder = so_join(s->cache_folder, "pictures");
    if (!folder) return SOTTO_NO_MEMORY;
    // Without a cache, pictures are made again each time.
    if (so_folder_make(folder) || so_cache_open(folder, SO_MIN(s->cache_bytes / 4, 256u << 20), &s->cache)) s->cache = NULL;
    so_free(folder);
    so_pictures_env pictures = { s, s->files, s->host.user, s->cache, picture_ready, picture_fetch };
    u32 threads = s->manual ? 0 : s->threads ? s->threads : SO_MIN(so_cpu_count(), SO_PICTURE_THREADS);
    if (!(s->pictures = so_pictures_new(&pictures, threads, (size_t)s->picture_memory, SO_PICTURE_MEMORY))) return SOTTO_NO_MEMORY;

    so_forget_rest(s);
    const char *source = so_get_setting(s, 's', "source", NULL);
    u32 type = source && *source >= '0' && *source <= '9' ? (u32)(*source - '0') : SOTTO_SOURCE_NONE;
    if (type != SOTTO_SOURCE_LOCAL && !so_service_of(type)) type = SOTTO_SOURCE_NONE; // written by a later version
    // The token is gone.
    if ((r = so_place_open(s, type, &s->place)) == SOTTO_SIGN_IN) { so_tell(s, r); r = so_place_open(s, SOTTO_SOURCE_NONE, &s->place); }
    if (r) return r;
    s->want_type = s->place->type;

    so_player_env player = so_env_for_player;
    player.user = s;
    if ((r = so_player_new(&player, s->manual, s->silent, &s->player))) return r;
    so_player_set_sound(s->player, &s->sound);
    u32 size = 0;
    const char *queue = so_get_setting(s, 's', "player", &size), *of = so_get_setting(s, 's', "player of", NULL);
    // With the lock: the threads of the player run already.
    if (queue) { r = so_player_load(s->player, queue, size); so_enter(s); so_tell(s, r); so_leave(s); }
    // The queue belongs to another source.
    if (queue && (!of || strcmp(of, s->place->folder))) { so_player_unheard(s->player); so_player_play(s->player, NULL, 0, 0, false, SOTTO_NOTHING, 0); }
    if (queue && !s->place->rebuilt) so_forget_lost(s);
    const char *scan = s->place->type == SOTTO_SOURCE_LOCAL ? so_get_setting(s, 's', "scan", NULL) : NULL;
    s->scan_wanted = s->place->rebuilt || scan; // a rebuilt library needs a scan, and one that was not finished goes on
    s->scan_thorough |= scan && *scan == '2';
    so_enter(s);
    so_poke(s, DO_INDEX | DO_SWITCH); // DO_SWITCH: sends what waits for the server and goes on with downloads that were not finished
    so_leave(s);
    return SOTTO_OK;
}

SOTTO_API uint32_t sotto_layout(void) { return SOTTO_LAYOUT; }
SOTTO_API int32_t sotto_open(const sotto_config *config, sotto **out) {
    if (!out) return SOTTO_BAD_ARGUMENT;
    *out = NULL;
    if (!config || config->layout != SOTTO_LAYOUT || !config->data_folder || !*config->data_folder) return SOTTO_BAD_ARGUMENT;
    sotto_config c = *config;
    sotto *s = so_alloc(1, sizeof *s);
    if (!s) return SOTTO_NO_MEMORY;
    so_mutex_init(&s->order);
    so_mutex_init(&s->writing);
    so_mutex_init(&s->next);
    so_mutex_init(&s->lock);
    so_mutex_init(&s->job_lock);
    so_cond_init(&s->job_more);
    so_cond_init(&s->job_done);
    so_cond_init(&s->more);
    so_cond_init(&s->rested);
    so_cond_init(&s->measure_wake);
    if (c.host) s->host = *c.host;
    s->files = s->host.files ? s->host.files : &so_system_files;
#if defined(SO_NO_THREADS)
    c.manual = 1;
#endif
    s->manual = c.manual != 0;
    s->silent = c.silent != 0;
    s->threads = c.threads > 0 ? (u32)c.threads : 0;
    s->cache_bytes = c.cache_bytes ? c.cache_bytes : 1u << 30;
    s->picture_memory = c.picture_memory ? SO_MIN(c.picture_memory, (u64)(SIZE_MAX / 2)) : SO_PICTURE_MEMORY;
    s->sign_in_state.code = s->sign_in_state.link = "";
    s->data_folder = so_file_absolute(c.data_folder);
    s->cache_folder = c.cache_folder && *c.cache_folder ? so_file_absolute(c.cache_folder) : s->data_folder ? so_join(s->data_folder, "cache") : NULL;
    s->device_name = so_join(c.device_name && *c.device_name ? c.device_name : "Sotto", NULL);
    s->pool = so_pool_new();
    i32 r = s->data_folder && s->cache_folder && s->device_name && s->pool ? open_all(s) : SOTTO_NO_MEMORY;
    if (!r && !s->manual && !(s->core_runs = so_thread_start(&s->core, run_core, s, "sotto", SO_PRIORITY_NORMAL))) r = SOTTO_NO_MEMORY;
    if (r) close_all(s); else *out = s;
    return r;
}
