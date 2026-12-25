// The store on disk: a snapshot and a journal in each file, and what is needed to survive crashes and damage. The
// interface and its promises are in store.h, the calls to the operating system in store_disk.c.
#include "store_disk.h"
#include "../include/sotto.h"

// One file holds a snapshot and its journal:
//
//   head | sections | table of sections | the head again | journal: groups of records, then zeros
//
// - A new snapshot goes to a free file. Its head is written last, after everything else was synced, so a file with a
//   head is complete. The file with the highest generation is the current one, and the only one that is appended to.
//   Nothing is ever overwritten.
// - Records are numbered from the first one in the store on. A head says which numbers its sections include, a group
//   which ones it holds. The journals of an older file and of newer ones can therefore be read one after the other,
//   even though each newer one repeats the end of the older one.
// - Each group names the group before it, and says how many of the records before it were not known to be on the disk.
//   After a power cut any part of what was not synced can be missing, so the journal ends at the first gap. When a
//   later group knows that the records in a gap were synced, the gap is damage: it is skipped and counted.
// - A snapshot that the caller cannot read (so_store_refuse) is not touched until the next one is safe. The generation
//   of that next one is REFUSAL higher than that of the refused one, so a later start also knows that it was refused.
//   Only then is the refused file renamed to "store.refused". Its journal is still used.
// - The journal grows into zeros that were written ahead. A small sync then writes one block and nothing about the file
//   itself.
#define VERSION 1u
#define PAGE 4096u          // the journal starts on a block of its own, so appending to it never touches a block of the snapshot
#if !defined(AHEAD)         // the fuzzers use smaller values, to reach these limits sooner
#define AHEAD 65536u
#define MOST_UNSYNCED (1u << 20)
#endif
#define MOST_WAITING (32u << 20) // bytes of groups that are not on the disk yet; 100,000 new tracks need 29 MB
#define MOST_NUMBER (1ull << 62)
#define REFUSAL (1ull << 32)
static const char magic[8] = "Sotto\r\n";

typedef struct head {       // the size, and the places of magic, version and check, are the same in every version
    char magic[8];
    u32 version, sections;
    u64 generation, number; // number: the first record that is not in the sections
    u64 table, journal;     // offsets
    u64 table_hash;
    u32 copied, check;      // copied: how many records the journal had when the file was finished
} head;
typedef struct entry { u64 name, at, size, hash; } entry;
// before: the check of the group before this one, or the generation of the file for the first group.
typedef struct group { u32 size, count; u64 number; u32 doubt, before, crc, check; } group;
typedef struct record { u32 type, size; } record; // followed by the bytes, then zeros up to a multiple of 8
_Static_assert(sizeof(head) == 64 && sizeof(entry) == 32 && sizeof(group) == 32 && sizeof(record) == 8, "file format");
_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "file format");

typedef struct spot { u64 number, at; u32 before; } spot; // where the next group goes
typedef struct buffer { u8 *at; u32 used, room; } buffer;
struct so_store {
    const so_disk *disk;
    so_handle folder;
    char *path;             // the path of the folder while a full disk keeps us from making it, otherwise NULL

    // Used only by the thread that adds records.
    buffer open;            // the group that records are being added to
    u64 number;             // the number of the next record
    bool left_out;          // out of memory: a record of this group is missing

    so_mutex lock;          // protects what follows. Held only to move memory, never while the disk works
    buffer in;              // closed groups that no write has taken yet
    u32 waiting;            // bytes in taken and queue
    // Records before this number exist only in the memory of the caller, so a snapshot has to be written. 0: none.
    u64 missing;
    bool held, saving;      // held: there was no memory to hand over the open group
    u64 synced_at, journal_bytes; // for the current file, after the last write
    i32 problem;            // atomic

    so_mutex writing;       // protects everything below. Held while the disk works, by a write and by the end of a snapshot
    so_handle file;
    i32 slot;               // of the current file; -1: there is none yet
    // best: the slot of the snapshot in use. aside: that of the newest refused one, until it is renamed. -1: none.
    i32 best, aside;
    // Why nothing is written any more: so_store_refuse could not read the files again, or so_store_leave was called.
    i32 broken;
    bool left;
    u64 generation[SO_STORE_FILES]; // 0: free
    u8 refused[SO_STORE_FILES];     // 1: since the start, 2: earlier, as the generations tell
    bool damaged[SO_STORE_FILES];   // damaged or refused: cannot be the spare
    bool started; // there is a current file
    spot written, synced;   // everything before synced is certainly on the disk
    head head;
    u64 size;               // the file is written up to here
    bool settled, unsure;   // see settle()
    bool dirty;             // at the start, something other than zeros was found after the last group
    u32 unproven;           // bytes of the groups found at the start that are not known to be synced
    i32 stuck;
    // Groups that are not known to be on the disk. At the start, these are the unproven ones of the last process: one
    // of its syncs may have failed while the system still shows us the bytes, so they are written again.
    buffer queue, taken;    // taken: moved out of in, but there was no memory to append them to the queue
    u32 doubt;              // the doubt of the last group in the file

    const u8 *map;          // valid until so_store_release
    size_t map_size;
    entry *table;
    u32 sections;
    u8 *replay;
    size_t replay_size;
    so_store_report report;
};

