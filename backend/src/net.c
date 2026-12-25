// HTTP requests through the host: queueing, time limits, retries and redirects. Also the text builder so_line, and
// clearing secrets. The declarations are in net.h.
#include "net.h"
#include <stdio.h>

#if defined(SO_TEST)
double so_test_skip; // added to the clock of net.c, server.c and stream.c
bool so_test_still;  // the clock stands still but for so_test_skip
#define so_now() ((so_test_still ? 0 : so_now()) + so_test_skip)
#endif

#define MOST_BODY (64u << 20) // of a small answer
#define NOBODY ((const char *const[]){ NULL })

typedef enum state { WAITING, RUNNING, FINISHED } state;
typedef struct request {
    struct request *next, *next_due;
    u64 id, wire;                  // wire: the id that the host sees, a new one for each try
    so_ask ask;                    // its texts are our own copies
    void (*later)(void *user);     // set for so_net_later: called instead of making a request
    sotto_request request;
    state state;
    bool due, dead, given, stopped; // dead: cancelled; given: part was called; stopped: part returned false
    // How many calls to the host, part or done are running for it. Whoever makes one takes care of r when it ends.
    u32 busy;
    const void *who;               // the thread that made the last of these calls
    u32 tries, hops;
    double begun;
    u64 got;                       // bytes of the answer
    double when;                   // if WAITING: when to go on. Otherwise: when it has failed unless more data comes
    i32 status, problem;
    char **headers;
    char *body;
    u32 size, room;
} request;

struct so_net {
    sotto_host host;
    void (*wake)(void *user);
    void *user;
    so_mutex lock;
    so_cond idle;                  // signalled when a request is no longer busy
    request *all, *first_due, **last_due;
    u64 last_id;
    bool woken;
    u32 inside;                    // how many calls from the host are running
};

// The address of this variable identifies the thread.
static _Thread_local char me;

// ---- Clearing secrets ----
#if defined(SO_TEST)
void (*so_test_forget)(const char *bytes, size_t size, bool cleared);
#define TELL(cleared) if (so_test_forget) so_test_forget(p, size, cleared)
#else
#define TELL(cleared)
#endif
void so_forget(void *p, size_t size) {
    if (!p) return;
    TELL(false);
    so_clear(p, size);
    TELL(true);
    so_free(p);
}

// Like so_reserve, but clears the whole old block, as a longer text may have been in it before.
static bool grow(char **at, u32 *room, u32 used, u64 need) {
    if (need <= *room) return true;
    char *more = NULL;
    u32 new_room = 0;
    if (!so_reserve(&more, &new_room, SO_MAX(need, SO_MIN((u64)*room + *room / 2, (u64)UINT32_MAX)))) return false;
    if (used) memcpy(more, *at, used);
    so_forget(*at, *room);
    *at = more;
    *room = new_room;
    return true;
}

// ---- Text ----
void so_line_str(so_line *l, so_str text) {
    if (l->bad || !grow(&l->at, &l->room, l->size, (u64)l->size + text.size + 1)) { l->bad = true; return; }
    if (text.size) memcpy(l->at + l->size, text.at, text.size);
    l->size += text.size;
}
void so_line_add(so_line *l, const char *text) { so_line_str(l, so_str_of(text)); }
void so_line_int(so_line *l, i64 number) { char t[24]; so_line_str(l, (so_str){ t, (u32)snprintf(t, sizeof t, "%lld", (long long)number) }); }

static bool plain(char c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '-' || c == '_' || c == '.' || c == '~'; }
void so_line_url(so_line *l, so_str text) {
    for (u32 i = 0, from = 0; i <= text.size; i++) {
        if (i < text.size && plain(text.at[i])) continue;
        so_line_str(l, (so_str){ text.at + from, i - from });
        from = i + 1;
        if (i < text.size) { u8 c = (u8)text.at[i]; so_line_str(l, (so_str){ (char[]){ '%', "0123456789ABCDEF"[c >> 4], "0123456789ABCDEF"[c & 15] }, 3 }); }
    }
}
void so_line_json(so_line *l, so_str text) {
    so_line_add(l, "\"");
    for (u32 i = 0, from = 0; i <= text.size; i++) {
        if (i < text.size && (u8)text.at[i] >= 0x20 && text.at[i] != '"' && text.at[i] != '\\') continue;
        so_line_str(l, (so_str){ text.at + from, i - from });
        from = i + 1;
        if (i < text.size) { char t[8]; so_line_str(l, (so_str){ t, (u32)snprintf(t, sizeof t, "\\u%04x", (u8)text.at[i]) }); }
    }
    so_line_add(l, "\"");
}
char *so_line_take(so_line *l) {
    so_line_str(l, SO_STR("")); // makes room for the zero
    char *at = l->bad ? NULL : l->at;
    if (at) at[l->size] = 0; else so_forget(l->at, l->size);
    *l = (so_line){ 0 };
    return at;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c | 32) : c; }
