// Accounts on servers: their secrets, their folders, signing in and signing out. The protocols are in server_sign_in.c,
// jellyfin.c and plex.c. Everything runs on the core thread unless noted.
#include "sotto_in.h"
#include "text.h"
#include <stdio.h>

static const char *name_of(u32 type) { const so_service *v = so_service_of(type); return v ? v->name : type == SOTTO_SOURCE_LOCAL ? "local" : "none"; }

char *so_account_secret(sotto *s, u32 type) {
    if (s->host.secret_get) {
        char *v = so_alloc(8192, 1);
        i32 n = v ? s->host.secret_get(s->host.user, name_of(type), v, 8191) : -1;
        if (n >= 0 && n < 8192) { v[n] = 0; return v; }
        so_free(v);
        return NULL;
    }
    u8 *bytes = NULL;
    size_t size = 0;
    char name[32];
    snprintf(name, sizeof name, "login-%s", name_of(type));
    char *path = so_join(s->data_folder, name);
    if (path) so_file_load(path, 65536, &bytes, &size);
    so_free(path);
    return (char *)bytes;
}
static void set_secret(sotto *s, u32 type, const char *value) { // NULL: forget it
    if (s->host.secret_set) { s->host.secret_set(s->host.user, name_of(type), value); return; }
    char name[32];
    snprintf(name, sizeof name, "login-%s", name_of(type));
    char *path = so_join(s->data_folder, name);
    i32 r = !path ? SOTTO_NO_MEMORY : value ? so_file_save(path, value, strlen(value)) : SOTTO_OK;
    if (path && !value) so_file_forget(path);
    so_enter(s);
    so_tell(s, r); // after a failure the next start asks to sign in again
    so_leave(s);
    so_free(path);
}
// Identifies an account, in the same way as so_server_login. It stays the same after signing in again, and also at
// another address of the same server if the server says who the user is.
u64 so_account_seed(const so_login *g) {
    bool told = g->user_id && *g->user_id;
    const char *where = told ? g->server : g->address, *who = told ? g->user_id : g->user;
    u64 h = so_hash(where ? where : "", where ? strlen(where) : 0, g->type);
    return so_hash(who ? who : "", who ? strlen(who) : 0, h); // case counts: "Bob" and "bob" may be two users
}

void so_account_name(char out[48], const so_login *g) { snprintf(out, 48, "%s-%016llx", name_of(g->type), (unsigned long long)so_account_seed(g)); }

bool so_place_known(sotto *s, u32 type) { // with the lock
    char key[] = { 'i', 'n', (char)('0' + type), 0 };
    return type == SOTTO_SOURCE_NONE || type == SOTTO_SOURCE_LOCAL || so_get_setting(s, 's', key, NULL);
}
// Remembers who is signed in, under the key "in2" for type 2: the folder of the account, then name, address and user,
// each ended by a zero. Nothing in it is secret. login NULL: forget it.
static bool set_known(sotto *s, const so_login *login, u32 type) {
    char key[] = { 'i', 'n', (char)('0' + type), 0 }, folder[48];
    bool ok = true;
    so_enter(s);
    if (login) {
        so_account_name(folder, login);
        const char *part[] = { folder, login->name, login->address, login->user };
        size_t size = 0, n;
        for (u32 i = 0; i < 4; i++) size += (part[i] ? strlen(part[i]) : 0) + 1;
        char *all = so_alloc(size, 1), *to = all;
        for (u32 i = 0; all && i < 4; i++, to += n + 1) if ((n = part[i] ? strlen(part[i]) : 0)) memcpy(to, part[i], n);
        // It may have been signed out a moment ago.
        ok = all && so_set_setting(s, 's', key, all, (u32)size) && so_set_setting(s, 'o', folder, NULL, 0);
        so_free(all);
    } else ok = so_set_setting(s, 's', key, NULL, 0);
    so_leave(s);
    return ok;
}
const char *so_shown(sotto *s, const char *text) { // with the lock. Names from a server may contain line ends and other control characters
    char line[512];
    const char *kept = text ? so_pool_intern(s->pool, (so_str){ line, so_text_clean(so_str_of(text), line, sizeof line) }) : NULL;
    return kept ? kept : "";
}
bool so_known(sotto *s, u32 type, sotto_source *out) { // with the lock
    char key[] = { 'i', 'n', (char)('0' + type), 0 };
    u32 size;
    const char *v = so_get_setting(s, 's', key, &size), *part[4] = { "", "", "", "" };
    for (u32 i = 0, at = 0; v && i < 4 && at < size; i++, at += (u32)strlen(v + at) + 1) part[i] = v + at;
    const char *address = so_pool_intern(s->pool, so_str_of(part[2]));
    *out = (sotto_source){ .type = type, .can_download = 1, .can_choose_quality = 1,
        .name = so_shown(s, part[1]), .address = address ? address : "", .user = so_shown(s, part[3]) };
    return v != NULL;
}

