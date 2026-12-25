// Tests the store on the disk of this machine. store_sim.h simulates power cuts, failures and damage; those runs start
// from here too.
// usage: test_store [SEEDS [KILLS]]
#include "test.h"
#include "store_sim.h"
#define LLVMFuzzerTestOneInput fuzz_files
#include "../fuzz/fuzz_store.c"
#undef LLVMFuzzerTestOneInput
#define LLVMFuzzerTestOneInput fuzz_sim
#include "../fuzz/fuzz_store_sim.c"
#undef LLVMFuzzerTestOneInput
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#if !defined(CRASHES)
#define CRASHES "tests/crashes/store" // from the backend folder
#endif

// ---- Power cuts, failures, damage ----
static void one_history(u64 seed, u32 cuts) {
    static use u;
    dice d = { .random = true, .seed = seed * 0x9e3779b97f4a7c15ull + 1 };
    for (int i = 0; i < 4; i++) pick(&d, 2);
    sim s;
    sim_init(&s, &d);
    memset(&u, 0, sizeof u);
    u.ends[0] = true;
    use_next_id = 1;
    if (seed % 3 == 1) {
        s.fail_at = 1 + pick(&d, 60);
        s.fail_end = s.fail_at + 1 + pick(&d, 2) * pick(&d, 40);
        s.failure = pick(&d, 2) ? SOTTO_NO_SPACE : SOTTO_BAD_FILE;
    }
    if (seed % 6 == 3) s.no_folder = 1 + (u32)seed % 5;
    if (use_store(&s, &u, 60, cuts, 2)) for (int i = 0; i < 20; i++) use_damage(&s, &u, &d);
    sim_free(&s);
}
static void test_sim(u64 seeds) {
    for (u64 seed = 0; seed < seeds; seed++) one_history(seed, seed % 4 ? 3 : 0);
    CHECK(seeds < 10 || (sim_seen.cuts && sim_seen.damages && sim_seen.backups && sim_seen.lost));
}

// Some calls around a snapshot fail, one after the other. When a later commit reports that everything is on the disk,
// it must be there.
static void test_failed_snapshot(void) {
    for (u32 start = 1; start < 40; start++) for (u32 length = 1; length < 12; length++) for (u32 seed = 0; seed < 4; seed++) {
        dice d = { .random = true, .seed = seed * 77 + start };
        sim disk, after;
        sim_init(&disk, &d);
        static use u;
        memset(&u, 0, sizeof u);
        u.ends[0] = true;
        so_store *s;
        so_snapshot *n;
        so_store_report r;
        CHECK(!so_store_open_on(&disk.disk, "", &s, &r));
        for (u32 step = 0; step < 6; step++) {
            for (u32 i = 0; i < 2; i++) {
                u8 bytes[4096];
                u32 id = u.records + 1, size = record_make(id, bytes);
                CHECK(!so_store_add(s, id, bytes, size));
                u.id[u.records++] = id;
            }
            u.ends[u.records] = true;
            if (!so_store_commit(s, step == 0 || step == 5)) u.promised = step == 0 || step == 5 ? u.records : u.promised;
            if (step == 1) { disk.fail_at = disk.calls + start; disk.fail_end = disk.fail_at + length; }
            if (step == 4) disk.fail_at = 0;
            if (step == 2 && !so_store_begin(s, &n)) { so_store_cut(n); use_put(&u, u.records, n); so_store_finish(n, true); }
        }
        if (so_store_problem(s)) { // a finished header could not be withdrawn: the store reports this until the next snapshot
            CHECK(!so_store_begin(s, &n));
            so_store_cut(n);
            CHECK(use_put(&u, u.records, n) && !so_store_finish(n, true));
            u.promised = u.records;
        }
        CHECK(u.promised == u.records && !so_store_problem(s));
        sim_power_cut(&disk, &after, &d);
        so_store_close(s);
        CHECK(!so_store_open_on(&after.disk, "", &s, &r));
        use_check(s, &u, &r, true);
        so_store_close(s);
        sim_free(&disk);
        sim_free(&after);
    }
}

// The app is killed after any call of a snapshot. The system may then show names and headers that are not on the disk
// yet. A call of the first commit after that fails as well: the store must report it, or everything must be there after
// a power cut.
static void kill_after(sim *disk, void *calls) { if (disk->calls + 1 >= *(u64 *)calls) disk->dead = true; } // this call is still carried out
static void test_first_commit(void) {
    u32 failed = 0, fine = 0;
    for (u64 kill = 1; kill < 24; kill++) for (u32 fail = 0; fail < 9; fail++) for (u32 seed = 0; seed < 16; seed++) {
        dice d = { .random = true, .seed = seed * 77 + kill * 1000 + fail };
        sim disk, after;
        sim_init(&disk, &d);
        static use u, then;
        memset(&u, 0, sizeof u);
        u.ends[0] = true;
        so_store *s;
        so_snapshot *n;
        so_store_report r;
        CHECK(!so_store_open_on(&disk.disk, "", &s, &r));
        for (u32 step = 0; step < 3; step++) {
            u8 bytes[4096];
            u32 id = u.records + 1, size = record_make(id, bytes);
            CHECK(!so_store_add(s, id, bytes, size));
            u.id[u.records++] = id;
            u.ends[u.records] = true;
            if (step == 2) { disk.fail_at = fail ? disk.calls + fail : 0; disk.fail_end = disk.fail_at + 1; }
            bool safe = !so_store_commit(s, step != 1);
            CHECK(safe || (step == 2 && fail));
            if (safe && step != 1) u.promised = u.records;
            if (step == 2) { failed += !safe; fine += safe; }
            if (step != 1) continue;
            CHECK(!so_store_begin(s, &n));
            so_store_cut(n);
            u64 last = disk.calls + kill;
            disk.before = kill_after;
            disk.arg = &last;
            use_put(&u, u.records, n);
            so_store_finish(n, true);
            so_store_close(s);
            disk.dead = false;
            disk.before = NULL;
            CHECK(!so_store_open_on(&disk.disk, "", &s, &r));
            use_check(s, &u, &r, false);
            CHECK(u.records == 2);
        }
        disk.fail_at = 0;
        sim_power_cut(&disk, &after, &d);
        disk.dead = true;
        so_store_close(s);
        then = u;
        CHECK(!so_store_open_on(&after.disk, "", &s, &r));
        use_check(s, &then, &r, true);
        so_store_close(s);
        sim_free(&disk);
        sim_free(&after);
    }
    CHECK(failed > 100 && fine > 100, "%u %u", failed, fine);
}

