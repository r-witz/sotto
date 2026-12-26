// HTTP for Windows, with WinHTTP, which knows the proxy and the certificates of the system. WinHTTP calls hear() on threads of
// its own whenever something is ready; nothing here waits.
#include "net.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdlib.h>

// Newer than some headers. Where the system does not know one, setting it fails and nothing changes.
enum { NEW_DECOMPRESSION = 118, NEW_PROTOCOLS = 133, NEW_KEEPALIVE = 152 };
enum { DEAD = 5000, BLOCK = 65536 };

typedef enum what { SEND, RECEIVE, READ } what;
typedef struct job {
    struct job *next;
    so_curl *home;
    u64 id;
    HINTERNET server, request;
    wchar_t *lines;            // the headers to send
    void *body;                // a copy, because WinHTTP may still read it for a moment after the request was cancelled
    DWORD body_size;
    bool head;                 // the method is HEAD
    i64 left;                  // of the body, as the server has announced it. -1: not known
    what now;                  // the call that is under way
    int state;                 // of that call: 0, or CAME or LEFT, whichever happened first
    DWORD problem, got;        // its result
    DWORD talks;               // the thread that is telling something to net.c
    u32 threads;               // that are working on this job; it is freed when there are none and the handle is closed
    bool gone, closing, closed;
    u8 block[BLOCK];
} job;
enum { CAME = 1, LEFT };

struct so_curl {
    HINTERNET session;
    so_net *net;
    so_mutex lock;
    so_cond quiet;             // a job has stopped talking, or was freed
    job *jobs;
};

static wchar_t *wide(const char *text) {
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t *w = n > 0 ? so_alloc((size_t)n, sizeof *w) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, 0, text, -1, w, n);
    return w;
}
static void forget_wide(wchar_t *w) { so_forget(w, w ? wcslen(w) * sizeof *w : 0); }

// ---- The life of a job. All with the lock ----
static void free_job(job *j) {
    for (job **p = &j->home->jobs; *p; p = &(*p)->next) if (*p == j) { *p = j->next; break; }
    if (j->server) WinHttpCloseHandle(j->server);
    forget_wide(j->lines);
    so_forget(j->body, j->body_size);
    so_cond_all(&j->home->quiet);
    so_free(j);
}
static void leave(job *j) { if (!--j->threads && j->closed) free_job(j); }
// Closing the handle also ends a call that is under way. Gives the lock back meanwhile, because WinHTTP may call hear() at once.
static void close_job(job *j) {
    if (j->closing) return;
    j->closing = true;
    j->threads++;
    so_unlock(&j->home->lock);
    WinHttpCloseHandle(j->request);
    so_lock(&j->home->lock);
    leave(j);
}

// ---- The answer ----
static bool begin_talk(job *j) { // false: it was cancelled
    so_lock(&j->home->lock);
    if (!j->gone) j->talks = GetCurrentThreadId();
    bool talks = !j->gone;
    so_unlock(&j->home->lock);
    return talks;
}
static void end_talk(job *j) {
    so_lock(&j->home->lock);
    j->talks = 0;
    so_cond_all(&j->home->quiet);
    so_unlock(&j->home->lock);
}
static bool tell_head(job *j) { // false: no memory
    DWORD status = 0, size = sizeof status, bytes = 0;
    WinHttpQueryHeaders(j->request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size, NULL);
    WinHttpQueryHeaders(j->request, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, NULL, &bytes, NULL);
    wchar_t *all = so_alloc(bytes / sizeof *all + 1, sizeof *all);
    if (!all || !WinHttpQueryHeaders(j->request, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, all, &bytes, NULL)) { so_free(all); return false; }
    int room = WideCharToMultiByte(CP_UTF8, 0, all, -1, NULL, 0, NULL, NULL);
    char *text = so_alloc((size_t)SO_MAX(room, 1), 1);
    if (text) WideCharToMultiByte(CP_UTF8, 0, all, -1, text, room, NULL, NULL);
    so_free(all);
    const char **header = NULL;
    u32 count = 0, most = 0;
    bool good = text && so_reserve(&header, &most, 1);
    for (char *line = text, *next; good && *line; line = next) {
        next = strpbrk(line, "\r\n");
        if (next) *next++ = 0; else next = line + strlen(line);
        char *value = strchr(line, ':');
        if (!value) continue; // the first line, or the second half of a line end
        *value++ = 0;
        value += strspn(value, " \t");
        for (char *end = value + strlen(value); end > value && (u8)end[-1] <= ' ';) *--end = 0;
        good = so_reserve(&header, &most, (u64)count + 3);
        if (good) { header[count++] = line; header[count++] = value; }
    }
    if (good) header[count] = NULL;
    // WinHTTP does not tell when a body ends too early. Of a packed one it gives us another size than the server has announced.
    const char *length = good ? so_header(header, "Content-Length") : "";
    j->left = *length && !j->head && status != 204 && status != 304 && !*so_header(header, "Content-Encoding") ? strtoll(length, NULL, 10) : -1;
    if (good && begin_talk(j)) { so_net_head(j->home->net, j->id, (i32)status, header); end_talk(j); }
    so_free(header);
    so_free(text);
    return good;
}
static void tell_done(job *j, i32 problem) {
    if (begin_talk(j)) { so_net_done(j->home->net, j->id, problem); end_talk(j); }
    so_lock(&j->home->lock);
    j->gone = true;
    close_job(j);
    so_unlock(&j->home->lock);
}

