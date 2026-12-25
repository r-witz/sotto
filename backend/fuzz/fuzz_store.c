// The snapshot and the journal as untrusted bytes. The input describes up to five files in a short form. Checksums are
// mostly corrected, so that the code after them is reached. Whatever is found, the store must open, return what it has,
// and save something new.
#include "../tests/store_sim.h"

// The format of the files, written down a second time, so that an accidental change of it in store.c is noticed here.
#define PAGE 4096u
typedef struct head { char magic[8]; u32 version, sections; u64 generation, number, table, journal, table_hash; u32 copied, check; } head;
typedef struct entry { u64 name, at, size, hash; } entry;
typedef struct group { u32 size, count; u64 number; u32 doubt, before, crc, check; } group;

typedef struct input { const u8 *at; size_t size; } input;
static void take(input *in, void *out, size_t size) {
    size_t n = SO_MIN(size, in->size);
    memset(out, 0, size);
    memcpy(out, in->at, n);
    in->at += n;
    in->size -= n;
}
static u32 take_byte(input *in) { u8 b; take(in, &b, 1); return b; }

static void make_file(sim *s, u32 slot, input *in) {
    u32 how = take_byte(in), size = 0;
    take(in, &size, 2);
    input part = { in->at, SO_MIN(in->size, size) };
    in->at += part.size;
    in->size -= part.size;
    if (how & 128) { sim_add_file(s, slot, part.at, part.size); return; }
    head h;
    take(&part, &h, sizeof h);
    memcpy(h.magic, "Sotto\r\n", 8);
    h.version = how & 64 ? h.version : 1;
    h.sections %= 9;
    h.generation = h.generation % 5 + (h.generation >> 63 << 32); // as after a refusal
    // Nobody has added 2^62 records, the most that the format allows. With a correct checksum such a number would not
    // count as damage.
    h.number %= 1ull << 60;
    h.journal %= 1u << 24;
    if (!(how & 32)) { h.number %= 64; h.copied %= 8; h.journal = (1 + h.journal % 4) * PAGE; h.table = 64 + h.table % 512 * 8; }
    sim_bytes f = { 0 };
    u64 journal = SO_MAX(SO_MIN(h.journal, (u64)5 * PAGE), sizeof h);
    bytes_put(&f, (size_t)journal - 1, "", 1);
    entry table[9];
    for (u32 i = 0; i < h.sections; i++) {
        take(&part, &table[i], sizeof *table);
        if (how & 16) continue;
        table[i].name %= 8;
        table[i].at = 64 + table[i].at % 32 * 64;
        table[i].size %= 512;
        if (table[i].at + table[i].size <= f.size && table[i].hash % 8)
            table[i].hash = table[i].size ? so_hash(f.at + table[i].at, (size_t)table[i].size, 0) : 0;
    }
    if (h.table < f.size && f.size - h.table >= sizeof table) bytes_put(&f, (size_t)h.table, table, h.sections * sizeof *table);
    if (h.table_hash % 8) h.table_hash = h.sections ? so_hash(table, h.sections * sizeof *table, 0) : 0;
    h.check = so_crc32(0, &h, offsetof(head, check));
    if (how & 1) bytes_put(&f, 0, &h, sizeof h);
    if (how & 2) bytes_put(&f, (size_t)journal - sizeof h, &h, sizeof h);
    u32 before = (u32)h.generation;
    while (part.size) {
        struct { group g; u8 records[512]; } whole;
        group *g = &whole.g;
        take(&part, g, sizeof *g);
        u32 wrong = g->check % 16;
        g->size = g->size % 65 * 8;
        g->number %= 128;
        take(&part, whole.records, g->size);
        if (wrong != 1) g->before = before;
        if (wrong != 2) g->crc = so_crc32(0, whole.records, g->size);
        if (wrong != 3) g->check = so_crc32(0, g, offsetof(group, check));
        before = g->check;
        bytes_put(&f, f.size + (wrong == 4) * 8, &whole, sizeof *g + g->size);
    }
    sim_add_file(s, slot, f.at, f.size);
    free(f.at);
}

static volatile u64 seen;
static void look(void *user, u32 type, const void *bytes, u32 size) {
    seen = so_crc32(type, bytes, size);
    if (type == 0xfeedbeef && size == 5 && !memcmp(bytes, "hello", 5)) ++*(u32 *)user;
}
static u32 look_at(so_store *s) {
    u32 hello = 0;
    for (u32 name = 0; name < 9; name++) {
        size_t size;
        const void *p = so_store_section(s, name, &size);
        SIM_ASSERT(p || !size);
        if (p) seen = so_crc32(0, p, size);
    }
    so_store_replay(s, look, &hello);
    return hello;
}

int LLVMFuzzerTestOneInput(const u8 *data, size_t size);
int LLVMFuzzerTestOneInput(const u8 *data, size_t size) {
    input in = { data, size };
    dice d = { .at = data, .end = data };
    sim disk;
    sim_init(&disk, &d);
    u32 what = take_byte(&in);
    for (u32 slot = 0; slot < SO_STORE_FILES && in.size; slot++) make_file(&disk, what & 16 ? slot : (slot + 4) % 5, &in);
    so_store *s;
    so_store_report r, again;
    i32 problem = so_store_open_on(&disk.disk, "", &s, &r);
    if (problem) {
        SIM_ASSERT(problem == SOTTO_NOT_SUPPORTED, "%d", problem);
        sim_free(&disk);
        return 0;
    }
    // refuses until there is no other snapshot; then everything is as it was
    if (what & 8) {
        for (u32 i = 0; (problem = so_store_refuse(s, &again)) == SOTTO_OK; i++) { look_at(s); SIM_ASSERT(i < SO_STORE_SLOTS); }
        SIM_ASSERT(problem == SOTTO_NOT_FOUND && !memcmp(&again, &r, sizeof r));
    }
    u32 before = look_at(s);
    bool lost = r.records_lost || r.snapshot_lost;
    SIM_ASSERT(!so_store_add(s, 0xfeedbeef, "hello", 5) && !so_store_commit(s, what & 1));
    u32 records = r.records + 1;
    if (what & 2) {
        so_snapshot *n;
        SIM_ASSERT(!so_store_begin(s, &n));
        if (what & 4) so_store_cut(n);
        else SIM_ASSERT(so_store_finish(n, true) == SOTTO_BAD_ARGUMENT && !so_store_begin(s, &n));
        if (!(what & 4)) so_store_cut(n);
        SIM_ASSERT(!so_store_add(s, 0xfeedbeef, "hello", 5) && !so_store_commit(s, false));
        SIM_ASSERT(!so_store_put(n, 1, data, size) && !so_store_finish(n, true));
        records = 1;
        before = 0;
        lost = false;
    }
    so_store_close(s);
    SIM_ASSERT(!so_store_open_on(&disk.disk, "", &s, &again));
    SIM_ASSERT(look_at(s) == before + 1 && again.records == records && (lost || !again.records_lost), "%u %u", again.records, records);
    so_store_close(s);
    sim_free(&disk);
    return 0;
}