static inline u64 up(u64 n, u64 to) { return (n + to - 1) & ~(to - 1); }
static inline group *group_at(const u8 *bytes, size_t at) { return (group *)(void *)(uintptr_t)(bytes + at); }
static void seal(group *g, u64 synced, spot *to) {
    g->doubt = (u32)SO_MIN(g->number - synced, (u64)UINT32_MAX);
    g->before = to->before;
    g->crc = so_crc32(0, g + 1, g->size);
    g->check = so_crc32(0, g, offsetof(group, check));
    *to = (spot){ g->number + g->count, to->at + sizeof *g + g->size, g->check };
}
// Small things are checked with a CRC, which never misses a short error. Sections are megabytes and are read at every
// start, so they use so_hash. The hash is computed in parts, each seeded with the result of the one before: a section
// can then be read back without memory for all of it.
#define PART (1u << 18)
static u64 hash_all(const void *bytes, size_t size) {
    u64 hash = 0;
    for (size_t at = 0; at < size; at += PART) hash = so_hash((const u8 *)bytes + at, SO_MIN(size - at, (size_t)PART), hash);
    return hash;
}
static i32 read_all(const so_store *s, so_handle file, u64 at, void *bytes, size_t size) {
    size_t done;
    i32 problem = s->disk->read(s->disk->user, file, at, bytes, size, &done);
    return problem ? problem : done == size ? SOTTO_OK : SOTTO_BAD_FILE;
}

// ---- Reading ----
typedef struct walk { const u8 *bytes; size_t size, used, at; } walk; // only zeros come after used
// Finds the next group whose own fields are right; its records may still be damaged. Skips bytes that are not a group.
static group *next_group(walk *w, bool *good) {
    for (; w->at < w->used && w->size - w->at >= sizeof(group); w->at += 8) {
        group *g = group_at(w->bytes, w->at);
        if (g->size % 8 || g->size > w->size - w->at - sizeof *g || g->number > MOST_NUMBER || g->doubt > g->number
            || g->check != so_crc32(0, g, offsetof(group, check))) continue;
        w->at += sizeof *g + g->size;
        *good = g->crc == so_crc32(0, g + 1, g->size);
        return g;
    }
    return NULL;
}

typedef struct found { head h; so_handle file; u64 size; u32 slot; } found;
static bool head_right(const head *h, u64 at) {
    if (memcmp(h->magic, magic, sizeof magic) || h->check != so_crc32(0, h, offsetof(head, check))) return false;
    if (h->version > VERSION) return true;
    return h->version && h->generation && h->generation < MOST_NUMBER && h->number <= MOST_NUMBER
        && h->journal % PAGE == 0 && h->journal && h->journal < MOST_NUMBER
        && h->table >= sizeof *h && h->table <= h->journal - sizeof *h && h->sections <= (h->journal - sizeof *h - h->table) / sizeof(entry)
        && (!at || at == h->journal - sizeof *h);
}
static i32 find_head(const so_store *s, found *f) { // SOTTO_NOT_FOUND: this file was never finished
    for (u64 at = 0; at + sizeof f->h <= f->size; at = at ? at + PAGE : PAGE - sizeof f->h) {
        i32 problem = read_all(s, f->file, at, &f->h, sizeof f->h);
        if (problem == SOTTO_NO_MEMORY) return problem;
        if (problem && at) break; // stop here: a failing disk can take seconds for each block
        if (!problem && head_right(&f->h, at)) return f->h.version > VERSION ? SOTTO_NOT_SUPPORTED : SOTTO_OK;
    }
    return SOTTO_NOT_FOUND;
}

static void unload(so_store *s) {
    if (s->map) s->disk->unmap(s->disk->user, s->map, s->map_size);
    so_free(s->table);
    s->map = NULL;
    s->table = NULL;
    s->sections = 0;
}
// Maps the sections and checks them. A damaged section gets at = 0.
static i32 load_sections(so_store *s, const found *f, u32 *lost) {
    const so_disk *d = s->disk;
    unload(s);
    *lost = f->h.sections;
    if (!f->h.sections) return SOTTO_OK;
    size_t bytes = f->h.sections * sizeof(entry);
    if (f->h.table > f->size) return SOTTO_OK; // the file was cut short
    if (f->h.table > SIZE_MAX || !(s->table = so_alloc(f->h.sections, sizeof(entry)))) return SOTTO_NO_MEMORY;
    // done is not checked: when only zeros at the end of the table are missing, the hash is still right, and the file
    // will grow to include them again.
    size_t done;
    i32 problem = d->read(d->user, f->file, f->h.table, s->table, bytes, &done);
    if (problem || hash_all(s->table, bytes) != f->h.table_hash) return problem == SOTTO_NO_MEMORY ? problem : SOTTO_OK;
    s->map_size = (size_t)f->h.table;
    if (!(s->map = d->map(d->user, f->file, s->map_size))) return SOTTO_NO_MEMORY;
    s->sections = f->h.sections;
    bool all = !d->fetch(d->user, f->file, s->map, 0, s->map_size);
    for (entry *e = s->table; e < s->table + s->sections; e++) {
        bool inside = e->at >= sizeof(head) && e->at % 64 == 0 && e->at <= s->map_size && e->size <= s->map_size - e->at;
        if (inside && (all || !d->fetch(d->user, f->file, s->map, (size_t)e->at, (size_t)e->size))
            && hash_all(s->map + e->at, (size_t)e->size) == e->hash) --*lost;
        else e->at = 0;
    }
    return SOTTO_OK;
}