// Three rare faults, tested directly. Random histories reach them about once in 100,000 runs.
static so_store *sim_store(sim *disk, dice *d, u32 count) { // with this many small records, all synced
    so_store *s;
    sim_init(disk, d);
    CHECK(!so_store_open_on(&disk->disk, "", &s, NULL));
    for (u32 i = 0; i < count; i++) { CHECK(!so_store_add(s, i, &i, sizeof i)); CHECK(!so_store_commit(s, true)); }
    return s;
}
static sim_bytes *sim_newest(sim *s) {
    sim_bytes *best = NULL;
    for (u32 i = 0; i < SO_STORE_SLOTS; i++) if (s->name[i] >= 0) {
        sim_bytes *f = &s->file[s->name[i]].now;
        if (f->size >= sizeof(head) && (!best || ((head *)(void *)f->at)->generation > ((head *)(void *)best->at)->generation)) best = f;
    }
    return best;
}
static void test_found(void) {
    dice d = { .random = true, .seed = 5 };
    sim disk;
    so_store_report r;
    so_snapshot *n;
    // A file ends inside its table, and only zeros are missing. Later writes make the file longer, which completes the
    // table with zeros. So the table must count as valid from the start.
    for (u32 i = 0, tried = 0; tried < 3 && i < 5000; i++) {
        so_store *s = sim_store(&disk, &d, 0);
        CHECK(!so_store_begin(s, &n));
        so_store_cut(n);
        CHECK(!so_store_put(n, 1, &i, sizeof i) && !so_store_finish(n, true));
        so_store_close(s);
        sim_bytes *f = sim_newest(&disk);
        size_t end = (size_t)((head *)(void *)f->at)->table + sizeof(entry);
        if (!f->at[end - 1]) {
            f->size = end - 1;
            CHECK(!so_store_open_on(&disk.disk, "", &s, &r) && !r.snapshot_lost && !r.from_backup);
            size_t size;
            const void *bytes = so_store_section(s, 1, &size);
            CHECK(bytes && size == sizeof i && !memcmp(bytes, &i, size));
            so_store_close(s);
            tried++;
        }
        sim_free(&disk);
        CHECK(i < 4999);
    }
    // Records that were added but not committed when a snapshot was cut are in the spare file too.
    so_store *s = sim_store(&disk, &d, 2);
    for (u32 i = 2; i < 5; i++) CHECK(!so_store_add(s, i, &i, sizeof i));
    CHECK(!so_store_begin(s, &n));
    so_store_cut(n);
    CHECK(!so_store_put(n, 1, "x", 1) && !so_store_finish(n, true));
    so_store_close(s);
    sim_bytes *f = sim_newest(&disk);
    memset(f->at, 0, f->size);
    CHECK(!so_store_open_on(&disk.disk, "", &s, &r) && r.records == 5, "%u records", (u32)r.records);
    so_store_close(s);
    sim_free(&disk);
    // Whatever a power cut left behind the last group must be erased on the disk before a new group is written. After
    // the first sync there must be only zeros.
    s = sim_store(&disk, &d, 6);
    so_store_close(s);
    f = sim_newest(&disk);
    size_t third = (size_t)((head *)(void *)f->at)->journal + 32 + 3 * (32 + 16); // after the empty group come groups of one small record each
    CHECK(((group *)(void *)(f->at + third))->number == 3);
    for (size_t i = third + 48; i < f->size; i++) f->at[i] = (u8)(i % 251 + 1);
    memset(f->at + third, 1, 32);
    CHECK(!so_store_open_on(&disk.disk, "", &s, &r) && r.unfinished && r.records == 3, "%u records", (u32)r.records);
    CHECK(!so_store_add(s, 9, "", 0) && !so_store_commit(s, true));
    u32 left = 0;
    for (size_t i = third + 32 + 8; i < f->size; i++) left += f->at[i] != 0;
    CHECK(!left, "%u bytes left", left);
    so_store_close(s);
    sim_free(&disk);
}

// Inputs that once found a bug.
static void test_crashes(const char *folder) {
    DIR *f = opendir(folder);
    CHECK(f != NULL, "%s", folder);
    for (struct dirent *e; f && (e = readdir(f));) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        FILE *in = fopen(path, "rb");
        static u8 bytes[1 << 16];
        size_t size = in ? fread(bytes, 1, sizeof bytes, in) : 0;
        if (in) fclose(in);
        u8 *copy = memcpy(malloc(size + 1), bytes, size);
        (e->d_name[0] == 'b' ? fuzz_files : fuzz_sim)(copy, size);
        free(copy);
        CHECK(in != NULL);
    }
    if (f) closedir(f);
}

// ---- The real disk ----
static char top[256];
static const char *path_in(const char *name) {
    static __thread char path[8][600];
    static __thread int turn;
    char *p = path[++turn % 8];
    snprintf(p, sizeof path[0], "%s/%s", top, name);
    return p;
}
static void delete_folder(const char *path) {
    char file[700];
    for (int i = 0; i < SO_STORE_SLOTS; i++) { snprintf(file, sizeof file, "%s/store.%d", path, i); unlink(file); }
    snprintf(file, sizeof file, "%s/store.refused", path);
    unlink(file);
    rmdir(path);
}

static int calls_fail; // how many of 8 calls are interrupted or do only a part
#if defined(__linux__) && defined(__LP64__)
static __thread u64 calls_seed = 1;
static bool trouble(void) { calls_seed = calls_seed * 6364136223846793005ull + 1; return calls_fail && (int)(calls_seed >> 60) % 8 < calls_fail; }
// These replace the functions of the C library, for the store and for the sanitizers.
ssize_t pread(int f, void *bytes, size_t size, off_t at) {
    if (trouble()) { if (size < 2 || calls_seed >> 59 & 1) { errno = EINTR; return -1; } size = 1 + calls_seed % (size - 1); }
    return syscall(SYS_pread64, f, bytes, size, at);
}
ssize_t pwrite(int f, const void *bytes, size_t size, off_t at) {
    if (trouble()) { if (size < 2 || calls_seed >> 59 & 1) { errno = EINTR; return -1; } size = 1 + calls_seed % (size - 1); }
    return syscall(SYS_pwrite64, f, bytes, size, at);
}
int fsync(int f) { if (trouble()) { errno = EINTR; return -1; } return (int)syscall(SYS_fsync, f); }
int fdatasync(int f) { if (trouble()) { errno = EINTR; return -1; } return (int)syscall(SYS_fdatasync, f); }
#endif

static u32 open_and_check(const char *path, so_store **s, use *u) { // returns the number of records
    so_store_report r;
    i32 problem = so_store_open(path, s, &r);
    CHECK(!problem, "%d", problem);
    if (problem) return 0;
    use_check(*s, u, &r, false);
    return u->records;
}
static void add_some(so_store *s, use *u, u32 count) {
    u8 bytes[4096];
    for (; count; count--) {
        u32 id = u->records + 1, size = record_make(id, bytes);
        CHECK(!so_store_add(s, id, bytes, size));
        u->id[u->records++] = id;
        u->ends[u->records] = false;
    }
    u->ends[u->records] = true;
}
static i32 save(so_store *s, use *u) {
    so_snapshot *n;
    i32 problem = so_store_begin(s, &n);
    if (problem) return problem;
    so_store_cut(n);
    use_put(u, u->records, n);
    return so_store_finish(n, true);
}
static use *new_use(void) { use *u = calloc(1, sizeof *u); u->ends[0] = true; return u; }

