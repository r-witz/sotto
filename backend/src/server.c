// The sync with a music server, and what all protocols share: requests with JSON answers, reading entries, logins and
// the table of services. Sending changes is in server_send.c, signing in in server_sign_in.c.
#include "server_own.h"
#include <stdio.h>
#include <stdlib.h>

#if defined(SO_TEST)
u32 so_test_page = 500;
#endif

// ---- Requests ----
static void free_op(so_op *op) { so_json_rows_free(&op->rows); so_keys_free(&op->keys); so_free(op->arg); so_free(op); }

static void unlink_op(so_op *op) { for (so_op **p = &op->all->first; *p; p = &(*p)->next) if (*p == op) { *p = op->next; return; } }

static void on_row(void *user, so_str array, so_json *j) {
    so_op *op = user;
    if (op->dead) return;
    op->seen++;
    op->row(op, array, j);
}

static bool on_part(void *user, i32 status, const char *const *headers, const void *bytes, size_t size) {
    so_op *op = user;
    (void)status; (void)headers;
    op->busy = true;
    bool good = so_json_feed(&op->rows, bytes, size);
    op->busy = false;
    if (!op->dead) return good;
    free_op(op);
    return false;
}

static void on_done(void *user, const so_answer *a) {
    so_op *op = user;
    so_answer strange = *a;
    unlink_op(op);
    // An answer that is not from the server itself says nothing about this track or playlist.
    if ((a->problem == SOTTO_NOT_FOUND || a->problem == SOTTO_NOT_ALLOWED) && !so_from_server(a)) {
        strange.problem = SOTTO_SERVER;
        a = &strange;
    }
    so_json rest = op->names ? so_json_open(op->rows.rest, op->rows.rest_size) : so_json_open(a->body, a->size), look = rest;
    i32 problem = a->problem;
    // The answer is something else, an HTML page say.
    if (problem == SOTTO_OK && rest.at < rest.end) { so_json_skip(&look); if (!so_json_done(&look)) problem = SOTTO_SERVER; }
    if (op->rows.bad || op->rows.inside) problem = problem ? problem : SOTTO_SERVER;
    op->end(op, problem, &rest, a);
    free_op(op);
}

bool so_op_go(so_ops *all, const so_op *how, const char *method, char *url, char *body, const char *type) {
    so_op *op = url ? so_alloc(1, sizeof *op) : NULL;
    if (op) {
        *op = *how;
        op->all = all;
        op->since = so_now();
        op->rows = (so_json_rows){ .names = how->names, .each = on_row, .user = op };
        const char *headers[32] = { NULL };
        u32 n = 0;
        for (; all->headers && all->headers[n] && n < 28; n++) headers[n] = all->headers[n];
        if (type) { headers[n++] = "Content-Type"; headers[n] = type; }
        op->next = all->first;
        all->first = op;
        op->request = so_net_ask(all->net,
            &(so_ask){ .method = method,
                .url = url,
                .headers = headers,
                .body = body,
                .size = body ? strlen(body) : 0,
                .again = !how->once && !how->fresh,
                .once = how->quick || how->fresh,
                .patience = how->quick ? 10000 : 0,
                .part = how->names ? on_part : NULL,
                .done = on_done,
                .user = op });
        if (!op->request) { unlink_op(op); so_free(op); op = NULL; }
    }
    so_forget_text(url);
    so_forget_text(body);
    return op != NULL;
}

void so_ops_cancel(so_ops *all) {
    for (so_op *op; (op = all->first);) {
        all->first = op->next;
        so_net_cancel(all->net, op->request);
        op->dead = true;
        if (!op->busy) free_op(op);
    }
}

// ---- Reading ----
so_item so_item_new(void) {
    return (so_item){ .t = { .plays = -1, .liked = -1, .track_gain = __builtin_nanf(""), .track_peak = __builtin_nanf(""), .album_gain = __builtin_nanf(""),
        .album_peak = __builtin_nanf("") } };
}

static so_str item_text(so_json *j, so_room *room) {
    so_str s = so_json_string(j, room->at, room->left);
    if (s.at == room->at) { room->at += s.size; room->left -= s.size; }
    return s;
}

so_str so_read_names(so_json *j, so_room *room, so_str key) {
    char *from = room->at;
    so_str k;
    if (so_json_array(j)) while (so_json_item(j)) {
        char *before = room->at;
        if (before > from && room->left) { *room->at++ = '\x1f'; room->left--; }
        so_str s = SO_STR("");
        if (so_json_peek(j) != SO_JSON_OBJECT) s = so_json_string(j, room->at, room->left);
        else if (so_json_object(j)) while (so_json_key(j, &k)) {
            if (so_str_same(k, key)) s = so_json_string(j, room->at, room->left); else so_json_skip(j);
        }
        size_t n = SO_MIN((size_t)s.size, room->left);
        if (n) memmove(room->at, s.at, n);
        if (n) { room->at += n; room->left -= n; } else { room->left += (size_t)(room->at - before); room->at = before; }
    }
    return (so_str){ from, (u32)(room->at - from) };
}
so_str so_first_of(so_str names) {
    const char *end = names.size ? memchr(names.at, '\x1f', names.size) : NULL;
    return end ? (so_str){ names.at, (u32)(end - names.at) } : names;
}

