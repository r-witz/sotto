// The few operations that store.c needs from a system. store_disk.c implements them; the tests use a disk of their own
// that loses power. Every function returns SOTTO_OK or a problem. A handle is a file descriptor or a pointer.
#ifndef SO_STORE_DISK_H
#define SO_STORE_DISK_H
#include "store.h"

#define SO_STORE_SLOTS 4                 // the files of a folder are "store.0" to "store.3"
#define SO_STORE_REFUSED SO_STORE_SLOTS  // the slot of "store.refused"
#define SO_STORE_FILES (SO_STORE_SLOTS + 1)
typedef intptr_t so_handle;
typedef struct so_disk {
    void *user;
    i32 (*enter)(void *user, const char *path, so_handle *folder); // creates the folder if necessary and locks it (SOTTO_IN_USE)
    void (*leave)(void *user, so_handle folder);
    i32 (*sync_folder)(void *user, so_handle folder);              // makes sure that the names of the files are on the disk
    // SOTTO_NOT_FOUND: no such file. fresh: creates a new, empty one.
    i32 (*open)(void *user, so_handle folder, u32 slot, bool fresh, so_handle *file, u64 *size);
    i32 (*remove)(void *user, so_handle folder, u32 slot);         // a missing file is not a problem
    i32 (*set_aside)(void *user, so_handle folder, u32 slot);      // renames the file to "store.refused", atomically replacing the old one
    void (*close)(void *user, so_handle file);
    // *done: how many bytes were read or written before the end of the file or the problem.
    i32 (*read)(void *user, so_handle file, u64 at, void *bytes, size_t size, size_t *done);
    i32 (*write)(void *user, so_handle file, u64 at, const void *bytes, size_t size, size_t *done);
    i32 (*sync)(void *user, so_handle file, bool forget);          // makes sure that the bytes are on the disk. forget: later reads must come from the disk
    // Memory that shows the first size bytes of a file (NULL: none). Before a part of it is used, fetch must say that
    // it can be read.
    const u8 *(*map)(void *user, so_handle file, size_t size);
    i32 (*fetch)(void *user, so_handle file, const u8 *map, size_t at, size_t size);
    void (*unmap)(void *user, const u8 *map, size_t size);
} so_disk;
extern const so_disk so_system_disk;
i32 so_store_open_on(const so_disk *disk, const char *folder, so_store **out, so_store_report *report); // disk is not copied
#endif