// The journal of one file while it is being read.
typedef struct journal {
    walk w;
    u64 from, existed;      // records before existed are known to have been on the disk
    u64 added;              // records before this number were in the journal when the file was finished
    u64 until;              // for an older file: the number at which the next file took over
    bool in_use;            // something was added after the file was finished
    spot end, unproven;     // after the last group; at the first group not known to be synced
    u32 doubt;
    const group *next;
} journal;
// Moves to the next group that counts. Only the file itself can prove that a gap is damage. Groups after its end may be
// leftovers of a power cut, and a newer file could seem to confirm them.
static void next_that_counts(journal *j) {
    bool good;
    group *g;
    while ((g = next_group(&j->w, &good))) {
        spot at = { g->number, j->from + j->w.at - sizeof *g - g->size, g->before };
        if (!good || at.number < j->end.number) continue;
        if (at.number >= j->until || (at.number > j->existed && (at.before != j->end.before || at.at != j->end.at))) g = NULL;
        else {
            j->end = (spot){ at.number + g->count, j->from + j->w.at, g->check };
            j->doubt = g->doubt;
            j->in_use |= at.number >= j->added;
            if (at.number <= j->existed) j->unproven = j->end.number <= j->existed ? j->end : at;
        }
        break;
    }
    j->next = g;
}
static i32 read_journal(const so_store *s, const found *f, const found *newer, journal *j, bool *unfinished) {
    const so_disk *d = s->disk;
    u64 until = newer ? newer->h.number + newer->h.copied : UINT64_MAX, step = newer ? newer->h.generation - f->h.generation : 1;
    u64 from = f->h.journal, bytes = f->size > from ? up(f->size - from, 8) : 0;
    size_t size = (size_t)bytes, used = size;
    u8 *all = bytes > SIZE_MAX / 2 ? NULL : so_resize(NULL, size, 1);
    if (!all) return SOTTO_NO_MEMORY;
    *j = (journal){ .w = { .bytes = all, .size = size }, .from = from, .until = until };
    j->added = j->existed = f->h.number + f->h.copied;
    j->end = j->unproven = (spot){ f->h.number, from, (u32)f->h.generation };
    *unfinished |= f->size < from; // the file was cut short
    for (size_t at = 0, done; at < size;) { // a block that cannot be read is treated like any other damage
        i32 problem = d->read(d->user, f->file, from + at, all + at, size - at, &done);
        at += SO_MIN(done, size - at);
        if (problem == SOTTO_NO_MEMORY) return problem;
        size_t end = problem ? SO_MIN((at / PAGE + 1) * PAGE, size) : size;
        memset(all + at, 0, end - at);
        at = end;
        *unfinished |= problem != 0;
    }
    while (used && !so_l64(all + used - 8)) used -= 8;
    j->w.used = used;
    bool good;
    for (group *g; (g = next_group(&j->w, &good));) j->existed = SO_MAX(j->existed, SO_MIN(g->number - g->doubt, until));
    // Another file came between these two. After a failed snapshot both files may have been appended to, so its records
    // can differ from the unproven ones here.
    if (step != 1 && step != REFUSAL) j->until = SO_MIN(until, j->existed);
    j->w.at = 0;
    next_that_counts(j);
    return SOTTO_OK;
}
// Appends the records of a group to those to replay. Returns how many are missing because there was no memory for them
// when they were added.
static u32 take_records(so_store *s, const group *g, so_store_report *r) {
    const u8 *at = (const u8 *)(g + 1);
    size_t whole = 0;
    u32 count = 0;
    for (; count < g->count && g->size - whole >= sizeof(record); count++) {
        u64 more = sizeof(record) + up(so_l32(at + whole + offsetof(record, size)), 8);
        if (more > g->size - whole) break;
        whole += (size_t)more;
    }
    memcpy(s->replay + s->replay_size, at, whole);
    s->replay_size += whole;
    r->records += count;
    return g->count - count;
}
// Merges the journals of files[0] to files[last] by record number, starting with the snapshot in files[best].
static i32 load_journals(so_store *s, const found *files, u32 best, u32 last, so_store_report *r) {
    journal j[SO_STORE_FILES] = { 0 };
    i32 problem = SOTTO_OK;
    size_t size = 0;
    for (u32 i = 0; i <= last && !problem; i++) {
        problem = read_journal(s, &files[i], i ? &files[i - 1] : NULL, &j[i], &r->unfinished);
        size += j[i].w.size;
    }
    so_free(s->replay);
    s->replay = NULL;
    s->replay_size = 0;
    if (!problem && !(s->replay = so_resize(NULL, size, 1))) problem = SOTTO_NO_MEMORY;
    u64 next = files[best].h.number, lost = 0;
    r->records = 0;
    for (journal *from = j; !problem && from;) {
        from = NULL;
        for (u32 i = 0; i <= last; i++) {
            while (j[i].next && j[i].next->number < next) next_that_counts(&j[i]);
            if (j[i].next && (!from || j[i].next->number < from->next->number)) from = &j[i];
        }
        u64 found_at = from ? from->next->number : next;
        for (u32 i = 0; !from && i <= last; i++) found_at = SO_MAX(found_at, SO_MAX(j[i].existed, j[i].end.number));
        lost += found_at - next;
        next = found_at;
        if (!from) break;
        lost += take_records(s, from->next, r);
        next += from->next->count;
        next_that_counts(from);
    }
    r->records_lost = (u32)SO_MIN(lost, (u64)UINT32_MAX);
    if (!problem) { // new groups go to the newest file
        const journal *n = &j[0];
        u32 bytes = (u32)(n->end.at - n->unproven.at);
        if (!so_reserve(&s->queue.at, &s->queue.room, bytes)) bytes = 0, problem = SOTTO_NO_MEMORY;
        if (bytes) memcpy(s->queue.at, n->w.bytes + (n->unproven.at - n->from), bytes);
        s->queue.used = s->unproven = bytes;
        s->written = s->synced = n->unproven;
        if (!bytes) s->written.number = s->synced.number = next;
        s->number = next;
        s->doubt = n->doubt;
        s->head = files[0].h;
        s->unsure = !n->in_use;
        s->size = SO_MAX(files[0].size, n->end.at);
        s->dirty = n->end.at - n->from < n->w.used;
        r->unfinished |= s->dirty;
    }
    for (u32 i = 0; i <= last; i++) so_free((void *)(uintptr_t)j[i].w.bytes);
    return problem;
}

