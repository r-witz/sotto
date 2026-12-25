// The operating system calls behind store.c, for Windows, POSIX systems and the browser.
#include "store_disk.h"
#include "../include/sotto.h"
#include <stdlib.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static i32 problem_now(void) {
    switch (GetLastError()) {
        case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return SOTTO_NOT_FOUND;
        case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: return SOTTO_NOT_ALLOWED;
        case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: case ERROR_DISK_QUOTA_EXCEEDED: case ERROR_FILE_TOO_LARGE: return SOTTO_NO_SPACE;
        case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: case ERROR_NO_SYSTEM_RESOURCES: case ERROR_TOO_MANY_OPEN_FILES: return SOTTO_NO_MEMORY;
        default: return SOTTO_BAD_FILE;
    }
}
typedef struct folder { HANDLE lock; size_t size; WCHAR path[]; } folder; // path ends with a backslash and has room for a file name after it
static WCHAR *in_folder(folder *f, const WCHAR *name) { memcpy(f->path + f->size, name, (wcslen(name) + 1) * sizeof(WCHAR)); return f->path; }
static WCHAR *slot_path(so_handle at, u32 slot) {
    WCHAR name[] = L"store.0";
    if (slot == SO_STORE_REFUSED) return in_folder((folder *)at, L"store.refused");
    name[6] = (WCHAR)(L'0' + slot);
    return in_folder((folder *)at, name);
}
// Virus scanners and indexers open files for a moment, so this waits for them, a quarter of a second at most.
static HANDLE open_file(const WCHAR *path, DWORD access, DWORD share, DWORD how) {
    for (DWORD wait = 1;; wait *= 2) {
        HANDLE h = CreateFileW(path, access, share, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
        DWORD e = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if ((e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED) || wait > 128) return h;
        Sleep(wait);
    }
}
static i32 disk_enter(void *user, const char *path, so_handle *out) {
    (void)user;
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0); // includes the final zero
    folder *f = size > 1 ? so_alloc(1, sizeof *f + ((size_t)size + 16) * sizeof(WCHAR)) : NULL;
    if (!f) return size > 1 ? SOTTO_NO_MEMORY : SOTTO_BAD_ARGUMENT;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, f->path, size);
    for (WCHAR *p = f->path; *p; p++) if (*p == L'/') *p = L'\\';
    f->size = (size_t)size - 1;
    if (f->path[f->size - 1] != L'\\') f->path[f->size++] = L'\\';
    f->path[f->size] = 0;
    bool full = false;
    for (WCHAR *p = f->path + 1; *p; p++) if (*p == L'\\') { // errors are ignored here, because opening the lock file shows whether the folder exists
        *p = 0;
        full |= !CreateDirectoryW(f->path, NULL) && problem_now() == SOTTO_NO_SPACE;
        *p = L'\\';
    }
    f->lock = CreateFileW(in_folder(f, L"lock"), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f->lock == INVALID_HANDLE_VALUE) {
        i32 problem = GetLastError() == ERROR_SHARING_VIOLATION ? SOTTO_IN_USE : problem_now();
        so_free(f);
        return problem != SOTTO_NOT_FOUND ? problem : full ? SOTTO_NO_SPACE : SOTTO_NOT_ALLOWED;
    }
    *out = (so_handle)f;
    return SOTTO_OK;
}
static void disk_leave(void *user, so_handle at) { (void)user; CloseHandle(((folder *)at)->lock); so_free((folder *)at); }
// Nothing to do on NTFS: FlushFileBuffers on a new file also writes the log that has its name.
static i32 disk_sync_folder(void *user, so_handle at) { (void)user; (void)at; return SOTTO_OK; }
static i32 disk_open(void *user, so_handle at, u32 slot, bool fresh, so_handle *file, u64 *size) {
    (void)user;
    const WCHAR *path = slot_path(at, slot);
    HANDLE h = open_file(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, fresh ? CREATE_ALWAYS : OPEN_EXISTING);
    if (h == INVALID_HANDLE_VALUE && !fresh && GetLastError() == ERROR_ACCESS_DENIED) h = open_file(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    LARGE_INTEGER n;
    if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &n)) return problem_now();
    *file = (so_handle)h;
    *size = (u64)n.QuadPart;
    return SOTTO_OK;
}
static i32 disk_remove(void *user, so_handle at, u32 slot) {
    (void)user;
    if (DeleteFileW(slot_path(at, slot))) return SOTTO_OK;
    i32 problem = problem_now();
    return problem == SOTTO_NOT_FOUND ? SOTTO_OK : problem;
}
static i32 disk_set_aside(void *user, so_handle at, u32 slot) {
    (void)user;
    const WCHAR *path = slot_path(at, slot);
    size_t size = (wcslen(path) + 1) * sizeof(WCHAR);
    WCHAR *from = so_resize(NULL, size, 1);
    if (!from) return SOTTO_NO_MEMORY;
    memcpy(from, path, size);
    i32 problem = MoveFileExW(from, slot_path(at, SO_STORE_REFUSED), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? SOTTO_OK : problem_now();
    so_free(from);
    return problem;
}
static void disk_close(void *user, so_handle file) { (void)user; CloseHandle((HANDLE)file); }
static i32 disk_read(void *user, so_handle file, u64 at, void *bytes, size_t size, size_t *done) {
    (void)user;
    for (*done = 0; *done < size;) {
        OVERLAPPED o = { .Offset = (DWORD)(at + *done), .OffsetHigh = (DWORD)((at + *done) >> 32) };
        DWORD n = 0;
        if (!ReadFile((HANDLE)file, (u8 *)bytes + *done, (DWORD)SO_MIN(size - *done, (size_t)1 << 30), &n, &o))
            return GetLastError() == ERROR_HANDLE_EOF ? SOTTO_OK : problem_now();
        if (!n) break;
        *done += n;
    }
    return SOTTO_OK;
}
static i32 disk_write(void *user, so_handle file, u64 at, const void *bytes, size_t size, size_t *done) {
    (void)user;
    for (*done = 0; *done < size;) {
        OVERLAPPED o = { .Offset = (DWORD)(at + *done), .OffsetHigh = (DWORD)((at + *done) >> 32) };
        DWORD n = 0;
        if (!WriteFile((HANDLE)file, (const u8 *)bytes + *done, (DWORD)SO_MIN(size - *done, (size_t)1 << 30), &n, &o)) return problem_now();
        if (!n) return SOTTO_NO_SPACE;
        *done += n;
    }
    return SOTTO_OK;
}
static i32 disk_sync(void *user, so_handle file, bool forget) { (void)user; (void)forget; return FlushFileBuffers((HANDLE)file) ? SOTTO_OK : problem_now(); }

#else
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/vfs.h>
#endif
#if !defined(__wasm__)
#include <sys/file.h>
#include <sys/mman.h>
#define MAPS 1
#endif
#if !defined(O_CLOEXEC)
#define O_CLOEXEC 0
#endif
#define AGAIN(call) ({ __typeof__(call) r_; do r_ = (call); while (r_ < 0 && errno == EINTR); r_; })

static i32 problem_of(int error) {
    switch (error) {
        case ENOENT: return SOTTO_NOT_FOUND;
        case EACCES: case EPERM: case EROFS: case EBADF: case ENOTDIR: return SOTTO_NOT_ALLOWED; // EBADF: the file is open for reading only
        case ENOSPC: case EDQUOT: case EFBIG: return SOTTO_NO_SPACE;
        case ENOMEM: case EMFILE: case ENFILE: return SOTTO_NO_MEMORY;
        default: return SOTTO_BAD_FILE;
    }
}
static int sync_fd(int f) {
#if defined(__APPLE__)
    if (!AGAIN(fcntl(f, F_FULLFSYNC))) return 0; // fsync leaves the bytes in the cache of the disk
#endif
    return AGAIN(fsync(f));
}
static i32 sync_names(int folder) { // some file systems cannot sync a folder, and do not need to
    return !sync_fd(folder) || errno == EINVAL || errno == ENOTSUP || errno == EOPNOTSUPP || errno == EBADF ? SOTTO_OK : problem_of(errno);
}
static i32 make_folder(char *path) { // and the folders above it
    size_t end = strlen(path);
    while (end > 1 && path[end - 1] == '/') path[--end] = 0;
    if (!mkdir(path, 0700)) {
        while (end && path[end - 1] != '/') end--;
        char first = path[end];
        path[end] = 0;
        int above = AGAIN(open(end ? path : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        path[end] = first;
        if (above >= 0) { sync_names(above); close(above); }
        return SOTTO_OK;
    }
    if (errno != ENOENT) return errno == EEXIST ? SOTTO_OK : problem_of(errno);
    while (end && path[end - 1] != '/') end--;
    if (end < 2) return SOTTO_NOT_FOUND;
    path[end - 1] = 0;
    i32 problem = make_folder(path);
    path[strlen(path)] = '/';
    return problem ? problem : mkdir(path, 0700) && errno != EEXIST ? problem_of(errno) : SOTTO_OK;
}
static i32 disk_enter(void *user, const char *path, so_handle *folder) {
    (void)user;
    int f = AGAIN(open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (f < 0 && errno == ENOENT) {
        size_t size = strlen(path) + 1;
        char *copy = so_resize(NULL, size, 1);
        if (!copy) return SOTTO_NO_MEMORY;
        i32 problem = make_folder(memcpy(copy, path, size));
        so_free(copy);
        if (problem) return problem == SOTTO_NOT_FOUND ? SOTTO_NOT_ALLOWED : problem;
        f = AGAIN(open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    }
    if (f < 0) return problem_of(errno);
#if defined(MAPS)
    // A lock on the folder needs no file, ends with the process, and works on a full disk. Where locks do not work
    // (NFS), go on without.
    if (AGAIN(flock(f, LOCK_EX | LOCK_NB)) && errno == EWOULDBLOCK) { close(f); return SOTTO_IN_USE; }
#endif
    *folder = f;
    return SOTTO_OK;
}
static void disk_leave(void *user, so_handle folder) { (void)user; close((int)folder); }
static i32 disk_sync_folder(void *user, so_handle folder) { (void)user; return sync_names((int)folder); }
static const char *const names[SO_STORE_FILES] = { "store.0", "store.1", "store.2", "store.3", "store.refused" };
static int open_slot(so_handle folder, u32 slot, int flags) { return AGAIN(openat((int)folder, names[slot], flags | O_CLOEXEC, 0600)); }
static i32 disk_open(void *user, so_handle folder, u32 slot, bool fresh, so_handle *file, u64 *size) {
    (void)user;
    int f = open_slot(folder, slot, fresh ? O_RDWR | O_CREAT | O_TRUNC : O_RDWR);
    if (f < 0 && !fresh && problem_of(errno) == SOTTO_NOT_ALLOWED) f = open_slot(folder, slot, O_RDONLY); // reading alone is better than nothing
    if (f < 0) return problem_of(errno);
    off_t end = lseek(f, 0, SEEK_END);
    if (end < 0) { i32 problem = problem_of(errno); close(f); return problem; }
    *file = f;
    *size = (u64)end;
    return SOTTO_OK;
}
static i32 disk_remove(void *user, so_handle folder, u32 slot) {
    (void)user;
#if defined(MAPS)
    int r = unlinkat((int)folder, names[slot], 0); // do not truncate it: it may still be mapped
#else
    int r = open_slot(folder, slot, O_RDWR | O_TRUNC); // a browser may have no way to delete a file
    if (r >= 0) r = close(r);
#endif
    return r < 0 && errno != ENOENT ? problem_of(errno) : SOTTO_OK;
}
static i32 disk_set_aside(void *user, so_handle folder, u32 slot) {
    (void)user;
    return renameat((int)folder, names[slot], (int)folder, names[SO_STORE_REFUSED]) ? problem_of(errno) : SOTTO_OK;
}
static void disk_close(void *user, so_handle file) { (void)user; close((int)file); }

#if defined(__wasm__) // files in the browser have no pread and pwrite; there is only one thread
static ssize_t read_at(int f, void *bytes, size_t size, off_t at) { return lseek(f, at, SEEK_SET) < 0 ? -1 : read(f, bytes, size); }
static ssize_t write_at(int f, const void *bytes, size_t size, off_t at) { return lseek(f, at, SEEK_SET) < 0 ? -1 : write(f, bytes, size); }
#else
#define read_at pread
#define write_at pwrite
#endif
#define MOST_AT_ONCE ((size_t)1 << 30)
static i32 disk_read(void *user, so_handle file, u64 at, void *bytes, size_t size, size_t *done) {
    (void)user;
    for (*done = 0; *done < size;) {
        ssize_t n = AGAIN(read_at((int)file, (u8 *)bytes + *done, SO_MIN(size - *done, MOST_AT_ONCE), (off_t)(at + *done)));
        if (n < 0) return problem_of(errno);
        if (!n) break;
        *done += (size_t)n;
    }
    return SOTTO_OK;
}
static i32 disk_write(void *user, so_handle file, u64 at, const void *bytes, size_t size, size_t *done) {
    (void)user;
    for (*done = 0; *done < size;) {
        ssize_t n = AGAIN(write_at((int)file, (const u8 *)bytes + *done, SO_MIN(size - *done, MOST_AT_ONCE), (off_t)(at + *done)));
        if (n <= 0) return n ? problem_of(errno) : SOTTO_NO_SPACE;
        *done += (size_t)n;
    }
    return SOTTO_OK;
}
static i32 disk_sync(void *user, so_handle file, bool forget) {
    (void)user;
#if defined(__linux__)
    if (forget ? AGAIN(fsync((int)file)) : AGAIN(fdatasync((int)file))) return problem_of(errno);
    // f2fs, used on most Android phones: the first sync after a checkpoint does not wait for the block that says where
    // the data is, so a power cut can still undo it (seen in Linux 5.15 to 7.3: f2fs_wait_on_node_pages_writeback does
    // not recognise a block with number 0). A second sync that has to write such a block again waits for both. Changing
    // the time of the file forces that.
    struct statfs fs;
    if (!fstatfs((int)file, &fs) && (u32)fs.f_type == 0xF2F52010 && (futimens((int)file, NULL) || AGAIN(fsync((int)file)))) return problem_of(errno);
    if (forget) posix_fadvise((int)file, 0, 0, POSIX_FADV_DONTNEED);
    return SOTTO_OK;
#else
    (void)forget;
    return sync_fd((int)file) ? problem_of(errno) : SOTTO_OK;
#endif
}
#endif

#if defined(MAPS)
static const u8 *disk_map(void *user, so_handle file, size_t size) {
    (void)user;
    void *p = mmap(NULL, size, PROT_READ, MAP_SHARED, (int)file, 0);
    return p == MAP_FAILED ? NULL : p;
}
static void disk_unmap(void *user, const u8 *map, size_t size) { (void)user; munmap((void *)(uintptr_t)map, size); }
// Touching a mapped page that the disk cannot read kills the process, so the system is asked to read the pages first.
static i32 disk_fetch(void *user, so_handle file, const u8 *map, size_t at, size_t size) {
#if defined(__linux__)
    size_t before = at & (size_t)(sysconf(_SC_PAGESIZE) - 1);
    if (!AGAIN(madvise((void *)(uintptr_t)(map + at - before), size + before, 22))) return SOTTO_OK; // MADV_POPULATE_READ, Linux 5.14
    if (errno != EINVAL) return SOTTO_BAD_FILE;
#endif
    (void)map;
    u8 part[16384];
    i32 problem = SOTTO_OK;
    for (size_t done; size && !problem; at += done, size -= done) {
        problem = disk_read(user, file, at, part, SO_MIN(size, sizeof part), &done);
        if (!problem && !done) problem = SOTTO_BAD_FILE;
    }
    return problem;
}
#else
static const u8 *disk_map(void *user, so_handle file, size_t size) { // aligned to 64 bytes. The pointer to free is stored just before the map
    (void)user; (void)file;
    u8 *p = size > SIZE_MAX - 128 ? NULL : so_resize(NULL, size + 128, 1);
    if (!p) return NULL;
    u8 *map = p + (128 - ((uintptr_t)p & 63));
    memcpy(map - sizeof p, &p, sizeof p);
    return map;
}
static void disk_unmap(void *user, const u8 *map, size_t size) { (void)user; (void)size; u8 *p; memcpy(&p, map - sizeof p, sizeof p); so_free(p); }
static i32 disk_fetch(void *user, so_handle file, const u8 *map, size_t at, size_t size) {
    size_t done;
    i32 problem = disk_read(user, file, at, (u8 *)(uintptr_t)map + at, size, &done);
    return problem ? problem : done == size ? SOTTO_OK : SOTTO_BAD_FILE;
}
#endif

const so_disk so_system_disk = {
    NULL, disk_enter, disk_leave, disk_sync_folder, disk_open, disk_remove, disk_set_aside, disk_close, disk_read, disk_write, disk_sync,
    disk_map, disk_fetch, disk_unmap
};
