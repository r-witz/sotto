// Tests net.c with a simulated host, then host_curl.c with a small server on this machine.
#include "test.h"
#include "../src/net.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#if __has_include(<curl/curl.h>)
#define CURL_DISABLE_DEPRECATION
#include <curl/curl.h>
#define SAME(ours, theirs) _Static_assert((long)(ours) == (long)(theirs), #theirs)
SAME(10002, CURLOPT_URL); SAME(181, CURLOPT_PROTOCOLS); SAME(10165, CURLOPT_COPYPOSTFIELDS); SAME(30120, CURLOPT_POSTFIELDSIZE_LARGE);
    SAME(10036, CURLOPT_CUSTOMREQUEST);
SAME(44, CURLOPT_NOBODY); SAME(10023, CURLOPT_HTTPHEADER); SAME(10018, CURLOPT_USERAGENT); SAME(10102, CURLOPT_ACCEPT_ENCODING); SAME(99, CURLOPT_NOSIGNAL);
SAME(78, CURLOPT_CONNECTTIMEOUT); SAME(20011, CURLOPT_WRITEFUNCTION); SAME(10001, CURLOPT_WRITEDATA); SAME(20079, CURLOPT_HEADERFUNCTION);
    SAME(10029, CURLOPT_HEADERDATA);
SAME(10103, CURLOPT_PRIVATE); SAME(237, CURLOPT_PIPEWAIT); SAME(213, CURLOPT_TCP_KEEPALIVE); SAME(98, CURLOPT_BUFFERSIZE);
SAME(214, CURLOPT_TCP_KEEPIDLE); SAME(215, CURLOPT_TCP_KEEPINTVL); SAME(20148, CURLOPT_SOCKOPTFUNCTION);
    SAME(7, CURLMOPT_MAX_HOST_CONNECTIONS);
SAME(0x200002, CURLINFO_RESPONSE_CODE); SAME(0x100015, CURLINFO_PRIVATE); SAME(1, CURLMSG_DONE); SAME(3, CURL_GLOBAL_DEFAULT); SAME(sizeof(CURLMsg), 24);
SAME(60, CURLE_PEER_FAILED_VERIFICATION); SAME(83, CURLE_SSL_ISSUER_ERROR); SAME(91, CURLE_SSL_INVALIDCERTSTATUS);
#endif

// ---- A host that only records what it is asked ----
typedef struct fake { so_net *n; sotto_request last; char url[300], headers[400], method[8]; u64 cancelled; int asked, woken; int32_t now_status;
    const char *now_body; } fake;
static void fake_http(void *user, const sotto_request *q) {
    fake *f = user;
    f->last = *q;
    f->asked++;
    snprintf(f->url, sizeof f->url, "%s", q->url);
    snprintf(f->method, sizeof f->method, "%s", q->method);
    f->headers[0] = 0;
    for (const char *const *h = q->headers; h[0]; h++) { strncat(f->headers, h[0], sizeof f->headers - strlen(f->headers) - 2); strcat(f->headers, "|"); }
    if (f->now_status) { // answers at once, before http returns
        so_net_head(f->n, q->id, f->now_status, NULL);
        so_net_body(f->n, q->id, f->now_body, strlen(f->now_body));
        so_net_done(f->n, q->id, SOTTO_OK);
    }
}
static void fake_cancel(void *user, u64 id) { ((fake *)user)->cancelled = id; }
static void fake_wake(void *user) { __atomic_add_fetch(&((fake *)user)->woken, 1, __ATOMIC_RELAXED); }

typedef struct got { int done, parts; i32 problem, status; char body[200], url[300]; size_t size; bool stop; so_net *cancel_in; u64 cancel_id; } got;
static void on_done(void *user, const so_answer *a) {
    got *g = user;
    g->done++;
    g->problem = a->problem;
    g->status = a->status;
    g->size = a->size;
    snprintf(g->body, sizeof g->body, "%.*s", (int)SO_MIN(a->size, sizeof g->body - 1), a->body);
    snprintf(g->url, sizeof g->url, "%s", a->url);
    if (g->cancel_in) so_net_cancel(g->cancel_in, g->cancel_id);
}
static u64 send_it(so_net *n, const char *method, const char *url, const char *const *headers, const void *body, size_t size, so_answered done, void *user) {
    return so_net_ask(n, &(so_ask){ .method = method, .url = url, .headers = headers, .body = body, .size = size, .again = strcmp(method, "POST"),
        .done = done, .user = user });
}
static bool on_part(void *user, i32 status, const char *const *headers, const void *bytes, size_t size) {
    got *g = user;
    (void)headers;
    g->status = status;
    g->parts++;
    g->size += size;
    strncat(g->body, bytes, SO_MIN(size, sizeof g->body - strlen(g->body) - 1));
    if (g->cancel_in) so_net_cancel(g->cancel_in, g->cancel_id);
    return !g->stop;
}
static void answer(fake *f, i32 status, const char *const *headers, const char *body, i32 problem) {
    u64 id = f->last.id;
    if (status) so_net_head(f->n, id, status, headers);
    if (body) so_net_body(f->n, id, body, strlen(body));
    so_net_done(f->n, id, problem);
}
static void turn_for(so_net *n, i32 ms) {
    double end = so_now() + ms;
    while (so_now() < end) { i32 w = so_net_turn(n); usleep((unsigned)(w < 0 || w > 5 ? 5 : w) * 1000); }
}
static void ran(void *user) { ++*(int *)user; }

