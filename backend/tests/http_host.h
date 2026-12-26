// Tests the HTTP host of the system (host_curl.c, host_windows.c) with a small server on this machine. For test_net.c and
// windows_http.c.
#include "test.h"
#include "../src/net.h"
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#define read(s, to, size) recv((SOCKET)(s), (char *)(to), (int)(size), 0)
#define write(s, from, size) send((SOCKET)(s), (const char *)(from), (int)(size), 0)
#define close(s) closesocket((SOCKET)(s))
#define SHUT_RDWR SD_BOTH
#define usleep(us) Sleep((us) / 1000)
#else
#include <arpa/inet.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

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

// ---- The server ----
static int listener;
static void serve_one(void *arg) {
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
}
static void serve(void *arg) {
    (void)arg;
    int s;
    so_thread t;
    while ((s = (int)accept(listener, NULL, NULL)) >= 0) { so_thread_start(&t, serve_one, (void *)(intptr_t)s, "one", 0); so_thread_leave(&t); }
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
static void with_host(void) {
    so_curl *c = so_curl_new();
    if (!c) { fprintf(stderr, "this system has no host: not tested\n"); return; }
#if defined(_WIN32)
    WSAStartup(MAKEWORD(2, 2), &(WSADATA){ 0 });
#else
    signal(SIGPIPE, SIG_IGN); // for the server
#endif
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t size = sizeof a;
    listener = (int)socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!bind(listener, (struct sockaddr *)&a, size) && !listen(listener, 64) && !getsockname(listener, (struct sockaddr *)&a, &size));
    so_thread server;
    CHECK(so_thread_start(&server, serve, NULL, "server", 0));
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
    so_thread_join(&server);
}