i64 so_read_date(so_str t) {
    // 2026-12-24T08:16:56.758Z, with any fraction, and Z, +01:00 or nothing for UTC
    static const u8 at[] = { 0, 5, 8, 11, 14, 17 }, digits[] = { 4, 2, 2, 2, 2, 2 };
    i64 v[6] = { 0 };
    if (t.size < 10 || t.at[4] != '-' || t.at[7] != '-') return 0;
    for (u32 i = 0; i < 6; i++) for (u32 k = 0; k < digits[i] && t.size >= (i < 3 ? 10u : 19u); k++) {
        char c = t.at[at[i] + k];
        if (c < '0' || c > '9') return 0;
        v[i] = v[i] * 10 + (c - '0');
    }
    if (v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 || v[0] < 1900) return 0;
    i64 zone = 0;
    u32 p = 19;
    while (p < t.size && (t.at[p] == '.' || (t.at[p] >= '0' && t.at[p] <= '9'))) p++;
    if (t.size - p >= 6 && t.size > p && (t.at[p] == '+' || t.at[p] == '-')) {
        zone = ((t.at[p + 1] - '0') * 10 + t.at[p + 2] - '0') * 3600 + ((t.at[p + 4] - '0') * 10 + t.at[p + 5] - '0') * 60;
        if (t.at[p] == '-') zone = -zone;
    }
    // Counts years from 1 March, so that the leap day comes last.
    i64 y = v[1] <= 2 ? v[0] - 1 : v[0], era = y / 400, of_era = y - era * 400, day = (153 * (v[1] + (v[1] > 2 ? -3 : 9)) + 2) / 5 + v[2] - 1;
    return (era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + day - 719468) * 86400 + v[3] * 3600 + v[4] * 60 + v[5] - zone;
}

void so_read(so_json *j, const so_field *fields, u32 count, void *to, so_room *room) {
    so_str key;
    if (so_json_object(j)) while (so_json_key(j, &key)) {
        const so_field *f = fields, *end = fields + count;
        while (f < end && !(f->name.size == key.size && f->name.at[0] == key.at[0] && !memcmp(f->name.at, key.at, key.size))) f++;
        if (f == end) { so_json_skip(j); continue; }
        void *at = (char *)to + f->at;
        switch (f->how) {
        case SO_TEXT: *(so_str *)at = item_text(j, room); break;
        case SO_INT: { i64 n = so_json_int(j); *(u32 *)at = n < 0 || n > UINT32_MAX ? 0 : (u32)n; break; }
        case SO_LONG: *(i64 *)at = so_json_int(j); break;
        case SO_SECONDS: { double d = so_json_number(j) * 1000; *(u32 *)at = d > 0 && d < 4e9 ? (u32)d : 0; break; }
        case SO_TICKS: { i64 n = so_json_int(j) / 10000; *(u32 *)at = n < 0 || n > UINT32_MAX ? 0 : (u32)n; break; }
        case SO_FLOAT: if (so_json_peek(j) == SO_JSON_NUMBER) *(float *)at = (float)so_json_number(j); else so_json_skip(j); break;
        case SO_DATE: { char t[40]; *(i64 *)at = so_read_date(so_json_string(j, t, sizeof t)); break; }
        case SO_THERE: if (so_json_peek(j) == SO_JSON_STRING) *(i32 *)at = item_text(j, room).size > 0; else so_json_skip(j); break;
        case SO_YES: *(i32 *)at = so_json_bool(j); break;
        case SO_INTO: f->into(at, j, room); break;
        }
    }
}

// Finds the codec from its name or from the end of a file name. All other numbers of f must be set already.
void so_codec(sotto_format *f, so_str name) {
    static const struct { const char *start; u8 codec, lossless; } codecs[] = {
        { "flac", SOTTO_CODEC_FLAC, 1 }, { "alac", SOTTO_CODEC_ALAC, 1 }, { "mp3", SOTTO_CODEC_MP3, 0 }, { "mp4", SOTTO_CODEC_AAC, 0 },
            { "m4", SOTTO_CODEC_AAC, 0 }, { "aac", SOTTO_CODEC_AAC, 0 },
        { "opus", SOTTO_CODEC_OPUS, 0 }, { "og", SOTTO_CODEC_VORBIS, 0 }, { "vorbis", SOTTO_CODEC_VORBIS, 0 }, { "wav", SOTTO_CODEC_PCM, 1 },
            { "pcm", SOTTO_CODEC_PCM, 1 }, { "aif", SOTTO_CODEC_PCM, 1 },
        { "wv", SOTTO_CODEC_WAVPACK, 1 }, { "ape", SOTTO_CODEC_APE, 1 }, { "ds", SOTTO_CODEC_DSD, 1 }, { "dff", SOTTO_CODEC_DSD, 1 },
            { "wm", SOTTO_CODEC_WMA, 0 },
    };
    f->codec = name.size ? SOTTO_CODEC_OTHER : SOTTO_CODEC_UNKNOWN;
    for (u32 i = 0; i < SO_LEN(codecs); i++) {
        if (name.size < strlen(codecs[i].start) || memcmp(name.at, codecs[i].start, strlen(codecs[i].start))) continue;
        f->codec = codecs[i].codec;
        f->lossless = codecs[i].lossless;
        break;
    }
    if (so_str_same(name, SO_STR("wavpack"))) f->codec = SOTTO_CODEC_WAVPACK;
    if (f->codec == SOTTO_CODEC_AAC && f->bits && f->kbps > 400) { f->codec = SOTTO_CODEC_ALAC; f->lossless = true; } // AAC and ALAC are both in .m4a
    if (!f->lossless) f->bits = 0;
}

