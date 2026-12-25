// HTTP for desktops, with the libcurl of the system, loaded when it is needed. Its header is not used: the numbers
// below are part of its stable interface (tests/test_net.c compares them with curl.h). One thread does the work and
// sleeps while there is nothing to do.
#include "net.h"

#if defined(__wasm__) || defined(__ANDROID__) || (defined(__APPLE__) && defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)) || defined(SO_NO_THREADS)
so_curl *so_curl_new(void) { return NULL; }
void so_curl_host(so_curl *c, sotto_host *out) { (void)c; (void)out; }
void so_curl_answers(so_curl *c, so_net *n) { (void)c; (void)n; }
void so_curl_free(so_curl *c) { (void)c; }
#else
#include <stdio.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

enum {
    OPT_URL = 10002, OPT_PROTOCOLS = 181, OPT_COPYPOSTFIELDS = 10165, OPT_POSTFIELDSIZE_LARGE = 30120, OPT_CUSTOMREQUEST = 10036, OPT_NOBODY = 44,
        OPT_HTTPHEADER = 10023,
    OPT_USERAGENT = 10018, OPT_ACCEPT_ENCODING = 10102, OPT_NOSIGNAL = 99, OPT_CONNECTTIMEOUT = 78, OPT_WRITEFUNCTION = 20011, OPT_WRITEDATA = 10001,
    OPT_HEADERFUNCTION = 20079, OPT_HEADERDATA = 10029, OPT_PRIVATE = 10103, OPT_PIPEWAIT = 237, OPT_TCP_KEEPALIVE = 213, OPT_BUFFERSIZE = 98,
    OPT_KEEPIDLE = 214, OPT_KEEPINTVL = 215, OPT_SOCKOPTFUNCTION = 20148,
    OPT_QUICK_EXIT = 322, MOPT_QUICK_EXIT = 21, MOPT_NETWORK_CHANGED = 17,
    MOPT_MAX_HOST_CONNECTIONS = 7, INFO_RESPONSE_CODE = 0x200002, INFO_PRIVATE = 0x100015, MSG_DONE = 1, GLOBAL_DEFAULT = 3
};
typedef struct curl_message { int what; void *easy; union { void *any; int result; } data; } curl_message;

#define FUNCTIONS(X) \
    X(int, global_init, (long)) X(void *, easy_init, (void)) X(int, easy_setopt, (void *, int, ...)) X(int, easy_getinfo, (void *, int, ...)) \
    X(void, easy_cleanup, (void *)) \
    X(void *, slist_append, (void *, const char *)) X(void, slist_free_all, (void *)) X(void *, multi_init, (void)) X(int, multi_setopt, (void *, int, ...)) \
    X(int, multi_add_handle, (void *, void *)) X(int, multi_remove_handle, (void *, void *)) X(int, multi_perform, (void *, int *)) \
    X(int, multi_cleanup, (void *)) \
    X(curl_message *, multi_info_read, (void *, int *)) X(int, multi_poll, (void *, void *, unsigned, int, int *)) X(int, multi_wakeup, (void *))

typedef struct job {
    struct job *next;
    so_curl *home;
    u64 id;
    void *easy, *lines;    // lines: the headers to send, a curl_slist
    char **headers;        // of the answer: name, value ..., NULL. curl accepts up to 300 kB of them
    u32 room;
    u32 count;
    bool added, gone, told;
    double heard;          // when data came last
} job;

struct so_curl {
    #define X(result, name, arguments) result (*name) arguments;
    FUNCTIONS(X)
    #undef X
    void *library, *multi;
    so_net *net;
    so_mutex lock;         // held while curl works, so that nothing is called after http_cancel has returned
    so_thread thread;
    job *jobs;
    const void *worker;    // identifies the thread that is working, NULL while it sleeps
    u64 here;              // a hash of the addresses of this computer
    double looked;         // when they were last read
    bool stop, anew;       // anew: the network may have changed and connections may be dead without notice, so none of the old ones is used again
};
static _Thread_local char me;

static void *load(void **library, const char *name) {
#if defined(_WIN32)
    if (!*library && !(*library = LoadLibraryA("libcurl.dll"))) *library = LoadLibraryA("libcurl-x64.dll");
    return *library ? (void *)(uintptr_t)GetProcAddress(*library, name) : NULL;
#else
    static const char *const names[] = { "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.4.dylib", "/usr/lib/libcurl.4.dylib" };
    for (u32 i = 0; !*library && i < SO_LEN(names); i++) *library = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    return *library ? dlsym(*library, name) : NULL;
#endif
}

