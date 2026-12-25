// The file system on Windows and on POSIX systems: so_system_files, and what the library does with files of its own.
// The snapshot and journal files are not here: see store_disk.c.
#define _FILE_OFFSET_BITS 64 // 64-bit offsets on 32-bit Android
#include "files.h"
#include <stdio.h>
#include <stdlib.h>

#define OURS "sotto-account" // the mark: a file with this name says that a folder is ours

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Long paths need \\?\ in front, and such a path may only contain backslashes.
static wchar_t *wide(const char *path) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (n <= 0 || n > 32000) return NULL;
    bool drive = path[0] && path[1] == ':', share = (path[0] == '/' || path[0] == '\\') && (path[1] == '/' || path[1] == '\\') && path[2] != '?';
    const wchar_t *front = drive ? L"\\\\?\\" : share ? L"\\\\?\\UNC" : L"";
    size_t f = wcslen(front), skip = share ? 1 : 0;
    wchar_t *w = so_alloc(f + (size_t)n + 1, sizeof *w);
    if (!w) return NULL;
    memcpy(w, front, f * sizeof *w);
    MultiByteToWideChar(CP_UTF8, 0, path + skip, -1, w + f, n);
    for (wchar_t *p = w; *p; p++) if (*p == L'/') *p = L'\\';
    return w;
}
static char *narrow(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = n > 0 ? so_alloc((size_t)n, 1) : NULL;
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    for (char *p = s; p && *p; p++) if (*p == '\\') *p = '/';
    return s;
}
static i32 problem(void) {
    switch (GetLastError()) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME:
        case ERROR_NOT_READY:
        case ERROR_INVALID_NAME: return SOTTO_NOT_FOUND;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION: return SOTTO_NOT_ALLOWED;
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL: return SOTTO_NO_SPACE;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY: return SOTTO_NO_MEMORY;
        default: return SOTTO_BAD_FILE;
    }
}
static u64 both(DWORD high, DWORD low) { return (u64)high << 32 | low; }

static i32 list(void *user, const char *folder, sotto_file_add add, void *to) {
    (void)user;
    size_t n = strlen(folder);
    char *pattern = so_alloc(n + 3, 1);
    if (!pattern) return SOTTO_NO_MEMORY;
    memcpy(pattern, folder, n);
    memcpy(pattern + n, "/*", 3);
    wchar_t *w = wide(pattern);
    so_free(pattern);
    if (!w) return SOTTO_NOT_FOUND;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    so_free(w);
    if (h == INVALID_HANDLE_VALUE) return problem();
    i32 r = SOTTO_OK;
    do {
        // Files that are only in the cloud (OneDrive) are left out: reading their tags would download them.
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..") || (d.dwFileAttributes & (0x400000 /* recall on data access */ | FILE_ATTRIBUTE_OFFLINE)))
            continue;
        bool link = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (d.dwReserved0 == IO_REPARSE_TAG_SYMLINK || d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
        char *name = narrow(d.cFileName), *path = name ? so_alloc(n + strlen(name) + 2, 1) : NULL;
        if (path) {
            memcpy(path, folder, n);
            path[n] = '/';
            memcpy(path + n + 1, name, strlen(name));
            add(to, path, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? SO_IS_FOLDER : 0) | (link ? SO_IS_LINK : 0), both(d.nFileSizeHigh, d.nFileSizeLow),
                (i64)(both(d.ftLastWriteTime.dwHighDateTime, d.ftLastWriteTime.dwLowDateTime) / 10000000) - 11644473600);
        } else r = SOTTO_NO_MEMORY;
        so_free(path);
        so_free(name);
    } while (!r && FindNextFileW(h, &d));
    if (!r && GetLastError() != ERROR_NO_MORE_FILES) r = problem();
    FindClose(h);
    return r;
}

static HANDLE open_file(const char *path, DWORD access, DWORD share, DWORD how, DWORD flags) {
    wchar_t *w = wide(path);
    HANDLE h = w ? CreateFileW(w, access, share, NULL, how, flags, NULL) : INVALID_HANDLE_VALUE;
    so_free(w);
    return h;
}
static void *file_open(void *user, const char *path, u64 *size) {
    (void)user;
    HANDLE h = open_file(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL);
    LARGE_INTEGER n;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    if (GetFileType(h) != FILE_TYPE_DISK || !GetFileSizeEx(h, &n)) { CloseHandle(h); return NULL; }
    *size = (u64)n.QuadPart;
    return h;
}
static i64 file_read(void *user, void *file, u64 offset, void *buffer, size_t size) {
    (void)user;
    OVERLAPPED at = { .Offset = (DWORD)offset, .OffsetHigh = (DWORD)(offset >> 32) };
    DWORD got = 0;
    if (!ReadFile(file, buffer, (DWORD)SO_MIN(size, (size_t)1 << 30), &got, &at)) return GetLastError() == ERROR_HANDLE_EOF ? 0 : problem();
    return got;
}
static void file_close(void *user, void *file) { (void)user; CloseHandle(file); }
void so_file_random(void *file) { (void)file; } // Windows takes this hint only when a file is opened

