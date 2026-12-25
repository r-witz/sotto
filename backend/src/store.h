// Keeps bytes on disk so that a crash, a full disk or an empty battery costs at most the last few moments of changes.
//
// A folder holds one snapshot (sections of bytes, written completely and then put in place of the old one) and one
// journal (records added one after the other). The state is the snapshot plus its journal, in order. Everything has
// checksums; damaged parts are skipped and reported. The previous snapshot is kept too, with all records since, so
// damage to the newest one alone loses nothing.
//
// One thread at a time, except where a function says otherwise. Functions that add (add, group, begin, cut) only use
// memory and never wait for the disk, so they can be called with a lock that the drawing thread needs. Functions that
// write (write, put, finish) can wait for the disk: call them without such a lock.
#ifndef SO_STORE_H
#define SO_STORE_H
#include "base.h"

typedef struct so_store so_store;
typedef struct so_store_report {
    // No snapshot is complete. so_store_section returns NULL for sections_lost sections of the best one.
    bool snapshot_lost;
    // The newest snapshot is damaged. This is the one before it, with all records since; write a new one soon.
    bool from_backup;
    // Something was left out: it was being written when the power went, or it is damaged. Damage in the last groups,
    // with none after them, looks the same as an unfinished write; if it left only zeros, it cannot be noticed at all.
    // All other damage is counted in records_lost.
    bool unfinished;
    u32 sections_lost;
    u32 records, records_lost; // records: to replay. records_lost: known to have existed, but gone
} so_store_report;
// Creates the folder if necessary, locks it (SOTTO_IN_USE when somebody else has it), reads everything and checks it.
// Writes nothing. Where the system allows it, the snapshot is mapped into memory instead of copied.
// SOTTO_NOT_SUPPORTED: a newer version of the app wrote these files; nothing was touched.
// A full disk is not an error, even if the folder cannot be created: the store is then empty, and every write tries
// again. If somebody else has a store there by then, these writes return SOTTO_IN_USE and touch nothing.
i32 so_store_open(const char *folder, so_store **out, so_store_report *report);
// For a snapshot whose checksums are right but which the caller cannot make sense of. Goes back to the one before it,
// with all records since, as if just opened. Call it only directly after opening, or again for the snapshot it went
// back to.
// SOTTO_NOT_FOUND: there is no other. Everything is then as so_store_open returned it, so that the readable sections
// can be used. After any other problem, close the store: it no longer writes anything.
// Nothing changes on the disk until the next snapshot is finished; if the app ends before that, the next start gets the
// refused snapshot again. Afterwards the file with the newest refused snapshot is kept as "store.refused". There is at
// most one such file, as large as that snapshot and its journal.
i32 so_store_refuse(so_store *s, so_store_report *report);
void so_store_close(so_store *s); // commits with a sync. No snapshot may be in progress
const void *so_store_section(so_store *s, u32 name, size_t *size); // aligned to 64 bytes; NULL when there is none. Valid until so_store_release
i32 so_store_replay(so_store *s, void (*record)(void *user, u32 type, const void *bytes, u32 size), void *user); // in the order of so_store_add
void so_store_release(so_store *s);                                 // unmaps the snapshot; call it when everything was copied
// Closes the files and the folder, so that they can be opened again while the sections of this store are still being
// read. Nothing is written after that. false: something is not on the disk yet, and nothing was changed; call
// so_store_write with sync and try again.
// Not while a snapshot is in progress.
bool so_store_leave(so_store *s);

#define SO_STORE_MOST_RECORD (1u << 28)
i32 so_store_add(so_store *s, u32 type, const void *bytes, u32 size); // only adds to memory
// Everything added since the last call becomes one group. After a crash a group is there completely or not at all, and
// if it is not, neither are the groups after it.
void so_store_group(so_store *s);
// Writes the groups in order. May run on another thread while records are being added; it need not include groups made
// after it began. sync: wait until they are on the disk. After a problem (such as SOTTO_NO_SPACE) the groups stay in
// memory, and the next call tries again.
// When more than 32 MB wait for a disk that hangs or is full, new groups are left out. This function and
// so_store_problem then return SOTTO_NO_MEMORY, even when the disk works again, until a new snapshot is written: that
// one has everything. Without it, the next start counts the missing records in records_lost.
i32 so_store_write(so_store *s, bool sync);
i32 so_store_commit(so_store *s, bool sync);                         // so_store_group, then so_store_write
// The problem of the last write. It is not SOTTO_OK while something is only in memory, or after a snapshot failed so
// badly that only another snapshot can repair it. Any thread.
i32 so_store_problem(so_store *s);
// The size of the journal in the file. Write a new snapshot when it is large compared with the last one. Any thread.
u64 so_store_journal_bytes(so_store *s);

// Writing a new snapshot:
//   1. so_store_begin
//   2. copy your state, then so_store_cut: it closes the group, and records added from here on belong to the new
//      snapshot
//   3. so_store_put for every section, then so_store_finish
// Step 3 may run on another thread while records are being added and written. Only one snapshot at a time.
// so_store_finish reads everything back before the snapshot counts. During its last step (three or four syncs) a write
// has to wait; adding does not.
typedef struct so_snapshot so_snapshot;
i32 so_store_begin(so_store *s, so_snapshot **out);
void so_store_cut(so_snapshot *n);
i32 so_store_put(so_snapshot *n, u32 name, const void *bytes, size_t size); // written at once; bytes are not kept
i32 so_store_finish(so_snapshot *n, bool keep); // keep false: give up. After a failure the old snapshot and the whole journal stay in use
#endif
