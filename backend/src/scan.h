// Walks through folders, finds new and changed music files and reads their tags. It knows nothing about the library and
// reports everything through so_scan_env.
#ifndef SO_SCAN_H
#define SO_SCAN_H
#include "base.h"
#include "library.h"

typedef struct so_scan_file { so_str path; u64 size; i64 stamp; bool known; } so_scan_file;
typedef struct so_scan_env {   // called from the threads of the scan, several at once and without a lock
    void *user;
    const sotto_files *files;
    void *files_user;
    // Sets known on the files that the library already has with this size and stamp (see so_import_keep). The stamp is
    // made from the dates of the file, its cover and its lyrics, and from the version of the reading code: when one of
    // them changes, the file is read again. The stamp reaches the library as so_track_in.modified.
    void (*known)(void *user, so_scan_file *files, u32 count);
    void (*tracks)(void *user, const so_track_in *t, u32 count);
    void (*spare)(void *user, so_str path);     // could not be read: keep what is known at or below this path
    void (*folder)(void *user, so_str path);    // a root was visited with everything below it, except what was spared
    // The last call; it must not call so_scan_free. again: a file was written a moment ago, so scan again in this many
    // ms; 0: no need.
    void (*end)(void *user, i32 problem, bool stopped, u32 again);
    const char *disks;          // what so_scan_disks returned after the previous scan, or NULL
} so_scan_env;

typedef struct so_scan so_scan;
// fresh: this folder was never scanned to the end, so the date of a file is used as the date it was added.
// known: some of its music is in the library even so.
typedef struct so_scan_root { const char *path; bool fresh, known; } so_scan_root;
// thorough: reads every file, without asking known first.
so_scan *so_scan_new(const so_scan_env *env, const so_scan_root *roots, u32 count, bool thorough);
bool so_scan_start(so_scan *s, u32 threads);    // false: no thread could be started, and nothing runs
bool so_scan_step(so_scan *s);                  // for use without threads: does one small step (a folder or a few files). false: the scan is over
void so_scan_stop(so_scan *s);                  // returns at once; the threads stop soon
void so_scan_free(so_scan *s);                  // waits for the threads
void so_scan_counts(so_scan *s, u32 *done, u32 *total, u32 *unreadable);
// After the end: the folders on which another disk is mounted, each followed by a line end. If one of them is empty at
// the next scan, its disk is not plugged in. so_free.
char *so_scan_disks(so_scan *s);

// Converts the bytes of any text file or file name to UTF-8. Understands UTF-8 and UTF-16 with a byte order mark and
// plain UTF-8; anything else is read as Windows-1252. so_free.
char *so_scan_text(const void *bytes, size_t size, u32 *length);
#endif
