// Measures the loudness of local tracks whose tags do not say it, for same_volume. Runs on a thread of its own, while
// the app allows it (sotto_measure).
#include "sotto_in.h"
#include <math.h>

// Works for a third of the time only: a library of 10,000 tracks takes hours, and a phone that charges is warm already.
typedef struct pace { sotto *home; double since; } pace;
static void rest(void *user) {
    pace *p = user;
    sotto *s = p->home;
    double now = so_now(), worked = now - p->since, end = now + SO_MIN(worked, 1000) * 2; // a second of sound takes 1000 ms only if the device slept
    if (worked < 20) return; // many short pauses would wake the processor more often
    so_lock(&s->lock);
    while (!so_flagged(&s->measure_stop) && (now = so_now()) < end) so_cond_wait(&s->measure_wake, &s->lock, (i64)(end - now) + 1);
    so_unlock(&s->lock);
    p->since = so_now();
}
static void measure(void *user) {
    so_place *p = place_of(user);
    sotto *s = p->home;
    so_enter(s);
    sotto_list *all = so_library_list(p->library, SOTTO_TRACK, SOTTO_EVERYTHING, 0, SOTTO_SORT_OWN, SOTTO_FILTER_NONE, "");
    so_leave(s);
    pace pace = { s, so_now() };
    for (u32 i = 0; all && i < all->count && !so_flagged(&s->measure_stop); i++) {
        sotto_track t;
        so_enter(s);
        bool wanted = so_library_tracks(p->library, &all->ids[i], 1, &t) && !t.gone && t.here && isnan(so_library_gain(p->library, t.id).track_gain);
        const char *path = so_library_key(p->library, SOTTO_TRACK, all->ids[i]);
        so_leave(s);
        ae_source *source = NULL;
        double lufs, peak;
        if (!wanted || so_open_local(s, path, &s->measure_stop, &source)) continue;
        if (ae_source_loudness(source, &lufs, &peak, rest, &pace) == AE_OK && !so_flagged(&s->measure_stop)) {
            so_enter(s);
            so_library_set_gain(p->library, t.id, lufs > -70 ? (float)(-18 - lufs) : 0, (float)peak);
            so_changed_something(s);
            so_leave(s);
            so_correct_length(p, t.id, t.length, source); // the file was read to its end, so its length is known
        }
        ae_source_close(source);
    }
    sotto_free_list(all);
    so_drop(p);
    so_enter(s);
    s->measure_ended = true;
    // Measuring may have been allowed again, or a scan may have found more.
    if (so_flagged(&s->measure_stop) || s->measure_more) so_poke(s, DO_MEASURE);
    so_leave(s);
}
void so_measure_stop(sotto *s) {
    so_flag(&s->measure_stop, s->measuring);
    so_cond_all(&s->measure_wake);
}
void so_measure_end(sotto *s) {
    if (!s->measuring) return;
    so_enter(s);
    so_measure_stop(s);
    so_leave(s);
    so_thread_join(&s->measurer);
    so_enter(s);
    so_flag(&s->measure_stop, false);
    s->measuring = false;
    so_leave(s);
}
void so_measure_turn(sotto *s) {
    so_enter(s);
    bool on = s->measure && s->sound.same_volume && s->place->type == SOTTO_SOURCE_LOCAL, ended = s->measure_ended;
    so_leave(s);
    if (s->measuring && (!on || ended)) so_measure_end(s);
    if (!on || s->measuring || s->manual) return;
    so_enter(s);
    so_place *p = so_hold(s);
    s->measure_ended = s->measure_more = false;
    so_leave(s);
    bool runs = so_thread_start(&s->measurer, measure, p, "sotto loudness", SO_PRIORITY_LOW);
    so_enter(s);
    s->measuring = runs;
    so_leave(s);
    if (!runs) so_drop(p);
}