static void test_everyday(void) {
    const char *path = path_in("a/b/c"); // the parent folders are created too
    use *u = new_use();
    so_store *s, *second;
    CHECK(open_and_check(path, &s, u) == 0);
    CHECK(!so_store_commit(s, true) && access(path_in("a/b/c/store.0"), F_OK)); // nothing to save, so nothing is written
    CHECK(so_store_open(path, &second, NULL) == SOTTO_IN_USE && !second);
    add_some(s, u, 3);
    CHECK(!so_store_commit(s, false) && !so_store_problem(s));
    CHECK(so_store_add(s, 1, NULL, SO_STORE_MOST_RECORD + 1) == SOTTO_BAD_ARGUMENT);
    for (int round = 0; round < 12; round++) {
        add_some(s, u, 40);
        CHECK(!so_store_commit(s, round & 1));
        if (round % 3 == 1) CHECK(!save(s, u));
        add_some(s, u, 1);
        u32 records = u->records;
        so_store_close(s);
        CHECK(open_and_check(path, &s, u) == records, "%u of %u", u->records, records);
        so_snapshot *n, *other;
        CHECK(!so_store_begin(s, &n) && so_store_begin(s, &other) == SOTTO_IN_USE && !so_store_finish(n, false)); // the sections stay as they are
        size_t size;
        CHECK(round < 1 || (so_store_section(s, 1, &size) && size && !so_store_section(s, 77, &size) && !size));
        if (round & 2) so_store_release(s);
        CHECK(!(round & 2) || !so_store_section(s, 1, &size));
    }
    CHECK(so_store_journal_bytes(s) > 1000);
    so_store_close(s);
    free(u);
}

// The library cannot read a snapshot although the snapshot itself is intact.
static u32 records_at(so_store *s, u32 *in_sections) {
    size_t size;
    u32 count = so_store_section(s, 1, &size) ? (u32)(size / 4) : 0;
    *in_sections = count;
    so_store_replay(s, use_count_record, &count);
    return count;
}
static void in_order_record(void *arg, u32 type, const void *bytes, u32 size) { (void)bytes; (void)size; u32 *n = arg; if (type == *n + 1) ++*n; else n[1]++; }
static bool in_order(so_store *s, u32 *count) { // checks that the records are 1, 2, 3 ...
    size_t size;
    u32 n[2] = { so_store_section(s, 1, &size) ? (u32)(size / 4) : 0, 0 };
    so_store_replay(s, in_order_record, n);
    *count = n[0];
    return !n[1];
}
static void test_refuse(void) {
    const char *path = path_in("refuse"), *aside = path_in("refuse/store.refused");
    use *u = new_use();
    so_store *s;
    so_store_report r;
    u32 in;
    open_and_check(path, &s, u);
    CHECK(so_store_refuse(s, &r) == SOTTO_NOT_FOUND && !r.snapshot_lost); // an empty folder
    add_some(s, u, 5);
    CHECK(!save(s, u));
    add_some(s, u, 3);
    CHECK(!save(s, u));
    add_some(s, u, 2);
    so_store_close(s);
    for (u32 round = 0; round < 3; round++) { // each round makes a new snapshot that is refused as well
        u32 newest, all;
        CHECK(!so_store_open(path, &s, &r) && !r.from_backup);
        all = records_at(s, &newest);
        CHECK(all == u->records);
        CHECK(!so_store_refuse(s, &r) && r.from_backup);
        CHECK(records_at(s, &in) + r.records_lost == all && in < newest, "%u in %u, %u", in, newest, r.records_lost);
        // in the third round, a journal in between was deleted together with an older refused snapshot
        CHECK((round < 2) == !r.records_lost, "%u", r.records_lost);
        CHECK(so_store_refuse(s, &r) == SOTTO_NOT_FOUND && !r.from_backup && records_at(s, &in) == all && in == newest);
        CHECK(so_store_refuse(s, &r) == SOTTO_NOT_FOUND && !r.from_backup && records_at(s, &in) == all);
        add_some(s, u, 1);
        CHECK(so_store_refuse(s, &r) == SOTTO_BAD_ARGUMENT);
        CHECK(!so_store_commit(s, true) && so_store_refuse(s, NULL) == SOTTO_BAD_ARGUMENT);
        struct stat before = { 0 }, after = { 0 };
        stat(aside, &before);
        CHECK(!round == !before.st_ino);
        CHECK(!save(s, u) && !stat(aside, &after) && after.st_ino != before.st_ino);
        FILE *f = fopen(aside, "rb"); // the file holds the sections as they were
        static u8 bytes[65536];
        size_t size = f ? fread(bytes, 1, sizeof bytes, f) : 0;
        if (f) fclose(f);
        CHECK(size > 64 + newest * 4 && !memcmp(bytes + 64, u->id, newest * 4));
        so_store_close(s);
        CHECK(open_and_check(path, &s, u) == all + 1);
        so_store_close(s);
    }
    // Two snapshots later everything is back to normal: refusing a snapshot leaves no trace.
    open_and_check(path, &s, u);
    for (int i = 0; i < 2; i++) { add_some(s, u, 2); CHECK(!save(s, u)); }
    add_some(s, u, 1);
    so_store_close(s);
    CHECK(!so_store_open(path, &s, &r) && !so_store_refuse(s, &r) && !r.records_lost && records_at(s, &in) == u->records);
    so_store_close(s);
    delete_folder(path);
    free(u);
}