static void with_fake(void) {
    fake f = { 0 };
    CHECK(!strcmp(so_header((const char *const[]){ "x-a", "1", "X-AZ@[", "2", NULL }, "x-az@["), "2"));
    CHECK(!*so_header((const char *const[]){ "x-a@", "1", NULL }, "x-a`"), "@ is no letter");
    sotto_host host = { .user = &f, .http = fake_http, .http_cancel = fake_cancel };
    so_net *n = f.n = so_net_new(&host, fake_wake, &f);
    CHECK(so_net_turn(n) == -1);
    const char *const headers[] = { "Authorization", "secret", "Range", "bytes=0-", NULL };
    { got g = { 0 }; CHECK(so_net_get(n, "http://a/x?t=0123456789abcdef0", headers, on_done, &g) && f.asked == 1 &&
        !strcmp(f.headers, "Authorization|secret|Range|bytes=0-|"));
        i32 w = so_net_turn(n); CHECK(w > 50000 && w <= 60001, "%d", w); answer(&f, 200, NULL, "hello", 0); CHECK(!g.done && f.woken); so_net_turn(n);
        CHECK(g.done == 1 && !g.problem && g.status == 200 && !strcmp(g.body, "hello") && so_net_turn(n) == -1); }
    { got g = { 0 }; f.now_status = 200; f.now_body = "at once"; so_net_get(n, "http://a/x", NULL, on_done, &g); CHECK(!g.done); so_net_turn(n);
        CHECK(g.done == 1 && !strcmp(g.body, "at once")); f.now_status = 0; }
    static const struct { i32 status, problem; } codes[] = { { 401, SOTTO_SIGN_IN }, { 403, SOTTO_NOT_ALLOWED }, { 404, SOTTO_NOT_FOUND },
        { 500, SOTTO_SERVER }, { 204, SOTTO_OK }, { 304, SOTTO_SERVER } };
    for (u32 i = 0; i < SO_LEN(codes); i++) { got g = { 0 }; so_net_get(n, "http://a/x", NULL, on_done, &g); answer(&f, codes[i].status, NULL, NULL, 0);
        so_net_turn(n); CHECK(g.done == 1 && g.problem == codes[i].problem, "%d", codes[i].status); }
    // Redirects keep the headers on the same server and drop them elsewhere. They never go from https to http, never
    // carry a copied secret, and are followed at most five times.
    #define TO(where) ((const char *const[]){ "location", where, NULL })
    #define GO(from, to) got g = { 0 }; so_net_get(n, from, headers, on_done, &g); int before = f.asked; (void)before; \
        answer(&f, 302, TO(to), "moved", 0); so_net_turn(n)
    { GO("http://a:80/b/x", "y?q"); CHECK(f.asked == before + 1 && !strcmp(f.url, "http://a:80/b/y?q") && strstr(f.headers, "secret"));
        answer(&f, 200, NULL, "there", 0); so_net_turn(n); CHECK(!strcmp(g.body, "there") && !strcmp(g.url, "http://a:80/b/y?q")); }
    { GO("http://a/x", "https://A/z"); CHECK(!strcmp(f.url, "https://A/z") && strstr(f.headers, "secret")); answer(&f, 200, NULL, "", 0); so_net_turn(n);
        CHECK(g.done); }
    { GO("http://a/x", "http://a:81/z"); CHECK(!strcmp(f.url, "http://a:81/z") && !strcmp(f.headers, "Range|bytes=0-|")); answer(&f, 200, NULL, "", 0);
        so_net_turn(n); CHECK(g.done); }
    { GO("https://a/x", "//b.c/z"); CHECK(!strcmp(f.url, "https://b.c/z") && !strstr(f.headers, "secret")); answer(&f, 200, NULL, "", 0); so_net_turn(n);
        CHECK(g.done); }
    { GO("https://a/x", "http://a/z"); CHECK(f.asked == before && g.done && g.problem == SOTTO_SERVER); }
    { GO("http://a/x?u=1&t=0123456789abcdef0", "http://evil/?0123456789abcdef0"); CHECK(f.asked == before && g.done && g.problem == SOTTO_SERVER); }
    { GO("http://a/x?u=1&t=0123456789abcdef0", "http://b/y?z=0123456789abcdef"); // a different value: this may be sent
        CHECK(!strcmp(f.url, "http://b/y?z=0123456789abcdef") && !strstr(f.headers, "secret")); answer(&f, 200, NULL, "", 0); so_net_turn(n);
        CHECK(g.done == 1); }
    static const struct { i32 status; const char *to, *method; } moved[] = { { 307, "http://evil/", NULL }, { 303, "http://evil/", NULL },
        { 307, "/y", "POST" }, { 303, "/y", "GET" } };
    for (u32 i = 0; i < SO_LEN(moved); i++) { // the body of a request never goes to another server
        got g = { 0 };
        send_it(n, "POST", "http://a/x", NULL, "password", 8, on_done, &g);
        int before = f.asked;
        answer(&f, moved[i].status, TO(moved[i].to), "", 0);
        so_net_turn(n);
        CHECK(f.asked == before + (moved[i].method != NULL) && g.done == !moved[i].method);
        if (!moved[i].method) { CHECK(g.problem == SOTTO_SERVER); continue; }
        CHECK(!strcmp(f.method, moved[i].method) && f.last.body_size == (moved[i].status == 307 ? 8 : 0), "%s", f.method);
        answer(&f, 200, NULL, "", 0);
        so_net_turn(n);
        CHECK(g.done == 1);
    }
    { GO("http://a/x", "file:///etc/passwd"); CHECK(f.asked == before && g.problem == SOTTO_SERVER); }
    { got g = { 0 }; so_net_get(n, "http://a/x", NULL, on_done, &g);
        for (int i = 0; i < 9; i++) { answer(&f, 301, TO("/x"), "", 0); so_net_turn(n); } CHECK(g.done == 1 && g.problem == SOTTO_SERVER); }
    // Invalid addresses, and headers with a line break, never reach the host.
    { const char *bad[] = { "", "a", "ftp://a", "http://", "http://:80/", "http://a b/", "http://a:0/", "http://a:70000/", "http://a/\r\nX: 1", "https:/" };
        for (u32 i = 0; i < SO_LEN(bad); i++) { got g = { 0 }; int before = f.asked; CHECK(so_net_get(n, bad[i], NULL, on_done, &g)); so_net_turn(n);
            CHECK(g.done == 1 && g.problem == SOTTO_BAD_ARGUMENT && f.asked == before, "%s", bad[i]); }
        got g = { 0 }; int before = f.asked; so_net_get(n, "http://a/", (const char *const[]){ "A", "b\r\nc", NULL }, on_done, &g); so_net_turn(n);
            CHECK(g.problem == SOTTO_BAD_ARGUMENT && f.asked == before); }
    // What each status means. A POST is not repeated after any of these.
    static const struct { i32 status, problem; } means[] = { { 200, 0 }, { 204, 0 }, { 299, 0 }, { 300, SOTTO_SERVER },
        { 400, SOTTO_SERVER }, { 401, SOTTO_SIGN_IN },
        { 403, SOTTO_NOT_ALLOWED }, { 404, SOTTO_NOT_FOUND }, { 410, SOTTO_NOT_FOUND }, { 498, SOTTO_SIGN_IN }, { 500, SOTTO_SERVER }, { 501, SOTTO_SERVER },
        { 502, SOTTO_NO_CONNECTION }, { 504, SOTTO_NO_CONNECTION } };
    for (u32 i = 0; i < SO_LEN(means); i++) {
        got g = { 0 };
        send_it(n, "POST", "http://a/", NULL, "x", 1, on_done, &g);
        answer(&f, means[i].status, NULL, "", 0);
        so_net_turn(n);
        CHECK(g.done == 1 && g.problem == means[i].problem, "%d: %d", means[i].status, g.problem);
    }
    { // Many answers before one turn: each arrives exactly once.
        got g[5] = { 0 };
        for (u32 i = 0; i < 5; i++) { so_net_get(n, "http://a/", NULL, on_done, &g[i]); answer(&f, 200, NULL, "", 0); }
        so_net_turn(n);
        for (u32 i = 0; i < 5; i++) CHECK(g[i].done == 1, "%u: %d", i, g[i].done);
        // The next turn is at the earliest time, wherever it stands in the list.
        for (u32 i = 0; i < 3; i++) {
            static const u32 times[] = { 5000, 9000, 5000, 9000 };
            int runs = 0;
            u64 one = so_net_later(n, times[i], ran, &runs), two = so_net_later(n, times[i + 1], ran, &runs);
            i32 w = so_net_turn(n);
            CHECK(w > 4900 && w <= 5001, "%d", w);
            so_net_cancel(n, one);
            so_net_cancel(n, two);
            CHECK(so_net_turn(n) == -1 && !runs);
        }
    }
    // Repeated: a lost connection and 503. Not repeated: 500, or a POST that may have arrived.
    { got g = { 0 }; int before = f.asked; so_net_get(n, "http://a/", NULL, on_done, &g); double t = so_now(); answer(&f, 0, NULL, NULL, SOTTO_NO_CONNECTION);
        i32 w = so_net_turn(n); CHECK(w >= 990 && w < 1600, "%d", w);
        turn_for(n, w + 30); CHECK(f.asked == before + 2 && so_now() - t >= 1000); answer(&f, 200, NULL, "late", 0); so_net_turn(n);
            CHECK(g.done == 1 && !strcmp(g.body, "late")); }
    { got g = { 0 }; send_it(n, "POST", "http://a/", NULL, "x", 1, on_done, &g); CHECK(!strcmp(f.method, "POST") && f.last.body_size == 1);
        answer(&f, 0, NULL, NULL, SOTTO_NO_CONNECTION); so_net_turn(n); CHECK(g.done == 1 && g.problem == SOTTO_NO_CONNECTION); }
    { got g = { 0 }; u64 id = send_it(n, "POST", "http://a/", NULL, "x", 1, on_done, &g);
        answer(&f, 429, (const char *const[]){ "Retry-After", "7", NULL }, NULL, 0); i32 w = so_net_turn(n); CHECK(!g.done && w > 6900 && w <= 7001, "%d", w);
            so_net_cancel(n, id); CHECK(so_net_turn(n) == -1); }
    { got g = { 0 }; send_it(n, "POST", "http://a/", NULL, "x", 1, on_done, &g); int before = f.asked; // the server may have carried it out all the same
        answer(&f, 503, NULL, NULL, 0); so_net_turn(n); CHECK(g.done == 1 && f.asked == before); }
    // No sign of life from the server.
    { got g = { 0 }; so_net_ask(n, &(so_ask){ .url = "http://a/", .once = true, .patience = 50, .done = on_done, .user = &g }); u64 id = f.last.id;
        turn_for(n, 30); CHECK(!g.done); so_net_head(n, id, 200, NULL); turn_for(n, 35); CHECK(!g.done); turn_for(n, 40);
        CHECK(g.done == 1 && g.problem == SOTTO_NO_CONNECTION && f.cancelled == id); so_net_body(n, id, "x", 1); so_net_done(n, id, 0); so_net_turn(n);
            CHECK(g.done == 1); }
    // Large answers.
    for (int direct = 0; direct < 2; direct++) {
        so_ask ask = { .url = "http://a/", .direct = direct, .part = on_part, .done = on_done };
        got g = { 0 }; ask.user = &g; so_net_ask(n, &ask); so_net_head(n, f.last.id, 200, NULL); so_net_body(n, f.last.id, "ab", 2); CHECK(g.parts == direct);
            so_net_turn(n); CHECK(g.parts == 1 && !g.done); so_net_body(n, f.last.id, "cd", 2); so_net_done(n, f.last.id, 0);
        CHECK(!g.done); so_net_turn(n); CHECK(g.done == 1 && !g.problem && g.parts == 2);
        got s = { .stop = true }; ask.user = &s; so_net_ask(n, &ask); u64 id = f.last.id; so_net_head(n, id, 206, NULL); so_net_body(n, id, "ab", 2);
            so_net_body(n, id, "cd", 2); so_net_turn(n); CHECK(s.parts == 1 && s.done == 1 && !s.problem && s.status == 206 && f.cancelled == id);
        got e = { 0 }; ask.user = &e; so_net_ask(n, &ask); answer(&f, 404, NULL, "nothing", 0); so_net_turn(n);
            CHECK(e.parts == 0 && e.done == 1 && e.problem == SOTTO_NOT_FOUND);
        got c = { .cancel_in = n }; ask.user = &c; c.cancel_id = so_net_ask(n, &ask); id = f.last.id; so_net_head(n, id, 200, NULL);
            so_net_body(n, id, "ab", 2); so_net_body(n, id, "ab", 2); so_net_done(n, id, 0); so_net_turn(n);
                CHECK(!c.done && c.parts <= 1, "%d %d", c.done, c.parts);
        got l = { 0 }; ask.user = &l; ask.again = true; so_net_ask(n, &ask); so_net_head(n, f.last.id, 200, NULL); so_net_body(n, f.last.id, "ab", 2);
            int before = f.asked; so_net_done(n, f.last.id, SOTTO_NO_CONNECTION); so_net_turn(n);
                CHECK(f.asked == before && l.done == 1 && l.problem == SOTTO_NO_CONNECTION);
    }
    { got g = { .cancel_in = n }; g.cancel_id = so_net_get(n, "http://a/", NULL, on_done, &g); answer(&f, 200, NULL, "", 0); so_net_turn(n);
        CHECK(g.done == 1 && so_net_turn(n) == -1); }
    { int runs = 0; so_net_later(n, 20, ran, &runs); u64 no = so_net_later(n, 10, ran, &runs); so_net_cancel(n, no); CHECK(so_net_turn(n) <= 21 && !runs);
        turn_for(n, 40); CHECK(runs == 1 && so_net_turn(n) == -1); }
    CHECK(so_net_now(n, "http://a/", NULL, f.url, 1) == SOTTO_NOT_SUPPORTED);
    got g = { 0 };
    so_net_get(n, "http://a/", NULL, on_done, &g);
    so_net_free(n);
    CHECK(!g.done && f.cancelled == f.last.id);
}