// Finds the files that were finished, newest first.
static i32 find_files(so_store *s, found *files, u32 *count, bool *unfinished) {
    const so_disk *d = s->disk;
    for (u32 slot = 0; slot < SO_STORE_FILES; slot++) {
        found f = { .slot = slot };
        i32 problem = d->open(d->user, s->folder, slot, false, &f.file, &f.size);
        if (problem == SOTTO_NOT_FOUND || (problem && problem != SOTTO_NO_MEMORY && slot == SO_STORE_REFUSED)) continue;
        if (problem) return problem; // do not treat this as an empty folder: the files that are there must not be overwritten
        problem = find_head(s, &f);
        if (problem) d->close(d->user, f.file);
        if (problem && problem != SOTTO_NO_MEMORY && slot == SO_STORE_REFUSED) continue; // nothing depends on the refused file
        *unfinished |= problem == SOTTO_NOT_FOUND && f.size;
        if (problem == SOTTO_NOT_FOUND) continue;
        if (problem) return problem;
        u32 i = (*count)++;
        for (; i && files[i - 1].h.generation < f.h.generation; i--) files[i] = files[i - 1];
        files[i] = f;
        s->generation[slot] = f.h.generation;
    }
    return SOTTO_OK;
}

// SOTTO_NOT_FOUND: every snapshot was refused, the last of them since the start. The store is then as it was after
// opening.
static i32 load(so_store *s, found *files, u32 *count, so_store_report *r) {
    i32 problem = find_files(s, files, count, &r->unfinished);
    if (problem || !*count) return problem;
    s->refused[SO_STORE_REFUSED] = 2;
    for (u32 i = *count; i--;) { // from the oldest to the newest
        u32 slot = files[i].slot;
        for (u32 k = 0; k < i; k++) if (files[k].h.generation == files[i].h.generation + REFUSAL) s->refused[slot] = 2;
        if (s->refused[slot] && files[i].h.generation > s->generation[SO_STORE_REFUSED]) s->aside = (i32)slot;
    }
    u32 best = UINT32_MAX, best_lost = UINT32_MAX, lost = 0, last = 0, most = 0;
    for (; best == UINT32_MAX && most < 2; most++) for (u32 i = 0; i < *count && best_lost; i++) {
        u32 slot = files[i].slot;
        s->damaged[slot] = true;
        if (s->refused[slot] > most) continue;
        if ((problem = load_sections(s, &files[i], &lost))) return problem;
        s->damaged[slot] = lost != 0;
        last = i;
        if (lost < best_lost) { best = i; best_lost = lost; }
    }
    if (best == UINT32_MAX) { // only "store.refused" is left, and new records cannot go there
        for (; *count; --*count) s->disk->close(s->disk->user, files[*count - 1].file);
        r->snapshot_lost = true;
        return SOTTO_OK;
    }
    if (last != best && (problem = load_sections(s, &files[best], &lost))) return problem;
    s->best = most < 2 ? (i32)files[best].slot : -1;
    r->snapshot_lost = best_lost != 0;
    r->sections_lost = best_lost;
    r->from_backup = best != 0;
    problem = load_journals(s, files, best, best, r);
    // The end of a journal is repeated at the start of the next file, so an older file may still have what is damaged
    // here.
    if (!problem && best != *count - 1 && (r->records_lost || r->unfinished)) problem = load_journals(s, files, best, *count - 1, r);
    return !problem && s->best < 0 ? SOTTO_NOT_FOUND : problem;
}

const void *so_store_section(so_store *s, u32 name, size_t *size) {
    for (u32 i = 0; i < s->sections; i++) if (s->table[i].name == name && s->table[i].at) {
        *size = (size_t)s->table[i].size;
        return s->map + s->table[i].at;
    }
    *size = 0;
    return NULL;
}

i32 so_store_replay(so_store *s, void (*record_)(void *user, u32 type, const void *bytes, u32 size), void *user) {
    for (size_t at = 0; at < s->replay_size;) {
        record r;
        memcpy(&r, s->replay + at, sizeof r);
        record_(user, r.type, s->replay + at + sizeof r, r.size);
        at += sizeof r + (size_t)up(r.size, 8);
    }
    return SOTTO_OK;
}

void so_store_release(so_store *s) {
    unload(s);
    so_free(s->replay);
    s->replay = NULL;
    s->replay_size = 0;
}
static void let_go(so_store *s) {
    so_store_release(s);
    if (s->slot >= 0) s->disk->close(s->disk->user, s->file);
    if (!s->path && !s->left) s->disk->leave(s->disk->user, s->folder);
    so_free(s->path);
    so_mutex_free(&s->lock);
    so_mutex_free(&s->writing);
    so_free(s->open.at);
    so_free(s->in.at);
    so_free(s->taken.at);
    so_free(s->queue.at);
    so_free(s);
}

static void swap(buffer *a, buffer *b) { buffer c = *a; *a = *b; *b = c; }
// Also frees the memory that a large import needed.
static void empty(buffer *b) {
    b->used = 0;
    if (b->room > MOST_UNSYNCED) { so_free(b->at); *b = (buffer){ 0 }; }
}
static u32 groups_before(const buffer *b, u64 number) { // returns their size in bytes
    u32 at = 0;
    while (at < b->used && group_at(b->at, at)->number < number) at += (u32)sizeof(group) + group_at(b->at, at)->size;
    return at;
}
// Call after the disk has worked: removes from the queue what is certainly on the disk, and tells the other threads how
// it went.
static i32 tell(so_store *s, i32 problem) {
    buffer *q = &s->queue;
    u32 there = groups_before(q, s->synced.number);
    q->used -= there;
    if (!q->used) empty(q);
    else if (there) memmove(q->at, q->at + there, q->used);
    so_lock(&s->lock);
    s->waiting = s->taken.used + s->queue.used;
    s->synced_at = s->synced.at;
    s->journal_bytes = s->written.at - s->head.journal;
    if (!problem) problem = s->held || s->missing ? SOTTO_NO_MEMORY : s->stuck;
    __atomic_store_n(&s->problem, problem, __ATOMIC_RELAXED);
    so_unlock(&s->lock);
    return problem;
}