static void free_headers(job *j) { while (j->count) so_free(j->headers[--j->count]); }

typedef struct text_list { char *data; struct text_list *next; } text_list; // curl_slist
static void free_lines(so_curl *c, void *lines) { // cleared first, as one of them holds the token
    for (text_list *l = lines; l; l = l->next) so_clear(l->data, strlen(l->data));
    c->slist_free_all(lines);
}

static void free_job(so_curl *c, job *j) { // with the lock
    for (job **p = &c->jobs; *p; p = &(*p)->next) if (*p == j) { *p = j->next; break; }
    if (j->added) c->multi_remove_handle(c->multi, j->easy);
    if (j->easy) c->easy_cleanup(j->easy);
    free_lines(c, j->lines);
    free_headers(j);
    so_free(j->headers);
    so_free(j);
}

static void tell(job *j) { // called when the headers are complete
    long status = 0;
    if (j->told) return;
    j->told = true;
    j->home->easy_getinfo(j->easy, INFO_RESPONSE_CODE, &status);
    so_net_head(j->home->net, j->id, (i32)status, (const char *const *)j->headers);
}

static size_t on_header(char *line, size_t size, size_t count, void *user) {
    job *j = user;
    size *= count;
    j->heard = so_now();
    if (j->gone) return 0;
    if (j->told) return size; // a trailer, after the body
    if (size >= 5 && !memcmp(line, "HTTP/", 5)) free_headers(j); // another answer begins, for example after status 100
    const char *colon = memchr(line, ':', size), *end = line + size;
    if (!colon || !so_reserve(&j->headers, &j->room, (u64)j->count + 3)) return size;
    const char *value = colon + 1;
    while (value < end && (*value == ' ' || *value == '\t')) value++;
    while (end > value && (u8)end[-1] <= ' ') end--;
    char *a = so_alloc((size_t)(colon - line) + 1, 1), *b = so_alloc((size_t)(end - value) + 1, 1);
    if (!a || !b) { so_free(a); so_free(b); return size; }
    memcpy(a, line, (size_t)(colon - line));
    memcpy(b, value, (size_t)(end - value));
    j->headers[j->count++] = a;
    j->headers[j->count++] = b;
    j->headers[j->count] = NULL;
    return size;
}

static size_t on_body(char *bytes, size_t size, size_t count, void *user) {
    job *j = user;
    j->heard = so_now();
    if (j->gone) return 0;
    tell(j);
    if (!j->gone) so_net_body(j->home->net, j->id, bytes, size * count);
    return j->gone ? 0 : size * count;
}

