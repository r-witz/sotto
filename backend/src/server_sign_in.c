// Signing in to a server: finds the address that the user means, tries the possible ones at once, and then lets the
// protocol take over.
#include "server_own.h"

static bool ends(const char *text, u32 size, const char *with) { size_t n = strlen(with); return size >= n && !memcmp(text + size - n, with, n); }

// Finds the addresses to try from what the user typed or copied from a browser: "music.example.org",
// "192.168.1.5:4533", "https://example.org/music/app/#/album/all".
static void find_places(so_sign_in *g, const char *typed, const char *port) {
    while (*typed == ' ' || *typed == '\t' || *typed == '\n') typed++;
    u32 size = (u32)SO_MIN(strcspn(typed, "?# \t\r\n"), (size_t)2000);
    static const char *const pages[] = { "/index.html", "/app", "/web", "/rest", "/" };
    // Starts the loop again.
    for (u32 i = 0; i < SO_LEN(pages); i++) if (ends(typed, size, pages[i])) { size -= (u32)strlen(pages[i]); i = UINT32_MAX; }
    const char *scheme = size > 8 ? strstr(typed, "://") : NULL;
    if (scheme && scheme > typed + 8) scheme = NULL;
    const char *host = scheme ? scheme + 3 : typed;
    u32 host_size = size > (u32)(host - typed) ? size - (u32)(host - typed) : 0, until_path = SO_MIN((u32)strcspn(host, "/"), host_size), digits = 0;
    while (digits < until_path && host[until_path - digits - 1] >= '0' && host[until_path - digits - 1] <= '9') digits++;
    // "user:password@" is refused: the address is shown to the user and stored with data that is not secret.
    if (memchr(host, '@', until_path)) return;
    bool has_port = digits && digits < until_path && host[until_path - digits - 1] == ':';
    bool secure = scheme && (scheme[-1] == 's' || scheme[-1] == 'S');
    for (u32 way = 0; way < 3; way++) { // https, then http, then http at the usual port of such servers
        if (way == 0 ? scheme && !secure : secure) continue;
        if (way == 2 && has_port) continue;
        so_line l = { 0 };
        so_line_add(&l, way ? "http://" : "https://");
        so_line_str(&l, (so_str){ host, until_path });
        if (way == 2) so_line_add(&l, port);
        so_line_str(&l, (so_str){ host + until_path, host_size - until_path });
        char *address = so_line_take(&l), *good = address ? so_url_join(address, "") : NULL;
        so_free(good);
        if (good) g->place[g->places++].address = address; else so_free(address);
    }
}

void so_sign_in_wipe(so_sign_in *g) { if (g->password) so_clear(g->password, strlen(g->password)); }

void so_sign_in_end(so_sign_in *g, i32 problem) {
    so_ops_cancel(&g->ops); // no callback comes after this
    if (g->later) so_net_cancel(g->net, g->later);
    g->later = 0;
    so_sign_in_wipe(g);
    g->done(g->user_data, problem, problem == SOTTO_OK ? &g->login : NULL);
}

static void timer(void *user) { so_sign_in *g = user; g->later = 0; g->then(g); }
void so_sign_in_wait(so_sign_in *g, u32 ms, void (*then)(void *g)) {
    if (g->later) so_net_cancel(g->net, g->later);
    g->then = then;
    if (!(g->later = so_net_later(g->net, ms, timer, g))) so_sign_in_end(g, SOTTO_NO_MEMORY);
}