// The same when something else goes wrong too: "store.refused" cannot be written, or the next snapshot is damaged.
static bool aside_fails;
static i32 stubborn_set_aside(void *user, so_handle folder, u32 slot) { return aside_fails ? SOTTO_BAD_FILE : so_system_disk.set_aside(user, folder, slot); }
static u64 whole_file(const char *path, u32 slot, u8 *bytes, size_t *size) { // returns the generation of the file; 0: there is none
    char name[700];
    snprintf(name, sizeof name, slot == SO_STORE_REFUSED ? "%s/store.refused" : "%s/store.%u", path, slot);
    FILE *f = fopen(name, "rb");
    *size = f ? fread(bytes, 1, 65536, f) : 0;
    if (f) fclose(f);
    return *size > 64 ? so_l64(bytes + 16) : 0;
}
static u32 newest_slot(const char *path, u8 *bytes, size_t *size) {
    u32 slot = 0;
    u64 most = 0;
    for (u32 i = 0; i < SO_STORE_SLOTS; i++) { u64 g = whole_file(path, i, bytes, size); if (g > most) { most = g; slot = i; } }
    whole_file(path, slot, bytes, size);
    return slot;
}
static bool is_there(const char *path, u64 generation) {
    static u8 bytes[65536];
    size_t size;
    for (u32 i = 0; i < SO_STORE_FILES; i++) if (whole_file(path, i, bytes, &size) == generation) return true;
    return false;
}
static void damage_section(const char *path, u32 slot) { // damages it, or repairs it when called again
    char name[700];
    u8 byte = 0;
    snprintf(name, sizeof name, "%s/store.%u", path, slot);
    FILE *f = fopen(name, "r+b");
    CHECK(f && !fseek(f, 64, SEEK_SET) && fread(&byte, 1, 1, f) == 1 && !fseek(f, 64, SEEK_SET) && fputc(byte ^ 1, f) != EOF && !fclose(f));
}
static void test_refuse_and_more(bool fails) {
    static u8 bytes[65536];
    const char *path = path_in("refuse2"), *aside = path_in("refuse2/store.refused");
    so_disk disk = so_system_disk;
    disk.set_aside = stubborn_set_aside;
    aside_fails = fails;
    use *u = new_use();
    so_store *s;
    so_store_report r;
    u32 in;
    size_t size;
    open_and_check(path, &s, u);
    add_some(s, u, 4);
    CHECK(!save(s, u));
    add_some(s, u, 3);
    CHECK(!save(s, u));
    add_some(s, u, 2);
    so_store_close(s);
    newest_slot(path, bytes, &size);
    u64 refused = so_l64(bytes + 16);
    CHECK(!so_store_open_on(&disk, path, &s, &r) && !so_store_refuse(s, &r) && records_at(s, &in) == 9 && in == 4);
    add_some(s, u, 1);
    CHECK(!save(s, u) && is_there(path, refused) && !access(aside, F_OK) == !fails);
    so_store_close(s);
    // The new snapshot is damaged. The store must go back to the older one, not to the refused one.
    u32 newest = newest_slot(path, bytes, &size);
    damage_section(path, newest);
    CHECK(!so_store_open_on(&disk, path, &s, &r) && r.from_backup && !r.records_lost && records_at(s, &in) == 10 && in == 4, "%u in %u", u->records, in);
    so_store_close(s);
    damage_section(path, newest);
    for (int i = 0; i < 3; i++) { // works however often it fails
        CHECK(!so_store_open_on(&disk, path, &s, &r) && records_at(s, &in) == u->records);
        if (i == 2) aside_fails = false;
        add_some(s, u, 1);
        CHECK(!save(s, u) && is_there(path, refused), "%d", i);
        so_store_close(s);
        if (i == 0 && fails) i++; // after a third failure in a row the mark of the refused snapshot would be gone
    }
    CHECK(whole_file(path, SO_STORE_REFUSED, bytes, &size) == refused);
    CHECK(open_and_check(path, &s, u) == 12 + !fails);
    so_store_close(s);
    for (u32 i = 0; i < SO_STORE_SLOTS; i++) if (whole_file(path, i, bytes, &size)) damage_section(path, i);
    CHECK(!so_store_open(path, &s, &r) && r.snapshot_lost && !so_store_section(s, 1, &size)); // not even when everything else is damaged
    so_store_close(s);
    delete_folder(path);
    free(u);
}
// Every slot is taken, and only the oldest snapshot is intact. It must stay until the new one is finished.
static void test_all_places(void) {
    static u8 bytes[SO_STORE_SLOTS][65536];
    size_t size[SO_STORE_SLOTS];
    const char *path = path_in("places");
    use *u = new_use();
    so_store *s;
    so_store_report r;
    u32 in;
    open_and_check(path, &s, u);
    for (u32 i = 0; i < SO_STORE_SLOTS; i++) {
        add_some(s, u, 3);
        CHECK(!save(s, u));
        if (i) newest_slot(path, bytes[i], &size[i]); // only now is the previous file complete
        for (u32 k = 0; i && k < SO_STORE_SLOTS; k++) {
            static u8 other[65536];
            size_t its;
            if (whole_file(path, k, other, &its) == so_l64(bytes[i] + 16) - 1) { memcpy(bytes[i - 1], other, its); size[i - 1] = its; }
        }
    }
    so_store_close(s);
    for (u32 i = 0; i < SO_STORE_SLOTS; i++) {
        char name[700];
        snprintf(name, sizeof name, "%s/store.%u", path, i);
        FILE *f = fopen(name, "wb");
        CHECK(f && fwrite(bytes[i], 1, size[i], f) == size[i] && !fclose(f));
        if (i) damage_section(path, i);
    }
    u64 oldest = so_l64(bytes[0] + 16);
    CHECK(!so_store_open(path, &s, &r) && r.from_backup && !r.records_lost && records_at(s, &in) == u->records && in == 3, "%u", r.records_lost);
    so_snapshot *n;
    CHECK(!so_store_begin(s, &n));
    so_store_cut(n);
    use_put(u, u->records, n);
    CHECK(is_there(path, oldest));
    CHECK(!so_store_finish(n, true));
    so_store_close(s);
    CHECK(open_and_check(path, &s, u) == 12);
    so_store_close(s);
    delete_folder(path);
    free(u);
}

static void put_file(const char *path, u32 slot, const u8 *bytes, size_t size) {
    char name[700];
    snprintf(name, sizeof name, "%s/store.%u", path, slot);
    FILE *f = fopen(name, "wb");
    CHECK(f && fwrite(bytes, 1, size, f) == size && !fclose(f));
}
// Two faults that the simulator found. If the power fails twice between a snapshot and the renaming of the refused one,
// there are four files. The next refusal must not overwrite the first refused snapshot.
static void test_refused_waits(void) {
    static u8 first[65536], bytes[65536];
    const char *path = path_in("waits");
    so_disk disk = so_system_disk;
    disk.set_aside = stubborn_set_aside;
    aside_fails = true;
    use *u = new_use();
    so_store *s;
    so_store_report r;
    size_t size, its;
    open_and_check(path, &s, u);
    add_some(s, u, 2);
    CHECK(!save(s, u));
    u32 slot = newest_slot(path, first, &size);
    add_some(s, u, 2);
    CHECK(!save(s, u));
    whole_file(path, slot, first, &size); // with all its records
    so_store_close(s);
    newest_slot(path, bytes, &its);
    u64 refused = so_l64(bytes + 16);
    for (int i = 0; i < 2; i++) {
        CHECK(!so_store_open_on(&disk, path, &s, &r) && (i || !so_store_refuse(s, &r)));
        add_some(s, u, 1);
        CHECK(!save(s, u) && is_there(path, refused));
        so_store_close(s);
    }
    CHECK(!whole_file(path, slot, bytes, &its));
    put_file(path, slot, first, size);
    aside_fails = false;
    CHECK(!so_store_open_on(&disk, path, &s, &r) && !so_store_refuse(s, &r) && !so_store_refuse(s, &r));
    so_snapshot *n;
    CHECK(!so_store_begin(s, &n));
    so_store_cut(n);
    use_put(u, u->records, n);
    CHECK(is_there(path, refused) && !so_store_finish(n, false) && is_there(path, refused));
    so_store_close(s);
    CHECK(open_and_check(path, &s, u) == 6);
    so_store_close(s);
    delete_folder(path);
    free(u);
}
// An old file holds records that were never confirmed to be on the disk. The app continued from the state before them
// and wrote other records. The file that recorded this is gone. The old records are lost, and must not come back in the
// place of the others.
static void test_other_records(void) {
    static u8 without[65536], with[65536];
    const char *path = path_in("others");
    use *u = new_use();
    so_store *s;
    so_store_report r;
    size_t size, more;
    u32 in = 0;
    open_and_check(path, &s, u);
    add_some(s, u, 2);
    CHECK(!save(s, u));
    add_some(s, u, 3);
    CHECK(!so_store_commit(s, true));
    u32 slot = newest_slot(path, without, &size);
    add_some(s, u, 3);
    CHECK(!so_store_commit(s, false));
    newest_slot(path, with, &more);
    so_store_close(s);
    put_file(path, slot, without, size);
    CHECK(open_and_check(path, &s, u) == 5);
    add_some(s, u, 3);
    CHECK(!save(s, u));
    u32 between = newest_slot(path, without, &size);
    add_some(s, u, 1);
    CHECK(!save(s, u));
    so_store_close(s);
    char name[700];
    snprintf(name, sizeof name, "%s/store.%u", path, between);
    CHECK(!unlink(name));
    put_file(path, slot, with, more);
    CHECK(!so_store_open(path, &s, &r) && !so_store_refuse(s, &r) && in_order(s, &in) && in == 5 && r.records_lost == 4, "%u, %u lost", in, r.records_lost);
    so_store_close(s);
    delete_folder(path);
    free(u);
}