bool so_keys_add(so_keys *k, so_str key) {
    if (!k->pool) k->pool = so_pool_new();
    const char *at = k->pool ? so_pool_add(k->pool, key) : NULL;
    if (!at || !so_reserve(&k->at, &k->room, (u64)k->count + 1)) { k->bad = true; return false; }
    k->at[k->count++] = at;
    return true;
}
void so_keys_free(so_keys *k) { so_pool_free(k->pool); so_free(k->at); *k = (so_keys){ 0 }; }

bool so_set(char **to, so_str text) {
    char *t = so_resize(NULL, (size_t)text.size + 1, 1);
    if (!t) return false;
    if (text.size) memcpy(t, text.at, text.size);
    t[text.size] = 0;
    so_forget_text(*to);
    *to = t;
    return true;
}

void so_lrc_line(so_line *l, i64 ms, so_str text) {
    char t[32];
    ms = SO_MIN(ms, 5999990);
    if (ms >= 0) so_line_str(l, (so_str){ t, (u32)snprintf(t, sizeof t, "[%02d:%02d.%02d]", (int)(ms / 60000), (int)(ms / 1000 % 60), (int)(ms / 10 % 100)) });
    for (u32 i = 0; i < text.size; i++) so_line_str(l, text.at[i] == '\n' || text.at[i] == '\r' ? SO_STR(" ") : (so_str){ text.at + i, 1 });
    so_line_add(l, "\n");
}

// ---- Login ----
#define LOGIN_TEXTS(X) X(address) X(user) X(token) X(user_id) X(name) X(device_id) X(section) X(server) X(others) X(device)

void so_login_free(so_login *g) {
    #define X(name) so_forget_text(g->name);
    LOGIN_TEXTS(X)
    #undef X
    *g = (so_login){ 0 };
}

static bool copy_login(const so_login *from, so_login *to) {
    *to = (so_login){ .type = from->type };
    bool good = true;
    #define X(name) good = good && so_set(&to->name, so_str_of(from->name));
    LOGIN_TEXTS(X)
    #undef X
    if (!good) so_login_free(to);
    return good;
}

i32 so_login_write(const so_login *g, char **out) {
    so_line l = { 0 };
    so_line_add(&l, "{\"type\":");
    so_line_int(&l, g->type);
    #define X(name) so_line_add(&l, ",\"" #name "\":"); so_line_json(&l, so_str_of(g->name));
    LOGIN_TEXTS(X)
    #undef X
    so_line_add(&l, "}");
    *out = so_line_take(&l);
    return *out ? SOTTO_OK : SOTTO_NO_MEMORY;
}

i32 so_login_read(const char *text, so_login *out) {
    so_json j = so_json_open(text, strlen(text));
    size_t size = strlen(text) + 1;
    char *room = so_resize(NULL, size, 1);
    so_str key;
    *out = (so_login){ 0 };
    bool good = room;
    #define X(name) good = good && so_set(&out->name, SO_STR(""));
    LOGIN_TEXTS(X)
    #undef X
    if (good && so_json_object(&j)) while (so_json_key(&j, &key)) {
        if (so_str_same(key, SO_STR("type"))) out->type = (u32)so_json_int(&j);
        #define X(name) else if (so_str_same(key, SO_STR(#name))) good = good && so_set(&out->name, so_json_string(&j, room, size));
        LOGIN_TEXTS(X)
        #undef X
        else so_json_skip(&j);
    }
    so_free(room);
    bool right = so_json_done(&j) && so_service_of(out->type) && *out->address;
    if (good && right) return SOTTO_OK;
    so_login_free(out);
    return good ? SOTTO_BAD_FILE : SOTTO_NO_MEMORY;
}

// ---- What the last sync saw ----
static void free_playlists(so_playlists *p) { so_pool_free(p->pool); so_free(p->at); *p = (so_playlists){ 0 }; }
static void free_mark(so_mark *m) { so_free(m->library); free_playlists(&m->playlists); *m = (so_mark){ 0 }; }

bool so_add_playlist(so_playlists *p, so_str key, so_str title, so_str changed, so_str base, bool can_edit) {
    if (!p->pool && !(p->pool = so_pool_new())) return false;
    so_playlist_of o = { so_pool_add(p->pool, key), so_pool_add(p->pool, title), so_pool_add(p->pool, changed), so_pool_add(p->pool, base), can_edit, false,
        false };
    if (!o.key || !o.title || !o.changed || !o.base || !so_reserve(&p->at, &p->room, (u64)p->count + 1)) return false;
    p->at[p->count++] = o;
    return true;
}

so_playlist_of *so_find_playlist(so_playlists *p, const char *key) {
    for (u32 i = 0; i < p->count; i++) if (!strcmp(p->at[i].key, key)) return &p->at[i];
    return NULL;
}