static i32 load_all(so_store *s, so_store_report *report) {
    so_store_report r = { 0 };
    found files[SO_STORE_FILES];
    u32 count = 0;
    i32 problem = load(s, files, &count, &r);
    bool usable = !problem || problem == SOTTO_NOT_FOUND;
    for (u32 i = 0; i < count; i++) if (i || !usable) s->disk->close(s->disk->user, files[i].file);
    if (usable && count) { s->started = true; s->slot = (i32)files[0].slot; s->file = files[0].file; }
    if (usable) tell(s, SOTTO_OK);
    s->report = r;
    if (report) *report = r;
    return problem;
}
i32 so_store_open_on(const so_disk *disk, const char *folder, so_store **out, so_store_report *report) {
    *out = NULL;
    so_store *s = so_alloc(1, sizeof *s);
    if (!s) return SOTTO_NO_MEMORY;
    s->disk = disk;
    s->slot = s->best = s->aside = -1;
    i32 problem = disk->enter(disk->user, folder, &s->folder);
    // Without a folder there are no files. The store starts empty and enters the folder before the first write.
    if (problem == SOTTO_NO_SPACE) {
        s->path = so_alloc(1, strlen(folder) + 1);
        problem = s->path ? SOTTO_OK : SOTTO_NO_MEMORY;
    }
    if (problem) { so_free(s); return problem; }
    so_mutex_init(&s->lock);
    so_mutex_init(&s->writing);
    if (s->path) { strcpy(s->path, folder); if (report) *report = s->report; }
    else problem = load_all(s, report);
    if (problem) let_go(s);
    else *out = s;
    return problem;
}
i32 so_store_refuse(so_store *s, so_store_report *report) {
    if (report) *report = s->report;
    if (s->settled || s->open.used || s->in.used || s->saving || s->broken) return SOTTO_BAD_ARGUMENT;
    if (s->best < 0) return SOTTO_NOT_FOUND;
    s->refused[s->best] = 1;
    unload(s);
    s->disk->close(s->disk->user, s->file);
    s->slot = s->best = -1;
    s->started = false;
    i32 problem = load_all(s, report);
    if (problem && problem != SOTTO_NOT_FOUND) s->broken = problem;
    return problem;
}
i32 so_store_open(const char *folder, so_store **out, so_store_report *report) { return so_store_open_on(&so_system_disk, folder, out, report); }

// ---- Adding ----
i32 so_store_add(so_store *s, u32 type, const void *bytes, u32 size) {
    if (size > SO_STORE_MOST_RECORD) return SOTTO_BAD_ARGUMENT;
    buffer *b = &s->open;
    u32 opening = b->used ? 0 : sizeof(group), whole = sizeof(record) + (u32)up(size, 8);
    u64 number = s->number++; // counts even without memory: the gap in the numbers shows that a record is missing
    if (!so_reserve(&b->at, &b->room, (u64)b->used + opening + whole)) { s->left_out = true; return SOTTO_NO_MEMORY; }
    if (opening) *group_at(b->at, 0) = (group){ .number = number };
    u8 *at = b->at + b->used + opening;
    memcpy(at, &(record){ type, size }, sizeof(record));
    if (size) memcpy(at + sizeof(record), bytes, size);
    memset(at + sizeof(record) + size, 0, whole - sizeof(record) - size);
    b->used += opening + whole;
    return SOTTO_OK;
}

static bool append(buffer *to, buffer *from) {
    if (!to->used) swap(to, from);
    else if (!so_reserve(&to->at, &to->room, (u64)to->used + from->used)) return false;
    else { memcpy(to->at + to->used, from->at, from->used); to->used += from->used; }
    empty(from);
    return true;
}

void so_store_group(so_store *s) {
    buffer *b = &s->open;
    if (b->used) {
        group *g = group_at(b->at, 0);
        g->size = b->used - (u32)sizeof *g;
        g->count = (u32)(s->number - g->number);
    }
    so_lock(&s->lock);
    if (b->used && (u64)s->waiting + s->in.used >= MOST_WAITING) { empty(b); s->left_out = true; }
    if (s->left_out) s->missing = s->number;
    s->left_out = false;
    s->held = b->used && !append(&s->in, b); // if held, the group stays open and also takes the records that are added next
    if ((s->held || s->missing) && !s->problem) __atomic_store_n(&s->problem, SOTTO_NO_MEMORY, __ATOMIC_RELAXED);
    so_unlock(&s->lock);
}

// ---- Writing ----
// The last step of a snapshot may have failed in the previous process. What the system shows us of the folder, and of
// the heads of the newest file, may then not be on the disk, so it is written and synced again before the first commit.
// A file that was appended to was certainly finished without a failure.
static i32 settle(so_store *s) {
    const so_disk *d = s->disk;
    size_t done;
    i32 problem = SOTTO_OK;
    if (s->unsure) {
        problem = d->write(d->user, s->file, s->head.journal - sizeof s->head, &s->head, sizeof s->head, &done);
        if (!problem) problem = d->write(d->user, s->file, 0, &s->head, sizeof s->head, &done);
        if (!problem) problem = d->sync(d->user, s->file, false);
    }
    if (!problem) problem = d->sync_folder(d->user, s->folder);
    s->settled = !problem;
    return problem;
}