// A store releases its files while it is still being read, and another one takes them over. The first must not write
// any more, even when its last write failed.
static bool write_fails;
static i32 fail_write(void *user, so_handle file, u64 at, const void *bytes, size_t size, size_t *done) {
    if (write_fails) { *done = 0; return SOTTO_NO_SPACE; }
    return so_system_disk.write(user, file, at, bytes, size, done);
}
static void test_leave(void) {
    const char *path = path_in("left");
    so_disk disk = so_system_disk;
    disk.write = fail_write;
    for (u32 fails = 0; fails < 2; fails++) {
        so_store *s, *other;
        use *u = new_use();
        CHECK(!so_store_open_on(&disk, path, &s, NULL));
        CHECK(so_store_open(path, &other, NULL) == SOTTO_IN_USE);
        for (int i = 0; i < 3; i++) { add_some(s, u, 1); CHECK(!so_store_leave(s)); CHECK(!so_store_commit(s, i == 2)); }
        write_fails = fails;
        CHECK(so_store_leave(s) && so_store_leave(s));
        write_fails = false;
        CHECK(open_and_check(path, &other, u) == 3);
        add_some(other, u, 1);
        CHECK(!so_store_commit(other, true));
        so_store_write(s, true);
        so_store_close(s);
        so_store_close(other);
        CHECK(open_and_check(path, &other, u) == 4, "%u", fails);
        so_store_close(other);
        delete_folder(path);
        free(u);
    }
}

static void test_not_allowed(void) {
    so_store *s;
    CHECK(so_store_open(path_in("file/below"), &s, NULL) == SOTTO_NOT_ALLOWED); // "file" is not a folder
    if (!getuid()) return;
    use *u = new_use();
    const char *path = path_in("locked");
    mkdir(path, 0500);
    CHECK(so_store_open(path_in("locked/below"), &s, NULL) == SOTTO_NOT_ALLOWED && !s);
    open_and_check(path, &s, u); // the store cannot be written, but the app runs
    add_some(s, u, 2);
    CHECK(so_store_commit(s, true) == SOTTO_NOT_ALLOWED && so_store_problem(s) == SOTTO_NOT_ALLOWED);
    chmod(path, 0700);
    CHECK(!so_store_commit(s, true) && !so_store_problem(s)); // everything was written after all
    so_store_close(s);
    chmod(path_in("locked/store.0"), 0400);
    chmod(path, 0500);
    CHECK(open_and_check(path, &s, u) == 2);
    add_some(s, u, 1);
    CHECK(so_store_commit(s, true) == SOTTO_NOT_ALLOWED);
    so_store_close(s);
    u->records = 2;
    chmod(path_in("locked/store.0"), 0);
    CHECK(so_store_open(path, &s, NULL) == SOTTO_NOT_ALLOWED && !s); // an unreadable folder must not be taken for an empty one
    chmod(path, 0700);
    chmod(path_in("locked/store.0"), 0600);
    delete_folder(path);
    free(u);
}

static void test_full(void) { // a limit on the file size acts like a full disk, without root rights
    struct rlimit old, small;
    signal(SIGXFSZ, SIG_IGN);
    getrlimit(RLIMIT_FSIZE, &old);
    const char *path = path_in("full");
    for (u32 limit = 0; limit < 60000; limit += 1511) {
        small = (struct rlimit){ limit, old.rlim_max };
        setrlimit(RLIMIT_FSIZE, &small);
        use *u = new_use();
        so_store *s;
        open_and_check(path, &s, u);
        u32 there = 0;
        bool failed = false;
        for (int i = 0; i < 40; i++) {
            add_some(s, u, 10);
            i32 problem = so_store_commit(s, i & 1);
            CHECK(!problem || problem == SOTTO_NO_SPACE, "%d", problem);
            failed |= problem != 0;
            if (!problem) there = u->records;
            if (i % 16 == 7) { problem = save(s, u); if (!problem) there = u->records; CHECK(!problem || problem == SOTTO_NO_SPACE); }
        }
        CHECK(failed || limit > 20000, "%u", limit);
        if (limit & 1) { // room again: everything is written
            setrlimit(RLIMIT_FSIZE, &old);
            CHECK(!so_store_commit(s, true) && !so_store_problem(s));
            there = u->records;
        }
        so_store_close(s);
        setrlimit(RLIMIT_FSIZE, &old);
        CHECK(open_and_check(path, &s, u) >= there, "%u of %u", u->records, there);
        so_store_close(s);
        delete_folder(path);
        free(u);
    }
}

// The disk is so full that even the folder cannot be created.
static bool no_folder;
static i32 full_enter(void *user, const char *path, so_handle *folder) { return no_folder ? SOTTO_NO_SPACE : so_system_disk.enter(user, path, folder); }
static void test_no_folder(void) {
    const char *path = path_in("no/folder"), *above = path_in("no");
    so_disk disk = so_system_disk;
    disk.enter = full_enter;
    so_store *s, *other;
    so_store_report r;
    // There is room again, which is noticed by a write, by a snapshot, or by closing; in the last case another store
    // got there first.
    for (int way = 0; way < 4; way++) {
        use *u = new_use();
        no_folder = true;
        CHECK(!so_store_open_on(&disk, path, &s, &r));
        use_check(s, u, &r, false);
        CHECK(so_store_refuse(s, &r) == SOTTO_NOT_FOUND && !so_store_commit(s, true)); // nothing to write
        add_some(s, u, 5);
        CHECK(so_store_commit(s, true) == SOTTO_NO_SPACE && so_store_problem(s) == SOTTO_NO_SPACE && access(above, F_OK));
        add_some(s, u, 5);
        CHECK(save(s, u) == SOTTO_NO_SPACE && so_store_write(s, false) == SOTTO_NO_SPACE && access(above, F_OK));
        no_folder = false;
        if (way == 0) CHECK(!so_store_commit(s, true) && !so_store_problem(s));
        if (way == 1) CHECK(!save(s, u) && !so_store_problem(s));
        if (way == 3) {
            use *v = new_use();
            open_and_check(path, &other, v);
            CHECK(so_store_commit(s, true) == SOTTO_IN_USE && so_store_problem(s) == SOTTO_IN_USE);
            add_some(other, v, 3);
            so_store_close(other);
            CHECK(so_store_commit(s, true) == SOTTO_IN_USE && save(s, u) == SOTTO_IN_USE && so_store_problem(s) == SOTTO_IN_USE);
            so_store_close(s);
            CHECK(open_and_check(path, &s, v) == 3);
            free(v);
        }
        so_store_close(s);
        if (way < 3) { CHECK(open_and_check(path, &s, u) == 10); so_store_close(s); }
        delete_folder(path);
        rmdir(above);
        free(u);
    }
}