static void read_mark(so_mark *m, const char *text) {
    free_mark(m);
    if (!text || !*text) return;
    so_json j = so_json_open(text, strlen(text));
    so_str key;
    size_t size = strlen(text) + 1;
    char *room = so_resize(NULL, size, 1);
    bool good = room;
    i64 version = 0;
    if (good && so_json_object(&j)) while (so_json_key(&j, &key)) {
        if (so_str_same(key, SO_STR("v"))) version = so_json_int(&j);
        else if (so_str_same(key, SO_STR("library"))) good = good && so_set(&m->library, so_json_string(&j, room, size));
        else if (so_str_same(key, SO_STR("likes"))) m->likes = (u64)so_json_int(&j);
        else if (so_str_same(key, SO_STR("tracks"))) m->tracks = (u32)so_json_int(&j);
        else if (so_str_same(key, SO_STR("playlists")) && so_json_array(&j)) while (so_json_item(&j)) { // [key, changed, base]
            so_str part[3] = { { "", 0 }, { "", 0 }, { "", 0 } };
            so_room left = { room, size };
            u32 n = 0;
            if (so_json_array(&j)) while (so_json_item(&j)) { if (n < 3) part[n++] = item_text(&j, &left); else so_json_skip(&j); }
            good = good && so_add_playlist(&m->playlists, part[0], SO_STR(""), part[1], part[2], true);
        }
        else so_json_skip(&j);
    }
    so_free(room);
    if (!good || !so_json_done(&j) || version != 1 || !m->library) free_mark(m); // without a mark, everything is read again
}

const char *so_server_mark(so_server *v) {
    so_line l = { 0 };
    const so_mark *m = &v->mark;
    so_free(v->mark_text);
    v->mark_text = NULL;
    if (!m->library) return "";
    so_line_add(&l, "{\"v\":1,\"library\":");
    so_line_json(&l, so_str_of(m->library));
    so_line_add(&l, ",\"likes\":");
    so_line_int(&l, (i64)m->likes);
    so_line_add(&l, ",\"tracks\":");
    so_line_int(&l, m->tracks);
    so_line_add(&l, ",\"playlists\":[");
    for (u32 i = 0; i < m->playlists.count; i++) {
        const so_playlist_of *p = &m->playlists.at[i];
        so_line_add(&l, i ? ",[" : "[");
        so_line_json(&l, so_str_of(p->key));
        so_line_add(&l, ",");
        so_line_json(&l, so_str_of(p->changed));
        so_line_add(&l, ",\"");
        so_line_add(&l, p->base);
        so_line_add(&l, "\"]");
    }
    so_line_add(&l, "]}");
    v->mark_text = so_line_take(&l);
    return v->mark_text ? v->mark_text : "";
}

// A sync starts with a check: a few small requests that tell whether anything has changed. If the tracks have, it then
// reads the albums and the tracks, and checks again, as pages may have shifted meanwhile. The playlists come last.
static void clear_albums(so_sync *s) {
    so_pool_free(s->pool);
    so_free(s->albums);
    so_free(s->slots);
    s->pool = NULL; s->albums = NULL; s->slots = NULL;
    s->album_count = s->album_room = s->slot_mask = 0;
}

static void clear_check(so_sync *s) {
    so_free(s->library);
    s->library = NULL;
    s->tracks = 0;
    s->scanning = false;
    for (u32 i = 0; i < 2; i++) so_keys_free(&s->liked[i]);
    free_playlists(&s->playlists);
}

void so_server_cancel(so_server *v) {
    so_ops_cancel(&v->sync_ops);
    clear_albums(&v->sync);
    clear_check(&v->sync);
    so_free(v->sync.before);
    v->sync = (so_sync){ 0 };
    so_pending_forget(v);
}

static void end_sync(so_server *v, i32 problem) { // v may be gone afterwards
    so_server_cancel(v);
    v->env.end(v->env.user, problem);
}

static u32 album_slot(const so_sync *s, so_str key) { // the slot of the album, or the free one where it belongs
    u32 i = (u32)so_hash(key.at, key.size, 1) & s->slot_mask;
    while (s->slots[i] && !so_str_same(so_str_of(s->albums[s->slots[i] - 1].key), key)) i = (i + 1) & s->slot_mask;
    return i;
}

static bool add_album(so_sync *s, const so_track_in *t) {
    if (!s->pool && !(s->pool = so_pool_new())) return false;
    #define KEEP(text) so_pool_intern(s->pool, text)
    so_album_of a = { KEEP(t->key), KEEP(t->label), KEEP(t->sort_album), KEEP(t->mb_album), KEEP(t->cover), KEEP(t->genre), t->added, t->liked, t->discs,
        t->compilation };
    if (!a.key || !a.label || !a.sort || !a.mb || !a.cover || !a.genre || !so_reserve(&s->albums, &s->album_room, (u64)s->album_count + 1)) return false;
    if (!s->slots || (u64)s->album_count * 4 >= (u64)s->slot_mask * 3) {
        u32 mask = s->slots ? s->slot_mask * 2 + 1 : 255, *slots = so_alloc((size_t)mask + 1, sizeof *slots);
        if (!slots) return false;
        so_free(s->slots);
        s->slots = slots;
        s->slot_mask = mask;
        for (u32 k = 0; k < s->album_count; k++) slots[album_slot(s, so_str_of(s->albums[k].key))] = k + 1;
    }
    s->albums[s->album_count++] = a;
    s->slots[album_slot(s, t->key)] = s->album_count;
    return true;
}
void so_sync_album(so_server *v, const so_item *i) {
    so_sync *s = &v->sync;
    const so_track_in *t = &i->t;
    if (!t->key.size || (s->slots && s->slots[album_slot(s, t->key)])) return;
    s->poor |= !add_album(s, t);
}