// Writes the groups that are not in the file yet. Call this and everything below with the writing lock.
static i32 write_queue(so_store *s) {
    buffer *q = &s->queue;
    if (!s->taken.used) {
        so_lock(&s->lock);
        swap(&s->taken, &s->in);
        s->waiting += s->taken.used;
        so_unlock(&s->lock);
    }
    bool all = !s->taken.used || append(q, &s->taken);
    u32 from = groups_before(q, s->written.number);
    if (from == q->used) return all ? SOTTO_OK : SOTTO_NO_MEMORY;
    spot to = s->written;
    for (u32 at = from; at < q->used; at += (u32)sizeof(group) + group_at(q->at, at)->size) {
        seal(group_at(q->at, at), s->synced.number, &to);
        s->doubt = group_at(q->at, at)->doubt;
    }
    size_t bytes = q->used - from, zeros = to.at > s->size ? (size_t)(up(to.at, AHEAD) - to.at) : 0, done;
    if (zeros && so_reserve(&q->at, &q->room, (u64)q->used + zeros)) memset(q->at + q->used, 0, zeros);
    else zeros = 0; // no memory: this is only slower
    i32 problem = s->disk->write(s->disk->user, s->file, s->written.at, q->at + from, bytes + zeros, &done);
    s->size = SO_MAX(s->size, s->written.at + done);
    if (done < bytes) return problem ? problem : SOTTO_NO_SPACE; // the next call writes the same bytes to the same place
    s->written = to;
    return all ? SOTTO_OK : SOTTO_NO_MEMORY;
}
static i32 sync_file(so_store *s) {
    i32 problem = s->disk->sync(s->disk->user, s->file, false);
    // After a failed sync the system may have dropped what it could not write, so everything unsynced is written again
    // next time.
    if (problem) s->written = s->synced;
    else s->synced = s->written;
    return problem;
}
// Clears what a power cut left after the last group, before anything new is written there. Otherwise parts of old and
// new data could form a valid group again, and a later group could claim that everything before it was synced.
static i32 wipe(so_store *s) {
    if (!s->dirty) return SOTTO_OK;
    u8 *zeros = so_alloc(1, AHEAD);
    i32 problem = zeros ? SOTTO_OK : SOTTO_NO_MEMORY;
    size_t done;
    for (u64 at = s->written.at + s->unproven; at < s->size && !problem; at += done) {
        problem = s->disk->write(s->disk->user, s->file, at, zeros, (size_t)SO_MIN(s->size - at, (u64)AHEAD), &done);
        if (!problem && !done) problem = SOTTO_NO_SPACE;
    }
    so_free(zeros);
    if (!problem) problem = sync_file(s);
    s->dirty = problem != 0;
    return problem;
}
static i32 write_and_sync(so_store *s, bool sync) {
    i32 problem = s->settled ? SOTTO_OK : settle(s);
    if (!problem) problem = wipe(s);
    if (!problem) problem = write_queue(s);
    if (problem || s->written.at == s->synced.at || (!sync && s->written.at - s->synced.at < MOST_UNSYNCED)) return problem;
    return sync_file(s);
}

static i32 first_file(so_store *s);
i32 so_store_write(so_store *s, bool sync) {
    so_lock(&s->writing);
    so_lock(&s->lock);
    bool nothing = !s->started && !s->in.used && !s->taken.used && !s->queue.used;
    so_unlock(&s->lock);
    i32 problem = nothing ? SOTTO_OK : first_file(s);
    if (!problem && !nothing) problem = write_and_sync(s, sync);
    problem = tell(s, problem);
    so_unlock(&s->writing);
    return problem;
}
i32 so_store_commit(so_store *s, bool sync) {
    so_store_group(s);
    return so_store_write(s, sync);
}
i32 so_store_problem(so_store *s) { return __atomic_load_n(&s->problem, __ATOMIC_RELAXED); }

u64 so_store_journal_bytes(so_store *s) {
    so_lock(&s->lock);
    u64 bytes = s->journal_bytes;
    so_unlock(&s->lock);
    return bytes;
}

// Writes an empty group which says that everything before it was synced. It goes after the last group if that one was
// written before earlier ones were synced; damage to one of those then does not cost the groups after it. It also goes
// at the start of a journal, where it shows that the file was finished.
static void mark_synced(so_store *s) {
    if (s->dirty || s->written.at != s->synced.at) return; // if dirty, the mark could join up with what a power cut left
    group g = { .number = s->written.number };
    spot to = s->written;
    size_t done;
    seal(&g, g.number, &to);
    if (s->disk->write(s->disk->user, s->file, s->written.at, &g, sizeof g, &done)) return;
    s->size = SO_MAX(s->size, to.at);
    s->written = s->synced = to;
    s->doubt = 0;
}

bool so_store_leave(so_store *s) {
    so_lock(&s->writing);
    so_lock(&s->lock);
    bool all = !s->path && !s->open.used && !s->held && !s->in.used && !s->taken.used && !s->queue.used && !s->saving;
    so_unlock(&s->lock);
    if (all && !s->left) {
        if (s->slot >= 0) {
            if (s->doubt) mark_synced(s);
            s->disk->close(s->disk->user, s->file);
        }
        s->disk->leave(s->disk->user, s->folder);
        s->slot = -1;
        s->doubt = 0; // so_store_close must not write to this file any more
        s->started = false;
        s->left = true;
        s->broken = SOTTO_NO_MEMORY;
    }
    so_unlock(&s->writing);
    return all;
}
void so_store_close(so_store *s) {
    if (!s) return;
    so_store_group(s);
    if ((s->in.used || s->waiting || s->doubt) && !so_store_write(s, true) && s->doubt) mark_synced(s);
    let_go(s);
}