static void test_no_memory(void) {
    const char *path = path_in("memory");
    for (u64 nth = 1, last = 0; !last; nth++) {
        use *u = new_use();
        so_store *s = NULL;
        open_and_check(path, &s, u);
        add_some(s, u, 30);
        CHECK(!so_store_commit(s, true) && !save(s, u));
        add_some(s, u, 30);
        so_store_close(s);
        so_fail_alloc(nth);
        so_store_report r;
        i32 problem = so_store_open(path, &s, &r);
        if (problem) { CHECK(problem == SOTTO_NO_MEMORY && !s); so_fail_alloc(0); open_and_check(path, &s, u); }
        else use_check(s, u, &r, false);
        u32 missing = 0, id = u->records;
        for (int i = 0; i < 60; i++) {
            u8 bytes[4096];
            u32 size = record_make(++id, bytes);
            missing += so_store_add(s, id, bytes, size) != SOTTO_OK;
            if (i % 7 == 0) so_store_group(s);
        }
        problem = so_store_commit(s, true);
        CHECK(!problem || problem == SOTTO_NO_MEMORY);
        // A record for which there was no memory is reported until a snapshot includes it.
        if (problem) CHECK(so_store_commit(s, true) == (missing ? SOTTO_NO_MEMORY : SOTTO_OK));
        so_snapshot *n;
        u32 all[200];
        for (u32 i = 0; i < 126; i++) all[i] = i + 1;
        bool ends_there = true; // a gap at the very end cannot be detected
        for (int i = 0; i < 6; i++) { // these are not written before the cut
            u8 bytes[4096];
            u32 size = record_make(++id, bytes);
            ends_there = !so_store_add(s, id, bytes, size);
            missing += !ends_there;
            if (i & 1) so_store_group(s);
        }
        problem = so_store_begin(s, &n);
        if (!problem) { so_store_cut(n); so_store_put(n, 9, all, sizeof all); problem = so_store_finish(n, true); }
        CHECK(!problem || problem == SOTTO_NO_MEMORY, "%d", problem);
        CHECK(problem || !so_store_commit(s, true));
        so_store_close(s);
        void *probe = so_alloc(1, 1); // the failure was not reached: this run made fewer allocations
        last = probe == NULL;
        so_free(probe);
        so_fail_alloc(0);
        CHECK(!so_store_open(path, &s, &r));
        if (problem) CHECK((r.records_lost == missing || (!ends_there && r.records_lost < missing)) && r.records == 96 - missing,
            "%u lost, %u missing, %u", r.records_lost, missing, r.records);
        else { size_t size; CHECK(so_store_section(s, 9, &size) && size == sizeof all && !r.records && !r.records_lost); }
        so_store_close(s);
        delete_folder(path);
        free(u);
        CHECK(!last || nth > 10, "%u", (u32)nth); // every allocation has failed once
    }
}

// The disk accepts nothing for a long time. Memory use must not grow without limit, and what was dropped is reported
// until a snapshot includes it.
static void test_waiting(void) {
    static u8 big[1 << 20];
    for (int save_ = 0; save_ < 2; save_++) {
        dice d = { .random = true, .seed = 3 };
        sim disk;
        sim_init(&disk, &d);
        so_store *s;
        so_store_report r;
        CHECK(!so_store_open_on(&disk.disk, "", &s, NULL) && !so_store_add(s, 0, "", 0) && !so_store_commit(s, true));
        disk.fail_at = disk.calls + 1;
        disk.fail_end = UINT64_MAX;
        disk.failure = SOTTO_NO_SPACE;
        for (u32 i = 1; i < 50; i++) {
            CHECK(!so_store_add(s, i, big, sizeof big));
            so_store_group(s);
            CHECK(so_store_problem(s) || i < 4);
            if (i % 3 == 0) CHECK(so_store_write(s, i & 1) == SOTTO_NO_SPACE);
        }
        disk.fail_at = 0;
        CHECK(so_store_write(s, true) == SOTTO_NO_MEMORY && so_store_problem(s) == SOTTO_NO_MEMORY);
        CHECK(!so_store_add(s, 50, "", 0) && so_store_commit(s, true) == SOTTO_NO_MEMORY); // the write works, but something is missing
        so_snapshot *n;
        if (save_) {
            CHECK(!so_store_begin(s, &n));
            so_store_cut(n);
            CHECK(!so_store_put(n, 1, "all", 3) && !so_store_finish(n, true) && !so_store_problem(s) && !so_store_commit(s, true));
        }
        so_store_close(s);
        CHECK(!so_store_open_on(&disk.disk, "", &s, &r));
        if (save_) CHECK(!r.records && !r.records_lost);
        else CHECK(r.records >= 33 && r.records <= 36 && r.records + r.records_lost == 51, "%u and %u lost", r.records, r.records_lost);
        so_store_close(s);
        sim_free(&disk);
    }
}

// While a snapshot is written, the old file accepts nothing any more, or there is no memory at the moment of the cut.
static so_handle no_writes = -1;
static i32 write_but(void *u, so_handle f, u64 at, const void *b, size_t n, size_t *done) {
    if (f != no_writes) return sim_write_(u, f, at, b, n, done);
    *done = 0;
    return SOTTO_NO_SPACE;
}
static void test_meanwhile(void) {
    static u8 big[1 << 20];
    for (int what = 0; what < 3; what++) {
        dice d = { .random = true, .seed = 3 };
        sim disk;
        so_store *s;
        so_store_report r;
        so_snapshot *n = NULL;
        sim_init(&disk, &d);
        no_writes = -1;
        disk.disk.write = write_but;
        CHECK(!so_store_open_on(&disk.disk, "", &s, NULL) && !so_store_add(s, 0, "", 0) && !so_store_commit(s, true));
        no_writes = what < 2 ? disk.name[0] : -1;
        CHECK(!so_store_add(s, 1, "", 0));
        so_store_group(s);
        CHECK(!so_store_add(s, 2, big, 5000) && !so_store_begin(s, &n));
        if (what == 2) so_fail_alloc(1);
        so_store_cut(n);
        so_fail_alloc(0);
        for (u32 i = 0; i < (what == 1 ? 40 : 1); i++) { CHECK(!so_store_add(s, 3 + i, big, what == 1 ? sizeof big : 9)); so_store_group(s); }
        if (what < 2) CHECK(so_store_write(s, false) == SOTTO_NO_SPACE);
        CHECK(!so_store_put(n, 1, "0 to 2", 6) || what == 2);
        CHECK(so_store_finish(n, true) == (what == 2 ? SOTTO_NO_MEMORY : SOTTO_OK));
        CHECK(so_store_problem(s) == (what == 1 ? SOTTO_NO_MEMORY : SOTTO_OK), "%d: %d", what, so_store_problem(s)); // case 1: some records exist nowhere
        disk.dead = true;
        so_store_close(s);
        disk.dead = false;
        CHECK(!so_store_open_on(&disk.disk, "", &s, &r));
        CHECK(what == 1 ? r.records > 30 && r.records < 40 : r.records == (what == 2 ? 4 : 1), "%d: %u", what, r.records);
        so_store_close(s);
        sim_free(&disk);
    }
}