char *so_file_real(const char *path) {
    HANDLE h = open_file(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    char *out = NULL;
    DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, 0);
    wchar_t *w = n ? so_alloc((size_t)n + 1, sizeof *w) : NULL;
    if (w && GetFinalPathNameByHandleW(h, w, n + 1, 0)) out = narrow(w);
    so_free(w);
    CloseHandle(h);
    return out;
}

char *so_file_absolute(const char *path) {
    bool slash = path[0] == '/' || path[0] == '\\';
    if ((slash && path[1] == path[0]) || (path[0] && path[1] == ':' && (path[2] == '/' || path[2] == '\\'))) {
        size_t size = strlen(path) + 1;
        char *same = so_alloc(size, 1);
        if (same) memcpy(same, path, size);
        return same;
    }
    wchar_t *w = wide(path), *all = NULL;
    DWORD n = w ? GetFullPathNameW(w, 0, NULL, NULL) : 0;
    if (n) all = so_alloc((size_t)n + 1, sizeof *all);
    char *out = all && GetFullPathNameW(w, n + 1, all, NULL) ? narrow(all) : NULL;
    so_free(all);
    so_free(w);
    return out;
}

static i32 make_one(const char *path) {
    wchar_t *w = wide(path);
    bool ok = w && (CreateDirectoryW(w, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
    so_free(w);
    return ok ? SOTTO_OK : problem();
}
static void delete_one(const char *path) {
    wchar_t *w = wide(path);
    if (w) DeleteFileW(w);
    so_free(w);
}

static wchar_t *under(const wchar_t *folder, const wchar_t *name) {
    size_t n = wcslen(folder), m = wcslen(name);
    wchar_t *p = so_alloc(n + m + 2, sizeof *p);
    if (p) { memcpy(p, folder, n * sizeof *p); p[n] = L'\\'; memcpy(p + n + 1, name, m * sizeof *p); }
    return p;
}
static bool is_real_folder(const wchar_t *path) {
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}
static bool empty(const wchar_t *folder, u32 deeper, bool top) { // true: nothing is left but the mark
    WIN32_FIND_DATAW d;
    wchar_t *all = under(folder, L"*");
    HANDLE h = all && is_real_folder(folder) ? FindFirstFileExW(all, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, 0) : INVALID_HANDLE_VALUE;
    bool clean = h != INVALID_HANDLE_VALUE;
    so_free(all);
    if (!clean) return false;
    do {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..") || (top && !wcscmp(d.cFileName, L"" OURS))) continue;
        wchar_t *p = under(folder, d.cFileName);
        bool dir = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, other = d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT, gone = false;
        if (p && !other && (d.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); // Windows keeps read-only files
        if (p && !dir) gone = DeleteFileW(p); // deletes a link itself, not its target
        else if (p && other) gone = d.dwReserved0 == IO_REPARSE_TAG_SYMLINK && RemoveDirectoryW(p); // a mounted disk stays
        else if (p) { if (deeper) empty(p, deeper - 1, false); gone = RemoveDirectoryW(p); }
        clean &= gone;
        so_free(p);
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return clean;
}
static void erase_at(const wchar_t *path, bool ours) {
    if (ours && empty(path, 8, true)) {
        wchar_t *mark = under(path, L"" OURS);
        if (mark) DeleteFileW(mark);
        so_free(mark);
    }
    if (is_real_folder(path)) RemoveDirectoryW(path); // only succeeds when it is empty
}
static void erase(const char *parent, const char *name, const char *gone, bool ours, bool gone_ours) {
    wchar_t *folder = wide(parent), *a = wide(name), *b = gone ? wide(gone) : NULL;
    wchar_t *from = folder && a ? under(folder, a) : NULL, *to = folder && b ? under(folder, b) : NULL;
    if (from && is_real_folder(from)) {
        if (to) erase_at(to, gone_ours);
        bool moved = to && MoveFileExW(from, to, 0); // can fail: something that is not ours may have that name
        erase_at(moved ? to : from, ours);
    }
    so_free(folder); so_free(a); so_free(b); so_free(from); so_free(to);
}
static i32 write_whole(const char *path, const void *bytes, size_t size) {
    HANDLE h = open_file(path, GENERIC_WRITE, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL);
    if (h == INVALID_HANDLE_VALUE) return problem();
    DWORD done = 0;
    bool ok = size < 1u << 30 && WriteFile(h, bytes, (DWORD)size, &done, NULL) && done == size && FlushFileBuffers(h);
    i32 r = ok ? SOTTO_OK : problem();
    CloseHandle(h);
    return r;
}
static i32 put_in_place(const char *from, const char *to) {
    wchar_t *a = wide(from), *b = wide(to);
    i32 r = !a || !b ? SOTTO_NO_MEMORY : MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? SOTTO_OK : problem();
    so_free(a);
    so_free(b);
    return r;
}

#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/vfs.h>
#endif

static i32 problem(void) {
    switch (errno) {
    case ENOENT: case ENOTDIR: case ENAMETOOLONG: case ENODEV: case ENXIO: return SOTTO_NOT_FOUND;
    case EACCES: case EPERM: case EROFS: return SOTTO_NOT_ALLOWED;
    case ENOSPC: return SOTTO_NO_SPACE;
#if defined(EDQUOT)
    case EDQUOT: return SOTTO_NO_SPACE;
#endif
    case ENOMEM: return SOTTO_NO_MEMORY;
    default: return SOTTO_BAD_FILE;
    }
}

static i32 list(void *user, const char *folder, sotto_file_add add, void *to) {
    (void)user;
    DIR *d = opendir(folder);
    if (!d) return problem();
// /proc and /sys, reached through a link, hold no music, but /proc shows the whole file system again for every process.
#if defined(__linux__)
    struct statfs disk;
    if (!fstatfs(dirfd(d), &disk) && (disk.f_type == 0x9fa0 || disk.f_type == 0x62656572)) { closedir(d); return SOTTO_OK; }
#endif
    size_t n = strlen(folder);
    char *path = NULL;
    u32 room = 0;
    i32 r = SOTTO_OK;
    while (errno = 0, true) {
        struct dirent *e = readdir(d);
        if (!e) { if (errno) r = problem(); break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        size_t m = strlen(e->d_name);
        if (!so_reserve(&path, &room, (u64)n + m + 2)) { r = SOTTO_NO_MEMORY; break; }
        memcpy(path, folder, n);
        path[n] = '/';
        memcpy(path + n + 1, e->d_name, m + 1);
        struct stat s;
        bool link = e->d_type == DT_LNK;
        if (e->d_type == DT_UNKNOWN) {
            if (fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW)) {
                if (errno != ENOENT) r = problem();
                continue;
            }
            link = S_ISLNK(s.st_mode);
        }
        if (e->d_type == DT_DIR) add(to, path, SO_IS_FOLDER, 0, 0);
        else if (e->d_type != DT_REG && e->d_type != DT_LNK && e->d_type != DT_UNKNOWN) continue; // pipes, sockets, devices
        // A link that leads nowhere is reported as a folder: opening it gives the reason.
        else if (fstatat(dirfd(d), e->d_name, &s, 0)) {
            if (link) add(to, path, SO_IS_FOLDER | SO_IS_LINK, 0, 0);
            else if (errno != ENOENT) r = problem();
        } else if (S_ISDIR(s.st_mode) || S_ISREG(s.st_mode))
            add(to, path, (S_ISDIR(s.st_mode) ? SO_IS_FOLDER : 0) | (link ? SO_IS_LINK : 0), (u64)s.st_size, (i64)s.st_mtime);
    }
    so_free(path);
    closedir(d);
    return r;
}

// A file handle is the descriptor + 1, so that it is never NULL. O_NONBLOCK: a pipe put in the place of a file must not
// block us.
static void *file_open(void *user, const char *path, u64 *size) {
    (void)user;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat s;
    if (fd < 0) return NULL;
    if (fstat(fd, &s) || !S_ISREG(s.st_mode)) { close(fd); return NULL; }
    *size = (u64)s.st_size;
    return (void *)((intptr_t)fd + 1);
}
static i64 file_read(void *user, void *file, u64 offset, void *buffer, size_t size) {
    (void)user;
    if (offset > INT64_MAX) return 0;
    ssize_t n;
    do n = pread((int)((intptr_t)file - 1), buffer, SO_MIN(size, (size_t)1 << 30), (off_t)offset); while (n < 0 && errno == EINTR);
    return n < 0 ? problem() : n;
}
static void file_close(void *user, void *file) { (void)user; close((int)((intptr_t)file - 1)); }
void so_file_random(void *file) {
    int fd = (int)((intptr_t)file - 1);
#if defined(__APPLE__)
    fcntl(fd, F_RDAHEAD, 0);
#else
    posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM);
#endif
}

char *so_file_real(const char *path) {
#if defined(__wasm__)
    (void)path;
    return NULL;
#else
    char *found = realpath(path, NULL); // so_free can free it: both use malloc
    return found;
#endif
}

char *so_file_absolute(const char *path) {
#if !defined(__wasm__)
    char here[4096], *real = path[0] == '/' ? NULL : so_file_real(path);
    if (real) return real;
    size_t n = path[0] == '/' ? 0 : getcwd(here, sizeof here - 1) ? strlen(here) : sizeof here, m = strlen(path) + 1;
    if (n == sizeof here) return NULL;
    if (n && here[n - 1] != '/') here[n++] = '/';
#else
    char here[1];
    size_t n = 0, m = strlen(path) + 1;
#endif
    char *all = so_alloc(n + m, 1);
    if (all) { memcpy(all, here, n); memcpy(all + n, path, m); }
    return all;
}

static i32 make_one(const char *path) {
    struct stat s;
    i32 r = mkdir(path, 0700) ? problem() : SOTTO_OK;
    return r && !stat(path, &s) && S_ISDIR(s.st_mode) ? SOTTO_OK : r; // a link to a disk that is not mounted is not a folder
}
static void delete_one(const char *path) { unlink(path); }

// Deleting works on descriptors, never on paths: even if someone replaces a folder meanwhile, nothing outside is
// touched.
static int open_real(int at, const char *name, dev_t disk) {
    struct stat s;
    int fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    bool other = fd >= 0 && (fstat(fd, &s) || s.st_dev != disk);
#if defined(STATX_ATTR_MOUNT_ROOT) && !defined(__ANDROID__) // another part of the same disk may be mounted here
    struct statx x;
    if (fd >= 0 && !other && !statx(fd, "", AT_EMPTY_PATH, 0, &x)) other = x.stx_attributes & STATX_ATTR_MOUNT_ROOT;
#endif
    if (other) { close(fd); return -1; }
    return fd;
}
// Deletes what is in the folder and closes fd. last (or NULL) is a file that is deleted only when nothing else is left.
static void empty(int fd, dev_t disk, u32 deeper, const char *last) {
    DIR *d = fdopendir(fd);
    if (!d) { close(fd); return; }
    bool left, some;
    do { // deleting while reading can make readdir skip entries, so repeat until a pass deletes nothing
        left = some = false;
        rewinddir(d);
        for (struct dirent *e; (e = readdir(d));) {
            struct stat s;
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (last && !strcmp(e->d_name, last))) continue;
            left = true;
            if (fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW)) continue;
            if (!S_ISDIR(s.st_mode)) { some |= !unlinkat(dirfd(d), e->d_name, 0); continue; }
            int inner = deeper ? open_real(dirfd(d), e->d_name, disk) : -1;
            if (inner >= 0) empty(inner, disk, deeper - 1, NULL);
            some |= !unlinkat(dirfd(d), e->d_name, AT_REMOVEDIR);
        }
    } while (some);
    if (!left && last) unlinkat(dirfd(d), last, 0);
    closedir(d);
}
static void erase_at(int at, const char *name, dev_t disk, bool ours) {
    int fd = ours ? open_real(at, name, disk) : -1;
    if (fd >= 0) empty(fd, disk, 8, OURS);
    unlinkat(at, name, AT_REMOVEDIR); // only succeeds when it is empty
}
static void erase(const char *parent, const char *name, const char *gone, bool ours, bool gone_ours) {
    struct stat s, f;
    int at = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC); // no O_NOFOLLOW: the folder given by the app may be reached through a link
    if (at < 0) return;
    if (!fstat(at, &s) && !fstatat(at, name, &f, AT_SYMLINK_NOFOLLOW) && S_ISDIR(f.st_mode) && f.st_dev == s.st_dev) {
        if (gone) erase_at(at, gone, s.st_dev, gone_ours); // left over from an earlier attempt
        bool moved = gone && !renameat(at, name, at, gone); // can fail: something that is not ours may have that name
        erase_at(at, moved ? gone : name, s.st_dev, ours);
    }
    close(at);
}
static i32 write_whole(const char *path, const void *bytes, size_t size) {
    unlink(path); // so that the file is new and only we can read it
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return problem();
    i32 r = SOTTO_OK;
    for (const u8 *p = bytes; size && !r;) {
        ssize_t n = write(fd, p, size);
        if (n > 0) { p += n; size -= (size_t)n; }
        else if (n < 0 && errno != EINTR) r = problem();
    }
    if (!r && fsync(fd)) r = problem();
    if (close(fd) && !r) r = problem();
    return r;
}
static i32 put_in_place(const char *from, const char *to) { return rename(from, to) ? problem() : SOTTO_OK; }
#endif

