// Buffered reading for the decoders, on top of ae_io, and the two kinds of storage built in: memory, and files that are
// only ever read.
#include "audio_in.h"
#include <stdlib.h>
#ifndef AE_NO_FILES
#include <errno.h>
#include <fcntl.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif
#endif

ae_result ae_reader_init(ae_reader *r, const ae_io *io) {
    memset(r, 0, sizeof *r);
    r->io = *io;
    r->owned = true;
    r->cap = AE_READER_BUFFER;
    r->buf = malloc(r->cap);
    r->old = malloc(r->cap);
    return r->buf && r->old ? AE_OK : AE_ERR_MEMORY;
}

void ae_reader_free(ae_reader *r) {
    free(r->buf);
    free(r->old);
    r->buf = r->old = NULL;
    if (r->owned && r->io.close) r->io.close(r->io.user);
    r->owned = false;
}

// Reads from the storage, with up to three attempts, and checks its answer.
static size_t fetch(ae_reader *r, uint64_t at, void *out, size_t n) {
    if (r->failed || at >= r->io.size) return 0; // AE_UNKNOWN is UINT64_MAX, so an unknown size never ends a read here
    if (n > r->io.size - at) n = (size_t)(r->io.size - at);
    if (!n) return 0;
    int64_t got = -1;
    for (int i = 0; i < 3 && got < 0 && !atomic_load(&r->stopped); i++) got = r->io.read(r->io.user, at, out, n); // a single failure may pass
    if (got < 0 || (uint64_t)got > n) { r->failed = true; return 0; }
    return (size_t)got;
}

// How many bytes from pos on are buffered. If pos lies outside the current buffer, the two are swapped: the other one
// may hold the bytes, and if not, it is the older one and can be filled again.
static size_t here(ae_reader *r) {
    if (r->pos < r->buf_at || r->pos - r->buf_at > r->buf_n) {
        uint8_t *b = r->buf;
        uint64_t at = r->buf_at;
        size_t n = r->buf_n;
        r->buf = r->old; r->buf_at = r->old_at; r->buf_n = r->old_n;
        r->old = b; r->old_at = at; r->old_n = n;
        if (r->pos < r->buf_at || r->pos - r->buf_at > r->buf_n) return 0;
    }
    return r->buf_n - (size_t)(r->pos - r->buf_at);
}

const uint8_t *ae_reader_peek(ae_reader *r, size_t want, size_t *got) {
    if (want > AE_PEEK_MAX) want = AE_PEEK_MAX;
    size_t have = here(r);
    if (have < want) {
        if (have) memmove(r->buf, r->buf + (r->buf_n - have), have);
        r->buf_at = r->pos;
        r->buf_n = have;
        while (r->buf_n < want) {
            size_t n = fetch(r, r->buf_at + r->buf_n, r->buf + r->buf_n, r->cap - r->buf_n);
            if (!n) break;
            r->buf_n += n;
        }
        have = r->buf_n;
    }
    *got = have;
    return r->buf + (have ? (size_t)(r->pos - r->buf_at) : 0);
}

size_t ae_reader_read(ae_reader *r, void *out, size_t n) {
    uint8_t *o = out;
    size_t done = 0;
    while (done < n) {
        size_t have = here(r);
        if (have) {
            size_t k = have < n - done ? have : n - done;
            memcpy(o + done, r->buf + (size_t)(r->pos - r->buf_at), k);
            r->pos += k;
            done += k;
        } else if (n - done >= r->cap) { // large reads bypass the buffer
            size_t k = fetch(r, r->pos, o + done, n - done);
            if (!k) break;
            r->pos += k;
            done += k;
        } else {
            r->buf_at = r->pos;
            r->buf_n = fetch(r, r->pos, r->buf, r->cap);
            if (!r->buf_n) break;
        }
    }
    return done;
}

bool ae_reader_skip(ae_reader *r, uint64_t n) {
    uint64_t to;
    if (__builtin_add_overflow(r->pos, n, &to) || to == AE_UNKNOWN) return false;
    if (r->io.size != AE_UNKNOWN && to > r->io.size) return false;
    r->pos = to;
    return true;
}

void ae_reader_seek(ae_reader *r, uint64_t pos) { r->pos = pos; }

// Storage in memory
typedef struct { const uint8_t *p; size_t n; } mem_io;
static int64_t mem_read(void *u, uint64_t at, void *out, size_t n) {
    const mem_io *m = u;
    if (at >= m->n) return 0;
    if (n > m->n - at) n = m->n - (size_t)at;
    memcpy(out, m->p + at, n);
    return (int64_t)n;
}
ae_result ae_source_open_memory(const void *bytes, size_t size, ae_source **out) {
    if (!out || (!bytes && size)) return AE_ERR_ARGUMENT;
    *out = NULL;
    mem_io *m = malloc(sizeof *m);
    if (!m) return AE_ERR_MEMORY;
    *m = (mem_io){bytes, size};
    return ae_source_open_io(&(ae_io){.user = m, .read = mem_read, .size = size, .close = free}, out);
}

// Storage in a file, opened for reading only
#ifndef AE_NO_FILES
#ifdef _WIN32
static int64_t read_at(int fd, void *out, size_t n, uint64_t at) {
    OVERLAPPED where = {.Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32)};
    DWORD got = 0;
    return ReadFile((HANDLE)_get_osfhandle(fd), out, (DWORD)n, &got, &where) || GetLastError() == ERROR_HANDLE_EOF ? (int64_t)got : -1;
}
static int64_t size_of(int fd) { return GetFileType((HANDLE)_get_osfhandle(fd)) == FILE_TYPE_DISK ? _filelengthi64(fd) : -1; }
static int open_file(const char *path) { // paths are UTF-8 on every system
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0), fd = -1;
    wchar_t *w = n > 0 ? malloc((size_t)n * sizeof *w) : NULL;
    if (w && MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n) == n) fd = _wopen(w, _O_RDONLY | _O_BINARY | _O_NOINHERIT);
    free(w);
    return fd;
}
#else
static int64_t read_at(int fd, void *out, size_t n, uint64_t at) {
    for (;;) {
        ssize_t got = pread(fd, out, n, (off_t)at);
        if (got >= 0 || errno != EINTR) return got;
    }
}
static int64_t size_of(int fd) { // -1 unless it is a regular file: a pipe or a terminal could block for ever
    struct stat st;
    return fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? (int64_t)st.st_size : -1;
}
static int open_file(const char *path) { return open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK); }
#endif

static int64_t fd_read(void *user, uint64_t at, void *out, size_t n) {
    if (at > INT64_MAX) return -1;
    return read_at(*(int *)user, out, n > 1 << 30 ? 1 << 30 : n, at);
}
static void fd_close(void *user) {
    close(*(int *)user);
    free(user);
}
ae_result ae_source_open_path(const char *path, ae_source **out) {
    if (!path || !out) return AE_ERR_ARGUMENT;
    *out = NULL;
    int fd = open_file(path);
    if (fd < 0) return AE_ERR_IO;
    int64_t size = size_of(fd);
    if (size < 0) { close(fd); return AE_ERR_IO; }
    int *own = malloc(sizeof *own);
    if (!own) { close(fd); return AE_ERR_MEMORY; }
    *own = fd;
    return ae_source_open_io(&(ae_io){.user = own, .read = fd_read, .size = (uint64_t)size, .close = fd_close}, out);
}
#else
ae_result ae_source_open_path(const char *path, ae_source **out) { (void)path; if (out) *out = NULL; return AE_ERR_UNSUPPORTED; }
#endif