typedef struct saver { so_snapshot *n; use u; u32 count; i32 problem; } saver;
static void save_run(void *arg) { saver *v = arg; use_put(&v->u, v->count, v->n); v->problem = so_store_finish(v->n, true); }
// One thread adds, one writes, one saves. The thread that adds must never wait for the disk.
typedef struct writer { so_store *s; u32 stop, writes; i32 problem; } writer;
static void write_run(void *arg) {
    writer *w = arg;
    for (bool last = false; !last; w->writes++) {
        last = __atomic_load_n(&w->stop, __ATOMIC_ACQUIRE);
        i32 problem = so_store_write(w->s, w->writes % 3 == 0);
        if (problem) w->problem = problem;
    }
}
static void test_three_threads(void) {
    const char *path = path_in("three");
    use *u = new_use();
    so_store *s;
    open_and_check(path, &s, u);
    static saver v;
    for (int round = 0; round < 12; round++) {
        writer w = { .s = s };
        so_thread writes, saves;
        CHECK(so_thread_start(&writes, write_run, &w, "write", SO_PRIORITY_NORMAL));
        for (int i = 0; i < 60; i++) { add_some(s, u, 1 + i % 3); so_store_group(s); }
        CHECK(!so_store_begin(s, &v.n));
        so_store_cut(v.n);
        v.u = *u;
        v.count = u->records;
        CHECK(so_thread_start(&saves, save_run, &v, "save", SO_PRIORITY_NORMAL));
        for (int i = 0; i < 60; i++) { add_some(s, u, 1 + i % 3); so_store_group(s); so_store_problem(s); so_store_journal_bytes(s); }
        so_thread_join(&saves);
        __atomic_store_n(&w.stop, 1, __ATOMIC_RELEASE);
        so_thread_join(&writes);
        CHECK(!v.problem && !w.problem && w.writes, "%d %d", v.problem, w.problem);
        u32 records = u->records;
        so_store_close(s);
        CHECK(open_and_check(path, &s, u) == records, "%u of %u", u->records, records);
    }
    so_store_close(s);
    delete_folder(path);
    free(u);
}
static void test_threads(void) { // likes continue while a snapshot is written
    const char *path = path_in("threads");
    use *u = new_use();
    so_store *s;
    open_and_check(path, &s, u);
    static saver v;
    for (int round = 0; round < 25; round++) {
        add_some(s, u, 20);
        CHECK(!so_store_begin(s, &v.n));
        v.u = *u;
        v.count = u->records;
        so_store_cut(v.n);
        so_thread t;
        CHECK(so_thread_start(&t, save_run, &v, "save", SO_PRIORITY_NORMAL));
        for (int i = 0; i < 40; i++) { add_some(s, u, 1); CHECK(!so_store_commit(s, i % 4 == 0)); so_store_problem(s); so_store_journal_bytes(s); }
        so_thread_join(&t);
        CHECK(!v.problem, "%d", v.problem);
        u32 records = u->records;
        if (round % 5 == 4) { so_store_close(s); CHECK(open_and_check(path, &s, u) == records); }
    }
    so_store_close(s);
    delete_folder(path);
    free(u);
}

// A process that is killed at any moment loses nothing that was committed, synced or not, because the system still has
// the data.
static void test_kill(u32 kills) {
    const char *path = path_in("kill");
    use *u = new_use();
    u32 told = 0;
    struct { u32 added, committed; } *shared = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    u64 seed = 5;
    for (u32 i = 0; i < kills; i++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        pid_t child = fork();
        if (!child) {
            bool wrong = test_failures != 0;
            so_store *s;
            open_and_check(path, &s, u);
            for (u32 k = (u32)(seed >> 40); u->records < USE_MOST - 8; k++) {
                add_some(s, u, 1 + k % 4);
                shared->added = u->records;
                if (so_store_commit(s, k % 8 == 0)) _exit(1);
                shared->committed = u->records;
                if (k % 32 == 0 && save(s, u)) _exit(1);
            }
            _exit(!wrong && test_failures);
        }
        usleep((useconds_t)(seed >> 33) % 6000);
        kill(child, SIGKILL);
        int status;
        waitpid(child, &status, 0);
        CHECK(WIFSIGNALED(status) || !WEXITSTATUS(status), "%d", status);
        // The ids follow from the position, so the model can be extended by what the child may have added.
        for (; u->records < shared->added; u->records++) { u->id[u->records] = u->records + 1; u->ends[u->records + 1] = true; }
        so_store *s;
        CHECK(open_and_check(path, &s, u) >= shared->committed, "%u of %u", u->records, shared->committed);
        so_store_close(s);
        told += u->records != shared->added;
        if (u->records > USE_MOST - 600) { delete_folder(path); u->records = shared->added = shared->committed = 0; }
    }
    CHECK(kills < 100 || told); // some were killed between add and commit
    munmap(shared, 4096);
    delete_folder(path);
    free(u);
}

static void test_two_processes(void) {
    const char *path = path_in("two");
    int in[2];
    CHECK(!pipe(in));
    pid_t child = fork();
    if (!child) {
        so_store *s;
        if (so_store_open(path, &s, NULL)) _exit(1);
        if (write(in[1], "x", 1) != 1) _exit(1);
        for (;;) pause();
    }
    char x;
    CHECK(read(in[0], &x, 1) == 1);
    so_store *s;
    CHECK(so_store_open(path, &s, NULL) == SOTTO_IN_USE);
    kill(child, SIGKILL);
    waitpid(child, NULL, 0);
    CHECK(!so_store_open(path, &s, NULL)); // the lock ends with the process
    so_store_close(s);
    delete_folder(path);
    close(in[0]);
    close(in[1]);
}