static void choose(so_sign_in *g, bool now);
static void choose_now(void *g) { choose(g, true); }
static void choose(so_sign_in *g, bool now) {
    bool waits = false, some = false;
    i32 problem = SOTTO_NO_CONNECTION;
    for (u32 i = 0; i < g->places; i++) {
        waits |= !g->place[i].answered;
        some |= g->place[i].good;
        if (g->place[i].good && (now || !waits)) {
            so_ops_cancel(&g->ops);
            if (g->later) { so_net_cancel(g->net, g->later); g->later = 0; }
            if (!so_set(&g->login.address, so_str_of(g->place[i].address))) so_sign_in_end(g, SOTTO_NO_MEMORY); else g->found(g);
            return;
        }
        i32 why = g->place[i].problem; // report the problem of a server that did answer, if there is one
        if (g->place[i].answered && why != SOTTO_NO_CONNECTION && problem != SOTTO_NOT_TRUSTED) problem = why;
    }
    if (!waits) so_sign_in_end(g, problem);
    else if (some && !g->later) so_sign_in_wait(g, 2000, choose_now); // give a better address two seconds to answer
}
static void on_place(so_op *op, i32 problem, so_json *rest, const so_answer *a) {
    so_sign_in *g = op->owner;
    u32 i = op->from;
    g->place[i].answered = true;
    g->place[i].good = (problem == SOTTO_OK || (g->locked && problem == SOTTO_SIGN_IN)) && g->is_server(g, rest, a);
    g->place[i].problem = problem == SOTTO_OK ? SOTTO_SERVER : problem;
    u32 size = (u32)strlen(a->url);
    // Use the address after redirects, from http to https say.
    if (g->place[i].good && ends(a->url, size, g->probe)) so_set(&g->place[i].address, (so_str){ a->url, size - (u32)strlen(g->probe) });
    choose(g, false);
}

void so_sign_in_look(so_sign_in *g) {
    if (!g->places) { so_sign_in_end(g, SOTTO_BAD_ARGUMENT); return; }
    for (u32 i = 0; i < g->places; i++) {
        so_line l = { 0 };
        so_line_add(&l, g->place[i].address);
        so_line_add(&l, g->probe);
        if (!so_op_go(&g->ops, &(so_op){ .owner = g, .from = i, .end = on_place, .quick = true }, "GET", so_line_take(&l), NULL, NULL)) {
            so_sign_in_end(g, SOTTO_NO_MEMORY);
            return;
        }
    }
}

static void start(void *user) { so_sign_in *g = user; so_service_of(g->type)->sign_in(g); }

so_sign_in *so_sign_in_new(so_net *net, u32 type, const char *address, const char *user, const char *password, const char *device_name, const char *device_id,
    so_sign_in_code code, so_signed_in done, void *user_data) {
    const so_service *service = so_service_of(type);
    so_sign_in *g = service ? so_alloc(1, sizeof *g) : NULL;
    if (!g) return NULL;
    g->net = g->ops.net = net;
    g->ops.headers = g->headers;
    g->type = g->login.type = type;
    g->code = code;
    g->done = done;
    g->user_data = user_data;
    bool good = so_set(&g->user, so_str_of(user)) && so_set(&g->password, so_str_of(password)) && so_set(&g->login.device_id, so_str_of(device_id)) &&
        so_set(&g->login.device, so_str_of(device_name && *device_name ? device_name : SO_CLIENT));
    char **const empty[] = { &g->login.address, &g->login.user, &g->login.user_id, &g->login.token, &g->login.name, &g->login.section,
        &g->login.server, &g->login.others };
    for (u32 i = 0; good && i < SO_LEN(empty); i++) good = so_set(empty[i], SO_STR(""));
    if (good && service->port) find_places(g, address ? address : "", service->port);
    // Through the timer, so that done is never called before this returns.
    if (good) { g->then = start; good = (g->later = so_net_later(net, 0, timer, g)); }
    if (good) return g;
    so_sign_in_free(g);
    return NULL;
}

void so_sign_in_free(so_sign_in *g) {
    if (!g) return;
    so_ops_cancel(&g->ops);
    if (g->later) so_net_cancel(g->net, g->later);
    so_sign_in_wipe(g);
    so_free(g->user);
    so_forget_text(g->password);
    so_forget_text(g->secret);
    so_forget_text(g->link);
    for (u32 i = 0; i < SO_LEN(g->place); i++) so_free(g->place[i].address);
    for (u32 i = 0; i < SO_LEN(g->held); i++) so_forget_text(g->held[i]);
    so_login_free(&g->login);
    so_free(g);
}
