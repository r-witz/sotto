// Sends what the user changed here to the server: in order, one request at a time. A change is kept until it has
// arrived. This file also merges a playlist that was changed on both sides.
#include "server_own.h"
#include <stdio.h>
#include <stdlib.h>

static void free_todo(so_todo *t) {
    so_free(t->key);
    so_free(t->title);
    so_free(t->base);
    so_free(t->tried);
    so_free(t->asked);
    so_keys_free(&t->tracks);
    so_free(t);
}

static void free_list(so_todo **list) { for (so_todo *t; (t = *list);) { *list = t->next; free_todo(t); } }
void so_pending_forget(so_server *v) { free_list(&v->sent); }
void so_pending_free(so_server *v) {
    if (v->later) so_net_cancel(v->net, v->later);
    v->later = 0;
    free_list(&v->todo);
    free_list(&v->sent);
    so_keys_free(&v->now_tracks);
    so_keys_free(&v->now_entries);
    so_keys_free(&v->merged);
    so_keys_free(&v->found);
}

i32 so_pending_like(const so_server *v, u32 kind, so_str key, i32 of_server) {
    for (u32 list = 0; list < 2; list++) for (const so_todo *t = list ? v->todo : v->sent; t; t = t->next)
        if (t->what == SO_DO_LIKE && t->kind == kind && so_str_same(so_str_of(t->key), key)) of_server = t->on;
    return of_server;
}

int so_pending_playlist(const so_server *v, const char *key) {
    int what = -1;
    for (u32 list = 0; list < 2; list++) for (const so_todo *t = list ? v->todo : v->sent; t; t = t->next)
        if ((t->what == SO_DO_PLAYLIST || t->what == SO_DO_GONE) && !strcmp(t->key, key)) what = (int)t->what;
    return what;
}

// ---- Two versions of a playlist ----
typedef struct mark { u32 hash, index; } mark;
static int by_hash(const void *a, const void *b) {
    const mark *x = a, *y = b;
    return x->hash != y->hash ? (x->hash > y->hash) - (x->hash < y->hash) : (x->index > y->index) - (x->index < y->index);
}

// Gives each entry a number, in the order of the list. A track that is in the list twice gets a different number the
// second time. NULL: no memory.
static u32 *numbers(const so_keys *k) {
    u32 *out = so_alloc(k->count, sizeof *out);
    mark *m = so_alloc(k->count, sizeof *m);
    for (u32 i = 0; out && m && i < k->count; i++) m[i] = (mark){ (u32)so_hash(k->at[i], strlen(k->at[i]), 3), i };
    if (out && m && k->count) qsort(m, k->count, sizeof *m, by_hash);
    for (u32 i = 0, first = 0; out && m && i < k->count; i++) {
        if (m[i].hash != m[first].hash) first = i;
        out[m[i].index] = i == first ? m[i].hash : (u32)so_hash(&(u32[]){ m[i].hash, i - first }, 8, 4);
    }
    so_free(m);
    if (!m) { so_free(out); out = NULL; }
    return out;
}

void so_keys_once(so_keys *k) { // removes entries that are in the list more than once
    u32 *n = numbers(k), count = 0;
    if (!n) return;
    for (u32 i = 0; i < k->count; i++) if (n[i] == (u32)so_hash(k->at[i], strlen(k->at[i]), 3)) k->at[count++] = k->at[i];
    k->count = count;
    so_free(n);
}

char *so_playlist_base(const so_keys *tracks) {
    u32 *n = numbers(tracks);
    char *text = n ? so_alloc((size_t)tracks->count * 8 + 1, 1) : NULL; // filled with zeros
    for (u32 i = 0; text && i < tracks->count; i++) for (u32 k = 0; k < 8; k++) text[(size_t)i * 8 + k] = "0123456789abcdef"[n[i] >> (28 - k * 4) & 15];
    so_free(n);
    return text;
}

static int by_number(const void *a, const void *b) { u32 x = *(const u32 *)a, y = *(const u32 *)b; return (x > y) - (x < y); }
static u32 *sorted(const u32 *n, u32 count) {
    u32 *s = so_alloc(count, sizeof *s);
    if (s && count) { memcpy(s, n, (size_t)count * sizeof *s); qsort(s, count, sizeof *s, by_number); }
    return s;
}
static bool is_in(const u32 *s, u32 count, u32 n) { return count && bsearch(&n, s, count, sizeof *s, by_number); }