// ---- The file format, and what a change costs ----
static u32 crc_of(const sim *s, u32 slot) { const sim_bytes *f = &s->file[s->name[slot]].now; return so_crc32(0, f->at, f->size); }
#define FORMAT_FIRST 0x8beabd46u
#define FORMAT_SECOND 0xc3494068u
static void test_format(void) {
    dice d = { .random = true, .seed = 1 };
    sim disk;
    sim_init(&disk, &d);
    so_store *s;
    so_store_report r;
    CHECK(!so_store_open_on(&disk.disk, "", &s, &r));
    CHECK(!so_store_add(s, 1, "like", 4) && !so_store_add(s, 2, "", 0) && !so_store_commit(s, true));
    so_snapshot *n;
    CHECK(!so_store_begin(s, &n));
    so_store_cut(n);
    CHECK(!so_store_put(n, 5, "tracks", 6) && !so_store_put(n, 6, "albums and artists", 18));
    CHECK(!so_store_add(s, 3, "played", 6) && !so_store_commit(s, false) && !so_store_finish(n, true));
    CHECK(!so_store_add(s, 4, "liked again", 11) && !so_store_commit(s, true));
    so_store_close(s);
    // When one of these fails, the format has changed: raise VERSION, and keep reading the old one.
    CHECK(so_crc32(0, disk.file[0].now.at, 8192 + 200) == FORMAT_FIRST, "0x%08x", so_crc32(0, disk.file[0].now.at, 8192 + 200));
    CHECK(so_crc32(0, disk.file[1].now.at, 8192 + 200) == FORMAT_SECOND, "0x%08x", so_crc32(0, disk.file[1].now.at, 8192 + 200));
    // A file of a newer version is not touched.
    u8 *bytes = disk.file[disk.name[1]].now.at;
    u32 version = 2;
    memcpy(bytes + 8, &version, 4);
    u32 check = so_crc32(0, bytes, 60);
    memcpy(bytes + 60, &check, 4);
    u32 before = crc_of(&disk, 1);
    u64 calls = disk.calls;
    CHECK(so_store_open_on(&disk.disk, "", &s, &r) == SOTTO_NOT_SUPPORTED && !s);
    CHECK(crc_of(&disk, 1) == before && !disk.locked && disk.calls - calls < 20);
    sim_free(&disk);
}

typedef struct cost { u64 writes, bytes, syncs, folders; } cost;
static cost counted;
static i32 count_write(void *u, so_handle f, u64 at, const void *b, size_t n, size_t *done) {
    counted.writes++;
    counted.bytes += n;
    return sim_write_(u, f, at, b, n, done);
}
static i32 count_sync(void *u, so_handle f, bool forget) { counted.syncs++; return sim_sync(u, f, forget); }
static i32 count_folder(void *u, so_handle f) { counted.folders++; return sim_sync_folder(u, f); }
static void test_cost(void) {
    dice d = { .random = true, .seed = 1 };
    sim disk;
    sim_init(&disk, &d);
    disk.disk.write = count_write;
    disk.disk.sync = count_sync;
    disk.disk.sync_folder = count_folder;
    so_store *s;
    CHECK(!so_store_open_on(&disk.disk, "", &s, NULL) && !so_store_add(s, 1, "x", 1) && !so_store_commit(s, true));
    counted = (cost){ 0 };
    for (int i = 0; i < 100; i++) CHECK(!so_store_add(s, 1, "a like: 123", 12) && !so_store_commit(s, true));
    CHECK(counted.writes == 100 && counted.syncs == 100 && !counted.folders && counted.bytes < 100 * 56 + 2 * 65536, "%llu", (unsigned long long)counted.bytes);
    counted = (cost){ 0 };
    for (int i = 0; i < 100; i++) CHECK(!so_store_add(s, 2, "a track was played", 18) && !so_store_commit(s, false));
    CHECK(counted.writes == 100 && !counted.syncs);
    so_store_close(s);
    for (int i = 0; i < 2; i++) { // opening and closing without a change writes nothing
        counted = (cost){ 0 };
        CHECK(!so_store_open_on(&disk.disk, "", &s, NULL) && !so_store_commit(s, true));
        so_store_close(s);
        CHECK(!counted.writes && !counted.syncs, "%llu writes", (unsigned long long)counted.writes);
    }
    sim_free(&disk);
}

static double clock_was;
#define RUN(...) do { \
    __VA_ARGS__; \
    if (getenv("STORE_TIMES")) fprintf(stderr, "%8.0f ms  %s\n", so_now() - clock_was, #__VA_ARGS__); \
    clock_was = so_now(); \
} while (0)
// The folder is deleted in any case, even when a check, a sanitizer or a signal stops the program.
static pid_t owner;
static void remove_all(const char *path) {
    char name[1024];
    DIR *d = unlink(path) ? opendir(path) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        snprintf(name, sizeof name, "%s/%s", path, e->d_name);
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) remove_all(name);
    }
    if (d) closedir(d);
    rmdir(path);
}
static void clean_up(void) { if (getpid() == owner) remove_all(top); }
static void stopped(int number) { clean_up(); signal(number, SIG_DFL); raise(number); }
extern void __sanitizer_set_death_callback(void (*call)(void)) __attribute__((weak));

int main(int argc, char **argv) {
    clock_was = so_now();
    u64 seeds = argc > 1 ? strtoull(argv[1], NULL, 0) : 12;
    u32 kills = argc > 2 ? (u32)strtoul(argv[2], NULL, 0) : 100;
    const char *tmp = getenv("TMPDIR");
    snprintf(top, sizeof top, "%s/sotto-store-XXXXXX", tmp ? tmp : "/tmp");
    if (!mkdtemp(top)) { perror(top); return 1; }
    owner = getpid();
    static const int ends[] = { SIGABRT, SIGINT, SIGTERM, SIGHUP };
    for (u32 i = 0; i < SO_LEN(ends); i++) signal(ends[i], stopped);
    if (__sanitizer_set_death_callback) __sanitizer_set_death_callback(clean_up);
    close(open(path_in("file"), O_CREAT | O_WRONLY, 0600));
    RUN(test_format());
    RUN(test_cost());
    RUN(test_sim(seeds));
    RUN(test_failed_snapshot());
    RUN(test_first_commit());
    RUN(test_found());
    RUN(test_crashes(CRASHES));
    for (calls_fail = 0; calls_fail < 7; calls_fail += 3) {
        RUN(test_everyday());
        delete_folder(path_in("a/b/c"));
        rmdir(path_in("a/b"));
        rmdir(path_in("a"));
        RUN(test_threads());
        RUN(test_full());
    }
    calls_fail = 0;
    RUN(test_refuse());
    RUN(test_refuse_and_more(false));
    RUN(test_refuse_and_more(true));
    RUN(test_all_places());
    RUN(test_refused_waits());
    RUN(test_other_records());
    RUN(test_leave());
    RUN(test_not_allowed());
    RUN(test_no_folder());
    RUN(test_no_memory());
    RUN(test_waiting());
    RUN(test_meanwhile());
    RUN(test_three_threads());
    RUN(test_two_processes());
    RUN(test_kill(kills));
    unlink(path_in("file"));
    CHECK(!rmdir(top));
    clean_up();
    printf("store: %llu power cuts, %llu damaged disks, %u kills\n", (unsigned long long)sim_seen.cuts, (unsigned long long)sim_seen.damages, kills);
    return test_end("store");
}
