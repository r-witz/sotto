// Puts the simulated servers of server_sim.h behind the whole library: their answers go in through sotto.h.
#ifndef APP_SERVER_H
#define APP_SERVER_H
#include "app.h"
#include "../src/server.h"
static sotto *home;
static void far_head(u64 id, i32 status, const char *const *headers);
#define so_net_head(net, id, status, ...) far_head(id, status, __VA_ARGS__)
#define so_net_body(net, id, bytes, size) sotto_http_body(home, id, bytes, size)
#define so_net_done(net, id, problem) sotto_http_done(home, id, problem)
#define say sim_say
#include "server_sim.h"
#undef say
#undef so_net_head
#undef so_net_body
#undef so_net_done
static void (*more_headers)(const char *more[8]); // may change or add some
static void far_head(u64 id, i32 status, const char *const *headers) {
    const char *all[8] = { headers[0], headers[1], headers[2], headers[3] };
    if (more_headers) more_headers(all);
    sotto_http_head(home, id, status, all);
}
static client nobody;
static void far_http(void *user, const sotto_request *r) {
    (void)user;
    if (getenv("SHOW"))
        say("      %s %.200s %.*s%s", r->method, strstr(r->url, "://") + 6, (int)SO_MIN(r->body_size, 200u), r->body_size ? (const char *)r->body : "",
            sim.away         ? " (away)"
                : sim.refuse ? " (refused)"
                             : "");
    sim_http(&nobody, r);
}
static void far_cancel(void *user, u64 id) { (void)user; sim_cancel(&nobody, id); }
static void far_host(sotto_host *h, sotto_config *c) { (void)c; h->http = far_http; h->http_cancel = far_cancel; }
// Manual mode. With sim.hold the answers are delivered here, because nobody can receive them yet during sotto_open.
static void turn(front *f, u32 rounds) {
    for (u32 i = 0; i < rounds; i++) {
        front_read(f);
        sotto_pump(f->s, 5);
        while (sim.held && home) sim_give(0);
        so_test_skip += 50;
    }
}
static void until_scanned(front *f) { for (u32 i = 0; i < 600 && (i < 20 || scanning(f->s)); i++) turn(f, 1); }
static void sign_in_sim(front *f) {
    bool plex = sim.type == SOTTO_SOURCE_PLEX;
    sotto_sign_in(f->s, sim.type, plex ? "" : "http://sim", plex ? "" : "admin", plex ? "" : "secret-pw");
    sotto_sign_in_state now;
    for (u32 i = 0; i < 400 && (sotto_get_sign_in(f->s, &now), now.running); i++) { turn(f, 1); }
    until_scanned(f);
}
#endif
