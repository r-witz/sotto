// Scans: brings what is in the folders into the library. Reading files is done in scan.c. Everything runs on the core
// thread unless noted.
#include "sotto_in.h"
#include <stdlib.h>

// ---- What a scan or a sync puts into the library. On any thread ----
void so_tell_progress(sotto *s, bool library) { // with the lock. The end of a scan always sends its events, so the last state is never missed
    double now = so_now();
    if (now - s->scan_told_at > 250) { s->scan_told_at = now; so_emit(s, SOTTO_EVENT_SCAN, SOTTO_NOTHING, 0, 0); }
    if (library && now - s->library_told_at > 1000) { s->library_told_at = now; so_emit(s, SOTTO_EVENT_LIBRARY, SOTTO_NOTHING, 0, 0); }
}
void so_begin_import(so_place *p, bool whole) {
    sotto *s = p->home;
    so_enter(s);
    if (!p->import) { p->import = so_import_begin(p->library, whole); p->import_failed = !p->import; }
    if (p == s->place) { s->scan_state = (sotto_scan_state){ .running = 1 }; so_emit(s, SOTTO_EVENT_SCAN, SOTTO_NOTHING, 0, 0); }
    so_leave(s);
}
bool so_has_tracks(so_library *l) { // with the lock
    sotto_list *all = so_library_list(l, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    bool any = !all || all->count;
    sotto_free_list(all);
    return any;
}
// The key of a picture contains the stamp of its file, so an old picture or look is never given out again. Only the app
// has to be told. With the lock.
void so_tell_covers(so_place *p) {
    if (!p->library) return; // the library could not be opened
    sotto_id ids[SO_EVENTS_EACH];
    u32 n = so_library_covers_changed(p->library, ids, SO_LEN(ids));
    if (p != p->home->place) return;
    if (n == UINT32_MAX) { ids[0] = 0; n = 1; } // too many to name
    for (u32 i = 0; i < n; i++) so_emit(p->home, SOTTO_EVENT_COVERS, SOTTO_NOTHING, ids[i], 0);
}
bool so_end_import(so_place *p, i32 problem, bool ok) { // returns whether everything got into the library
    sotto *s = p->home;
    sotto_scan_state counts = { 0 };
    so_enter(s);
    if (p->import_failed) { ok = false; if (!problem) problem = SOTTO_NO_MEMORY; }
    p->import_failed = false;
    while (p->import && so_import_step(p->import, ok)) { so_leave(s); so_enter(s); } // in slices, so that others get the lock in between
    if (p->import) so_import_end(p->import, ok, &counts);
    p->import = NULL;
    so_tell_covers(p);
    if (p == s->place) {
        counts.done = s->scan_state.done;
        counts.total = s->scan_state.total;
        counts.unreadable = s->scan_state.unreadable;
        counts.added += s->scan_before.added; counts.changed += s->scan_before.changed; counts.removed += s->scan_before.removed;
        s->scan_before = s->scan_wanted ? counts : (sotto_scan_state){ 0 };
        // Memory ran out in the middle: the library stays as it is until it is opened again.
        bool lost = so_library_broken(p->library);
        counts.problem = lost ? SOTTO_NO_MEMORY : problem;
        s->scan_state = counts;
        if (lost) so_emit(s, SOTTO_EVENT_PROBLEM, SOTTO_NOTHING, 0, SOTTO_NO_MEMORY);
        so_emit(s, SOTTO_EVENT_SCAN, SOTTO_NOTHING, 0, 0);
        if ((counts.added || counts.changed) && s->measure) { s->measure_more = true; so_poke(s, DO_MEASURE); }
        if (counts.added || counts.changed || counts.removed) {
            so_emit(s, SOTTO_EVENT_LIBRARY, SOTTO_NOTHING, 0, 0);
            so_emit(s, SOTTO_EVENT_HOME, SOTTO_NOTHING, 0, 0);
        }
    }
    so_changed_something(s);
    ok = ok && !so_library_broken(p->library);
    if (ok) s->mend_wait = 0;
    bool again = ok && p->rebuilt;
    if (again) p->rebuilt = false;
    if (ok && so_get_setting(s, 'h', p->folder, NULL) == NULL) p->save_soon = true; // the first import that ended well
    if (ok) so_set_setting(s, 'h', p->folder, so_has_tracks(p->library) ? "1" : NULL, 1);
    so_leave(s);
    if (again) so_know_again(s, p);
    return ok;
}
void so_put_tracks(void *user, const so_track_in *t, u32 count) {
    so_place *p = place_of(user);
    sotto *s = p->home;
    for (u32 i = 0; i < count; i += 8) { // in slices, so that a thread that draws never waits long
        sotto_id other[8], id;
        u32 others = 0;
        so_enter(s);
        for (u32 j = i; p->import && j < SO_MIN(i + 8, count); j++) {
            if (p->streams && (id = so_library_replaced(p->library, &t[j]))) other[others++] = id;
            if (so_import_track(p->import, &t[j]) == SOTTO_NO_MEMORY) p->import_failed = true;
        }
        // A bad sector costs one group: a few tracks, which the next scan brings again.
        if (i % 64 == 56 || i + 8 >= count) so_library_group(p->library);
        if (p == s->place) so_tell_progress(s, true);
        so_changed_something(s);
        so_leave(s);
        for (u32 j = 0; j < others; j++) so_replaced(s, p, other[j]);
    }
}

// ---- Scanning folders ----
typedef struct so_job {
    struct so_job *next;
    so_place *place;
    so_scan_file *files;
    const so_track_in *tracks;
    so_str spare, folder;
    u32 count;
    bool done;
} so_job;
static void do_job(const so_job *j) {
    so_place *p = j->place;
    sotto *s = p->home;
    if (j->tracks) { so_put_tracks(p, j->tracks, j->count); return; }
    so_enter(s);
    for (u32 i = 0; p->import && i < j->count; i++) j->files[i].known = so_import_keep(p->import, j->files[i].path, j->files[i].size, j->files[i].stamp);
    if (p->import && j->spare.at) so_import_spare(p->import, j->spare);
    if (p->import && j->folder.at) so_import_folder(p->import, j->folder);
    // "1": the folder was read at least once.
    if (j->folder.at && so_get_setting(s, 'f', j->folder.at, NULL)) so_set_setting(s, 'f', j->folder.at, "1", 1);
    if (j->files) so_tell_progress(s, false);
    so_leave(s);
}
static void help(void *user) {
    sotto *s = user;
    so_lock(&s->job_lock);
    while (s->jobs || !s->helper_over) {
        so_job *j = s->jobs;
        if (!j) { so_cond_wait(&s->job_more, &s->job_lock, -1); continue; }
        s->jobs = j->next;
        so_unlock(&s->job_lock);
        do_job(j);
        so_lock(&s->job_lock);
        j->done = true;
        so_cond_all(&s->job_done);
    }
    so_unlock(&s->job_lock);
}
void so_helper_stop(sotto *s) {
    if (!s->helps) return;
    so_lock(&s->job_lock);
    s->helper_over = true;
    so_cond_signal(&s->job_more);
    so_unlock(&s->job_lock);
    so_thread_join(&s->helper);
    s->helps = s->helper_over = false;
}
static void hand_in(so_job *j) {
    sotto *s = j->place->home;
    if (!s->helps) { do_job(j); return; }
    so_job **at = &s->jobs;
    so_lock(&s->job_lock);
    while (*at) at = &(*at)->next;
    *at = j;
    so_cond_signal(&s->job_more);
    while (!j->done) so_cond_wait(&s->job_done, &s->job_lock, -1);
    so_unlock(&s->job_lock);
}
static void scan_known(void *user, so_scan_file *files, u32 count) { hand_in(&(so_job){ .place = place_of(user), .files = files, .count = count }); }
static void scan_tracks(void *user, const so_track_in *t, u32 count) {
    so_place *p = place_of(user);
    if (!so_flagged(&p->home->scan_stopped)) hand_in(&(so_job){ .place = p, .tracks = t, .count = count });
}
static void scan_spare(void *user, so_str path) { hand_in(&(so_job){ .place = place_of(user), .spare = path }); }
static void scan_folder(void *user, so_str path) { hand_in(&(so_job){ .place = place_of(user), .folder = path }); }
static void scan_end(void *user, i32 problem, bool stopped, u32 again) {
    sotto *s = place_of(user)->home;
    so_enter(s);
    s->scan_problem = problem;
    // The app may have stopped the scan a moment ago. Then tracks were left out, and none may count as gone.
    if (stopped) so_flag(&s->scan_stopped, true);
    s->scan_again = again ? SO_MIN(SO_MAX(again, s->scan_again * 2), 600000u) : 0; // a file that grows for an hour must not be read every ten seconds
    so_poke(s, DO_SCAN_OVER);
    so_leave(s);
}

static bool start_scan(sotto *s, so_place *p) {
    so_scan_root *roots = NULL;
    u32 count = 0, room = 0;
    bool ok = true;
    so_enter(s);
    // This scan does everything that is asked for before the folders are read below. The settings are saved first, so
    // that a removed folder is on the disk as removed before its tracks go. Otherwise, after a kill in between, the
    // folder would still be in the list, but empty.
    for (u32 i = 0; i < 4 && (!i || s->scan_wanted); i++) {
        s->scan_wanted = false;
        so_leave(s);
        so_save_settings(s);
        so_enter(s);
    }
    bool thorough = s->scan_thorough;
    s->scan_thorough = false;
    s->scan_is_thorough = thorough;
    s->rescan_at = 0;
    for (const so_setting *t = s->settings; t && ok; t = t->next) if (t->key[0] == 'f' && (ok = so_reserve(&roots, &room, (u64)count + 1)))
        roots[count++] = (so_scan_root){ t->key + 1, t->value[0] == '0', false };
    so_leave(s);
    for (u32 i = 0; i < count; i++) for (u32 row = roots[i].fresh; row && !roots[i].known;) { // in slices
        so_enter(s);
        roots[i].known = so_library_knows_folder(p->library, so_str_of(roots[i].path), &row);
        so_leave(s);
    }
    so_enter(s);
    const char *disks = so_library_note(p->library, "disks"); // only the end of a scan changes this note
    so_leave(s);
    so_scan_env env = { p, s->files, s->host.user, scan_known, scan_tracks, scan_spare, scan_folder, scan_end, disks };
    so_scan *scan = ok ? so_scan_new(&env, roots, count, thorough) : NULL;
    so_free(roots);
    if (!scan) return false;
    so_begin_import(p, true);
    so_enter(s);
    for (const so_setting *t = s->settings; p->import && t; t = t->next) {
        // True if it is inside another folder of the list: then that folder says what is there.
        bool inside = t->key[0] != 'x' || so_get_setting(s, 'f', t->key + 1, NULL);
        for (const so_setting *o = s->settings; o && !inside; o = o->next) if (o->key[0] == 'f') {
            size_t n = strlen(o->key + 1);
            inside = !strncmp(o->key + 1, t->key + 1, n) && (t->key[1 + n] == '/' || (n && o->key[n] == '/'));
        }
        if (!inside) so_import_folder(p->import, so_str_of(t->key + 1));
    }
    s->scan = scan;
    s->scan_place = p;
    so_flag(&s->scan_stopped, false);
    so_leave(s);
    s->helps = !s->manual && so_thread_start(&s->helper, help, s, "sotto library", SO_PRIORITY_NORMAL);
    // Without threads the scan runs here.
    if (!s->manual && !so_scan_start(scan, s->threads ? s->threads : SO_MIN(so_cpu_count(), SO_SCAN_THREADS))) while (so_scan_step(scan)) {}
    return true;
}

void so_scan_turn(sotto *s, u32 todo) {
    so_enter(s);
    so_place *p = s->scan_place;
    so_scan *scan = s->scan;
    i32 early = s->place->library ? so_library_answered_early(s->place->library) : 0;
    if (early > 0) so_poke(s, DO_SCAN); // index_some is not done: look again after it
    if (early < 0) so_emit(s, SOTTO_EVENT_LIBRARY, SOTTO_NOTHING, 0, 0); // a search may find more now
    if (scan && (s->scan_stopped || p != s->place)) { so_flag(&s->scan_stopped, true); so_leave(s); so_scan_stop(scan); so_enter(s); }
    if (scan && todo & DO_SCAN_OVER) {
        s->scan = NULL;
        s->scan_place = NULL;
        i32 problem = s->scan_problem;
        bool stopped = s->scan_stopped;
        if (stopped && p == s->place) s->scan_thorough |= s->scan_is_thorough; // the next scan has to be thorough
        if (p == s->place) so_scan_counts(scan, &s->scan_state.done, &s->scan_state.total, &s->scan_state.unreadable);
        so_leave(s);
        char *disks = so_scan_disks(scan);
        so_scan_free(scan);
        so_helper_stop(s);
        so_enter(s);
        if (disks) so_library_set_note(p->library, "disks", disks);
        so_free(disks);
        s->rescan_at = !stopped && s->scan_again ? so_now() + s->scan_again : 0;
        so_leave(s);
        bool whole = so_end_import(p, problem, !stopped);
        so_drop(p);
        so_enter(s);
        if (whole && !s->scan_wanted) { // the removed folders are done, unless one was removed just now
            so_forget_settings(s, 'x', NULL);
            // A file that was still growing must be read again, also after a restart.
            so_set_setting(s, 's', "scan", s->rescan_at ? "1" : NULL, 1);
        }
        scan = NULL;
    }
    if (!s->scan_wanted || scan) { so_leave(s); return; }
    s->scan_state.running = 1;
    p = so_hold(s);
    so_leave(s);
    bool local = p->type == SOTTO_SOURCE_LOCAL;
    if (local && start_scan(s, p)) return; // the scan keeps the place until it is over
    if (!p->server) {
        so_enter(s);
        s->scan_wanted = false;
        if (p == s->place) s->scan_state = (sotto_scan_state){ .problem = local ? SOTTO_NO_MEMORY : SOTTO_OK };
        so_emit(s, SOTTO_EVENT_SCAN, SOTTO_NOTHING, 0, 0);
        so_leave(s);
    }
    if (p->server) {
        so_save_waiting(s, p); // so that the mark that is read below covers what was sent a moment ago
        so_enter(s);
        const char *mark = p->rebuilt ? NULL : so_library_note(p->library, "mark");
        bool thorough = s->scan_thorough || p->rebuilt;
        s->scan_wanted = s->scan_thorough = false;
        s->rescan_at = 0;
        so_leave(s);
        so_server_sync(p->server, mark, thorough);
    }
    so_drop(p);
}