static bool same_text(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

const char *so_header(const char *const *headers, const char *name) {
    size_t n = strlen(name) + 1;
    for (; headers && headers[0] && headers[1]; headers += 2) if (strlen(headers[0]) + 1 == n && same_text(headers[0], name, n)) return headers[1];
    return "";
}

// Plex and Jellyfin send the last two headers with answers that are not JSON.
bool so_from_server(const so_answer *a) {
    return strstr(so_header(a->headers, "Content-Type"), "json") || *so_header(a->headers, "X-Plex-Protocol") || *so_header(a->headers, "X-Response-Time-ms");
}

// ---- Addresses ----
typedef struct place { bool good, https; so_str host; u32 port; const char *path; } place;

static place place_of(const char *url) {
    place p = { 0 };
    p.https = same_text(url, "https://", SO_MIN(strlen(url), (size_t)8));
    if (!p.https && !same_text(url, "http://", SO_MIN(strlen(url), (size_t)7))) return p;
    for (const char *c = url; *c; c++) if ((u8)*c <= ' ' || *c == 127) return p;
    if (strlen(url) < 8) return p;
    const char *host = url + (p.https ? 8 : 7), *end = host + strcspn(host, "/?#");
    // Browsers read \ as /, and would see another host than we do.
    for (const char *c = host; c < end; c++) { if (*c == '\\') return p; if (*c == '@') host = c + 1; }
    const char *colon = end;
    while (colon > host && colon[-1] >= '0' && colon[-1] <= '9') colon--;
    p.port = p.https ? 443 : 80;
    if (colon > host && colon < end && colon[-1] == ':') {
        p.port = 0;
        for (const char *c = colon; c < end; c++) p.port = SO_MIN(p.port * 10 + (u32)(*c - '0'), 65536);
        colon--;
    } else colon = end;
    p.host = (so_str){ host, (u32)(colon - host) };
    p.path = end;
    p.good = p.host.size && p.port && p.port < 65536;
    return p;
}

char *so_url_join(const char *base, const char *to) {
    place b = place_of(base);
    if (!b.good) return NULL;
    so_line l = { 0 };
    if (strcspn(to, ":") < strcspn(to, "/?#")) so_line_add(&l, to);
    else {
        size_t keep = to[0] == '/' && to[1] == '/' ? strcspn(base, "/") : (size_t)(b.path - base); // keeps the scheme, or the scheme and the host
        so_line_str(&l, (so_str){ base, (u32)keep });
        if (*to != '/') {
            size_t path = strcspn(b.path, *to == '?' ? "?#" : *to ? "?#" : "#");
            if (*to && *to != '?') while (path && b.path[path - 1] != '/') path--;
            so_line_str(&l, (so_str){ b.path, (u32)path });
            if (!path && *to != '?') so_line_add(&l, "/");
        }
        so_line_add(&l, to);
    }
    char *url = so_line_take(&l);
    if (url && strchr(url, '#')) *strchr(url, '#') = 0;
    if (url && !place_of(url).good) { so_forget_text(url); url = NULL; }
    return url;
}

// May a request to `from` be redirected to `to`? 0: no. 1: yes, with all headers: it is the same server, and going from
// http to https on the same host does not change that. 2: yes, but without secrets, as it is another server.
static int may_go(const char *from, const char *to) {
    place a = place_of(from), b = place_of(to);
    if (!a.good || !b.good || (a.https && !b.https)) return 0;
    if (a.host.size == b.host.size && same_text(a.host.at, b.host.at, a.host.size) &&
        ((a.https == b.https && a.port == b.port) || (!a.https && b.https))) return 1;
    // A secret in the address must not have been copied into the new one.
    for (const char *p = from + strcspn(from, "?"); *p; p += strcspn(p, "&")) {
        if (*p) p++;
        const char *value = p + strcspn(p, "=&");
        size_t n = *value == '=' ? strcspn(++value, "&") : 0;
        for (const char *at = to; n >= 16 && strlen(at) >= n; at++) if (!memcmp(at, value, n)) return 0;
    }
    return 2;
}

// ---- Requests ----
static void free_texts(char **t) {
    for (char **p = t; p && *p; p++) so_forget_text(*p);
    so_free(t);
}

static char *copy_text(const char *t, size_t n) {
    char *c = so_resize(NULL, n + 1, 1);
    if (c) { if (n) memcpy(c, t, n); c[n] = 0; }
    return c;
}

static char **copy_texts(const char *const *t) {
    size_t n = 0;
    while (t && t[n]) n++;
    char **c = so_alloc(n + 1, sizeof *c);
    for (size_t i = 0; c && i < n; i++) if (!(c[i] = copy_text(t[i], strlen(t[i])))) { free_texts(c); return NULL; }
    return c;
}

static void free_request(request *r) {
    if (!r) return;
    so_forget_text((char *)(uintptr_t)r->ask.url);
    so_free((char *)(uintptr_t)r->ask.method);
    free_texts((char **)(uintptr_t)r->ask.headers);
    so_forget((void *)(uintptr_t)r->ask.body, r->ask.size);
    free_texts(r->headers);
    so_forget(r->body, r->room); // all of room, as an earlier try may have written more
    so_free(r);
}

static request *find(so_net *n, u64 id, bool by_wire) {
    for (request *r = n->all; r; r = r->next) if ((by_wire ? r->wire : r->id) == id) return r;
    return NULL;
}

// Takes a request out of all lists, without freeing it.
static void unlink_request(so_net *n, request *r) {
    for (request **p = &n->all; *p; p = &(*p)->next) if (*p == r) { *p = r->next; break; }
    if (r->due) for (request **p = &n->first_due; *p; p = &(*p)->next_due) if (*p == r) {
        if (!(*p = r->next_due)) n->last_due = p;
        break;
    }
    so_cond_all(&n->idle);
}

// Puts a request in the list of those that are due. With the lock. true: call wake after giving it back.
static bool make_due(so_net *n, request *r) {
    if (r->due) return false;
    r->due = true;
    r->next_due = NULL;
    *n->last_due = r;
    n->last_due = &r->next_due;
    bool wake = !n->woken;
    n->woken = true;
    return wake;
}

// Returns when a request has failed unless more data comes. Music may take as long as it likes. Anything else has two
// minutes, plus a second for each 1000 bytes, so a server that sends a byte now and then does not keep it open.
static double patience(const request *r) {
    double end = so_now() + (r->ask.patience ? r->ask.patience : 60000);
    return r->ask.direct ? end : SO_MIN(end, r->begun + 120000 + (double)r->got);
}

static bool finish(so_net *n, request *r, i32 problem) {
    r->state = FINISHED;
    r->problem = problem;
    return make_due(n, r);
}

// Frees a request that is not busy. Called with the lock, returns without it.
static void drop(so_net *n, request *r) {
    bool running = r->state == RUNNING;
    unlink_request(n, r);
    so_unlock(&n->lock);
    if (running && n->host.http_cancel) n->host.http_cancel(n->host.user, r->wire); // before freeing the request, as the host may still read it
    free_request(r);
}

static void leave(so_net *n, request *r) { r->busy++; r->who = &me; so_unlock(&n->lock); }
static bool come_back(so_net *n, request *r) { // false: r is gone
    so_lock(&n->lock);
    r->busy--;
    if (!r->dead) return true; // if dead and still busy, the last call drops it, which wakes the thread waiting in so_net_cancel
    if (!r->busy) { drop(n, r); so_lock(&n->lock); }
    return false;
}

// Tells the host to stop a request. With the lock. false: r is gone.
static bool halt(so_net *n, request *r, i32 problem) {
    r->state = FINISHED;
    r->problem = problem;
    leave(n, r);
    if (n->host.http_cancel) n->host.http_cancel(n->host.user, r->wire);
    return come_back(n, r);
}

// Gives a request to the host, under a new id. With the lock. true: call wake after giving the lock back.
static bool start(so_net *n, request *r) {
    r->state = RUNNING;
    r->wire = ++n->last_id;
    r->begun = so_now();
    r->got = 0;
    r->when = patience(r);
    r->status = r->problem = 0;
    r->size = 0;
    bool good = place_of(r->ask.url).good;
    for (const char *const *t = r->ask.headers; *t; t++) if (strpbrk(*t, "\r\n")) good = false;
    if (!good || !n->host.http) return finish(n, r, good ? SOTTO_NOT_SUPPORTED : SOTTO_BAD_ARGUMENT);
    r->request = (sotto_request){ .id = r->wire, .method = r->ask.method, .url = r->ask.url, .headers = r->ask.headers, .body = r->ask.body,
        .body_size = r->ask.size,
        .background = r->ask.background };
    leave(n, r);
    n->host.http(n->host.user, &r->request);
    return come_back(n, r) && (r->state == FINISHED || (r->ask.part && r->size)) && make_due(n, r);
}

static u64 add(so_net *n, request *r) {
    so_lock(&n->lock);
    u64 id = r->id = ++n->last_id;
    r->next = n->all;
    n->all = r;
    if (!r->later) start(n, r);
    bool wake = !n->woken; // also for the time limit of the request, which so_net_turn has to return to its caller
    n->woken = true;
    so_unlock(&n->lock);
    if (wake) n->wake(n->user);
    return id;
}

u64 so_net_ask(so_net *n, const so_ask *ask) {
    request *r = so_alloc(1, sizeof *r);
    if (!r) return 0;
    r->ask = *ask;
    const char *method = ask->method ? ask->method : "GET";
    r->ask.method = copy_text(method, strlen(method));
    r->ask.url = copy_text(ask->url, strlen(ask->url));
    r->ask.headers = (const char *const *)copy_texts(ask->headers);
    r->ask.body = ask->size ? copy_text(ask->body, ask->size) : NULL;
    r->headers = copy_texts(NULL);
    if (!r->ask.method || !r->ask.url || !r->ask.headers || !r->headers || (ask->size && !r->ask.body)) { free_request(r); return 0; }
    return add(n, r);
}
u64 so_net_get(so_net *n, const char *url, const char *const *headers, so_answered done, void *user) {
    return so_net_ask(n, &(so_ask){ .url = url, .headers = headers, .again = true, .done = done, .user = user });
}
u64 so_net_later(so_net *n, u32 ms, void (*run)(void *user), void *user) {
    request *r = so_alloc(1, sizeof *r);
    if (!r) return 0;
    r->later = run;
    r->ask.user = user;
    r->state = WAITING;
    r->when = so_now() + ms;
    return add(n, r);
}

i64 so_net_now(so_net *n, const char *url, const char *const *headers, void *buffer, size_t size) {
    if (!n->host.http_now) return SOTTO_NOT_SUPPORTED;
    so_lock(&n->lock);
    u64 id = ++n->last_id;
    so_unlock(&n->lock);
    sotto_request q = { .id = id, .method = "GET", .url = url, .headers = headers ? headers : NOBODY };
    i64 got = place_of(url).good ? n->host.http_now(n->host.user, &q, buffer, size) : SOTTO_BAD_ARGUMENT;
    return got > (i64)size ? SOTTO_SERVER : got;
}

static void nothing(void *user) { (void)user; }

so_net *so_net_new(const sotto_host *host, void (*wake)(void *user), void *user) {
    so_net *n = so_alloc(1, sizeof *n);
    if (!n) return NULL;
    if (host) n->host = *host;
    n->wake = wake ? wake : nothing;
    n->user = user;
    n->last_due = &n->first_due;
    so_mutex_init(&n->lock);
    so_cond_init(&n->idle);
    return n;
}

void so_net_free(so_net *n) {
    if (!n) return;
    while (n->all) so_net_cancel(n, n->all->id);
    so_lock(&n->lock);
    while (n->inside) so_cond_wait(&n->idle, &n->lock, -1); // the host may be inside so_net_done, and its thread is still using n
    so_unlock(&n->lock);
    so_cond_free(&n->idle);
    so_mutex_free(&n->lock);
    so_free(n);
}

void so_net_cancel(so_net *n, u64 id) {
    so_lock(&n->lock);
    request *r = find(n, id, false);
    if (r) r->dead = true;
    while (r && r->busy && r->who != &me) { so_cond_wait(&n->idle, &n->lock, -1); r = find(n, id, false); }
    if (r && !r->busy) drop(n, r);
    else so_unlock(&n->lock);
}

// Calls part, giving back the lock meanwhile. false: r is gone.
static bool give(so_net *n, request *r, const void *bytes, size_t size) {
    r->given = true;
    leave(n, r);
    bool more = r->ask.part(r->ask.user, r->status, (const char *const *)r->headers, bytes, size);
    if (!come_back(n, r)) return false;
    if (!more) r->stopped = true;
    return true;
}

static bool good_status(i32 status) { return status >= 200 && status < 300; }

// Ends a call from the host. Called with the lock, returns without it.
static void let_out(so_net *n, bool wake) {
    if (wake) { so_unlock(&n->lock); n->wake(n->user); so_lock(&n->lock); }
    if (!--n->inside) so_cond_all(&n->idle);
    so_unlock(&n->lock);
}

void so_net_head(so_net *n, u64 id, i32 status, const char *const *headers) {
    char **copy = copy_texts(headers);
    so_lock(&n->lock);
    n->inside++;
    request *r = find(n, id, true);
    if (r && !r->dead && r->state != FINISHED && !r->given && copy) { // headers that come later would change what part looks at
        char **old = r->headers;
        r->headers = copy;
        copy = old;
        r->status = status;
        r->size = 0;
        r->when = patience(r);
    }
    let_out(n, false);
    free_texts(copy);
}

void so_net_body(so_net *n, u64 id, const void *bytes, size_t size) {
    bool wake = false, here = true;
    so_lock(&n->lock);
    n->inside++;
    request *r = size ? find(n, id, true) : NULL;
    if (r && !r->dead && r->state != FINISHED && !r->stopped && (!r->ask.part || good_status(r->status))) {
        r->got += size;
        r->when = patience(r);
        if (r->ask.direct) {
            here = give(n, r, bytes, size);
            if (here && r->stopped && r->state != FINISHED) here = halt(n, r, SOTTO_OK);
        } else if (size > MOST_BODY - r->size) here = halt(n, r, SOTTO_SERVER);
        else if (!grow(&r->body, &r->room, r->size, (u64)r->size + size)) here = halt(n, r, SOTTO_NO_MEMORY);
        else {
            memcpy(r->body + r->size, bytes, size);
            r->size += (u32)size;
        }
        wake = here && (r->state == FINISHED || (r->ask.part && r->size)) && make_due(n, r);
    }
    let_out(n, wake);
}

void so_net_done(so_net *n, u64 id, i32 problem) {
    so_lock(&n->lock);
    n->inside++;
    request *r = find(n, id, true);
    let_out(n, r && !r->dead && r->state != FINISHED && finish(n, r, problem));
}

// ---- What is due ----
static i32 problem_of(i32 status) {
    if (good_status(status)) return SOTTO_OK;
    if (status == 429 || status >= 502) return SOTTO_NO_CONNECTION; // from a proxy whose server is not running just now
    return status == 401 || status == 498 ? SOTTO_SIGN_IN : status == 403 ? SOTTO_NOT_ALLOWED : status == 404 || status == 410 ? SOTTO_NOT_FOUND : SOTTO_SERVER;
}

// Points the request to the address in the answer. false: that is not allowed, or there is none.
static bool redirect(request *r) {
    const char *to = so_header((const char *const *)r->headers, "Location");
    char *url = *to && r->hops < 5 ? so_url_join(r->ask.url, to) : NULL;
    int how = url ? may_go(r->ask.url, url) : 0;
    if (!how || (how == 2 && r->ask.size)) { so_forget_text(url); return false; }
    r->hops++;
    so_forget_text((char *)(uintptr_t)r->ask.url);
    r->ask.url = url;
    // Keeps only headers that say how to send the file, none that say who asks.
    if (how == 2) for (char **from = (char **)(uintptr_t)r->ask.headers, **out = from; ; from += 2) {
        if (!*from) { *out = NULL; break; }
        if (*so_header((const char *const[]){ "Range", "1", "If-Range", "1", "Accept", "1", "Accept-Encoding", "1", NULL }, from[0])) {
            out[0] = from[0];
            out[1] = from[1];
            out += 2;
        }
        else { so_free(from[0]); so_forget_text(from[1]); }
    }
    if (r->status == 303) {
        char *get = copy_text("GET", 3);
        if (!get) return false;
        so_free((char *)(uintptr_t)r->ask.method);
        r->ask.method = get;
        so_forget((void *)(uintptr_t)r->ask.body, r->ask.size);
        r->ask.body = NULL;
        r->ask.size = 0;
    }
    return true;
}

// Milliseconds to wait before trying again, or -1.
static i32 try_again(const request *r) {
    if (r->ask.once || r->tries >= 2 || r->given || r->stopped) return -1;
    bool refused = r->status == 429 || r->status == 503, lost = r->problem == SOTTO_NO_CONNECTION || r->status == 502 || r->status == 504;
    if (r->problem != SOTTO_OK && r->problem != SOTTO_NO_CONNECTION) return -1;
    // After 429 the server has done nothing. After 503 it may have acted all the same, so a request that must not be
    // done twice is not repeated here; its caller first looks what has happened.
    bool harmless = r->status == 429 || r->ask.again || !r->ask.method || !strcmp(r->ask.method, "GET");
    if (!(refused && harmless) && !(lost && r->ask.again)) return -1;
    u8 chance;
    so_random(&chance, 1);
    i32 wait = (r->tries ? 4000 : 1000) + chance * 2;
    const char *after = so_header((const char *const *)r->headers, "Retry-After");
    if (refused && *after >= '0' && *after <= '9') {
        so_json j = so_json_open(after, strlen(after));
        i64 seconds = so_json_int(&j);
        wait = SO_MAX(wait, (i32)SO_MIN(seconds, 30) * 1000);
    }
    return wait;
}

// Does what is due for one request. With the lock, which is given back during every call.
static void deal(so_net *n, request *r, double now) {
    if (r->busy) return; // whoever is calling makes it due again
    if (r->state == WAITING) {
        if (r->when > now) return;
        if (!r->later) { start(n, r); return; }
        leave(n, r);
        r->later(r->ask.user);
        if (come_back(n, r)) { drop(n, r); so_lock(&n->lock); }
        return;
    }
    if (r->state == RUNNING && r->when <= now && !halt(n, r, SOTTO_NO_CONNECTION)) return;
    if (r->ask.part && r->size && !r->stopped) { // passes on what has come in
        char *body = r->body;
        u32 size = r->size;
        r->body = NULL;
        r->size = r->room = 0;
        bool here = give(n, r, body, size);
        so_free(body);
        if (!here || (r->stopped && r->state != FINISHED && !halt(n, r, SOTTO_OK))) return;
        if (r->size && !r->stopped) { make_due(n, r); return; } // more came in during the call
    }
    if (r->state != FINISHED) return;
    i32 status = r->status;
    if (r->problem == SOTTO_OK && (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && redirect(r)) { start(n, r); return; }
    i32 wait = try_again(r);
    if (wait >= 0) {
        r->tries++;
        r->state = WAITING;
        r->when = now + wait;
        return;
    }
    so_answer a = { .problem = r->problem != SOTTO_OK || r->stopped ? r->problem : problem_of(status), .status = status, .body = r->size ? r->body :
        "", .size = r->size,
        .headers = (const char *const *)r->headers, .url = r->ask.url };
    leave(n, r);
    if (r->ask.done) r->ask.done(r->ask.user, &a);
    if (come_back(n, r)) { drop(n, r); so_lock(&n->lock); }
}

i32 so_net_turn(so_net *n) {
    double now = so_now();
    so_lock(&n->lock);
    for (request *r = n->all; r; r = r->next) if (r->state != FINISHED && r->when <= now) make_due(n, r);
    n->woken = true; // no wake is needed during this turn
    for (request *r; (r = n->first_due);) {
        if (!(n->first_due = r->next_due)) n->last_due = &n->first_due;
        r->due = false;
        deal(n, r, now);
    }
    n->woken = false;
    double next = -1;
    now = so_now();
    for (request *r = n->all; r; r = r->next) if (r->state != FINISHED) next = next < 0 ? SO_MAX(r->when - now, 0) : SO_MIN(next, SO_MAX(r->when - now, 0));
    so_unlock(&n->lock);
    return next < 0 ? -1 : (i32)SO_MIN(next + 1, 3600000);
}
bool so_net_can_now(const so_net *n) { return n->host.http_now; }