// ---- Folders of accounts, directly in data_folder and cache_folder ----
// They are found by looking there, never by what a setting or a server says.
typedef struct so_found { char (*name)[48]; u32 count, room; bool more; } so_found; // more: some are missing, as there was no memory
static u32 account_type(const char *name) { // "navidrome-0123456789abcdef"; 0: not an account
    for (u32 type = SO_FIRST_SERVICE; so_service_of(type); type++) {
        size_t n = strlen(name_of(type));
        if (!strncmp(name, name_of(type), n) && name[n] == '-' && strlen(name + n + 1) == 16 && strspn(name + n + 1, "0123456789abcdef") == 16) return type;
    }
    return 0;
}
static void found_folder(void *to, const char *path, i32 is_folder, u64 size, i64 modified) {
    so_found *all = to;
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;
    (void)size; (void)modified;
    if (is_folder != SO_IS_FOLDER || !account_type(!strncmp(name, "gone-", 5) ? name + 5 : name)) return;
    if (so_reserve(&all->name, &all->room, (u64)all->count + 1)) snprintf(all->name[all->count++], sizeof all->name[0], "%s", name); else all->more = true;
}
static bool is_open(sotto *s, const char *name) {
    so_enter(s);
    bool open = s->place && !strcmp(s->place->folder, name);
    for (const so_place *p = s->old; p && !open; p = p->next) open = !strcmp(p->folder, name);
    so_leave(s);
    return open;
}
// Does the folder contain music of the user? They may have added a folder of downloads to the library.
static bool has_music(sotto *s, const char *parent, const char *name) {
    char *folder = so_join(parent, name), *real = folder ? so_file_real(folder) : NULL;
    const char *here = real ? real : folder;
    size_t n = here ? strlen(here) : 0;
    const char **all = NULL; // the texts stay until sotto_close
    u32 count = 0, room = 0;
    bool found = !here;
    so_enter(s);
    for (const so_setting *t = s->settings; t && !found; t = t->next) if (t->key[0] == 'f') {
        if (so_reserve(&all, &room, (u64)count + 1)) all[count++] = t->key + 1; else found = true;
    }
    so_leave(s);
    for (u32 k = 0; k < count && !found; k++) {
        char *music = so_file_real(all[k]);
        const char *there[] = { all[k], music ? music : all[k] };
        for (u32 i = 0; i < 2; i++) found |= !strncmp(there[i], here, n) && (!there[i][n] || there[i][n] == '/');
        so_free(music);
    }
    so_free(all);
    so_free(folder);
    so_free(real);
    return found;
}
static void erase(sotto *s, const char *parent, const char *name) { if (!has_music(s, parent, name)) so_folder_erase(parent, name); }
static void mark(const char *parent, const char *name) { // marks a folder that this library has used, so that it may be erased
    char *folder = so_join(parent, name);
    if (folder) so_folder_mark(folder);
    so_free(folder);
}
void so_account_delete(sotto *s, const char *name, bool used) { // deletes an account that is not open. used: it was open until now
    if (used) { // the mark could not be written earlier if the disk was full
        mark(s->data_folder, name);
        mark(s->cache_folder, name);
    }
    so_enter(s);
    so_set_setting(s, 'w', name, NULL, 0);
    so_set_setting(s, 'h', name, NULL, 0);
    so_forget_settings(s, 'k', name);
    so_forget_settings(s, 'd', name);
    so_leave(s);
    // All pictures go: they do not say which account they belong to, and they can be made again.
    if (s->pictures) so_pictures_clear(s->pictures); else if (s->cache) so_cache_clear(s->cache);
    erase(s, s->cache_folder, name);
    erase(s, s->data_folder, name); // last: while it exists, the next start finishes the deletion
}
// Signing out happens in one step. The name of each folder of the account is saved with the letter "o", together with
// the new source and without the account. From then on the folders are deleted, at the next start if need be. The saved
// names are only compared with folders that were found: a setting never decides alone what is deleted.
static bool is_out(sotto *s, const char *name) {
    so_enter(s);
    char key[] = { 'i', 'n', (char)('0' + account_type(name)), 0 };
    const char *known = so_get_setting(s, 's', key, NULL);
    // If both are set, memory ran out while signing out, and that will be tried again.
    bool out = so_get_setting(s, 'o', name, NULL) && !(known && !strcmp(known, name));
    so_leave(s);
    return out;
}
static void drop_found(so_found all[2]) { for (u32 i = 0; i < 2; i++) { so_free(all[i].name); all[i] = (so_found){ 0 }; } }
static void accounts_in(sotto *s, so_found all[2]) { // all: empty, or the result of an earlier call
    drop_found(all);
    so_system_files.list(NULL, s->data_folder, found_folder, &all[0]);
    so_system_files.list(NULL, s->cache_folder, found_folder, &all[1]);
}
static bool found(const so_found all[2], const char *name) {
    for (u32 i = 0; i < 2; i++) for (u32 k = 0; k < all[i].count; k++) if (!strcmp(all[i].name[k], name)) return true;
    return all[0].more || all[1].more;
}
static void delete_signed_out(sotto *s) { // deletes all signed-out accounts that are not open; an open one is deleted when it is closed
    so_found all[2] = { 0 };
    accounts_in(s, all);
    for (u32 i = 0; i < 2; i++) for (u32 k = 0; k < all[i].count; k++)
        if (is_out(s, all[i].name[k]) && !is_open(s, all[i].name[k])) so_account_delete(s, all[i].name[k], false);
    accounts_in(s, all);
    so_enter(s);
    for (so_setting *t = s->settings, *next; t; t = next) {
        next = t->next;
        if (t->key[0] == 'o' && !found(all, t->key + 1)) so_set_setting(s, 'o', t->key + 1, NULL, 0);
    }
    so_leave(s);
    drop_found(all);
}
// Before a place is open. Finishes what was interrupted: folders that were deleted in part, and accounts that were
// signed out.
void so_forget_rest(sotto *s) {
    const char *parent[] = { s->data_folder, s->cache_folder };
    so_found all[2] = { 0 };
    accounts_in(s, all);
    // Only folders called "gone-..." are no account by name: they were partly deleted.
    for (u32 i = 0; i < 2; i++) for (u32 k = 0; k < all[i].count; k++) if (!account_type(all[i].name[k])) erase(s, parent[i], all[i].name[k]);
    for (u32 type = SO_FIRST_SERVICE; so_service_of(type); type++) {
        so_enter(s);
        bool out = false;
        for (const so_setting *t = s->settings; t && !out; t = t->next) out = t->key[0] == 'o' && account_type(t->key + 1) == type;
        out = out && !so_place_known(s, type);
        so_leave(s);
        if (out) set_secret(s, type, NULL);
    }
    drop_found(all);
    delete_signed_out(s);
}
void so_tidy(sotto *s) {
    so_found all[2] = { 0 };
    so_enter(s);
    bool server = s->place->type > SOTTO_SOURCE_LOCAL; // while local files are the source, the last server keeps its cache
    so_leave(s);
    char *a = server ? so_file_real(s->cache_folder) : NULL, *b = server ? so_file_real(s->data_folder) : NULL;
    // If both are the same folder, the libraries are in it too.
    if (a && b && strcmp(a, b)) so_system_files.list(NULL, s->cache_folder, found_folder, all);
    so_free(a);
    so_free(b);
    for (u32 i = 0; i < all->count; i++) if (!is_open(s, all->name[i])) erase(s, s->cache_folder, all->name[i]);
    drop_found(all);
}