// ---- A new snapshot ----
struct so_snapshot {
    so_store *s;
    so_handle file;
    u32 slot, count, room;
    i32 problem;
    bool cut, made;         // made: the file exists
    entry *table;
    u64 at, number, from;   // from: a place in the old file, at or before the first group that belongs to the new snapshot
};

static void end_saving(so_store *s) { so_lock(&s->lock); s->saving = false; so_unlock(&s->lock); }
i32 so_store_begin(so_store *s, so_snapshot **out) {
    so_lock(&s->lock);
    bool saving = s->saving;
    s->saving = true;
    so_unlock(&s->lock);
    *out = saving ? NULL : so_alloc(1, sizeof **out);
    if (*out) { (*out)->s = s; return SOTTO_OK; }
    if (saving) return SOTTO_IN_USE;
    end_saving(s);
    return SOTTO_NO_MEMORY;
}

void so_store_cut(so_snapshot *n) {
    so_store *s = n->s;
    so_store_group(s);
    n->number = s->number;
    n->cut = true;
    so_lock(&s->lock);
    n->from = s->synced_at;
    if (s->held) n->problem = SOTTO_NO_MEMORY; // otherwise half of a group would be in the sections
    so_unlock(&s->lock);
}

// Renames the refused snapshot in this slot to "store.refused", replacing an older one. If that fails, the next
// snapshot tries again.
static void put_aside(so_store *s, i32 slot) {
    if (s->disk->set_aside(s->disk->user, s->folder, (u32)slot)) return;
    s->generation[SO_STORE_REFUSED] = s->generation[slot];
    s->generation[slot] = 0;
    s->refused[slot] = 0;
    if (s->aside == slot) s->aside = -1;
    s->disk->sync_folder(s->disk->user, s->folder);
}
// Creates the file. Call with the writing lock.
static void make_file(so_snapshot *n) {
    so_store *s = n->s;
    const so_disk *d = s->disk;
    u64 size;
    // The power may have gone after a snapshot but before the rename. Do it now, because the slot may be needed.
    for (i32 i = 0; i < SO_STORE_SLOTS; i++) if (s->refused[i] == 2 && s->generation[i] > s->generation[SO_STORE_REFUSED]) put_aside(s, i);
    n->slot = SO_STORE_FILES;
    for (i32 i = 0; i < SO_STORE_SLOTS; i++) { // takes a free slot, or else the oldest one that nothing depends on
        if (i != s->slot && i != s->best && i != s->aside && (n->slot == SO_STORE_FILES || s->generation[i] < s->generation[n->slot])) n->slot = (u32)i;
    }
    n->at = sizeof(head);
    s->generation[n->slot] = 0;
    n->problem = d->remove(d->user, s->folder, n->slot);
    if (!n->problem) n->problem = d->open(d->user, s->folder, n->slot, true, &n->file, &size);
    n->made = !n->problem;
}
static void start_file(so_snapshot *n) {
    if (n->made || n->problem) return;
    so_lock(&n->s->writing);
    n->problem = first_file(n->s); // other threads need a file to write to in the meantime
    if (!n->problem) make_file(n);
    so_unlock(&n->s->writing);
}

static void put_bytes(so_snapshot *n, u64 at, const void *bytes, size_t size) {
    size_t done = 0;
    if (!n->problem && size) n->problem = n->s->disk->write(n->s->disk->user, n->file, at, bytes, size, &done);
    if (!n->problem && done < size) n->problem = SOTTO_NO_SPACE;
}
i32 so_store_put(so_snapshot *n, u32 name, const void *bytes, size_t size) {
    start_file(n);
    if (!n->problem && !so_reserve(&n->table, &n->room, (u64)n->count + 1)) n->problem = SOTTO_NO_MEMORY;
    if (n->problem) return n->problem;
    n->at = up(n->at, 64);
    n->table[n->count++] = (entry){ name, n->at, size, hash_all(bytes, size) };
    put_bytes(n, n->at, bytes, size);
    n->at += size;
    return n->problem;
}

static void sync_new(so_snapshot *n, bool forget) { if (!n->problem) n->problem = n->s->disk->sync(n->s->disk->user, n->file, forget); }

static void read_back(so_snapshot *n, u64 at, u64 size, u64 hash) {
    size_t room = (size_t)SO_MIN(size, (u64)PART);
    u8 *bytes = so_resize(NULL, room, 1);
    if (!n->problem && !bytes) n->problem = SOTTO_NO_MEMORY;
    u64 now = 0;
    for (size_t part; size && !n->problem; at += part, size -= part) {
        part = (size_t)SO_MIN(size, (u64)room);
        n->problem = read_all(n->s, n->file, at, bytes, part);
        if (!n->problem) now = so_hash(bytes, part, now);
    }
    if (!n->problem && now != hash) n->problem = SOTTO_BAD_FILE;
    so_free(bytes);
}

// Copies the groups that were written after the cut from the old file into the new one.
static void copy_groups(so_snapshot *n, spot *to) {
    so_store *s = n->s;
    u64 from = SO_MAX(n->from, s->head.journal), size = s->written.at - from, start = to->at;
    if (n->problem || s->slot < 0 || !size || s->written.number <= n->number) return;
    u8 *bytes = size > SIZE_MAX / 2 ? NULL : so_resize(NULL, (size_t)size, 1);
    n->problem = bytes ? read_all(s, s->file, from, bytes, (size_t)size) : SOTTO_NO_MEMORY;
    walk w = { bytes, (size_t)size, (size_t)size, 0 };
    for (bool good; !n->problem && w.at < w.size;) {
        size_t at = w.at;
        group *g = next_group(&w, &good);
        if (!g || !good || w.at != at + sizeof *g + g->size) { n->problem = SOTTO_BAD_FILE; break; }
        if (g->number < n->number || !g->count) continue;
        g = memmove(bytes + (to->at - start), g, sizeof *g + g->size);
        seal(g, g->number, to);
    }
    put_bytes(n, start, bytes, (size_t)(to->at - start));
    sync_new(n, false);
    so_free(bytes);
}