static u32 *listed(const char *base, u32 *count) { // the numbers in a base, sorted
    *count = (u32)(strlen(base) / 8);
    u32 *n = so_alloc(*count, sizeof *n);
    for (u32 i = 0; n && i < *count; i++) { char hex[9] = { 0 }; memcpy(hex, base + (size_t)i * 8, 8); n[i] = (u32)strtoul(hex, NULL, 16); }
    if (n && *count) qsort(n, *count, sizeof *n, by_number);
    return n;
}

bool so_keys_missing(const so_keys *wanted, const so_keys *there, so_keys *out) {
    u32 *w = numbers(wanted), *t = numbers(there), *ts = t ? sorted(t, there->count) : NULL;
    bool good = w && ts;
    for (u32 i = 0; good && i < wanted->count; i++) if (!is_in(ts, there->count, w[i])) good = so_keys_add(out, so_str_of(wanted->at[i]));
    so_free(w); so_free(t); so_free(ts);
    return good;
}

// Merges two versions of a playlist, ours and theirs, that both come from base ("" if unknown).
// - What either side added is in the result, and what either side removed is not. Without a base nothing is removed.
// - The order is ours, unless only theirs has changed.
// - If a change was sent before and no answer came, theirs may already contain it. So whatever differs from base in the
//   same way as job->tried was changed by us.
// - Theirs may have a track that this library does not know, from another library of the server or a video. It is
//   missing in ours although nobody removed it, so it stays, at the end.
static bool merge(const so_server *v, const so_todo *job, const so_keys *theirs, so_keys *out) {
    const so_keys *ours = &job->tracks;
    const char *base = job->base ? job->base : "", *tried = job->tried;
    char *of_ours = so_playlist_base(ours), *of_theirs = so_playlist_base(theirs);
    bool good = of_ours && of_theirs;
    const so_keys *all = !good ? NULL : (*base && !strcmp(of_theirs, base)) || (tried && !strcmp(of_theirs, tried)) ? ours :
        *base && !tried && !strcmp(of_ours, base) ? theirs : NULL;
    so_free(of_ours);
    so_free(of_theirs);
    for (u32 i = 0; good && all && i < all->count; i++) good = so_keys_add(out, so_str_of(all->at[i]));
    if (all == theirs || !good) return good;
    u32 count, sent;
    u32 *bs = listed(base, &count), *ss = listed(tried ? tried : "", &sent), *o = numbers(ours), *t = numbers(theirs);
    u32 *os = o ? sorted(o, ours->count) : NULL, *ts = t ? sorted(t, theirs->count) : NULL;
    good = bs && ss && os && ts;
    for (u32 i = 0; good && !all && i < ours->count; i++) {
        bool by_us = job->begun || (tried && !is_in(ss, sent, o[i])); // if it is missing in theirs, that was our own request
        if (by_us || is_in(ts, theirs->count, o[i]) || !is_in(bs, count, o[i])) good = so_keys_add(out, so_str_of(ours->at[i]));
    }
    for (u32 i = 0; good && i < theirs->count; i++) {
        if (is_in(os, ours->count, t[i])) continue;
        bool known = all || is_in(bs, count, t[i]) || is_in(ss, sent, t[i]); // both sides had it before
        if (!known || (v->env.knows && !v->env.knows(v->env.user, so_str_of(theirs->at[i])))) good = so_keys_add(out, so_str_of(theirs->at[i]));
    }
    so_free(bs); so_free(ss); so_free(o); so_free(t); so_free(os); so_free(ts);
    return good;
}

bool so_keys_same(const so_keys *a, const so_keys *b) {
    for (u32 i = 0; a->count == b->count && i < a->count; i++) if (strcmp(a->at[i], b->at[i])) return false;
    return a->count == b->count;
}

// ---- Sending ----
static void changed(so_server *v) { if (v->env.changed) v->env.changed(v->env.user); }
static void later(void *user) { so_server *v = user; v->later = 0; so_pending_go(v); }