// ---- One call after the other ----
// A call can end before it returns, on this thread, or on another one. Whoever comes second, the call or hear(), goes on. So
// calls that end at once run in this loop and not inside each other.
static bool call(job *j) { // false: hear() goes on, or the job was closed
    so_lock(&j->home->lock);
    bool closing = j->closing;
    BOOL good = TRUE;
    if (!closing) {
        j->state = 0;
        j->got = j->problem = 0;
        if (j->now == SEND) good = WinHttpSendRequest(j->request, j->lines ? j->lines : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1,
            j->body, j->body_size, j->body_size, (DWORD_PTR)j);
        else if (j->now == RECEIVE) good = WinHttpReceiveResponse(j->request, NULL);
        else good = WinHttpReadData(j->request, j->block, sizeof j->block, NULL);
        if (!good) j->problem = GetLastError();
    }
    so_unlock(&j->home->lock);
    return !closing && (!good || __atomic_exchange_n(&j->state, LEFT, __ATOMIC_ACQ_REL) == CAME);
}
static i32 problem_of(DWORD error) {
    return error == ERROR_WINHTTP_SECURE_FAILURE ? SOTTO_NOT_TRUSTED : error == ERROR_NOT_ENOUGH_MEMORY ? SOTTO_NO_MEMORY : SOTTO_NO_CONNECTION;
}
static void go_on(job *j) { // the call has ended
    do {
        if (j->problem) { tell_done(j, problem_of(j->problem)); return; }
        if (j->now == SEND) j->now = RECEIVE;
        else if (j->now == RECEIVE) {
            if (!tell_head(j)) { tell_done(j, SOTTO_NO_MEMORY); return; }
            j->now = READ;
        } else if (!j->got) { tell_done(j, j->left > 0 ? SOTTO_NO_CONNECTION : SOTTO_OK); return; }
        else {
            if (j->left > 0) j->left -= SO_MIN((i64)j->got, j->left);
            if (begin_talk(j)) { so_net_body(j->home->net, j->id, j->block, j->got); end_talk(j); }
        }
    } while (call(j));
}
static void CALLBACK hear(HINTERNET handle, DWORD_PTR user, DWORD news, void *info, DWORD size) {
    job *j = (job *)user;
    if (!j || handle != j->request) return;
    so_curl *c = j->home;
    if (news == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) { // the last call for this job
        so_lock(&c->lock);
        j->closed = true;
        j->threads++;
        leave(j);
        so_unlock(&c->lock);
        return;
    }
    if (news == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) j->problem = ((const WINHTTP_ASYNC_RESULT *)info)->dwError;
    else if (news == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) j->got = size;
    else if (news != WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE && news != WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE) return;
    if (__atomic_exchange_n(&j->state, CAME, __ATOMIC_ACQ_REL) != LEFT) return;
    so_lock(&c->lock);
    j->threads++;
    so_unlock(&c->lock);
    go_on(j);
    so_lock(&c->lock);
    leave(j);
    so_unlock(&c->lock);
}

