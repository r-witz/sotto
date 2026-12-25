// File access: the sotto_files used when the host gives none, and what the library does with files and folders of its
// own.
#ifndef SO_FILES_H
#define SO_FILES_H
#include "base.h"
#include "../include/sotto.h"

// The flags of is_folder, as given to sotto_file_add. A host that does not know about links passes 0 or 1.
enum { SO_IS_FOLDER = 1, SO_IS_LINK = 2 };
extern const sotto_files so_system_files;
// Tells the system that only a few places of this file will be read, so nothing should be read ahead: reading the tags
// of a file then takes 26 KB from the disk instead of 74. Only for files of so_system_files.
void so_file_random(void *file);
// The path with all links resolved (so_free), or NULL when it cannot be found out. Only for paths of so_system_files.
char *so_file_real(const char *path);
// The absolute path, whether the file exists or not; a path that is absolute already is returned as a copy. NULL: no
// memory.
char *so_file_absolute(const char *path);

// For our own data. Paths are UTF-8 with '/', on Windows too.
i32 so_folder_make(const char *path);                                    // also makes the folders above it. On POSIX systems only the owner can open them
// The library makes a folder for each account and deletes it at sign-out. A mark (a file of ours) in it says that it is
// ours; a folder without one is never emptied.
bool so_folder_ours(const char *path);
void so_folder_mark(const char *path);                                   // makes it ours. Writes only when the mark is missing
// Deletes the folder name in parent with everything in it, if so_folder_ours. The folder is first renamed to "gone-" +
// name, so that nobody finds it half deleted under its own name; a folder already called that is the rest of an
// interrupted deletion.
// Links inside are deleted, not followed. Anything mounted inside is left alone.
void so_folder_erase(const char *parent, const char *name);
i32 so_file_load(const char *path, size_t most, u8 **out, size_t *size); // so_free. One zero follows the last byte
i32 so_file_save(const char *path, const void *bytes, size_t size);      // whole or not at all. On POSIX systems only the owner can read it
void so_file_forget(const char *path);                                   // deletes the file
#endif