// Writes everything but the head, and reads it back.
static void write_table(so_snapshot *n, head *h) {
    size_t table = n->count * sizeof(entry);
    *h = (head){ .version = VERSION, .sections = n->count, .number = n->number, .table = up(n->at, 8) };
    memcpy(h->magic, magic, sizeof magic);
    h->journal = SO_MAX(up(h->table + table + sizeof *h, PAGE), 2 * PAGE); // the two heads must never share a block
    h->table_hash = hash_all(n->table, table);
    put_bytes(n, h->table, n->table, table);
    sync_new(n, true);
    for (u32 i = 0; i < n->count; i++) read_back(n, n->table[i].at, n->table[i].size, n->table[i].hash);
    read_back(n, h->table, table, h->table_hash);
}
// Makes the new file the current one. Call with the writing lock.
static void take_over(so_snapshot *n, head *h) {
    so_store *s = n->s;
    const so_disk *d = s->disk;
    h->generation = 1;
    for (u32 i = 0; i < SO_STORE_FILES; i++) h->generation = SO_MAX(h->generation, s->generation[i] + 1);
    if (s->aside >= 0) h->generation = SO_MAX(h->generation, s->generation[s->aside] + REFUSAL);
    // From now on the old file is the spare, so it must have all its records.
    if (!n->problem && s->slot >= 0 && !write_and_sync(s, true) && s->doubt) mark_synced(s);
    spot to = { h->number, h->journal, (u32)h->generation };
    copy_groups(n, &to);
    if (to.number - h->number > UINT32_MAX) n->problem = SOTTO_NO_MEMORY;
    h->copied = (u32)(to.number - h->number);
    h->check = so_crc32(0, h, offsetof(head, check));
    bool ready = !n->problem;
    put_bytes(n, h->journal - sizeof *h, h, sizeof *h);
    put_bytes(n, 0, h, sizeof *h);
    sync_new(n, false);
    if (!n->problem) n->problem = d->sync_folder(d->user, s->folder);
    if (n->problem) {
        if (!n->made) return;
        d->close(d->user, n->file);
        i32 gone = d->remove(d->user, s->folder, n->slot);
        if (ready && !gone) gone = d->sync_folder(d->user, s->folder);
        // If the file is still there and has a head, it would hide everything that is added to the old file from now
        // on.
        if (ready && gone) s->stuck = n->problem;
        return;
    }
    if (s->slot >= 0) d->close(d->user, s->file);
    s->file = n->file;
    s->slot = s->best = (i32)n->slot;
    s->generation[n->slot] = h->generation;
    s->damaged[n->slot] = false;
    s->refused[n->slot] = 0;
    s->written = s->synced = to;
    s->head = *h;
    s->settled = true;
    s->size = to.at;
    s->dirty = false;
    s->stuck = SOTTO_OK;
    mark_synced(s);
    if (s->aside >= 0) put_aside(s, s->aside);
    // The newest undamaged file before this one is the spare. Older and unfinished files are deleted.
    u64 spare = 0;
    for (i32 i = 0; i < SO_STORE_SLOTS; i++) if (i != s->slot && !s->damaged[i]) spare = SO_MAX(spare, s->generation[i]);
    for (i32 i = 0; i < SO_STORE_SLOTS; i++) if (i != s->aside && (!s->generation[i] || s->generation[i] < spare)) {
        s->generation[i] = 0;
        d->remove(d->user, s->folder, (u32)i);
    }
}
// Makes the folder that could not be made at the start. If it contains a store by now, that is not ours and nothing in
// it is touched.
static i32 enter_late(so_store *s) {
    if (!s->path) return SOTTO_OK;
    const so_disk *d = s->disk;
    i32 problem = d->enter(d->user, s->path, &s->folder);
    if (problem) return problem;
    for (u32 slot = 0; slot < SO_STORE_FILES && !problem; slot++) {
        so_handle f;
        u64 size;
        problem = d->open(d->user, s->folder, slot, false, &f, &size);
        if (!problem) { d->close(d->user, f); problem = SOTTO_IN_USE; }
        if (problem == SOTTO_NOT_FOUND) problem = SOTTO_OK;
    }
    if (problem) { d->leave(d->user, s->folder); return problem; }
    so_free(s->path);
    s->path = NULL;
    return SOTTO_OK;
}
static i32 first_file(so_store *s) { // writes an empty snapshot
    if (s->broken || s->started) return s->broken;
    i32 problem = enter_late(s);
    if (problem) return problem;
    so_snapshot n = { .s = s, .number = s->written.number };
    head h;
    make_file(&n);
    write_table(&n, &h);
    take_over(&n, &h);
    s->started = !n.problem;
    return n.problem;
}

i32 so_store_finish(so_snapshot *n, bool keep) {
    so_store *s = n->s;
    head h;
    if (!keep || !n->cut) n->problem = SOTTO_BAD_ARGUMENT;
    start_file(n);
    write_table(n, &h);
    so_lock(&s->writing);
    take_over(n, &h);
    so_lock(&s->lock);
    if (!n->problem && s->missing <= n->number) s->missing = 0;
    so_unlock(&s->lock);
    if (s->started) tell(s, write_and_sync(s, false)); // writes what the old file could not take
    so_unlock(&s->writing);
    i32 problem = keep ? n->problem : SOTTO_OK;
    end_saving(s);
    so_free(n->table);
    so_free(n);
    return problem;
}
