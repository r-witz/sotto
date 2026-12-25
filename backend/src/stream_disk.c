// The real file operations for stream.c, for Windows and for POSIX systems.
#define _FILE_OFFSET_BITS 64 // 32-bit Android
#include "stream_disk.h"
#include "files.h"

static i32 list(void *user, const char *folder, sotto_file_add add, void *to) { (void)user; return so_system_files.list(NULL, folder, add, to); }

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static i32 problem(void) {
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return SOTTO_NOT_FOUND;
    case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return SOTTO_NO_SPACE;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: case ERROR_WRITE_PROTECT: return SOTTO_NOT_ALLOWED;
    default: return SOTTO_BAD_FILE;
    }
}
// Our paths are far shorter than what Windows allows with this prefix.
static WCHAR *wide(const char *path) {
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    WCHAR *w = n > 0 ? so_alloc((size_t)n + 4, sizeof *w) : NULL;
    if (!w) return NULL;
    bool drive = path[0] && path[1] == ':';
    if (drive) memcpy(w, L"\\\\?\\", 4 * sizeof *w);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w + (drive ? 4 : 0), n);
    for (WCHAR *p = w; *p; p++) if (*p == L'/') *p = L'\\';
    return w;
}
static HANDLE handle(const char *path, DWORD access, DWORD how) {
    WCHAR *w = wide(path);
    if (!w) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return INVALID_HANDLE_VALUE; }
    HANDLE h = CreateFileW(w, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
    so_free(w);
    return h;
}
static i32 disk_open(void *user, const char *path, bool fresh, intptr_t *file, u64 *size) {
    LARGE_INTEGER s = { 0 };
    (void)user;
    HANDLE h = handle(path, GENERIC_READ | GENERIC_WRITE, fresh ? CREATE_ALWAYS : OPEN_EXISTING);
    if (h == INVALID_HANDLE_VALUE) return problem();
    GetFileSizeEx(h, &s);
    *file = (intptr_t)h;
    *size = (u64)s.QuadPart;
    return SOTTO_OK;
}
static void disk_close(void *user, intptr_t file) { (void)user; CloseHandle((HANDLE)file); }
static bool disk_read(void *user, intptr_t file, u64 at, void *bytes, size_t size) {
    (void)user;
    for (DWORD n; size; at += n, bytes = (u8 *)bytes + n, size -= n) {
        OVERLAPPED o = { .Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32) };
        if (!ReadFile((HANDLE)file, bytes, (DWORD)SO_MIN(size, 1u << 30), &n, &o) || !n) return false;
    }
    return true;
}
static i32 disk_write(void *user, intptr_t file, u64 at, const void *bytes, size_t size) {
    (void)user;
    for (DWORD n; size; at += n, bytes = (const u8 *)bytes + n, size -= n) {
        OVERLAPPED o = { .Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32) };
        if (!WriteFile((HANDLE)file, bytes, (DWORD)SO_MIN(size, 1u << 30), &n, &o)) return problem();
    }
    return SOTTO_OK;
}
static i32 disk_sync(void *user, intptr_t file) { (void)user; return FlushFileBuffers((HANDLE)file) ? SOTTO_OK : problem(); }
static i32 disk_rename(void *user, const char *from, const char *to) {
    WCHAR *a = wide(from), *b = wide(to);
    (void)user;
    i32 r = !a || !b ? SOTTO_NO_MEMORY : MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? SOTTO_OK : problem();
    so_free(a);
    so_free(b);
    return r;
}
static void disk_remove(void *user, const char *path) { WCHAR *w = wide(path); (void)user; if (w) DeleteFileW(w); so_free(w); }
static void disk_touch(void *user, const char *path) {
    FILETIME now;
    (void)user;
    HANDLE h = handle(path, FILE_WRITE_ATTRIBUTES, OPEN_EXISTING);
    if (h == INVALID_HANDLE_VALUE) return;
    GetSystemTimeAsFileTime(&now);
    SetFileTime(h, NULL, NULL, &now);
    CloseHandle(h);
}
#else
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#if !defined(O_CLOEXEC)
#define O_CLOEXEC 0
#endif

static i32 problem(void) {
    switch (errno) {
    case ENOENT: return SOTTO_NOT_FOUND;
#if defined(EDQUOT)
    case EDQUOT:
#endif
    case ENOSPC: case EFBIG: return SOTTO_NO_SPACE;
    case EACCES: case EPERM: case EROFS: return SOTTO_NOT_ALLOWED;
    default: return SOTTO_BAD_FILE;
    }
}
static i32 disk_open(void *user, const char *path, bool fresh, intptr_t *file, u64 *size) {
    struct stat s = { 0 };
    (void)user;
    int f = open(path, O_RDWR | O_CLOEXEC | (fresh ? O_CREAT | O_TRUNC : 0), 0600);
    if (f < 0) return problem();
    if (fstat(f, &s) || !S_ISREG(s.st_mode)) { close(f); return SOTTO_BAD_FILE; }
    *file = f;
    *size = (u64)s.st_size;
    return SOTTO_OK;
}
static void disk_close(void *user, intptr_t file) { (void)user; close((int)file); }
static bool disk_read(void *user, intptr_t file, u64 at, void *bytes, size_t size) {
    (void)user;
    while (size) {
        ssize_t n = pread((int)file, bytes, size, (off_t)at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += (u64)n; bytes = (u8 *)bytes + n; size -= (size_t)n;
    }
    return true;
}
static i32 disk_write(void *user, intptr_t file, u64 at, const void *bytes, size_t size) {
    (void)user;
    while (size) {
        ssize_t n = pwrite((int)file, bytes, size, (off_t)at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n ? problem() : SOTTO_NO_SPACE;
        at += (u64)n; bytes = (const u8 *)bytes + n; size -= (size_t)n;
    }
    return SOTTO_OK;
}
static i32 disk_sync(void *user, intptr_t file) {
    (void)user;
#if defined(__APPLE__)
    if (!fcntl((int)file, F_FULLFSYNC)) return SOTTO_OK; // fsync alone may leave the bytes in the cache of the drive
#endif
    return fsync((int)file) ? problem() : SOTTO_OK;
}
static i32 disk_rename(void *user, const char *from, const char *to) {
    char folder[4096];
    (void)user;
    if (rename(from, to)) return problem();
    const char *end = strrchr(to, '/');
    snprintf(folder, sizeof folder, "%.*s", end ? (int)(end - to) : 1, end ? to : ".");
    int f = open(folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (f >= 0) { fsync(f); close(f); } // some file systems cannot do this, and do not need it
    return SOTTO_OK;
}
static void disk_remove(void *user, const char *path) { (void)user; unlink(path); }
static void disk_touch(void *user, const char *path) { (void)user; utimensat(AT_FDCWD, path, NULL, 0); }
#endif

const so_stream_disk so_system_stream_disk = { NULL, disk_open, disk_close, disk_read, disk_write, disk_sync, disk_rename, disk_remove, disk_touch, list };
