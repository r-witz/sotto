// A disk that loses power, and a user of the store on it. Chance decides what happens in the tests, and the input
// decides it in the fuzzer.
//
// The disk keeps two versions of every file and name: what programs see, and what is safely on the platter. Between
// them are the writes that were not synced. A power cut applies any part of them: each block of each write is there,
// missing, or torn at any byte; a file can have its new size without the data, with zeros or random bytes instead; each
// new or deleted name is there or not. This is more than a real system does.
//
// The model is the list of all records ever added, with the ends of the groups. After every power cut the store must
// return the beginning of that list, up to the end of a group, with at least everything that a sync has promised.
#ifndef STORE_SIM_H
#define STORE_SIM_H
#include "../src/store_disk.h"
#include "../include/sotto.h"
#include <stdio.h>
#include <stdlib.h>

static bool sim_trace; // prints every step, to find out what a failing run did
#define TELL(...) do { if (sim_trace) fprintf(stderr, __VA_ARGS__); } while (0)

#define SIM_FILES 64
#define SIM_BLOCK 512
#define SIM_ASSERT(ok, ...) do { if (!(ok)) { \
    fprintf(stderr, "%s:%d: %s ", __FILE__, __LINE__, #ok); fprintf(stderr, " " __VA_ARGS__); fputc('\n', stderr); abort(); } } while (0)

// ---- Chance, or the input of the fuzzer ----
typedef struct dice { const u8 *at, *end; u64 seed; bool random; } dice;
static u32 pick(dice *d, u32 n) { // 0 to n - 1
    if (n < 2) return 0;
    if (d->random) { d->seed = d->seed * 6364136223846793005ull + 1442695040888963407ull; return (u32)(((d->seed >> 32) * n) >> 32); }
    u32 v = 0;
    for (u32 more = n - 1; more; more >>= 8) v = v << 8 | (d->at < d->end ? *d->at++ : 0);
    return v % n;
}
static bool dice_left(const dice *d) { return d->random || d->at < d->end; }

// ---- The disk ----
typedef struct sim_bytes { u8 *at; size_t size, room; } sim_bytes;
static void bytes_put(sim_bytes *b, size_t at, const void *from, size_t size) {
    if (!size) return;
    if (at + size > b->room) { b->room = (at + size) * 2; b->at = realloc(b->at, b->room); }
    if (at > b->size) memset(b->at + b->size, 0, at - b->size);
    memcpy(b->at + at, from, size);
    b->size = SO_MAX(b->size, at + size);
}
typedef struct sim_file { sim_bytes now, platter; } sim_file;
typedef struct sim_write { i32 file; size_t at, size; u8 *bytes; } sim_write; // file -1: a name, and then at is the slot and size the file + 1, or 0 for none
// Added to the slot: the file leaves it and becomes "store.refused", both or neither.
#define SIM_ASIDE 16
static void sim_name_lands(i32 *name, const sim_write *w) {
    if (w->at >= SIM_ASIDE) name[w->at - SIM_ASIDE] = -1;
    name[w->at >= SIM_ASIDE ? SO_STORE_REFUSED : w->at] = (i32)w->size - 1;
}
typedef struct sim sim;
struct sim {
    so_disk disk;
    dice *dice;
    sim_file file[SIM_FILES];
    u32 files, writes, room;
    i32 name[SO_STORE_FILES], name_platter[SO_STORE_FILES]; // -1: none
    sim_write *write;                                      // not synced yet, in order
    u32 no_folder;                                         // how often creating the folder fails, as on a full disk
    bool locked, dead;                                     // dead: the process was killed, and nothing reaches the disk any more
    u64 calls, fail_at, fail_end;                          // these calls fail: from fail_at (0: none) up to but not including fail_end
    i32 failure;
    size_t space;                                          // no file may grow beyond this many bytes; 0: no limit
    i32 bad_file; size_t bad_at, bad_end;                  // this range cannot be read
    void (*before)(sim *s, void *arg);                     // called before each call that changes something
    void *arg;
};
static bool sim_fails(sim *s, bool changes) {
    if (s->dead) return true;
    if (changes && s->before) s->before(s, s->arg);
    s->calls++;
    bool fails = s->fail_at && s->calls >= s->fail_at && s->calls < s->fail_end;
    if (fails) TELL("    the next call fails\n");
    return fails;
}
static void sim_note(sim *s, sim_write w) {
    if (s->writes == s->room) { s->room = s->room * 2 + 16; s->write = realloc(s->write, s->room * sizeof *s->write); }
    s->write[s->writes++] = w;
}
static i32 sim_enter(void *user, const char *path, so_handle *folder) {
    sim *s = user;
    (void)path;
    if (s->locked) return SOTTO_IN_USE;
    if (s->no_folder) { s->no_folder--; return SOTTO_NO_SPACE; }
    if (sim_fails(s, false)) return s->failure;
    s->locked = true;
    *folder = 0;
    return SOTTO_OK;
}
static void sim_leave(void *user, so_handle folder) { (void)folder; ((sim *)user)->locked = false; }
static i32 sim_sync_folder(void *user, so_handle folder) {
    sim *s = user;
    (void)folder;
    if (sim_fails(s, true)) return s->failure;
    TELL("    sync folder\n");
    u32 kept = 0;
    for (u32 i = 0; i < s->writes; i++) {
        if (s->write[i].file >= 0) s->write[kept++] = s->write[i];
        else sim_name_lands(s->name_platter, &s->write[i]);
    }
    s->writes = kept;
    return SOTTO_OK;
}
static void sim_name(sim *s, u32 slot, i32 file) {
    TELL("    slot %u is file %d\n", slot, file);
    s->name[slot] = file;
    sim_note(s, (sim_write){ .file = -1, .at = slot, .size = (size_t)(file + 1) });
}
static i32 sim_open(void *user, so_handle folder, u32 slot, bool fresh, so_handle *file, u64 *size) {
    sim *s = user;
    (void)folder;
    if (sim_fails(s, fresh)) return s->failure;
    if (fresh) {
        SIM_ASSERT(s->files < SIM_FILES);
        sim_name(s, slot, (i32)s->files++);
    }
    if (s->name[slot] < 0) return SOTTO_NOT_FOUND;
    *file = s->name[slot];
    *size = s->file[*file].now.size;
    return SOTTO_OK;
}
static i32 sim_remove(void *user, so_handle folder, u32 slot) {
    sim *s = user;
    (void)folder;
    if (sim_fails(s, true)) return s->failure;
    if (s->name[slot] >= 0) sim_name(s, slot, -1);
    return SOTTO_OK;
}
static i32 sim_set_aside(void *user, so_handle folder, u32 slot) {
    sim *s = user;
    (void)folder;
    if (sim_fails(s, true)) return s->failure;
    SIM_ASSERT(slot < SO_STORE_SLOTS && s->name[slot] >= 0);
    TELL("    file %d of slot %u is refused\n", s->name[slot], slot);
    sim_write w = { .file = -1, .at = slot + SIM_ASIDE, .size = (size_t)(s->name[slot] + 1) };
    sim_name_lands(s->name, &w);
    sim_note(s, w);
    return SOTTO_OK;
}
static void sim_close(void *user, so_handle file) { (void)user; (void)file; }
static i32 sim_read(void *user, so_handle file, u64 at, void *bytes, size_t size, size_t *done) {
    sim *s = user;
    const sim_bytes *f = &s->file[file].now;
    *done = 0;
    if (sim_fails(s, false)) return s->failure;
    *done = at < f->size ? SO_MIN(size, f->size - (size_t)at) : 0;
    bool bad = s->bad_file == file && at < s->bad_end && at + *done > s->bad_at;
    if (bad) *done = at < s->bad_at ? s->bad_at - (size_t)at : 0;
    if (*done) memcpy(bytes, f->at + at, *done);
    return bad ? SOTTO_BAD_FILE : SOTTO_OK;
}
static i32 sim_write_(void *user, so_handle file, u64 at, const void *bytes, size_t size, size_t *done) {
    sim *s = user;
    *done = 0;
    bool fails = sim_fails(s, true);
    if (s->dead) return s->failure;
    bool full = s->space && at + size > s->space;
    *done = fails ? pick(s->dice, (u32)size + 1) : full ? (at < s->space ? s->space - (size_t)at : 0) : size;
    TELL("    write file %d at %zu: %zu of %zu\n", (int)file, (size_t)at, *done, size);
    if (*done) {
        bytes_put(&s->file[file].now, (size_t)at, bytes, *done);
        sim_note(s, (sim_write){ (i32)file, (size_t)at, *done, memcpy(malloc(*done), bytes, *done) });
    }
    return fails ? s->failure : full ? SOTTO_NO_SPACE : SOTTO_OK;
}
// Decides which blocks of one write reach the platter. how 0: none, 1: all, 2: decided for each block, 3: all up to
// some byte.
static void sim_land(dice *d, sim_bytes *platter, const sim_write *w, u32 how) {
    size_t stop = how == 3 ? pick(d, (u32)w->size + 1) : w->size;
    if (how == 1 || how == 3) bytes_put(platter, w->at, w->bytes, stop);
    for (size_t from = 0, to; how == 2 && from < w->size; from = to) {
        to = SO_MIN(((w->at + from) / SIM_BLOCK + 1) * SIM_BLOCK - w->at, w->size);
        u32 fate = pick(d, 8), size = (u32)(to - from), part = fate < 3 ? 0 : fate < 6 ? size : pick(d, size + 1);
        if (fate == 7) bytes_put(platter, w->at + from + part, w->bytes + from + part, size - part); // its end arrived first
        else bytes_put(platter, w->at + from, w->bytes + from, part);
    }
}
static i32 sim_sync(void *user, so_handle file, bool forget) {
    sim *s = user;
    (void)forget;
    bool fails = sim_fails(s, true);
    if (s->dead) return s->failure;
    TELL("    sync file %d%s\n", (int)file, fails ? ": fails" : "");
    u32 kept = 0;
    for (u32 i = 0; i < s->writes; i++) {
        sim_write *w = &s->write[i];
        if (w->file != file) { s->write[kept++] = *w; continue; }
        // After a failed sync the system treats its pages as clean, so what is not on the platter now never gets there.
        sim_land(s->dice, &s->file[file].platter, w, fails ? pick(s->dice, 3) : 1);
        free(w->bytes);
    }
    s->writes = kept;
    return fails ? s->failure : SOTTO_OK;
}
static const u8 *sim_map(void *user, so_handle file, size_t size) {
    sim *s = user;
    SIM_ASSERT(size <= s->file[file].now.size);
    return memcpy(aligned_alloc(64, (size + 63) & ~(size_t)63), s->file[file].now.at, size);
}
static i32 sim_fetch(void *user, so_handle file, const u8 *map, size_t at, size_t size) {
    sim *s = user;
    (void)map;
    SIM_ASSERT(at + size <= s->file[file].now.size);
    return sim_fails(s, false) ? s->failure : s->bad_file == file && at < s->bad_end && at + size > s->bad_at ? SOTTO_BAD_FILE : SOTTO_OK;
}
static void sim_unmap(void *user, const u8 *map, size_t size) { (void)user; (void)size; free((void *)(uintptr_t)map); }
static void sim_init(sim *s, dice *d) {
    *s = (sim){ .disk = { s, sim_enter, sim_leave, sim_sync_folder, sim_open, sim_remove, sim_set_aside, sim_close, sim_read,
            sim_write_, sim_sync, sim_map, sim_fetch, sim_unmap },
        .dice = d, .name = { -1, -1, -1, -1, -1 }, .name_platter = { -1, -1, -1, -1, -1 }, .failure = SOTTO_BAD_FILE, .bad_file = -1 };
}
static void sim_free(sim *s) {
    for (u32 i = 0; i < s->files; i++) { free(s->file[i].now.at); free(s->file[i].platter.at); }
    for (u32 i = 0; i < s->writes; i++) if (s->write[i].file >= 0) free(s->write[i].bytes);
    free(s->write);
}
static i32 sim_add_file(sim *s, u32 slot, const void *bytes, size_t size) { // as if it had always been there
    i32 f = (i32)s->files++;
    bytes_put(&s->file[f].now, 0, bytes, size);
    bytes_put(&s->file[f].platter, 0, bytes, size);
    s->name[slot] = s->name_platter[slot] = f;
    return f;
}
// Makes the state that is found when the power is back.
static void sim_power_cut(const sim *old, sim *s, dice *d) {
    sim_init(s, d);
    TELL("power cut {\n");
    u32 mode = pick(d, 8); // nothing, all, all but one, only one, up to one, or anything (three times)
    u32 one = old->writes ? pick(d, old->writes) : 0;
    i32 name[SO_STORE_FILES];
    memcpy(name, old->name_platter, sizeof name);
    sim_bytes platter[SIM_FILES] = { 0 };
    for (u32 i = 0; i < old->files; i++) bytes_put(&platter[i], 0, old->file[i].platter.at, old->file[i].platter.size);
    for (u32 i = 0; i < old->writes; i++) {
        const sim_write *w = &old->write[i];
        u32 how = mode == 0 ? 0 : mode == 1 ? 1 : mode == 2 ? i != one : mode == 3 ? i == one : mode == 4 ? (i < one ? 1 : i == one ? 3 : 0) : pick(d, 4);
        if (w->file < 0) { if (how) sim_name_lands(name, w); }
        else sim_land(d, &platter[w->file], w, how);
    }
    for (u32 slot = 0; slot < SO_STORE_FILES; slot++) if (name[slot] >= 0) {
        sim_bytes *p = &platter[name[slot]];
        size_t full = old->file[name[slot]].now.size, more = full > p->size ? pick(d, 3) : 0; // the size arrived without the data
        if (more) {
            size_t from = p->size, size = 1 + pick(d, (u32)(full - from));
            u8 *fill = calloc(size, 1);
            if (more == 2) for (size_t i = (size_t)(-(u64)from % SIM_BLOCK); i < size; i++) fill[i] = (u8)pick(d, 256); // only in new blocks
            bytes_put(p, from, fill, size);
            free(fill);
        }
        sim_add_file(s, slot, p->at, p->size);
    }
    for (u32 i = 0; i < old->files; i++) free(platter[i].at);
}

// ---- The user ----
#define USE_MOST 4096
typedef struct use { // what was done so far
    u32 id[USE_MOST], records;   // every record ever added that can still exist
    bool ends[USE_MOST + 1];     // a group ends before this record
    u32 closed;                  // this many are in finished groups
    u32 promised;                // this many must exist after a power cut
    // committed: this many are in the current file. twice: this many are there and in the previous file as well.
    u32 committed, twice;
    // The last process had failures and was killed. Until the next sync a power cut may bring back records that it was
    // not promised.
    bool unsure;
    // The disk was damaged: the store may report that each time, but must return the same records.
    bool damaged;
    // Calls failed: a refused snapshot may be missing, and the previous one may lack something.
    bool failed;
    // Generations, 0: none. refused: another snapshot followed, so it must be kept. trying: none has followed yet.
    u64 refused, trying;
    u32 refused_crc, trying_crc; // checksums of the sections and their table
    u32 thin;                    // this many more snapshots until there are two good ones again
} use;
static u32 use_next_id = 1;
static struct { u64 refused, kept, cuts, opens, steps, records, backups, unfinished, damages, lost; } sim_seen;

static u32 record_make(u32 id, u8 bytes[4096]) { // the bytes of a record follow from its number
    u64 h = so_hash(&id, 4, 7);
    u32 size = h % 16 ? (u32)(h >> 8) % 48 : (u32)(h >> 8) % 3000;
    for (u32 i = 0; i < size; i++) bytes[i] = (u8)(h >> (i % 8 * 8)) ^ (u8)(i / 8);
    if (size >= 4) memcpy(bytes, &id, 4);
    return size;
}
typedef struct use_reader { const use *u; u32 records; bool exact; } use_reader;
static void use_record(void *arg, u32 type, const void *bytes, u32 size) {
    use_reader *r = arg;
    u8 want[4096];
    TELL("%u ", type);
    SIM_ASSERT(((uintptr_t)bytes & 7) == 0);
    if (r->exact) SIM_ASSERT(r->records < r->u->records && type == r->u->id[r->records], "record %u is %u", r->records, type);
    u32 n = record_make(type, want);
    SIM_ASSERT(n == size && !memcmp(want, bytes, n), "record %u", type);
    r->records++;
}
static const u32 use_big[16] = { 0, 1, 63, 64, 65, 700, 4000, 4096, 5000, 0, 128, 300, 9000, 12, 4032, 8128 };
// The state is the list of ids, in one section. The other sections only add size.
static bool use_put(const use *u, u32 count, so_snapshot *n) {
    u32 size = use_big[count % 16];
    u8 *big = malloc(size + 1);
    memset(big, (int)(count | 1), size);
    bool ok = !so_store_put(n, 1, u->id, count * 4u) && !so_store_put(n, 2, big, size) && !so_store_put(n, 3, &count, 4);
    free(big);
    return ok;
}
// Reads the store and compares it with u, which is then cut to what was found.
static void use_check(so_store *s, use *u, const so_store_report *report, bool power_cut) {
    size_t size;
    const u32 *ids = so_store_section(s, 1, &size), *count;
    use_reader r = { u, ids ? (u32)(size / 4) : 0, true };
    SIM_ASSERT(r.records <= u->records && (!ids || !memcmp(ids, u->id, size)));
    if (ids) {
        SIM_ASSERT(((uintptr_t)ids & 63) == 0);
        count = so_store_section(s, 3, &size);
        SIM_ASSERT(count && *count == r.records);
        const u8 *big = so_store_section(s, 2, &size);
        SIM_ASSERT(big && size == use_big[*count % 16]);
        for (size_t i = 0; i < size; i++) SIM_ASSERT(big[i] == (u8)(*count | 1));
    }
    u32 before = r.records;
    so_store_replay(s, use_record, &r);
    TELL("  found %u records, %u in the snapshot, of %u, promised %u; backup %d unfinished %d\n",
        r.records, before, u->records, u->promised, report->from_backup, report->unfinished);
    SIM_ASSERT(r.records - before == report->records);
    SIM_ASSERT(r.records >= u->promised, "%u of %u promised", r.records, u->promised);
    SIM_ASSERT(u->ends[r.records], "half a group at %u", r.records);
    SIM_ASSERT(u->damaged || (!report->snapshot_lost && !report->records_lost), "%u", report->records_lost);
    u->records = r.records;                  // the user sees this now
    if (power_cut) u->promised = r.records;  // and this is on the platter
    u->committed = u->closed = r.records;
    u->twice = SO_MIN(u->twice, r.records);
    sim_seen.records += r.records;
    sim_seen.backups += report->from_backup;
    sim_seen.unfinished += report->unfinished;
}

// Offsets in a header: generation at 16, journal at 40, checksum at 60. There are two headers, at the start and before
// the journal, and one is enough.
// Returns 0 when there is no intact header. crc: checksum of the sections and their table.
static u64 sim_generation(const sim *s, u32 slot, u32 *crc) {
    const sim_bytes *f = s->name[slot] < 0 ? NULL : &s->file[s->name[slot]].now;
    for (size_t at = 0; f && at + 64 <= f->size; at += 64) {
        const u8 *h = f->at + at;
        u64 journal = so_l64(h + 40);
        if (so_crc32(0, h, 60) != so_l32(h + 60) || journal < 128 || (at && at != journal - 64)) continue;
        // the second header and the zeros before it may still be missing
        size_t end = SO_MIN(f->size, (size_t)journal - 64);
        while (end > 64 && !f->at[end - 1]) end--;
        *crc = so_crc32(0, f->at + 64, end - 64);
        return so_l64(h + 16);
    }
    return 0;
}
static void use_refused(use *u) { if (u->trying) { u->refused = u->trying; u->refused_crc = u->trying_crc; u->trying = 0; } }
// A refused snapshot must be kept intact from the moment the next one exists. Until then the previously refused one
// must be.
static void use_kept(const sim *s, use *u) {
    u32 crc = 0;
    if (u->failed || u->damaged) return;
    for (u32 slot = 0; slot < SO_STORE_FILES && u->trying; slot++) {
        u64 g = sim_generation(s, slot, &crc);
        if (g > u->trying || (g == u->trying && slot == SO_STORE_REFUSED)) use_refused(u);
    }
    u->trying = 0; // as if it had not been refused
    if (!u->refused) return;
    bool there = false;
    for (u32 slot = 0; slot < SO_STORE_FILES; slot++) there |= sim_generation(s, slot, &crc) == u->refused && crc == u->refused_crc;
    SIM_ASSERT(there, "generation %llu", (unsigned long long)u->refused);
    sim_seen.kept++;
}
static void use_count_record(void *arg, u32 type, const void *bytes, u32 size) { (void)type; (void)bytes; (void)size; ++*(u32 *)arg; }
// The library reports that it cannot read this snapshot. Returns false when the store must be opened again because
// records are missing.
static bool use_refuse(const sim *disk, use *u, so_store *s, dice *d) {
    u64 newest = 0;
    u32 crc = 0;
    for (u32 slot = 0; slot < SO_STORE_SLOTS; slot++) {
        u32 its = 0;
        u64 g = sim_generation(disk, slot, &its);
        if (g > newest) { newest = g; crc = its; }
    }
    // After a second refusal the records between the two may be out of reach.
    bool sound = !u->damaged && !u->failed, all = sound && !u->refused;
    if (newest && sound) { u->trying = newest; u->trying_crc = crc; }
    u->thin = 2;
    for (u32 times = 1 + pick(d, 3); times; times--) {
        so_store_report r;
        i32 problem = so_store_refuse(s, &r);
        SIM_ASSERT(!problem || problem == SOTTO_NOT_FOUND, "%d", problem);
        sim_seen.refused++;
        size_t size;
        const void *ids = so_store_section(s, 1, &size);
        u32 records = ids ? (u32)(size / 4) : 0;
        so_store_replay(s, use_count_record, &records);
        TELL("  refused %llu: problem %d, %u of %u records\n", (unsigned long long)newest, problem, records, u->records);
        // older things may be missing
        if (records == u->records && !r.snapshot_lost) { use_check(s, u, &r, false); all = false; continue; }
        SIM_ASSERT(!all && (r.records_lost || r.snapshot_lost || !sound), "%u of %u", records, u->records);
        return false;
    }
    return true;
}
static void use_open(sim *disk, use *u, so_store **s, dice *d, bool power_cut, bool refuse) {
    so_store_report r;
    use_kept(disk, u);
    SIM_ASSERT(!so_store_open_on(&disk->disk, "", s, &r));
    use_check(*s, u, &r, power_cut);
    if (!refuse || pick(d, 4) || use_refuse(disk, u, *s, d)) return;
    so_store_close(*s);
    use_kept(disk, u);
    SIM_ASSERT(!so_store_open_on(&disk->disk, "", s, &r));
    use_check(*s, u, &r, false);
}
typedef struct use_run { // cuts: before each call that changes the disk
    use *u;
    dice *dice;
    u32 cuts, depth;
    bool busy;               // the disk is busy with a write or a snapshot, while another thread may add
    so_store *s;
    so_snapshot *n;
    u32 cut, put;
} use_run;
static void use_add(use_run *r) {
    static __thread u8 bytes[4096];
    use *u = r->u;
    for (u32 i = 1 + pick(r->dice, 3); i && u->records < USE_MOST - 8; i--) {
        u32 id = use_next_id++, size = record_make(id, bytes);
        u->id[u->records++] = id;
        u->ends[u->records] = false;
        SIM_ASSERT(!so_store_add(r->s, id, bytes, size));
    }
}
static void use_close_group(use *u) { u->ends[u->records] = true; u->closed = u->records; }
static void use_group(use_run *r) { TELL("  group to %u\n", r->u->records); use_close_group(r->u); so_store_group(r->s); }
static void use_cut_here(use_run *r) { // the start of a snapshot
    if (so_store_begin(r->s, &r->n)) return;
    use_close_group(r->u);
    r->cut = r->u->records;
    r->put = 0;
    TELL("  cut at %u\n", r->cut);
    so_store_cut(r->n);
}
static bool use_store(sim *disk, use *u, u32 steps, u32 cuts, u32 depth);
static void use_cut(sim *old, void *arg) {
    use_run *r = arg;
    if (r->busy && !pick(r->dice, 4)) { // a function that waits for the disk would hang here
        r->busy = false;
        u32 what = pick(r->dice, 8);
        if (what < 4) use_add(r);
        else if (what < 7 || r->n) use_group(r);
        else use_cut_here(r);
        so_store_problem(r->s);
        so_store_journal_bytes(r->s);
        r->busy = true;
    }
    for (u32 i = 0; i < r->cuts && !r->u->unsure; i++) {
        if (!r->dice->random && pick(r->dice, 4)) continue; // the fuzzer chooses the moment
        sim *s = malloc(sizeof *s);
        use *u = malloc(sizeof *u);
        *u = *r->u;
        sim_power_cut(old, s, r->dice);
        sim_seen.cuts++;
        // Usually only look at the result. Sometimes go on from there, with further power cuts.
        bool on = r->depth && !pick(r->dice, 16);
        use_store(s, u, on ? 12 : 0, on ? SO_MIN(r->cuts, 2) : 0, r->depth ? r->depth - 1 : 0);
        TELL("}\n");
        sim_free(s);
        free(s);
        free(u);
    }
}

// Opens the store, compares it, and does `steps` things with it. The model learns what is promised only from what the
// store returned. Returns true when everything is on the disk at the end.
static bool use_store(sim *disk, use *u, u32 steps, u32 cuts, u32 depth) {
    dice *d = disk->dice;
    use_run run = { .u = u, .dice = d, .cuts = cuts, .depth = depth };
    so_store *s;
    u64 fail_at = disk->fail_at;
    disk->fail_at = 0;
    bool full = disk->no_folder;
    u->failed |= fail_at || disk->space || full;
    use_open(disk, u, &s, d, true, steps);
    sim_seen.opens++;
    disk->fail_at = fail_at;
    disk->before = cuts ? use_cut : NULL;
    disk->arg = &run;
    if (pick(d, 2)) so_store_release(s);
    for (u32 step = 0; step < steps && dice_left(d) && u->records < USE_MOST - 8 && disk->files < SIM_FILES - 4; step++) {
        sim_seen.steps++;
        run.s = s;
        u32 what = pick(d, 16), records;
        switch (what) {
            case 0: case 1: case 2: case 3: use_add(&run); break;
            case 4: case 5: use_group(&run); break;
            // odd: including the last group, even: only what was finished before; from 9 on with a sync
            case 6: case 7: case 8: case 9: case 10: case 11: {
                if (what & 1) use_close_group(u);
                records = u->closed;
                TELL("  %s %u%s\n", what & 1 ? "commit" : "write", records, what > 8 ? " sync" : "");
                run.busy = true;
                i32 problem = (what & 1 ? so_store_commit : so_store_write)(s, what > 8);
                run.busy = false;
                if (!problem) u->committed = SO_MAX(u->committed, records);
                if (!problem && what > 8) { u->promised = records; u->unsure = false; }
                break;
            }
            case 12: case 13: case 14: // the next step of a snapshot
                if (!run.n) { use_cut_here(&run); break; }
                run.busy = true;
                if (!run.put) run.put = use_put(u, run.cut, run.n) ? 1 : 2;
                else {
                    bool keep = pick(d, 8) != 0;
                    TELL("  finish, keep %d\n", keep);
                    records = u->closed;
                    if (!so_store_finish(run.n, keep) && keep) {
                        u->promised = SO_MAX(u->promised, run.cut);
                        if (u->thin) u->thin--;
                        u->twice = u->thin ? 0 : records;
                        use_refused(u);
                    }
                    run.n = NULL;
                }
                run.busy = false;
                break;
            case 15: { // the app ends or is killed, and starts again
                bool kill = pick(d, 2);
                TELL("  restart, kill %d\n", kill);
                if (run.n) so_store_finish(run.n, false);
                run.n = NULL;
                use_close_group(u);
                u32 there = u->committed;
                if (kill) disk->dead = true;
                fail_at = disk->fail_at;
                so_store_close(s);
                disk->dead = false;
                bool sound = !fail_at && !disk->space && !full;
                if (!kill && sound) there = u->promised = u->records;
                u->unsure |= !sound;
                disk->fail_at = 0;
                disk->before = NULL;
                use_open(disk, u, &s, d, false, true);
                // the system still has what was written
                SIM_ASSERT(!sound || u->records >= there, "%u of %u written", u->records, there);
                disk->fail_at = fail_at;
                disk->before = cuts ? use_cut : NULL;
                break;
            }
        }
    }
    if (run.n) so_store_finish(run.n, false);
    if (!pick(d, 4)) disk->dead = true;
    use_close_group(u);
    so_store_close(s);
    return !disk->dead && !fail_at && !disk->space && !full;
}

// ---- Damage ----
typedef struct use_part { const use *u; u32 found[USE_MOST], records, at; } use_part;
static void use_find(use_part *p, u32 id) { // what is left must be in the old order, with nothing new
    while (p->at < p->u->records && p->u->id[p->at] != id) p->at++;
    SIM_ASSERT(p->at < p->u->records, "record %u was never there, or not in this place", id);
    p->found[p->records++] = p->at++;
}
static void use_part_record(void *arg, u32 type, const void *bytes, u32 size) {
    u8 want[4096];
    SIM_ASSERT(record_make(type, want) == size && !memcmp(want, bytes, size), "record %u", type);
    use_find(arg, type);
}
// Damages a disk on which everything was synced, opens the store, and compares what is left with what is reported. Then
// the store is used further.
static void use_damage(const sim *old, const use *before, dice *d) {
    sim *s = malloc(sizeof *s);
    sim_init(s, d);
    u32 there[SO_STORE_FILES], count = 0, spots = pick(d, 4), kind = 0, slot = 0;
    size_t at = 0;
    // The file was cut short. When the cut is at the end of a group, nobody can notice.
    bool cut = false;
    for (u32 i = 0; i < SO_STORE_FILES; i++) if (old->name[i] >= 0) {
        const sim_bytes *f = &old->file[old->name[i]].now;
        sim_add_file(s, i, f->at, f->size);
        there[count++] = i;
    }
    spots = count ? 1 + (spots == 3) * pick(d, 8) : 0; // usually one
    for (u32 i = 0; i < spots; i++) {
        slot = there[pick(d, count)];
        sim_bytes *f = &s->file[s->name[slot]].now;
        if (!f->size) continue;
        at = pick(d, (u32)f->size);
        while (pick(d, 8) && at && !f->at[at]) at--; // preferably not in the zeros
        kind = pick(d, 8);
        size_t block = kind < 5 ? 1 : kind == 5 ? 512 : 4096, from = at / block * block, to = SO_MIN(from + block, f->size);
        TELL("damage %u in slot %u at %zu\n", kind, slot, from);
        if (kind < 4) f->at[at] ^= (u8)(1u << pick(d, 8));
        else if (kind == 4) f->size = at;
        else if (kind == 7) { s->bad_file = s->name[slot]; s->bad_at = from; s->bad_end = to; }
        else {
            for (size_t k = from; k < to; k++) f->at[k] = pick(d, 2) ? 0 : (u8)pick(d, 256);
            f->at[to - 1] |= 1; // an end that is all zeros cannot be noticed either
        }
        cut |= kind == 4;
        s->file[s->name[slot]].platter.size = 0;
        bytes_put(&s->file[s->name[slot]].platter, 0, f->at, f->size);
    }
    so_store *store;
    so_store_report r;
    SIM_ASSERT(!so_store_open_on(&s->disk, "", &store, &r));
    sim_seen.damages++;
    use_part *p = calloc(1, sizeof *p);
    p->u = before;
    size_t size;
    const u32 *ids = so_store_section(store, 1, &size);
    SIM_ASSERT(ids || !size);
    for (u32 i = 0; i < size / 4; i++) use_find(p, ids[i]);
    so_store_replay(store, use_part_record, p);
    u32 missing = before->records - p->records;
    TELL("  %u of %u left; snapshot lost %d, from backup %d, unfinished %d, lost %u\n",
        p->records, before->records, r.snapshot_lost, r.from_backup, r.unfinished, r.records_lost);
    if (!r.snapshot_lost && !r.unfinished && !cut) SIM_ASSERT(r.records_lost == missing, "%u of %u", r.records_lost, missing);
    if (spots == 1 && kind < 4 && !before->thin) { // one bit: at most its own group is lost
        u32 groups = missing != 0;
        for (u32 i = 1, k = 0; i < before->records; i++) {
            while (k < p->records && p->found[k] < i) k++;
            bool gone = k == p->records || p->found[k] != i, gone_before = !k || p->found[k - 1] != i - 1;
            groups += gone && gone_before && before->ends[i];
        }
        SIM_ASSERT(groups <= 1 && !r.snapshot_lost, "%u groups lost by one bit", groups);
        for (u32 i = 0; i < before->twice; i++) SIM_ASSERT(i < p->records && p->found[i] == i, "%u was there twice", i);
    }
    sim_seen.lost += missing;
    sim_seen.backups += r.from_backup;
    so_store_close(store);
    if (!r.snapshot_lost && s->bad_file < 0) {
        use *u = calloc(1, sizeof *u);
        for (; u->records < p->records; u->records++) { u->id[u->records] = before->id[p->found[u->records]]; u->ends[u->records] = true; }
        u->ends[u->records] = u->damaged = true;
        // The next commit overwrites the end of a damaged journal. A power cut during that write can bring back a part
        // of what was there.
        use_store(s, u, 30, spots == 1 && !r.unfinished && pick(d, 2), 0);
        free(u);
    }
    free(p);
    sim_free(s);
    free(s);
}
#endif