void so_server_quiet(so_server *v) { v->quiet = true; }

// Requests a new playlist. If the answer was lost, or an overloaded server reported a failure halfway, the playlist may
// exist all the same. So before asking again we look for it: a playlist with this title that nobody here has seen
// before and that has no other tracks.
static bool make(so_server *v, so_todo *t) {
    char *tried = so_playlist_base(&t->tracks);
    if (!tried || !so_set(&t->asked, so_str_of(t->title))) { so_free(tried); return false; }
    so_free(t->tried);
    t->tried = tried;
    changed(v);
    if (v->env.save) v->env.save(v->env.user); // saved before the request, as the app may be killed before the answer comes
    return v->how->playlist_write(v, NULL, t->asked, &t->tracks, NULL);
}
// Can this be the playlist that we asked for? It may have only some of the tracks, or others that were added since.
static bool made_of(const so_todo *t, const so_keys *tracks) {
    u32 sent;
    u32 *ss = listed(t->tried ? t->tried : "", &sent), *n = numbers(tracks);
    bool good = ss && n && (tracks->count || !t->tried || !*t->tried);
    if (good) {
        u32 of_ours = 0;
        for (u32 i = 0; i < tracks->count; i++) of_ours += is_in(ss, sent, n[i]);
        qsort(n, tracks->count, 4, by_number);
        u32 there = 0;
        for (u32 i = 0; i < sent; i++) there += is_in(n, tracks->count, ss[i]);
        // This is only wrong if another new playlist has the same title just now. Then the two become one, and nothing
        // is lost.
        good = of_ours == tracks->count || there == sent;
    }
    so_free(ss); so_free(n);
    return good;
}
static bool look_at_next(so_server *v) { // looks at the next playlist that has the title
    for (; v->found.count; v->found.count--) {
        const char *key = v->found.at[v->found.count - 1];
        const so_playlist_of *old = so_find_playlist(&v->mark.playlists, key);
        if (old && !old->ours) continue;
        so_keys_free(&v->now_tracks);
        so_keys_free(&v->now_entries);
        return v->how->playlist_read(v, key);
    }
    return make(v, v->todo);
}
void so_lists_found(so_server *v, i32 problem) {
    if (v->found.bad) problem = SOTTO_NO_MEMORY;
    if (problem != SOTTO_OK) so_sent(v, problem, SO_STR(""));
    else if (!look_at_next(v)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}

void so_pending_go(so_server *v) {
    so_todo *t = v->todo;
    if (!t || t->sending || v->quiet) return;
    if (v->later) { so_net_cancel(v->net, v->later); v->later = 0; }
    t->sending = true;
    v->batch = 1;
    v->put_in = false;
    bool started = false;
    if (t->what == SO_DO_LIKE) started = v->how->like(v, t);
    else if (t->what == SO_DO_PLAYED) started = v->how->played(v, t);
    else if (t->what == SO_DO_GONE) started = v->how->playlist_gone(v, t->key);
    else if (*t->key == '+' && t->asked) { so_keys_free(&v->found); started = v->how->lists(v, &v->ops); }
    else if (*t->key == '+') started = make(v, t);
    else if (!t->has_tracks) started = v->how->playlist_write(v, t->key, t->title, NULL, NULL);
    else {
        so_keys_free(&v->now_tracks);
        so_keys_free(&v->now_entries);
        started = v->how->playlist_read(v, t->key);
    }
    so_todo *last = t;
    for (u32 i = 1; i < v->batch && last->next; i++) { last = last->next; last->sending = true; }
    if (!started) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}

// t->tried is about to be replaced, so this works out how much of it has arrived and corrects t->base. A track that is
// there and was sent from here is known to both sides, so it belongs to base. A track that we had removed and that is
// gone there does not. Without this, after two lost answers, a removed track could come back, or one that was added
// again could vanish.
static bool learn(so_todo *t, const so_keys *theirs) {
    const char *was = t->base ? t->base : "";
    char *base = so_playlist_base(theirs);
    if (!base) return false;
    if (strcmp(base, t->tried)) {
        so_free(base);
        so_line l = { 0 };
        char hex[12];
        u32 count, sent;
        u32 *bs = listed(was, &count), *ss = listed(t->tried, &sent), *n = numbers(theirs), *ts = n ? sorted(n, theirs->count) : NULL;
        l.bad = !bs || !ss || !ts;
        for (u32 i = 0; !l.bad && i < theirs->count; i++)
            if (is_in(bs, count, n[i]) || is_in(ss, sent, n[i])) { snprintf(hex, sizeof hex, "%08x", n[i]); so_line_add(&l, hex); }
        for (u32 i = 0; !l.bad && i < count; i++) // removed by somebody else, and it stays removed
            if (is_in(ss, sent, bs[i]) && !is_in(ts, theirs->count, bs[i])) { snprintf(hex, sizeof hex, "%08x", bs[i]); so_line_add(&l, hex); }
        so_free(bs); so_free(ss); so_free(n); so_free(ts);
        if (!(base = so_line_take(&l))) return false;
    }
    so_free(t->base);
    t->base = base;
    return true;
}

void so_playlist_got(so_server *v, i32 problem) {
    so_todo *t = v->todo;
    if (*t->key == '+') { // is this the new playlist that we asked for before?
        if (v->now_tracks.bad) problem = SOTTO_NO_MEMORY;
        if (problem == SOTTO_OK && made_of(t, &v->now_tracks)) { so_playlist_begun(v, so_str_of(v->found.at[v->found.count - 1])); return; }
        if (problem == SOTTO_OK || problem == SOTTO_NOT_FOUND) { v->found.count--; problem = look_at_next(v) ? SOTTO_OK : SOTTO_NO_MEMORY; }
        if (problem != SOTTO_OK) so_sent(v, problem, SO_STR(""));
        return;
    }
    // Deleted on the server. It is made anew, unless it was deleted here as well since then.
    if (problem == SOTTO_NOT_FOUND && t->has_tracks && v->env.anew) {
        bool over = false;
        for (const so_todo *n = t->next; n; n = n->next) over |= n->what == SO_DO_GONE && !strcmp(n->key, t->key);
        if (!over) v->env.anew(v->env.user, so_str_of(t->key));
    }
    so_keys_free(&v->merged);
    if (v->now_tracks.bad || v->now_entries.bad) problem = SOTTO_NO_MEMORY; // otherwise the missing track would be removed on the server
    if (problem == SOTTO_OK && !merge(v, t, &v->now_tracks, &v->merged)) problem = SOTTO_NO_MEMORY;
    bool same = problem == SOTTO_OK && so_keys_same(&v->merged, &v->now_tracks);
    if (problem == SOTTO_OK && !same) {
        char *tried = so_playlist_base(&t->tracks);
        if (!tried) problem = SOTTO_NO_MEMORY;
        else if (t->tried && !strcmp(t->tried, tried)) so_free(tried);
        else if (t->tried && !learn(t, &v->now_tracks)) { so_free(tried); problem = SOTTO_NO_MEMORY; }
        else { so_free(t->tried); t->tried = tried; changed(v); }
    }
    if (problem != SOTTO_OK || (same && !t->title)) so_sent(v, problem, SO_STR(""));
    else if (!v->how->playlist_write(v, t->key, t->title, same ? NULL : &v->merged, &v->now_tracks)) so_sent(v, SOTTO_NO_MEMORY, SO_STR(""));
}

// Called before the playlist is emptied, and saved first: after a kill in between, the empty list would look like a
// change by somebody else.
void so_playlist_emptied(so_server *v) {
    if (v->todo->begun) return;
    v->todo->begun = true;
    changed(v);
    if (v->env.save) v->env.save(v->env.user);
}

// The app knows this playlist as it was sent. A track that was added on the server since then is not in it, and must
// not count as removed here. So the mark gets the sent list as its base, and so do later changes that wait for the same
// playlist. false: no memory.
static bool remember(so_server *v, const so_todo *t) {
    so_playlists *all = &v->mark.playlists;
    if (!so_find_playlist(all, t->key) && !so_add_playlist(all, so_str_of(t->key), SO_STR(""), SO_STR(""), SO_STR(""), true)) return false;
    if (!t->has_tracks) return true;
    so_playlist_of *p = so_find_playlist(all, t->key);
    char *base = so_playlist_base(&t->tracks);
    const char *kept = base ? so_pool_add(all->pool, so_str_of(base)) : NULL;
    if (kept) p->base = kept;
    bool good = kept;
    for (so_todo *n = t->next; good && n; n = n->next) if (n->what == SO_DO_PLAYLIST && !strcmp(n->key, t->key)) good = so_set(&n->base, so_str_of(base));
    so_free(base);
    return good;
}

// At the end of a sync: a playlist that was changed here meanwhile keeps its base, and one that was made here is added.
// false: no memory.
bool so_pending_lists(so_server *v, so_playlists *now) {
    for (u32 list = 0; list < 2; list++) for (const so_todo *t = list ? v->todo : v->sent; t; t = t->next) {
        if (t->what != SO_DO_PLAYLIST || *t->key == '+') continue;
        const so_playlist_of *old = so_find_playlist(&v->mark.playlists, t->key); // NULL: it was made a moment ago and is not complete yet
        so_playlist_of *p = so_find_playlist(now, t->key);
        if (!p && !so_add_playlist(now, so_str_of(t->key), SO_STR(""), SO_STR(""), SO_STR(""), true)) return false;
        p = so_find_playlist(now, t->key);
        const char *base = so_pool_add(now->pool, so_str_of(old ? old->base : ""));
        if (!base) return false;
        p->base = base;
        p->changed = "";
    }
    return true;
}

// After a change was sent or finally refused, the next sync must look at it again, even if the server then says the
// same as before.
static void look_again(so_server *v, const so_todo *t) {
    // '+': a new playlist was refused. This makes the next sync report which playlists there are.
    if (t->what == SO_DO_LIKE || *t->key == '+') v->mark.likes = 0;
    so_playlist_of *p = t->what == SO_DO_PLAYLIST || t->what == SO_DO_GONE ? so_find_playlist(&v->mark.playlists, t->key) : NULL;
    if (p) p->changed = "";
}

static void name_it(so_server *v, so_todo *t, so_str key) {
    bool gone = false, again = false; // after a deletion the same name stands for a new playlist again
    for (so_todo *n = t->next; n; n = n->next) if (!strcmp(n->key, t->key)) {
        // After several deletions and restorations there are several deletions in a row.
        if (gone && n->what != SO_DO_GONE) { again = n->what == SO_DO_PLAYLIST; break; }
        gone |= n->what == SO_DO_GONE;
        if (!so_set(&n->key, key)) break;
    }
    if (t->made) t->made(t->user, key);
    else if (v->env.made && !again) v->env.made(v->env.user, so_str_of(t->key), key);
    so_set(&t->key, key);
}

bool so_playlist_ours(so_server *v, so_playlist_of *p, const so_keys *tracks) {
    const so_playlist_of *old = so_find_playlist(&v->mark.playlists, p->key);
    if (old && !old->ours) return false;
    for (so_todo *t = v->todo; t; t = t->next) {
        if (t->what != SO_DO_PLAYLIST || *t->key != '+' || !t->asked || strcmp(t->asked, p->title) || !made_of(t, tracks)) continue;
        if (t->sending) return true;
        name_it(v, t, so_str_of(p->key));
        t->made = NULL;
        changed(v);
        return false; // from now on it is an existing playlist that was changed here
    }
    return false;
}

void so_playlist_begun(so_server *v, so_str key) {
    name_it(v, v->todo, key);
    v->todo->sending = false;
    v->todo->made = NULL;
    changed(v);
    so_pending_go(v);
}

void so_sent(so_server *v, i32 problem, so_str made) {
    so_todo *t = v->todo;
    if (made.size && *t->key == '+') name_it(v, t, made);
    // Sending it once more does no harm.
    if (problem == SOTTO_OK && t->what == SO_DO_PLAYLIST && *t->key != '+' && !remember(v, t)) problem = SOTTO_NO_MEMORY;
    bool stays = problem == SOTTO_NO_CONNECTION || problem == SOTTO_NO_MEMORY || problem == SOTTO_SIGN_IN || problem == SOTTO_NOT_TRUSTED ||
        problem == SOTTO_NOT_SUPPORTED; // not supported: this concerns the way of signing in, not the change
    bool renewed = v->renewed && problem == SOTTO_SIGN_IN;
    v->renewed = false;
    for (so_todo *s = t; s; s = s->next) s->sending = false;
    if (renewed) { v->later = so_net_later(v->net, 0, later, v); return; }
    // If the server gave good answers to other requests meanwhile, it refuses this change. If not, something else may
    // be answering, such as the login page of a hotel.
    if (problem == SOTTO_SERVER) {
        t->tries += t->heard != v->heard;
        t->heard = v->heard;
        stays = t->tries < 4;
    }
    if (stays) {
        // After these, only a new event starts another attempt, to save the battery of a phone without a connection.
        static const u32 wait[] = { 5000, 60000, 300000 };
        if (problem != SOTTO_SIGN_IN && v->waits < SO_LEN(wait)) v->later = so_net_later(v->net, wait[v->waits], later, v);
        v->waits++;
        return;
    }
    v->waits = 0; // it was sent, or the server will never take it
    // One entry of the batch may be the cause: send fewer at a time.
    if (problem != SOTTO_OK && v->batch > 1) { v->most = v->batch / 2; so_pending_go(v); return; }
    v->most = SO_MIN(v->most * 2, SO_MOST_AT_ONCE);
    for (u32 i = 0; i < v->batch && (t = v->todo); i++) {
        v->todo = t->next;
        t->next = NULL;
        look_again(v, t);
        so_todo **last = &v->sent; // at the end, as the last change counts
        while (*last) last = &(*last)->next;
        if (v->sync.running && t->what != SO_DO_PLAYED) *last = t; else free_todo(t);
    }
    changed(v);
    so_pending_go(v);
}

// ---- New changes ----
static void add(so_server *v, so_todo *t) {
    if (v->how->online) { free_todo(t); changed(v); return; } // it stays on this device
    so_todo **p = &v->todo;
    while (*p) p = &(*p)->next;
    *p = t;
    v->waits = 0;
    changed(v);
    so_pending_go(v);
}

static so_todo *new_todo(u32 what, const char *key) {
    so_todo *t = so_alloc(1, sizeof *t);
    if (t) t->what = what;
    if (t && !so_set(&t->key, so_str_of(key))) { free_todo(t); t = NULL; }
    return t;
}

// Removes entries that a newer one replaces, but not one that is being sent.
static void remove_old(so_server *v, u32 what, u32 kind, const char *key) {
    for (so_todo **p = &v->todo, *t; (t = *p);) {
        if (!t->sending && t->what == what && t->kind == kind && !strcmp(t->key, key)) { *p = t->next; free_todo(t); } else p = &t->next;
    }
}

void so_server_like(so_server *v, u32 kind, const char *key, bool liked) {
    so_todo *t = new_todo(SO_DO_LIKE, key);
    if (!t) return;
    t->kind = kind;
    t->on = liked;
    remove_old(v, SO_DO_LIKE, kind, key);
    add(v, t);
}

// Limits a date to the years 1970 to 9999, as it comes from the app or from a file that may be damaged.
static i64 a_date(i64 seconds) { return SO_MAX(0, SO_MIN(seconds, 253402300799)); }
void so_server_played(so_server *v, const char *track, i64 when) {
    u32 plays = 0;
    for (const so_todo *t = v->todo; t; t = t->next) plays += t->what == SO_DO_PLAYED;
    so_todo *t = plays < 10000 ? new_todo(SO_DO_PLAYED, track) : NULL;
    if (!t) return;
    t->when = a_date(when);
    add(v, t);
}

void so_server_playlist(so_server *v, const char *key, const char *title, const char *const *tracks, u32 count, void (*made)(void *user, so_str key),
    void *user) {
    char name[24];
    if (!key) { u32 n; so_random(&n, sizeof n); snprintf(name, sizeof name, "+new-%08x", n); key = name; }
    so_todo *t = new_todo(SO_DO_PLAYLIST, key);
    if (!t) return;
    const so_playlist_of *seen = so_find_playlist(&v->mark.playlists, key);
    bool good = (!title || so_set(&t->title, so_str_of(title))) && (!seen || so_set(&t->base, so_str_of(seen->base)));
    if (tracks) for (u32 i = 0; good && i < count; i++) good = so_keys_add(&t->tracks, so_str_of(tracks[i]));
    if (!good) { free_todo(t); return; }
    t->has_tracks = tracks != NULL;
    t->made = made;
    t->user = user;
    bool first = true;
    // One entry for all waiting changes: the newest title and tracks.
    for (so_todo *o = v->todo; o; o = o->next) if (o->what == SO_DO_PLAYLIST && !strcmp(o->key, key) && !o->sending) {
        if (!title && o->title) { so_free(t->title); t->title = o->title; o->title = NULL; }
        if (!tracks && o->has_tracks) { so_keys_free(&t->tracks); t->tracks = o->tracks; t->has_tracks = true; o->tracks = (so_keys){ 0 }; }
        if (!made && o->made) { t->made = o->made; t->user = o->user; }
        // The base stays the one of the oldest entry.
        if (first) {
            so_free(t->base);
            t->base = o->base;
            t->tried = o->tried;
            t->begun = o->begun;
            o->base = o->tried = NULL;
            t->asked = o->asked;
            o->asked = NULL;
        }
        first = false;
    }
    remove_old(v, SO_DO_PLAYLIST, 0, key);
    add(v, t);
}

void so_server_playlist_gone(so_server *v, const char *key) {
    remove_old(v, SO_DO_PLAYLIST, 0, key);
    bool on_its_way = false;
    for (const so_todo *t = v->todo; t; t = t->next) on_its_way |= t->what == SO_DO_PLAYLIST && !strcmp(t->key, key);
    so_todo *t = *key != '+' || on_its_way ? new_todo(SO_DO_GONE, key) : NULL;
    if (t) add(v, t); else changed(v);
}

bool so_server_playlist_back(so_server *v, const char *key) {
    bool waits = false;
    for (const so_todo *t = v->todo; t; t = t->next) if (t->what == SO_DO_GONE && !strcmp(t->key, key)) { if (t->sending) return false; waits = true; }
    if (!waits) return false;
    remove_old(v, SO_DO_GONE, 0, key);
    changed(v);
    return true;
}

// ---- Across a restart ----
i32 so_server_waiting(so_server *v, u8 **out, size_t *size) {
    so_line l = { 0 };
    so_line_add(&l, "[");
    for (const so_todo *t = v->todo; t; t = t->next) {
        so_line_add(&l, t == v->todo ? "{\"what\":" : ",{\"what\":");
        so_line_int(&l, t->what);
        so_line_add(&l, ",\"kind\":"); so_line_int(&l, t->kind);
        so_line_add(&l, ",\"on\":"); so_line_int(&l, t->on);
        so_line_add(&l, ",\"when\":"); so_line_int(&l, t->when);
        so_line_add(&l, ",\"key\":"); so_line_json(&l, so_str_of(t->key));
        if (t->title) { so_line_add(&l, ",\"title\":"); so_line_json(&l, so_str_of(t->title)); }
        if (t->base) { so_line_add(&l, ",\"base\":"); so_line_json(&l, so_str_of(t->base)); }
        if (t->tried) { so_line_add(&l, ",\"tried\":"); so_line_json(&l, so_str_of(t->tried)); }
        if (t->asked) { so_line_add(&l, ",\"asked\":"); so_line_json(&l, so_str_of(t->asked)); }
        if (t->begun) so_line_add(&l, ",\"begun\":1");
        if (t->has_tracks) {
            so_line_add(&l, ",\"tracks\":[");
            for (u32 i = 0; i < t->tracks.count; i++) { if (i) so_line_add(&l, ","); so_line_json(&l, so_str_of(t->tracks.at[i])); }
            so_line_add(&l, "]");
        }
        so_line_add(&l, "}");
    }
    so_line_add(&l, "]");
    *size = l.size;
    *out = (u8 *)so_line_take(&l);
    return *out ? SOTTO_OK : SOTTO_NO_MEMORY;
}

static bool names_of_now(so_server *v, so_todo **all) {
    so_todo *first = *all;
    for (so_todo *t = first; t; t = t->next) if (*t->key == '+' && strncmp(t->key, "+new-", 5)) {
        char *old = NULL, *now = v->env.who(v->env.user, t->key), other[24];
        bool good = now && so_set(&old, so_str_of(t->key)), gone = false;
        // That key is no longer valid: the deletion was undone.
        for (const so_todo *n = first; good && n; n = n->next) gone |= n->what == SO_DO_GONE && !strcmp(n->key, now);
        bool over = good && !strcmp(now, "-"), told = false; // told: the server must be asked to delete it, as it may have it
        for (const so_todo *n = t; over && n; n = n->next) told |= n->what == SO_DO_GONE && !strcmp(n->key, old);
        if (over) *now = 0;
        if (over && !told) for (so_todo *n = t; good && n; n = n->next) if (!strcmp(n->key, old)) *n->key = 0; // removed below
        if (good && !*now) { u32 n; so_random(&n, sizeof n); snprintf(other, sizeof other, "+new-%08x", n); }
        for (so_todo *n = t; good && !gone && n; n = n->next) if (!strcmp(n->key, old)) good = so_set(&n->key, so_str_of(*now ? now : other));
        so_free(now);
        so_free(old);
        if (!good) return false;
    }
    for (so_todo **p = all, *t; (t = *p);) if (!*t->key) { *p = t->next; free_todo(t); } else p = &t->next;
    return true;
}

i32 so_server_resume(so_server *v, const void *bytes, size_t size) {
    so_json j = so_json_open(bytes, size);
    char *room = so_resize(NULL, size + 1, 1);
    so_str key;
    so_todo *first = NULL, **last = &first;
    bool good = room;
    if (good && so_json_array(&j)) while (so_json_item(&j)) {
        so_todo *t = good ? new_todo(0, "") : NULL;
        if (!t) { good = false; so_json_skip(&j); continue; }
        *last = t;
        last = &t->next;
        if (so_json_object(&j)) while (so_json_key(&j, &key)) {
            if (so_str_same(key, SO_STR("what"))) t->what = (u32)so_json_int(&j);
            else if (so_str_same(key, SO_STR("kind"))) t->kind = (u32)so_json_int(&j);
            else if (so_str_same(key, SO_STR("on"))) t->on = so_json_int(&j) != 0;
            else if (so_str_same(key, SO_STR("when"))) t->when = a_date(so_json_int(&j));
            else if (so_str_same(key, SO_STR("key"))) good = good && so_set(&t->key, so_json_string(&j, room, size));
            else if (so_str_same(key, SO_STR("title"))) good = good && so_set(&t->title, so_json_string(&j, room, size));
            else if (so_str_same(key, SO_STR("base"))) good = good && so_set(&t->base, so_json_string(&j, room, size));
            else if (so_str_same(key, SO_STR("tried"))) good = good && so_set(&t->tried, so_json_string(&j, room, size));
            else if (so_str_same(key, SO_STR("asked"))) good = good && so_set(&t->asked, so_json_string(&j, room, size));
            else if (so_str_same(key, SO_STR("begun"))) t->begun = so_json_int(&j) != 0;
            else if (so_str_same(key, SO_STR("tracks")) && so_json_array(&j)) {
                t->has_tracks = true;
                while (so_json_item(&j)) good = so_keys_add(&t->tracks, so_json_string(&j, room, size)) && good;
            } else so_json_skip(&j);
        }
        if (t->what > SO_DO_GONE || !*t->key) j.bad = true;
    }
    so_free(room);
    bool right = so_json_done(&j);
    if (good && right && v->env.who) good = names_of_now(v, &first);
    if (!good || !right) { free_list(&first); return good ? SOTTO_BAD_FILE : SOTTO_NO_MEMORY; }
    so_todo **p = &v->todo; // before newer changes, but after those that are being sent
    while (*p && (*p)->sending) p = &(*p)->next;
    for (last = &first; *last;) last = &(*last)->next;
    *last = *p;
    *p = first;
    so_pending_go(v);
    return SOTTO_OK;
}