const sotto_files so_system_files = { list, file_open, file_read, file_close };

i32 so_folder_make(const char *path) {
    size_t n = strlen(path);
    char *p = so_alloc(n + 1, 1);
    if (!p) return SOTTO_NO_MEMORY;
    memcpy(p, path, n);
    i32 r = make_one(p);
    for (size_t i = 1; r && i < n; i++) if (p[i] == '/') { p[i] = 0; make_one(p); p[i] = '/'; }
    if (r) r = make_one(p);
    so_free(p);
    return r;
}

void so_file_forget(const char *path) { delete_one(path); }

static char *mark_of(const char *folder) {
    size_t n = strlen(folder);
    char *p = so_alloc(n + sizeof OURS + 1, 1);
    if (p) { memcpy(p, folder, n); p[n] = '/'; memcpy(p + n + 1, OURS, sizeof OURS); }
    return p;
}
bool so_folder_ours(const char *path) {
    char *mark = mark_of(path);
    u8 *text = NULL;
    size_t size = 0;
    bool ours = mark && !so_file_load(mark, 64, &text, &size) && !strcmp((char *)text, "sotto\n");
    so_free(text);
    so_free(mark);
    return ours;
}
void so_folder_mark(const char *path) {
    char *mark = so_folder_ours(path) ? NULL : mark_of(path);
    if (mark) so_file_save(mark, "sotto\n", 6);
    so_free(mark);
}
void so_folder_erase(const char *parent, const char *name) {
    size_t n = strlen(parent), m = strlen(name);
    bool rest = !strncmp(name, "gone-", 5);
    char *path = so_alloc(n + m + 2, 1), *gone = so_alloc(n + m + 7, 1); // parent/name, parent/gone-name
    if (path && gone) {
        memcpy(path, parent, n);
        path[n] = '/';
        memcpy(gone, path, n + 1);
        memcpy(path + n + 1, name, m);
        memcpy(gone + n + 1, "gone-", 5);
        memcpy(gone + n + 6, name, m);
        bool ours = so_folder_ours(path);
        // A leftover folder ("gone-...") whose mark is gone too can only be empty.
        if (ours || rest) erase(parent, name, rest ? NULL : gone + n + 1, ours, !rest && so_folder_ours(gone));
    }
    so_free(path);
    so_free(gone);
}

i32 so_file_load(const char *path, size_t most, u8 **out, size_t *size) {
    u64 n = 0;
    *out = NULL;
    *size = 0;
    void *f = file_open(NULL, path, &n);
    if (!f) return problem();
    i32 r = n > most ? SOTTO_BAD_FILE : SOTTO_OK;
    u8 *p = r ? NULL : so_alloc((size_t)n + 1, 1);
    if (!r && !p) r = SOTTO_NO_MEMORY;
    while (!r && *size < n) {
        i64 got = file_read(NULL, f, *size, p + *size, (size_t)n - *size);
        if (got <= 0) { if (got) r = (i32)got; break; }
        *size += (size_t)got;
    }
    file_close(NULL, f);
    if (r) { so_free(p); *size = 0; } else *out = p;
    return r;
}

i32 so_file_save(const char *path, const void *bytes, size_t size) {
    size_t n = strlen(path);
    char *new = so_alloc(n + 5, 1);
    if (!new) return SOTTO_NO_MEMORY;
    memcpy(new, path, n);
    memcpy(new + n, ".new", 4);
    i32 r = write_whole(new, bytes, size);
    if (!r) r = put_in_place(new, path);
    if (r) delete_one(new);
    so_free(new);
    return r;
}