// ---- The host ----
static bool prepare(job *j, const sotto_request *q) {
    URL_COMPONENTS part = { .dwStructSize = sizeof part, .dwHostNameLength = (DWORD)-1, .dwUrlPathLength = (DWORD)-1, .dwExtraInfoLength = (DWORD)-1 };
    so_line l = { 0 };
    bool identity = false, good = false;
    for (const char *const *h = q->headers; h[0] && h[1]; h += 2) {
        identity |= *so_header((const char *const[]){ h[0], "1", NULL }, "Accept-Encoding") != 0;
        so_line_add(&l, h[0]); so_line_add(&l, ": "); so_line_add(&l, h[1]); so_line_add(&l, "\r\n");
    }
    char *lines = l.size || l.bad ? so_line_take(&l) : NULL;
    wchar_t *url = wide(q->url), *method = wide(q->method), *host = NULL;
    j->head = !strcmp(q->method, "HEAD");
    if (q->body_size && !(j->body = so_alloc(q->body_size, 1))) goto end;
    if (q->body_size) memcpy(j->body, q->body, j->body_size = (DWORD)q->body_size);
    if (l.bad || (lines && !(j->lines = wide(lines))) || !url || !method || !WinHttpCrackUrl(url, 0, 0, &part)) goto end;
    if (!(host = so_alloc((size_t)part.dwHostNameLength + 1, sizeof *host))) goto end;
    memcpy(host, part.lpszHostName, part.dwHostNameLength * sizeof *host);
    if (!(j->server = WinHttpConnect(j->home->session, host, part.nPort, 0))) goto end;
    j->request = WinHttpOpenRequest(j->server, method, part.dwUrlPathLength + part.dwExtraInfoLength ? part.lpszUrlPath : L"/", NULL, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_ESCAPE_DISABLE_QUERY |
        (part.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION, packed = 3; // gzip and deflate
    DWORD_PTR user = (DWORD_PTR)j;
    if (!j->request) goto end;
    if (!WinHttpSetOption(j->request, WINHTTP_OPTION_CONTEXT_VALUE, &user, sizeof user)) { // then hear() would never learn that it is closed
        WinHttpCloseHandle(j->request);
        j->request = NULL;
        goto end;
    }
    good = WinHttpSetOption(j->request, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    if (!identity) WinHttpSetOption(j->request, NEW_DECOMPRESSION, &packed, sizeof packed);
end:
    so_forget_text(lines);
    forget_wide(url);
    so_free(method);
    so_free(host);
    return good;
}
static void on_http(void *user, const sotto_request *q) {
    so_curl *c = user;
    job *j = so_alloc(1, sizeof *j);
    if (!j) { so_net_done(c->net, q->id, SOTTO_NO_MEMORY); return; }
    j->home = c;
    j->id = q->id;
    j->threads = 1;
    bool good = prepare(j, q);
    so_lock(&c->lock);
    j->next = c->jobs;
    c->jobs = j;
    j->closed = !j->request;
    j->closing = j->closed;
    so_unlock(&c->lock);
    if (!good) tell_done(j, SOTTO_NO_CONNECTION);
    else if (call(j)) go_on(j);
    so_lock(&c->lock);
    leave(j);
    so_unlock(&c->lock);
}
static void on_cancel(void *user, u64 id) {
    so_curl *c = user;
    DWORD me = GetCurrentThreadId();
    so_lock(&c->lock);
    for (;;) { // nothing is told any more after this has returned
        job *j = c->jobs;
        while (j && j->id != id) j = j->next;
        if (!j) break;
        j->gone = true;
        if (!j->closing) { close_job(j); continue; } // j may be freed by now
        if (!j->talks || j->talks == me) break;
        so_cond_wait(&c->quiet, &c->lock, -1);
    }
    so_unlock(&c->lock);
}

so_curl *so_curl_new(void) {
    so_curl *c = so_alloc(1, sizeof *c);
    if (!c) return NULL;
    c->session = WinHttpOpen(L"Sotto", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!c->session) c->session = WinHttpOpen(L"Sotto", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!c->session || WinHttpSetStatusCallback(c->session, hear, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) ==
        WINHTTP_INVALID_STATUS_CALLBACK) {
        if (c->session) WinHttpCloseHandle(c->session);
        so_free(c);
        return NULL;
    }
    DWORD connections = 6, http2 = 1;
    ULONG keep[3] = { 1, DEAD, 1000 }; // on, ms until the first check, ms between checks: notices a dead connection while we wait
    WinHttpSetTimeouts(c->session, 15000, 15000, 0, 0); // none for the answer: net.c knows how long to wait
    WinHttpSetOption(c->session, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &connections, sizeof connections);
    WinHttpSetOption(c->session, NEW_PROTOCOLS, &http2, sizeof http2);
    WinHttpSetOption(c->session, NEW_KEEPALIVE, keep, sizeof keep);
    so_mutex_init(&c->lock);
    so_cond_init(&c->quiet);
    return c;
}
void so_curl_host(so_curl *c, sotto_host *out) { out->user = c; out->http = on_http; out->http_cancel = on_cancel; }
void so_curl_answers(so_curl *c, so_net *n) { c->net = n; }
void so_curl_free(so_curl *c) {
    if (!c) return;
    so_lock(&c->lock);
    while (c->jobs) { // so_net_free has cancelled them, but WinHTTP may still be busy with some
        job *j = c->jobs;
        while (j && j->closing) j = j->next;
        if (j) { j->gone = true; close_job(j); } else so_cond_wait(&c->quiet, &c->lock, -1);
    }
    so_unlock(&c->lock);
    WinHttpCloseHandle(c->session);
    so_cond_free(&c->quiet);
    so_mutex_free(&c->lock);
    so_free(c);
}
#endif