// ---- Signing in and out ----
// With the lock: the sign-in was cancelled, or another one was asked for. It ends in the next turn.
static bool taken_back(const sotto *s) { return s->sign_in_stop || s->sign_in_start; }
static void sign_in_code(void *user, const char *code, const char *link) {
    sotto *s = user;
    so_enter(s);
    if (taken_back(s)) { so_leave(s); return; }
    const char *c = so_pool_intern(s->pool, so_str_of(code)), *l = so_pool_intern(s->pool, so_str_of(link));
    s->sign_in_state.code = c ? c : "";
    s->sign_in_state.link = l ? l : "";
    so_emit(s, SOTTO_EVENT_SIGN_IN, SOTTO_NOTHING, 0, 0);
    so_leave(s);
}
static void sign_in_over(sotto *s, i32 problem) {
    so_enter(s);
    if (s->sign_in_start) { so_leave(s); return; } // another sign-in was asked for, and the app now sees the state of that one
    s->sign_in_state = (sotto_sign_in_state){ s->sign_in_state.type, 0, problem, "", "" };
    so_emit(s, SOTTO_EVENT_SIGN_IN, SOTTO_NOTHING, 0, 0);
    so_leave(s);
}
static bool sign_out_begin(sotto *s, u32 type);
static void sign_out_end(sotto *s, u32 type);
static void signed_in(void *user, i32 problem, const so_login *login) {
    sotto *s = user;
    char *text = NULL;
    if (!problem) problem = so_login_write(login, &text);
    so_enter(s);
    bool back = taken_back(s), out = !problem && s->sign_out & 1u << login->type;
    s->chosen = SOTTO_SOURCE_NONE;
    so_leave(s);
    if (back) { so_forget_text(text); return; }
    // The sign-out was asked for before this sign-in.
    if (out && !sign_out_begin(s, login->type)) problem = SOTTO_NO_MEMORY; else if (out) sign_out_end(s, login->type);
    if (!problem && !set_known(s, login, login->type)) problem = SOTTO_NO_MEMORY;
    if (!problem) {
        set_secret(s, login->type, text);
        so_enter(s);
        if (!s->chosen || s->chosen == login->type) { // unless the app chose another source while this was saved
            s->want_type = login->type;
            s->want_switch = true;
            so_poke(s, DO_SWITCH);
        }
        so_leave(s);
    }
    so_forget_text(text);
    sign_in_over(s, problem);
    so_enter(s);
    s->sign_in_stop = true; // so_sign_in_turn frees the sign-in in the next turn
    so_poke(s, DO_SIGN_IN);
    so_leave(s);
}
void so_sign_in_stop(sotto *s) {
    so_sign_in_free(s->sign_in);
    s->sign_in = NULL;
    so_free(s->sign_in_wanted.address);
    so_free(s->sign_in_wanted.user);
    so_forget_text(s->sign_in_wanted.password);
    memset(&s->sign_in_wanted, 0, sizeof s->sign_in_wanted);
}
void so_sign_in_turn(sotto *s) {
    so_enter(s);
    bool start = s->sign_in_start, stop = s->sign_in_stop || start;
    s->sign_in_start = s->sign_in_stop = false;
    u32 type = s->sign_in_wanted.type;
    char *address = s->sign_in_wanted.address, *user = s->sign_in_wanted.user, *password = s->sign_in_wanted.password;
    if (start) memset(&s->sign_in_wanted, 0, sizeof s->sign_in_wanted);
    so_leave(s);
    if (stop && s->sign_in) { so_sign_in_free(s->sign_in); s->sign_in = NULL; }
    if (!start) return;
    if (!so_need_net(s)) sign_in_over(s, SOTTO_NOT_SUPPORTED);
    else {
        s->sign_in = so_sign_in_new(s->net, type, address, user, password, s->device_name, s->device_id, sign_in_code, signed_in, s);
        if (!s->sign_in) sign_in_over(s, SOTTO_NO_MEMORY);
    }
    so_free(address);
    so_free(user);
    so_forget_text(password);
}
static bool sign_out_begin(sotto *s, u32 type) { // false: no memory
    so_found all[2] = { 0 };
    accounts_in(s, all);
    bool ok = !all[0].more && !all[1].more;
    so_enter(s);
    for (u32 i = 0; i < 2; i++)
        for (u32 k = 0; k < all[i].count; k++)
            if (account_type(all[i].name[k]) == type) ok &= so_set_setting(s, 'o', all[i].name[k], "1", 1);
    if (s->place->type == type) ok &= so_set_setting(s, 's', "source", "0", 1);
    char key[] = { 'i', 'n', (char)('0' + type), 0 };
    ok = ok && so_set_setting(s, 's', key, NULL, 0);
    if (ok) s->sign_out_begun |= 1u << type;
    so_leave(s);
    drop_found(all);
    if (!ok) return false;
    so_save_settings(s);
    set_secret(s, type, NULL);
    return true;
}
static void sign_out_end(sotto *s, u32 type) {
    so_enter(s);
    s->sign_out &= ~(1u << type);
    s->sign_out_begun &= ~(1u << type);
    for (so_place *p = s->old; p; p = p->next) if (p->type == type) p->forget = true;
    if (!s->sign_out) s->sign_out_until = 0;
    if (s->place->type == type) {
        s->place->forget = true;
        if (!s->want_switch || s->want_type == type) s->want_type = SOTTO_SOURCE_NONE; // unless another source was asked for since
        s->want_switch = true;
        so_poke(s, DO_SWITCH);
    }
    so_leave(s);
    delete_signed_out(s);
}
// Changes that were not sent yet go out first if there is a connection. This takes a few seconds at most, and is
// skipped when the app closes.
void so_sign_out_turn(sotto *s, bool closing) {
    for (u32 type = SO_FIRST_SERVICE; so_service_of(type); type++) {
        so_enter(s);
        bool asked = s->sign_out & 1u << type, here = asked && s->place->type == type, begun = s->sign_out_begun & 1u << type;
        so_place *p = here && !closing && s->place->connected ? so_hold(s) : NULL;
        if (p && !begun) s->sign_out_until = so_now() + 3000;
        so_leave(s);
        if (!asked) continue;
        if (!begun && !sign_out_begin(s, type)) { // try again soon
            if (p) so_drop(p);
            so_enter(s);
            s->sign_out_until = so_now() + 1000;
            so_leave(s);
            continue;
        }
        bool wait = false;
        if (p) {
            so_send_changes(s, p);
            so_save_waiting(s, p);
            so_enter(s);
            wait = p->waits && so_now() < s->sign_out_until;
            so_leave(s);
            so_drop(p);
        }
        if (wait) continue;
        sign_out_end(s, type);
    }
}