// After a change of network, or when a router has forgotten us, a connection can be dead without notice, and a request
// on it would wait for a minute. We cannot tell this from a server that is slow to answer, but the system can: a living
// server confirms packets at once, however long its answer takes. So the system is told to give up when no confirmation
// has come for DEAD seconds. Linux checks this 0.2, 0.6, 1.4, 3 and 6.2 s after a request that it could not even send
// because the old address is gone.
#define DEAD 5
#if defined(_WIN32)
static u64 addresses(void) { return 0; }
static int on_socket(void *user, uintptr_t fd, int purpose) {
    typedef int (__stdcall *set)(uintptr_t, int, int, const char *, int);
    static const DWORD most = DEAD;
    HMODULE sockets = GetModuleHandleA("ws2_32.dll");
    set f = sockets ? (set)(uintptr_t)GetProcAddress(sockets, "setsockopt") : NULL;
    (void)user; (void)purpose;
    if (f) f(fd, 6, 5, (const char *)&most, sizeof most); // IPPROTO_TCP, TCP_MAXRT
    return 0;
}
#else
// When an address has gone, the connections made from it are dead, and we know that without waiting for them. This
// takes 0.05 ms and sends nothing.
static u64 addresses(void) {
    struct ifaddrs *all = NULL;
    u64 sum = 0;
    if (getifaddrs(&all)) return 0;
    for (const struct ifaddrs *a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || !(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
        if (a->ifa_addr->sa_family == AF_INET) sum += so_hash(&((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr, 4, 4);
        if (a->ifa_addr->sa_family == AF_INET6) sum += so_hash(&((const struct sockaddr_in6 *)(const void *)a->ifa_addr)->sin6_addr, 16, 6);
    }
    freeifaddrs(all);
    return sum;
}
static int on_socket(void *user, int fd, int purpose) {
    (void)user; (void)purpose;
#if defined(TCP_USER_TIMEOUT)
    setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &(unsigned){ DEAD * 1000 }, sizeof(unsigned));
#elif defined(TCP_RXT_CONNDROPTIME)
    setsockopt(fd, IPPROTO_TCP, TCP_RXT_CONNDROPTIME, &(int){ DEAD }, sizeof(int));
#else
    (void)fd;
#endif
    return 0;
}
#endif

static void work(void *user) {
    so_curl *c = user;
    so_lock(&c->lock);
    while (!c->stop) {
        int running = 0, left;
        __atomic_store_n(&c->worker, &me, __ATOMIC_RELAXED);
        bool more = false;
        for (const job *j = c->jobs; j; j = j->next) more |= !j->added;
        if (more && !(so_now() - c->looked < 1000)) {
            u64 here = addresses();
            c->anew |= c->looked > 0 && here != c->here;
            c->here = here;
            c->looked = so_now();
        }
        if (c->anew) { c->anew = false; c->multi_setopt(c->multi, MOPT_NETWORK_CHANGED, 1L); }
        for (job *j = c->jobs, *next; j; j = next) {
            next = j->next;
            if (j->gone) free_job(c, j);
            else if (!j->added) j->added = c->multi_add_handle(c->multi, j->easy) == 0;
        }
        c->multi_perform(c->multi, &running);
        for (curl_message *m; (m = c->multi_info_read(c->multi, &left));) {
            job *j = NULL;
            int result = m->data.result; // m is gone after the next call to curl
            if (m->what != MSG_DONE || c->easy_getinfo(m->easy, INFO_PRIVATE, &j) || !j) continue;
            if (!j->gone && !result) tell(j);
            u64 id = j->id;
            bool gone = j->gone;
            c->anew |= result && so_now() - j->heard > (DEAD - 1) * 1000; // the other old connections are probably dead too
            free_job(c, j);
            if (!gone) so_net_done(c->net, id, !result ? SOTTO_OK : result == 60 || result == 51 || result == 83 ||
                result == 91 ? SOTTO_NOT_TRUSTED : SOTTO_NO_CONNECTION);
        }
        __atomic_store_n(&c->worker, NULL, __ATOMIC_RELAXED);
        bool again = false;
        for (job *j = c->jobs; j; j = j->next) again |= j->gone || !j->added;
        so_unlock(&c->lock);
        if (!again) c->multi_poll(c->multi, NULL, 0, 3600000, NULL); // wakes for data, for a timer of curl and for multi_wakeup
        so_lock(&c->lock);
    }
    so_unlock(&c->lock);
}

static void on_http(void *user, const sotto_request *q) {
    so_curl *c = user;
    job *j = so_alloc(1, sizeof *j);
    bool good = j && (j->easy = c->easy_init());
    bool identity = false;
    for (const char *const *h = q->headers; good && h[0] && h[1]; h += 2) {
        so_line l = { 0 };
        so_line_add(&l, h[0]);
        so_line_add(&l, ": ");
        so_line_add(&l, h[1]);
        char *line = so_line_take(&l);
        void *more = line ? c->slist_append(j->lines, line) : NULL;
        so_forget_text(line);
        if (more) j->lines = more; else good = false;
        identity |= *so_header((const char *const[]){ h[0], "1", NULL }, "Accept-Encoding") != 0;
    }
    if (good) {
        j->home = c;
        j->id = q->id;
        j->heard = so_now();
        void *e = j->easy;
        c->easy_setopt(e, OPT_URL, q->url);
        c->easy_setopt(e, OPT_PROTOCOLS, 3L); // http and https
        c->easy_setopt(e, OPT_NOSIGNAL, 1L);
        // Closing does not wait for a name lookup, which takes many seconds without a DNS server.
        c->easy_setopt(e, OPT_QUICK_EXIT, 1L);
        c->easy_setopt(e, OPT_CONNECTTIMEOUT, 15L);
        c->easy_setopt(e, OPT_TCP_KEEPALIVE, 1L); // checks the connection while we wait for an answer
        c->easy_setopt(e, OPT_KEEPIDLE, 8L);
        c->easy_setopt(e, OPT_KEEPINTVL, 3L);
        c->easy_setopt(e, OPT_SOCKOPTFUNCTION, on_socket);
        c->easy_setopt(e, OPT_BUFFERSIZE, 65536L);
        c->easy_setopt(e, OPT_USERAGENT, "Sotto");
        if (!identity) c->easy_setopt(e, OPT_ACCEPT_ENCODING, "");
        if (q->body_size || !strcmp(q->method, "POST") || !strcmp(q->method, "PUT")) {
            c->easy_setopt(e, OPT_POSTFIELDSIZE_LARGE, (i64)q->body_size);
            c->easy_setopt(e, OPT_COPYPOSTFIELDS, q->body_size ? q->body : "");
        }
        if (!strcmp(q->method, "HEAD")) c->easy_setopt(e, OPT_NOBODY, 1L);
        else if (strcmp(q->method, "GET") || q->body_size) c->easy_setopt(e, OPT_CUSTOMREQUEST, q->method);
        c->easy_setopt(e, OPT_HTTPHEADER, j->lines);
        c->easy_setopt(e, OPT_HEADERFUNCTION, on_header);
        c->easy_setopt(e, OPT_HEADERDATA, j);
        c->easy_setopt(e, OPT_WRITEFUNCTION, on_body);
        c->easy_setopt(e, OPT_WRITEDATA, j);
        c->easy_setopt(e, OPT_PRIVATE, j);
        so_lock(&c->lock);
        j->next = c->jobs;
        c->jobs = j;
        so_unlock(&c->lock);
        c->multi_wakeup(c->multi);
        return;
    }
    if (j) { if (j->easy) c->easy_cleanup(j->easy); free_lines(c, j->lines); so_free(j); }
    so_net_done(c->net, q->id, SOTTO_NO_MEMORY);
}

static void on_cancel(void *user, u64 id) {
    so_curl *c = user;
    bool inside = __atomic_load_n(&c->worker, __ATOMIC_RELAXED) == &me; // called from a callback, so this thread already has the lock
    if (!inside) so_lock(&c->lock);
    for (job *j = c->jobs; j; j = j->next) if (j->id == id) { j->gone = true; c->anew |= so_now() - j->heard > 10000; }
    if (!inside) { so_unlock(&c->lock); c->multi_wakeup(c->multi); }
}

so_curl *so_curl_new(void) {
    so_curl *c = so_alloc(1, sizeof *c);
    if (!c) return NULL;
    bool good = true;
    #define X(result, name, arguments) { void *f = load(&c->library, "curl_" #name); memcpy(&c->name, &f, sizeof f); good = good && f; }
    FUNCTIONS(X)
    #undef X
    // The library stays loaded even after a failure: curl must not be unloaded.
    if (!good || c->global_init(GLOBAL_DEFAULT) || !(c->multi = c->multi_init())) { so_free(c); return NULL; }
    c->multi_setopt(c->multi, MOPT_MAX_HOST_CONNECTIONS, 6L);
    c->multi_setopt(c->multi, MOPT_QUICK_EXIT, 1L); // newer versions need it here too; older ones do not know it and refuse
    so_mutex_init(&c->lock);
    if (!so_thread_start(&c->thread, work, c, "sotto-http", SO_PRIORITY_NORMAL)) {
        c->multi_cleanup(c->multi);
        so_mutex_free(&c->lock);
        so_free(c);
        return NULL;
    }
    return c;
}
void so_curl_host(so_curl *c, sotto_host *out) { out->user = c; out->http = on_http; out->http_cancel = on_cancel; }
void so_curl_answers(so_curl *c, so_net *n) { c->net = n; }

void so_curl_free(so_curl *c) {
    if (!c) return;
    so_lock(&c->lock);
    c->stop = true;
    so_unlock(&c->lock);
    c->multi_wakeup(c->multi);
    so_thread_join(&c->thread);
    while (c->jobs) free_job(c, c->jobs);
    c->multi_cleanup(c->multi);
    so_mutex_free(&c->lock);
    so_free(c);
}
#endif
