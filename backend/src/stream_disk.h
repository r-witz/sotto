// The file operations that stream.c needs. stream_disk.c has the real ones; the tests use a disk of their own that can
// be full or lose power.
// All i32 functions return SOTTO_OK or a problem. Paths are UTF-8 with '/'.
#ifndef SO_STREAM_DISK_H
#define SO_STREAM_DISK_H
#include "base.h"
#include "../include/sotto.h"

typedef struct so_stream_disk {
    void *user;
    // Opens for reading and writing. fresh: creates the file or empties it. Otherwise a missing file gives
    // SOTTO_NOT_FOUND.
    i32 (*open)(void *user, const char *path, bool fresh, intptr_t *file, u64 *size);
    void (*close)(void *user, intptr_t file);
    // Reads exactly size bytes, or returns false. read and write may be called from any thread.
    bool (*read)(void *user, intptr_t file, u64 at, void *bytes, size_t size);
    i32 (*write)(void *user, intptr_t file, u64 at, const void *bytes, size_t size);
    i32 (*sync)(void *user, intptr_t file);                                           // when it returns, all earlier writes are on the disk
    // Replaces `to`. When it returns, the new name is on the disk. Also works while the file is open.
    i32 (*rename)(void *user, const char *from, const char *to);
    void (*remove)(void *user, const char *path);
    void (*touch)(void *user, const char *path);                                      // marks the file as used now
    i32 (*list)(void *user, const char *folder, sotto_file_add add, void *to);        // as in sotto_files
} so_stream_disk;
extern const so_stream_disk so_system_stream_disk;
#endif