void so_sync_track(so_op *op, so_item *i) {
    so_server *v = op->owner;
    so_track_in *t = &i->t;
    if (!t->key.size) return;
    u32 slot = v->sync.slots ? v->sync.slots[album_slot(&v->sync, t->album_key)] : 0;
    if (slot) {
        const so_album_of *a = &v->sync.albums[slot - 1];
        if (!t->label.size) t->label = so_str_of(a->label);
        if (!t->sort_album.size) t->sort_album = so_str_of(a->sort);
        if (!t->mb_album.size) t->mb_album = so_str_of(a->mb);
        if (!t->genre.size) t->genre = so_str_of(a->genre);
        if (*a->cover) t->cover = so_str_of(a->cover);
        t->discs = a->discs;
        t->compilation = a->compilation;
    }
    t->liked = so_pending_like(v, SOTTO_TRACK, t->key, t->liked);
    v->env.tracks(v->env.user, t, 1);
}

void so_sync_playlist(so_op *op, const so_item *i) {
    so_server *v = op->owner;
    if (op->all == &v->ops) { // look whether the new playlist is there already
        if (i->t.key.size && so_str_same(i->t.title, so_str_of(v->todo->asked))) so_keys_add(&v->found, i->t.key);
        return;
    }
    so_line l = { 0 };
    so_line_str(&l, i->changed);
    so_line_add(&l, "|");
    so_line_int(&l, i->count);
    char *changed = so_line_take(&l);
    v->sync.poor |= !changed || (i->t.key.size && !so_add_playlist(&v->sync.playlists, i->t.key, i->t.title, so_str_of(changed), SO_STR(""), !i->fixed));
    so_free(changed);
}

void so_sync_library(so_server *v, so_str text, u32 tracks) {
    so_set(&v->sync.library, text);
    v->sync.tracks = tracks;
}

static u64 hash_likes(const so_sync *s) { // does not depend on the order. Never 0, which means unknown
    u64 sum = 2;
    for (u32 k = 0; k < 2; k++) for (u32 i = 0; i < s->liked[k].count; i++) sum += so_hash(s->liked[k].at[i], strlen(s->liked[k].at[i]), k + 7);
    return SO_MAX(sum >> 8, 1); // at most 17 digits: so_json_int reads no more than 18
}

// The library as it was when the tracks were last read.
const char *so_sync_known(const so_server *v) { return v->sync.begun ? v->sync.before : v->mark.library ? v->mark.library : ""; }

static void open_step(so_sync *s, so_step step) {
    s->step = step;
    s->next = s->total = 0;
    s->more = true;
    // One page at first, to see how fast the server is.
    s->window = step == SO_STEP_CHECK ? 0 : step == SO_STEP_PLAYLISTS || step == SO_STEP_ONE_BY_ONE ? 2 : 1;
    s->page = SO_PAGE;
    if (step == SO_STEP_ALBUMS || step == SO_STEP_TRACKS) s->seen = 0;
    if (step == SO_STEP_ALBUMS) clear_albums(s);
}

static void start_check(so_server *v) { // go_on follows when the answers are here
    open_step(&v->sync, SO_STEP_CHECK);
    clear_check(&v->sync);
    v->sync.more = false;
    if (!v->how->check(v)) end_sync(v, SOTTO_NO_MEMORY);
}

// Everything was read. Reports what is not part of the tracks, and makes the new mark.
static void finish(so_server *v) {
    so_sync *s = &v->sync;
    const so_server_env *env = &v->env;
    u64 likes = hash_likes(s);
    s->poor |= !so_pending_lists(v, &s->playlists);
    u32 room = SO_MAX(SO_MAX(s->liked[0].count, s->liked[1].count), s->playlists.count);
    bool ours = false; // likes from here: the server may have answered before it knew them
    for (u32 k = 0; k < 2; k++) for (const so_todo *t = k ? v->todo : v->sent; t; t = t->next) { room++; ours |= t->what == SO_DO_LIKE; }
    so_str *keys = so_alloc(room, sizeof *keys);
    // The server has suddenly no tracks, perhaps because it lost its music folder: keep what is known.
    i32 problem = !keys || s->poor ? SOTTO_NO_MEMORY : s->all && !s->seen && v->mark.tracks ? SOTTO_SERVER : s->unsure ? SO_SYNC_AGAIN : SOTTO_OK;
    if (problem < 0) { so_free(keys); end_sync(v, problem); return; }
    for (u32 i = 0; i < s->album_count; i++) {
        so_str key = so_str_of(s->albums[i].key);
        env->album(env->user, key, so_pending_like(v, SOTTO_ALBUM, key, s->albums[i].liked), s->albums[i].added);
    }
    bool tell = env->likes && (likes != v->mark.likes || s->seen); // a track may have been read just before its like changed
    for (u32 k = 0; tell && k < 2; k++) {
        u32 kind = k ? SOTTO_ALBUM : SOTTO_TRACK, n = 0;
        for (u32 i = 0; i < s->liked[k].count; i++) { so_str key = so_str_of(s->liked[k].at[i]); if (so_pending_like(v, kind, key, 1)) keys[n++] = key; }
        // A key that is listed twice does no harm.
        for (u32 list = 0; list < 2; list++) for (const so_todo *t = list ? v->todo : v->sent; t; t = t->next)
            if (t->what == SO_DO_LIKE && t->kind == kind && so_pending_like(v, kind, so_str_of(t->key), 0)) keys[n++] = so_str_of(t->key);
        env->likes(env->user, kind, keys, n);
    }
    if (env->playlists) {
        u32 n = 0;
        for (u32 i = 0; i < s->playlists.count; i++) {
            const char *key = s->playlists.at[i].key;
            if (so_pending_playlist(v, key) != SO_DO_GONE) keys[n++] = so_str_of(key);
        }
        env->playlists(env->user, keys, n);
    }
    so_free(keys);
    free_mark(&v->mark);
    v->mark = (so_mark){ .library = s->library, .likes = ours ? 0 : likes, .tracks = s->tracks, .playlists = s->playlists };
    if (problem == SO_SYNC_AGAIN) *v->mark.library = 0; // the next sync reads everything
    s->library = NULL;
    s->playlists = (so_playlists){ 0 };
    end_sync(v, problem);
}