static void text(void) {
    static const char *const joins[][3] = { { "http://a/b/c?d", "e", "http://a/b/e" }, { "http://a", "e", "http://a/e" },
        { "http://a/b/c?d#x", "?e", "http://a/b/c?e" }, { "http://a/b", "/e#f", "http://a/e" },
        { "https://a:1/b", "//c/e", "https://c/e" }, { "http://a/b", "http://c", "http://c" }, { "http://a/b?c", "", "http://a/b?c" },
            { "http://u:p@a/b", "c:d", NULL }, { "x", "http://a", NULL }, { "http://a/b", "http://[::1]:80/c", "http://[::1]:80/c" },
            { "http://a/b", "http://evil\\@a/c", NULL }, { "http://a/b", "//evil\\@a/c", NULL }, { "http://a/b", "c\\d", "http://a/c\\d" } };
    for (u32 i = 0; i < SO_LEN(joins); i++) {
        char *u = so_url_join(joins[i][0], joins[i][1]);
        CHECK(joins[i][2] ? u && !strcmp(u, joins[i][2]) : !u, "%u %s", i, u ? u : "-");
        so_free(u);
    }
    static const char *const sums[][2] = { { "", "d41d8cd98f00b204e9800998ecf8427e" }, { "message digest", "f96b697d7cb7938d525a2f31aaf161d0" },
        { "12345678901234567890123456789012345678901234567890123456789012345678901234567890", "57edf4a22be3c955ac49da2e2107b67a" },
        { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f" } };
    for (u32 i = 0; i < SO_LEN(sums); i++) { char hex[33]; so_md5(sums[i][0], strlen(sums[i][0]), hex); CHECK(!strcmp(hex, sums[i][1]), "%s", hex); }
    so_line l = { 0 };
    for (u32 k = 1; k < 6; k++) { // without memory there is no text at all, never one with a gap
        so_fail_alloc(k);
        for (u32 i = 0; i < 300; i++) so_line_add(&l, "0123456789");
        char *t = so_line_take(&l);
        so_fail_alloc(0);
        CHECK(!t || strlen(t) == 3000, "%u: %zu", k, strlen(t));
        CHECK(k > 1 || !t);
        so_free(t);
    }
    so_line_url(&l, SO_STR("azAZ09-_.~@[`{:"));
    char *plain = so_line_take(&l);
    CHECK(plain && !strcmp(plain, "azAZ09-_.~%40%5B%60%7B%3A"), "%s", plain);
    so_free(plain);
    so_line_url(&l, SO_STR("a b&\xc3\xa9/~"));
    char *t = so_line_take(&l);
    CHECK(t && !strcmp(t, "a%20b%26%C3%A9%2F~"), "%s", t);
    so_free(t);
    so_line_json(&l, SO_STR("q\"\\\n\xc3\xa9")); so_line_int(&l, -5);
    t = so_line_take(&l);
    char room[16];
    so_json j = so_json_open(t, strlen(t));
    CHECK(so_str_same(so_json_string(&j, room, sizeof room), SO_STR("q\"\\\n\xc3\xa9")) && so_json_int(&j) == -5);
    so_free(t);
    for (u64 fail = 1; fail < 4; fail++) {
        so_fail_alloc(fail);
        so_line_url(&l, SO_STR("a b c d e f g h i j k l m n o p q r s t u"));
        t = so_line_take(&l);
        so_fail_alloc(0);
        so_free(t);
    }
}

// ---- No secret stays in memory that was freed ----
extern double so_test_skip;
static u32 marked; static bool unclean; // marked: blocks with the secret that were cleared; unclean: a block was not empty afterwards
static void look(const char *p, size_t size, bool cleared) {
    if (cleared) { for (size_t i = 0; i < size; i++) unclean |= p[i] != 0; return; }
    for (size_t i = 0; i + 6 <= size; i++) if (!memcmp(p + i, "SECRET", 6)) { marked++; return; }
}
#define MARKED(count) do { CHECK(marked == (count) && !unclean, "%u blocks", marked); marked = 0; } while (0)
static void forgotten(void) {
    fake f = { 0 };
    sotto_host host = { .user = &f, .http = fake_http, .http_cancel = fake_cancel };
    so_net *n = f.n = so_net_new(&host, fake_wake, &f);
    static const char *const headers[] = { "Authorization", "SECRET-token", "Range", "bytes=0-", NULL };
    #define ASK(method) (g = (got){ 0 }, send_it(n, method, "http://a/x", headers, "pw=SECRET", !strcmp(method, "GET") ? 0 : 9, on_done, &g))
    #define TURN(status, to) (answer(&f, status, to ? (const char *const[]){ "Location", to, NULL } : NULL, "", 0), so_net_turn(n))
    #define NOWHERE ((const char *)NULL)
    got g;
    so_test_forget = look;
    marked = 0;
    ASK("POST"); TURN(200, NOWHERE); CHECK(g.done == 1); MARKED(2); // the header line and the body
    ASK("POST"); TURN(401, NOWHERE); MARKED(2);
    so_net_cancel(n, ASK("POST")); MARKED(2);
    ASK("PUT"); TURN(503, NOWHERE); MARKED(0); // both attempts share one copy
    so_test_skip += 5000; so_net_turn(n); TURN(200, NOWHERE); CHECK(g.done == 1); MARKED(2);
    ASK("POST"); TURN(303, "/y"); MARKED(1); TURN(200, NOWHERE); MARKED(1); // the body is dropped at once
    ASK("GET"); TURN(302, "http://b/"); MARKED(1); TURN(200, NOWHERE); CHECK(g.done == 1); MARKED(0); // the header line is dropped at once
    ASK("POST"); TURN(307, "http://b/"); CHECK(g.problem == SOTTO_SERVER); MARKED(2);
    send_it(n, "POST", "http://a/x", (const char *const[]){ "A", "SECRET\r\n", NULL }, "SECRET", 6, on_done, &g); so_net_turn(n); MARKED(2);
    static const u32 left[] = { 0, 2, 2, 1, 1, 1, 2, 2, 1, 2 }; // the number of copies that were made when each allocation in turn fails
    for (u32 k = 0; k < SO_LEN(left); k++) {
        so_fail_alloc(k + 1);
        CHECK(!ASK("POST"), "%u", k);
        so_fail_alloc(0);
        CHECK(marked == left[k] && !unclean, "%u: %u", k, marked);
        marked = 0;
    }
    so_net_get(n, "http://a/?token=SECRET", NULL, on_done, &g); TURN(200, NOWHERE); MARKED(1); // the secret is in the address
    so_net_get(n, "http://a/?token=SECRET", NULL, on_done, &g); TURN(302, "/y"); MARKED(1); TURN(200, NOWHERE); MARKED(0);
    so_net_get(n, "http://a/", NULL, on_done, &g); // the answer to the second attempt overwrites the first
    answer(&f, 503, NULL, "a longer SECRET", 0); so_net_turn(n); so_test_skip += 5000; so_net_turn(n);
    answer(&f, 200, NULL, "short", 0); so_net_turn(n); MARKED(1);
    static char much[5000];
    memset(much, 'a', sizeof much - 1);
    so_net_get(n, "http://a/", NULL, on_done, &g); // an answer that contains a token, and grows
    answer(&f, 200, NULL, "SECRET", 0); so_net_turn(n); MARKED(1);
    so_net_get(n, "http://a/", NULL, on_done, &g);
    so_net_head(n, f.last.id, 200, NULL); so_net_body(n, f.last.id, "SECRET", 6); so_net_body(n, f.last.id, much, sizeof much - 1);
    MARKED(1); so_net_done(n, f.last.id, 0); so_net_turn(n); MARKED(1);
    ASK("POST");
    so_net_free(n);
    MARKED(2);
    so_line l = { 0 };
    u32 moves = 0;
    so_line_add(&l, "SECRET");
    for (u32 i = 0; i < 300; i++) { u32 room = l.room; so_line_add(&l, "0123456789"); moves += l.room != room; }
    CHECK(moves > 3 && l.size == 3006 && !memcmp(l.at, "SECRET0123", 10));
    MARKED(moves);
    so_fail_alloc(1);
    so_line_add(&l, much);
    so_fail_alloc(0);
    CHECK(!so_line_take(&l));
    MARKED(1);
    so_forget(NULL, 5);
    so_forget_text(NULL);
    so_test_forget = NULL;
}

// Memory runs out at each allocation in turn: only the request itself may be lost.
static void no_memory(void) {
    for (u64 nth = 1; nth < 40; nth++) {
        fake f = { 0 };
        sotto_host host = { .user = &f, .http = fake_http, .http_cancel = fake_cancel };
        so_net *n = f.n = so_net_new(&host, fake_wake, &f);
        got g = { 0 };
        so_fail_alloc(nth);
        u64 id = so_net_get(n, "http://a/b", (const char *const[]){ "A", "b", NULL }, on_done, &g);
        if (id) { answer(&f, 302, TO("/c"), "x", 0); so_net_turn(n); if (!g.done) { answer(&f, 200, TO("/c"), "body", 0); so_net_turn(n); } }
        so_fail_alloc(0);
        CHECK(g.done == (id != 0), "%d", (int)nth);
        so_net_free(n);
    }
}

// ---- Many threads make, answer and cancel requests at once ----
typedef struct storm { so_net *n; so_mutex lock; u64 ids[64]; u32 count; bool end; unsigned long parts, dones; } storm;
static void storm_http(void *user, const sotto_request *q) {
    storm *s = user;
    so_lock(&s->lock);
    if (s->count < 64) s->ids[s->count++] = q->id;
    so_unlock(&s->lock);
}
static void storm_cancel(void *user, u64 id) { (void)user; (void)id; }
static void storm_host(void *user) {
    storm *s = user;
    while (!__atomic_load_n(&s->end, __ATOMIC_RELAXED)) {
        so_lock(&s->lock); u64 id = s->count ? s->ids[--s->count] : 0; so_unlock(&s->lock);
        if (!id) { usleep(50); continue; }
        so_net_head(s->n, id, 200, NULL);
        for (int i = 0; i < 3; i++) so_net_body(s->n, id, "0123456789", 10);
        so_net_done(s->n, id, SOTTO_OK);
    }
}
typedef struct owned { storm *s; bool alive; } owned;
static bool storm_part(void *user, i32 status, const char *const *headers, const void *bytes, size_t size) {
    owned *o = user;
    (void)status;
    (void)headers;
    (void)bytes;
    (void)size;
    CHECK(o->alive);
    __atomic_add_fetch(&o->s->parts, 1, __ATOMIC_RELAXED);
    return true;
}
static void storm_done(void *user, const so_answer *a) { owned *o = user; (void)a; CHECK(o->alive); __atomic_add_fetch(&o->s->dones, 1, __ATOMIC_RELAXED); }
static void storm_user(void *user) {
    storm *s = user;
    for (int i = 0; i < 3000; i++) {
        owned *o = malloc(sizeof *o); *o = (owned){ s, true };
        u64 id = so_net_ask(s->n, &(so_ask){ .url = "http://a/", .part = i % 3 ? storm_part : NULL, .direct = i % 3 == 2, .done = storm_done, .user = o });
        if (i % 4) usleep((unsigned)(i * 7 % 90));
        so_net_cancel(s->n, id); // after this call o may be freed
        o->alive = false;
        free(o);
    }
}
static void storm_turn(void *user) { storm *s = user; while (!__atomic_load_n(&s->end, __ATOMIC_RELAXED)) { so_net_turn(s->n); usleep(20); } }
static void threads(void) {
    storm s = { 0 };
    so_mutex_init(&s.lock);
    s.n = so_net_new(&(sotto_host){ .user = &s, .http = storm_http, .http_cancel = storm_cancel }, NULL, NULL);
    so_thread t[6];
    void (*run[6])(void *) = { storm_host, storm_host, storm_turn, storm_user, storm_user, storm_user };
    for (int i = 0; i < 6; i++) CHECK(so_thread_start(&t[i], run[i], &s, "storm", 0));
    for (int i = 3; i < 6; i++) so_thread_join(&t[i]);
    __atomic_store_n(&s.end, true, __ATOMIC_RELAXED);
    for (int i = 0; i < 3; i++) so_thread_join(&t[i]);
    CHECK(s.parts > 100 && s.dones > 100, "%lu %lu", s.parts, s.dones);
    so_net_free(s.n);
    so_mutex_free(&s.lock);
}

// ---- A server for curl ----
static int listener;
static void *serve_one(void *arg) {
    int s = (int)(intptr_t)arg;
    char in[4096]; size_t have = 0; ssize_t n;
    while (have < sizeof in - 1 && (n = read(s, in + have, sizeof in - 1 - have)) > 0) {
        have += (size_t)n; in[have] = 0;
        char *end = strstr(in, "\r\n\r\n");
        if (!end) continue;
        size_t want = strstr(in, "Content-Length: ") ? (size_t)atoi(strstr(in, "Content-Length: ") + 16) : 0;
        if (have < (size_t)(end + 4 - in) + want) continue;
        char out[6000];
        #define SAY(...) do { int n_ = snprintf(out, sizeof out, __VA_ARGS__); if (write(s, out, (size_t)n_) != n_) goto close; } while (0)
        if (!strncmp(in, "GET /big ", 9)) {
            static char zeros[65536];
            SAY("HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", 65536 * 100);
            for (int i = 0; i < 100; i++) if (write(s, zeros, sizeof zeros) != (ssize_t)sizeof zeros) goto close;
        } else if (!strncmp(in, "GET /cut ", 9)) { SAY("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nshort"); goto close; }
        else if (!strncmp(in, "GET /hang ", 10)) { while (read(s, out, sizeof out) > 0) {} goto close; }
        else if (!strncmp(in, "GET /away ", 10)) SAY("HTTP/1.1 302 Found\r\nLocation: http://127.0.0.2:%d/echo\r\nContent-Length: 0\r\n\r\n", 1);
        else if (!strncmp(in, "GET /here ", 10)) SAY("HTTP/1.1 302 Found\r\nLocation: /echo\r\nContent-Length: 0\r\n\r\n");
        else SAY("HTTP/1.1 200 OK\r\nX-Test:  yes \r\nContent-Length: %zu\r\n\r\n%s", have, in); // sends back what it received
        have = 0;
    }
close:
    close(s);
    return NULL;
}
static void *serve(void *arg) {
    (void)arg;
    int s;
    pthread_t t;
    while ((s = accept(listener, NULL, NULL)) >= 0) { pthread_create(&t, NULL, serve_one, (void *)(intptr_t)s); pthread_detach(t); } return NULL;
}

static so_mutex bell_lock; static so_cond bell;
static void ring(void *user) { (void)user; so_lock(&bell_lock); so_cond_all(&bell); so_unlock(&bell_lock); }
static bool until(so_net *n, const int *flag, i32 ms) {
    double end = so_now() + ms;
    while (!*flag && so_now() < end) {
        i32 w = so_net_turn(n);
        if (*flag) break;
        so_lock(&bell_lock);
        so_cond_wait(&bell, &bell_lock, SO_MIN(w < 0 ? 20 : w, 20));
        so_unlock(&bell_lock);
    }
    return *flag;
}
static void with_curl(void) {
    so_curl *c = so_curl_new();
    if (!c) { fprintf(stderr, "no libcurl: not tested\n"); return; }
    signal(SIGPIPE, SIG_IGN); // for the server
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t size = sizeof a;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!bind(listener, (struct sockaddr *)&a, size) && !listen(listener, 64) && !getsockname(listener, (struct sockaddr *)&a, &size));
    pthread_t server;
    pthread_create(&server, NULL, serve, NULL);
    so_mutex_init(&bell_lock); so_cond_init(&bell);
    sotto_host host = { 0 };
    so_curl_host(c, &host);
    so_net *n = so_net_new(&host, ring, NULL);
    so_curl_answers(c, n);
    char url[64];
    #define AT(path) (snprintf(url, sizeof url, "http://127.0.0.1:%d" path, ntohs(a.sin_port)), url)
    { got g = { 0 }; so_net_get(n, AT("/echo"), (const char *const[]){ "X-One", "1", NULL }, on_done, &g);
        CHECK(until(n, &g.done, 5000) && !g.problem && g.size > 50 && !strncmp(g.body, "GET /echo HTTP/1.1", 18), "%d %s", g.problem, g.body); }
    { got g = { 0 }; send_it(n, "POST", AT("/p"), NULL, "a=b", 3, on_done, &g); CHECK(until(n, &g.done, 5000) && !strncmp(g.body, "POST /p", 7)); }
    { got g = { 0 }; send_it(n, "DELETE", AT("/d"), NULL, NULL, 0, on_done, &g); CHECK(until(n, &g.done, 5000) && !strncmp(g.body, "DELETE /d", 9)); }
    { got g = { 0 }; so_net_get(n, AT("/here"), NULL, on_done, &g); CHECK(until(n, &g.done, 5000) && !strncmp(g.body, "GET /echo", 9)); }
    { got g = { 0 }; so_net_ask(n, &(so_ask){ .url = AT("/away"), .once = true, .done = on_done, .user = &g });
        CHECK(until(n, &g.done, 5000) && g.problem == SOTTO_NO_CONNECTION && strstr(g.url, "127.0.0.2")); }
    { got g = { 0 }; so_net_ask(n, &(so_ask){ .url = AT("/cut"), .once = true, .done = on_done, .user = &g });
        CHECK(until(n, &g.done, 5000) && g.problem == SOTTO_NO_CONNECTION && !strcmp(g.body, "short"), "%d %s", g.problem, g.body); }
    for (int direct = 0; direct < 2; direct++) { got g = { 0 };
        so_net_ask(n, &(so_ask){ .url = AT("/big"), .direct = direct, .part = on_part, .done = on_done, .user = &g });
            CHECK(until(n, &g.done, 10000) && !g.problem && g.parts > 2, "%d", g.parts); }
    { got g = { .stop = true }; so_net_ask(n, &(so_ask){ .url = AT("/big"), .direct = true, .part = on_part, .done = on_done, .user = &g });
        CHECK(until(n, &g.done, 5000) && g.parts == 1 && !g.problem); }
    { got g = { 0 }; so_net_ask(n, &(so_ask){ .url = AT("/hang"), .once = true, .patience = 100, .done = on_done, .user = &g });
        CHECK(until(n, &g.done, 5000) && g.problem == SOTTO_NO_CONNECTION); }
    for (int i = 0; i < 200; i++) { got g = { 0 };
        u64 id = so_net_ask(n, &(so_ask){ .url = AT("/big"), .direct = i & 1, .part = on_part, .done = on_done, .user = &g });
            usleep((unsigned)(i * 13 % 700)); if (i % 3) so_net_turn(n); so_net_cancel(n, id); }
    got left[4] = { 0 };
    for (int i = 0; i < 4; i++) so_net_get(n, AT("/hang"), NULL, on_done, &left[i]);
    so_net_free(n);
    so_curl_free(c);
    shutdown(listener, SHUT_RDWR); close(listener);
    pthread_join(server, NULL);
}

int main(void) {
    text();
    with_fake();
    forgotten();
    no_memory();
    threads();
    with_curl();
    return test_end("net");
}