static bool compare_playlists(so_server *v) { // true: something is new, changed or gone
    so_playlists *now = &v->sync.playlists;
    u32 found = 0;
    bool any = false;
    for (u32 i = 0; i < now->count; i++) {
        so_playlist_of *p = &now->at[i], *old = so_find_playlist(&v->mark.playlists, p->key);
        found += old != NULL;
        p->wanted = v->sync.thorough || !old || strcmp(old->changed, p->changed);
        any |= p->wanted;
        if (p->wanted) continue;
        const char *base = so_pool_add(now->pool, so_str_of(old->base));
        if (base) p->base = base; else v->sync.poor = true;
    }
    return any || found < v->mark.playlists.count;
}

static bool checked(so_server *v) { // false: the sync is over
    so_sync *s = &v->sync;
    if (v->how->online) { end_sync(v, SOTTO_OK); return false; }
    bool lists = compare_playlists(v), likes = hash_likes(s) != v->mark.likes;
    so_step next = SO_STEP_PLAYLISTS;
    if (s->poor || s->liked[0].bad || s->liked[1].bad) { end_sync(v, SOTTO_NO_MEMORY); return false; }
    if (!s->library) { end_sync(v, SOTTO_SERVER); return false; }
    if (!s->begun) {
        const char *before = v->mark.library;
        if (s->thorough || !before || !*before || (likes && !v->env.likes)) s->all = true;
        else s->all = strcmp(before, s->library) != 0;
        if (!s->all && !likes && !lists) { end_sync(v, SOTTO_OK); return false; }
        for (u32 i = 0; s->all && !v->env.playlists && i < s->playlists.count; i++) s->playlists.at[i].wanted = true;
        s->begun = true;
        v->env.begin(v->env.user, s->all);
        if (s->all) next = SO_STEP_ALBUMS;
    } else if (strcmp(s->before, s->library)) { // the music changed while it was read
        if (s->scanning || ++s->passes == 3) s->unsure = true; else next = SO_STEP_ALBUMS;
    }
    s->unsure |= s->scanning;
    if (next == SO_STEP_ALBUMS && !so_set(&s->before, so_str_of(s->library))) { end_sync(v, SOTTO_NO_MEMORY); return false; }
    open_step(s, next);
    return true;
}

static void go_on(so_server *v) {
    so_sync *s = &v->sync;
    for (;;) {
        while (s->more && s->open < s->window) {
            if (s->step == SO_STEP_PLAYLISTS) while (s->next < s->playlists.count && !s->playlists.at[s->next].wanted) s->next++;
            if (s->step == SO_STEP_PLAYLISTS || s->step == SO_STEP_ONE_BY_ONE) {
                s->page = 1;
                s->total = s->step == SO_STEP_PLAYLISTS ? s->playlists.count : s->album_count;
            }
            if (s->next > SO_MOST_ROWS || (s->page == 1 && s->next >= s->total)) { s->more = false; break; }
            s->open++;
            if (!v->how->page(v, s->step, s->next, s->page)) { end_sync(v, SOTTO_NO_MEMORY); return; }
            s->next += s->page;
            if (s->total && s->next >= s->total) s->more = false;
        }
        if (s->open) return;
        if (s->step == SO_STEP_CHECK) { if (!checked(v)) return; }
        else if (s->step == SO_STEP_ALBUMS) open_step(s, SO_STEP_TRACKS);
        else if (s->step == SO_STEP_TRACKS && s->all && !s->seen && s->album_count && v->how->by_album) open_step(s, SO_STEP_ONE_BY_ONE);
        else if (s->step == SO_STEP_PLAYLISTS) { finish(v); return; }
        else if (s->all && !s->unsure) { start_check(v); return; } // pages may have shifted meanwhile
        else open_step(s, SO_STEP_PLAYLISTS);
    }
}

// Changes to the next address of the server, for example when a phone has left the home network.
static bool move(so_server *v) {
    so_login *g = &v->login;
    size_t n = strcspn(g->others, " ");
    if (!n || v->sync.moves > 8) return false;
    v->sync.moves++;
    so_line l = { 0 };
    so_line_add(&l, g->others + n + (g->others[n] == ' '));
    if (l.size) so_line_add(&l, " ");
    so_line_add(&l, g->address);
    char *others = so_line_take(&l);
    if (!others || !so_set(&g->address, (so_str){ g->others, (u32)n })) { so_free(others); return false; }
    so_free(g->others);
    g->others = others;
    return v->how->open(v);
}

void so_sync_ended(so_op *op, i32 problem, u32 total) {
    so_server *v = op->owner;
    so_sync *s = &v->sync;
    if (op->all == &v->ops) { so_lists_found(v, problem); return; }
    s->open--;
    // Not trusted: in this network the address may belong to another machine.
    bool away = problem == SOTTO_NO_CONNECTION || problem == SOTTO_NOT_TRUSTED;
    if (away && s->step == SO_STEP_CHECK && !s->begun && move(v)) {
        so_ops_cancel(&v->sync_ops);
        s->open = 0;
        start_check(v);
        return;
    }
    if (problem == SOTTO_NO_CONNECTION && s->step != SO_STEP_CHECK && ++s->lost < 4) { // ask for the same page again
        s->open++;
        if (!v->how->page(v, op->step, op->from, op->count)) end_sync(v, SOTTO_NO_MEMORY);
        return;
    }
    if (problem == SOTTO_NOT_FOUND && s->step == SO_STEP_PLAYLISTS) problem = SOTTO_OK; // deleted since the check
    if (problem != SOTTO_OK) { end_sync(v, problem); return; }
    v->heard++;
    if (s->step == SO_STEP_ONE_BY_ONE) s->seen += op->seen;
    if (s->step == SO_STEP_ALBUMS || s->step == SO_STEP_TRACKS) {
        u32 end = op->from + op->seen;
        s->seen += op->seen;
        if (total) s->total = total;
        bool last = !op->seen || op->seen > op->count /* all at once: it knows no pages */ || (s->total && end >= s->total) ||
            (s->step == SO_STEP_TRACKS && s->all && end == s->tracks);
        if (last || (s->total && s->next >= s->total)) s->more = false;
        if (!last && op->seen < op->count) { // the server sends fewer at a time than asked for: ask for the rest
            s->open++;
            if (!v->how->page(v, op->step, end, op->count - op->seen)) { end_sync(v, SOTTO_NO_MEMORY); return; }
        }
        bool slow = so_now() - op->since > 5000;
        s->window = slow ? 1 : 2;
        if (slow) s->page = SO_MAX(s->page / 2, 50);
        if (s->step == SO_STEP_TRACKS) v->env.progress(v->env.user, s->seen, SO_MAX(SO_MAX(s->total, s->all ? s->tracks : 0), s->seen));
    }
    go_on(v);
}

void so_server_known(so_server *v, const char *last) { read_mark(&v->mark, last); }
void so_server_sync(so_server *v, const char *last, bool thorough) {
    so_server_cancel(v);
    read_mark(&v->mark, last);
    v->sync.running = true;
    v->sync.thorough = thorough;
    v->quiet = false; // the server is in use again
    v->waits = 0; // what could not be sent, because the server has moved say, is tried again soon
    so_pending_go(v);
    start_check(v);
}

// The tracks of one playlist have arrived.
void so_sync_entries(so_server *v, u32 index, const so_keys *tracks) {
    so_playlists *all = &v->sync.playlists;
    so_playlist_of *p = &all->at[index];
    char *base = so_playlist_base(tracks);
    const char *kept = base ? so_pool_add(all->pool, so_str_of(base)) : NULL;
    so_free(base);
    if (tracks->bad || !kept) { v->sync.poor = true; return; }
    p->base = kept;
    if (so_playlist_ours(v, p, tracks)) { p->changed = ""; p->ours = true; return; }
    // What the user changed here comes first; the next sync reads the playlist again.
    if (so_pending_playlist(v, p->key) >= 0) { p->changed = ""; return; }
    so_str *keys = so_alloc(tracks->count, sizeof *keys);
    if (!keys) { v->sync.poor = true; return; }
    for (u32 i = 0; i < tracks->count; i++) keys[i] = so_str_of(tracks->at[i]);
    v->env.playlist(v->env.user, so_str_of(p->key), so_str_of(p->title), keys, tracks->count, p->can_edit);
    so_free(keys);
}

// ---- The services ----
static const so_service services[] = {
    [SOTTO_SOURCE_NAVIDROME] = { "navidrome", ":4533", so_subsonic_start, &so_subsonic },
    [SOTTO_SOURCE_JELLYFIN] = { "jellyfin", ":8096", so_jellyfin_start, &so_jellyfin },
    [SOTTO_SOURCE_PLEX] = { "plex", NULL, so_plex_start, &so_plex },
    [SOTTO_SOURCE_HIFI] = { "hifi", ":8000", so_hifi_start, &so_hifi },
};
_Static_assert(SO_LEN(services) <= 10, "the settings write the number as one digit");
const so_service *so_service_of(u32 type) { return type >= SO_FIRST_SERVICE && type < SO_LEN(services) ? &services[type] : NULL; }

// ---- One server ----
so_server *so_server_new(so_net *net, const so_login *login, const so_server_env *env) {
    const so_service *service = so_service_of(login->type);
    so_server *v = service ? so_alloc(1, sizeof *v) : NULL;
    if (!v) return NULL;
    v->net = v->ops.net = v->sync_ops.net = v->find_ops.net = net;
    v->most = SO_MOST_AT_ONCE;
    v->ops.headers = v->sync_ops.headers = v->find_ops.headers = v->headers;
    v->env = *env;
    v->how = service->how;
    if (copy_login(login, &v->login) && v->how->open(v)) return v;
    so_server_free(v);
    return NULL;
}

i32 so_server_login(so_server *v, const so_login *login) {
    const so_login old = v->login;
    so_login fresh;
    const char *headers[SO_LEN(v->headers)];
    char *held[SO_LEN(v->held)];
    if (!copy_login(login, &fresh)) return SOTTO_NO_MEMORY;
    bool same = fresh.type == old.type && (!*fresh.server || !*old.server || !strcmp(fresh.server, old.server));
    if (!same || (*fresh.user_id && *old.user_id ? strcmp(fresh.user_id, old.user_id) : strcasecmp(fresh.user, old.user))) {
        so_login_free(&fresh);
        return SOTTO_BAD_ARGUMENT;
    }
    memcpy(headers, v->headers, sizeof headers);
    memcpy(held, v->held, sizeof held);
    memset(v->held, 0, sizeof held);
    v->login = fresh;
    bool good = v->how->open(v);
    char **waste = good ? held : v->held;
    for (u32 i = 0; i < SO_LEN(held); i++) so_forget_text(waste[i]);
    if (!good) {
        memcpy(v->headers, headers, sizeof headers);
        memcpy(v->held, held, sizeof held);
        v->login = old;
        so_login_free(&fresh);
        return SOTTO_NO_MEMORY;
    }
    so_login unused = old;
    so_login_free(&unused);
    so_server_cancel(v);
    v->waits = 0;
    v->renewed = v->todo && v->todo->sending;
    so_pending_go(v);
    return SOTTO_OK;
}

void so_server_free(so_server *v) {
    if (!v) return;
    so_server_cancel(v);
    so_ops_cancel(&v->ops);
    so_ops_cancel(&v->find_ops);
    if (v->find_later) so_net_cancel(v->net, v->find_later);
    so_free(v->find);
    so_keys_free(&v->looked);
    so_pending_free(v);
    free_mark(&v->mark);
    so_free(v->mark_text);
    for (u32 i = 0; i < SO_LEN(v->held); i++) so_forget_text(v->held[i]);
    so_free(v->lyrics_at);
    so_login_free(&v->login);
    so_free(v);
}

char *so_server_track_url(so_server *v, const char *track, u32 kbps) { return v->how->track_url(v, track, kbps); }
char *so_server_cover_url(so_server *v, const char *cover, u32 side) { return v->how->cover_url(v, cover, side); }
const char *const *so_server_headers(so_server *v) { return v->headers; }
const char *const *so_server_cover_headers(so_server *v) {
    static const char *const none[] = { NULL };
    return v->how->online ? none : v->headers;
}

// ---- Servers that are searched instead of synced ----
bool so_server_online(const so_server *v) { return v->how->online; }
static void find_now(void *user) {
    so_server *v = user;
    v->find_later = 0;
    if (!v->how->find(v, v->find)) so_set(&v->find, SO_STR(""));
}
void so_server_find(so_server *v, const char *text) {
    so_str t = so_str_of(text);
    while (t.size && *t.at == ' ') { t.at++; t.size--; }
    while (t.size && t.at[t.size - 1] == ' ') t.size--;
    // The app also searches again when something was found.
    if (t.size < 2 || (v->find && so_str_same(so_str_of(v->find), t)) || !so_set(&v->find, t)) return;
    so_ops_cancel(&v->find_ops);
    if (v->find_later) so_net_cancel(v->net, v->find_later);
    v->find_later = so_net_later(v->net, 300, find_now, v); // when the user stops typing
}
void so_server_look(so_server *v, u32 kind, const char *key) {
    so_line l = { 0 };
    so_line_int(&l, kind);
    so_line_add(&l, " ");
    so_line_add(&l, key);
    char *name = so_line_take(&l);
    bool known = !name || !*key;
    for (u32 i = 0; !known && i < v->looked.count; i++) known = !strcmp(v->looked.at[i], name);
    if (known || !so_keys_add(&v->looked, so_str_of(name))) { so_free(name); return; }
    if (v->how->look(v, kind, key, name)) return;
    so_look_failed(v, name);
    so_free(name);
}
void so_look_failed(so_server *v, const char *name) {
    for (u32 i = 0; i < v->looked.count; i++) if (!strcmp(v->looked.at[i], name)) { v->looked.at[i] = v->looked.at[--v->looked.count]; return; }
}

typedef struct lyrics_ask { void (*done)(void *user, i32 problem, so_str lrc); void *user; } lyrics_ask;
void so_server_lyrics(so_server *v, const char *track, void (*done)(void *user, i32 problem, so_str lrc), void *user) {
    lyrics_ask *a = so_alloc(1, sizeof *a);
    if (a) *a = (lyrics_ask){ done, user };
    if (a && v->how->lyrics(v, track, a)) return;
    so_free(a);
    done(user, SOTTO_NO_MEMORY, SO_STR(""));
}
void so_lyrics_got(void *ask, i32 problem, so_str lrc) {
    lyrics_ask a = *(lyrics_ask *)ask;
    so_free(ask);
    a.done(a.user, problem == SOTTO_OK && !lrc.size ? SOTTO_NOT_FOUND : problem, lrc);
}
