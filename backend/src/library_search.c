// Search in the library: which words go into the index, and how the results are ordered. The index itself is in
// search.c.
#include "library_data.h"
#include "tags.h"

enum { I_TRACKS, I_ALBUMS, I_ARTISTS, I_PLAYLISTS };

// How much the listener likes something, 0 to 255. A heart counts as much as about 15 plays, and each further play
// counts less the more there are.
static u8 weight_of(u64 plays, bool liked) {
    u32 log = 63 - (u32)__builtin_clzll(plays + 1);
    return (u8)SO_MIN((liked ? 96 : 0) + log * 24 + (u32)(((plays + 1) << 3 >> log & 7) * 3), 255u);
}
static u8 track_weight(const so_library *l, u32 t) { return weight_of(track(l, t)->plays, track(l, t)->flags & T_LIKED); }
static u8 album_weight(const so_library *l, u32 a) {
    return weight_of(album(l, a)->plays / SO_MAX(album(l, a)->tracks, 1), album(l, a)->likes || album(l, a)->flags & B_LIKED);
}
static u8 artist_weight(const so_library *l, u32 a) {
    u64 plays = artist(l, a)->albums; // so that among artists never played, the one with the most albums comes first
    u32 likes = 0, left = 4096;
    for (u32 b = artist(l, a)->first; b && left--; b = album(l, b)->artist_next) { plays += album(l, b)->plays; likes |= album(l, b)->likes; }
    return weight_of(plays, likes != 0);
}

static bool in_index(const so_library *l, u32 kind, u32 id) { return id < l->indexed[kind]; } // the other rows are added later, by so_library_work
void so_index_words(const so_library *l, u32 what, u32 id, so_str out[SO_INDEX_FIELDS]) {
    if (what == SOTTO_TRACK) {
        out[0] = text_of(l, track(l, id)->title);
        out[1] = text_of(l, track(l, id)->artist);
        out[2] = text_of(l, part(l, track(l, id)->part)->title);
    } else if (what == SOTTO_ALBUM) { out[0] = text_of(l, album(l, id)->title); out[1] = text_of(l, album(l, id)->artist); }
    else out[0] = text_of(l, what == SOTTO_ARTIST ? name(l, artist(l, id)->name)->text : l->lists[id].title);
}
u32 so_index_rows(so_library *l, u32 what, so_str find, bool forgive, u32 *in, u32 count) {
    u32 kind = what - SOTTO_TRACK, known = l->lines && !l->unsearched ? SO_MIN(l->indexed[kind], count) : 0;
    if (known) so_index_match(l->index[kind], l->scratch, find, forgive, in, known);
    return l->early && l->lines && !l->unsearched ? count : known; // early: leaves out the rows that are not in the index yet
}
// tie decides which of two equal hits comes first. It is made from what the files say, because row numbers only show
// the order of arrival.
static void put(so_library *l, u32 kind, u32 id, u8 weight, u64 tie) {
    so_str words[SO_INDEX_FIELDS] = { SO_STR(""), SO_STR(""), SO_STR("") };
    so_index_words(l, SOTTO_TRACK + kind, id, words);
    if (!so_index_put(l->index[kind], id, words, weight)) l->unsearched = true;
    so_index_tie(l->index[kind], id, tie);
}
// Tracks of one album stand together, by disc and number, those without a number last. Only what never changes in a part is used, because
// its tracks are not put into the index again when their album changes.
static u64 track_tie(const so_library *l, u32 t) {
    const so_track *x = track(l, t);
    const so_part *p = part(l, x->part);
    u64 own = so_hash_of(text_of(l, x->key)), album_ = 0;
    if (p->flags & P_LOOSE) return own << 32;
    so_str words[2] = { text_of(l, p->flags & P_SERVER ? p->key : p->title), p->flags & P_SERVER ? SO_STR("") : text_of(l, folder(l, set(l, p->set)->folder)->path) };
    for (u32 i = 0; i < 2; i++) album_ = so_hash(words[i].at, words[i].size, album_);
    return album_ >> 44 << 44 | (u64)SO_MAX(x->disc, 1) << 34 | (u64)(u16)(x->number - 1) << 18 | (own & 0x3ffff);
}

static void put_lyrics(so_library *l, u32 t, bool there) {
    u32 words = there ? more(l, t)->lyrics : 0;
    so_lyrics y;
    if (words && !so_lyrics_parse(text_of(l, words), &y)) {
        if (!so_lines_put(l->lines, t, y.lines, y.count)) l->unsearched = true;
        so_lines_tie(l->lines, t, track_tie(l, t));
        so_free(y.lines);
    } else so_lines_remove(l->lines, t);
}
void so_index_track(so_library *l, u32 t, bool there) {
    if (!in_index(l, I_TRACKS, t)) return;
    if (there) put(l, I_TRACKS, t, track_weight(l, t), track_tie(l, t));
    else so_index_remove(l->index[I_TRACKS], t);
    put_lyrics(l, t, there);
}
void so_index_album(so_library *l, u32 a) {
    if (!in_index(l, I_ALBUMS, a)) return;
    if (album(l, a)->flags & B_LISTED) put(l, I_ALBUMS, a, album_weight(l, a), so_mix(album(l, a)->sign, so_hash_of(text_of(l, album(l, a)->tie))));
    else so_index_remove(l->index[I_ALBUMS], a);
}
void so_index_artist(so_library *l, u32 a) {
    if (!in_index(l, I_ARTISTS, a)) return;
    if (artist(l, a)->tracks) put(l, I_ARTISTS, a, artist_weight(l, a), artist(l, a)->sign);
    else so_index_remove(l->index[I_ARTISTS], a);
}
void so_index_playlist(so_library *l, u32 p) {
    if (p < L_FIRST || !in_index(l, I_PLAYLISTS, p)) return;
    if (so_visible(l, SOTTO_PLAYLIST, p)) put(l, I_PLAYLISTS, p, 0, p);
    else so_index_remove(l->index[I_PLAYLISTS], p);
}
void so_index_weigh(so_library *l, u32 t) { // call after a play or a changed heart
    u32 a = part(l, track(l, t)->part)->album, who = album(l, a)->artist_id;
    if (in_index(l, I_TRACKS, t)) so_index_weight(l->index[I_TRACKS], t, track_weight(l, t));
    if (in_index(l, I_ALBUMS, a)) so_index_weight(l->index[I_ALBUMS], a, album_weight(l, a));
    if (who && in_index(l, I_ARTISTS, who)) so_index_weight(l->index[I_ARTISTS], who, artist_weight(l, who));
}

bool so_library_work(so_library *l) {
    static const u8 order[4] = { I_ARTISTS, I_ALBUMS, I_PLAYLISTS, I_TRACKS }; // small tables first, so that an early search finds these
    if (l->broken || l->indexed[I_TRACKS] == UINT32_MAX) return false;
    if (!l->lines) { // lines is made last: when it exists, the indexes do too
        if (!l->scratch && !(l->scratch = so_scratch_new())) return false;
        for (u32 i = 0; i < 4; i++) if (!l->index[i] && !(l->index[i] = so_index_new())) return false;
        if (!(l->lines = so_lines_new())) return false;
        for (u32 i = 0; i < 4; i++) l->indexed[i] = 1;
    }
    so_settle(l);
    const u32 count[4] = { so_count(l, TRACKS), so_count(l, ALBUMS), so_count(l, ARTISTS), l->list_count };
    for (u32 i = 0, left = 64; i < 4; i++) {
        u32 kind = order[i];
        for (; l->indexed[kind] < count[kind] && left; left--) {
            u32 id = l->indexed[kind]++;
            if (kind == I_TRACKS && so_there(l, id)) so_index_track(l, id, true);
            else if (kind == I_ALBUMS) so_index_album(l, id);
            else if (kind == I_ARTISTS) so_index_artist(l, id);
            else if (kind == I_PLAYLISTS) so_index_playlist(l, id);
        }
        if (!left) return true;
        l->indexed[kind] = UINT32_MAX;
    }
    return false;
}
void so_library_answer_early(so_library *l) { l->early = true; }
i32 so_library_answered_early(so_library *l) {
    if (!l->early) return 0;
    l->early = so_library_work(l);
    return l->early ? 1 : -1;
}

// ---- Finding ----
// How the typed text fits a name:
//   BEGINS        it is the beginning of the name
//   LAST_NAME     it is the last word or words of the name
//   ARTIST_TITLE  it is the artist and the title together, without the part of the title after ":" or "("
//   ARTIST_WHOLE  it is the artist and the whole title together
//   WHOLE         it is the whole name
enum { BEGINS = 1, LAST_NAME, ARTIST_TITLE, ARTIST_WHOLE, WHOLE };
static u32 fits_name(so_str name_, so_str folded) {
    char room[SO_FOLD_ROOM(1000)], *at = room;
    u32 n = so_text_fold((so_str){ name_.at, SO_MIN(name_.size, 1000u) }, room, sizeof room, NULL);
    for (u32 i = 0; i < 2; i++) {
        if (n >= folded.size && !memcmp(at, folded.at, folded.size)) return n == folded.size ? WHOLE : BEGINS;
        if (n <= 4 || memcmp(at, "the ", 4)) break;
        at += 4;
        n -= 4;
    }
    return n > folded.size && at[n - folded.size - 1] == ' ' && !memcmp(at + n - folded.size, folded.at, folded.size) ? LAST_NAME : 0;
}
static so_str name_in(const so_library *l, u32 kind, u32 id) {
    return text_of(l, kind == I_TRACKS ? track(l, id)->title : kind == I_ALBUMS ? album(l, id)->title : name(l, artist(l, id)->name)->text);
}

static bool is_joint(so_str s) { so_str guests; return so_first_artist(s, &guests) != s.size || so_before_joint(s).size != s.size; } // "A & B" or "A feat. B"
// Artist and title together, in either order, with no word left over: "joni mitchell blue", "help beatles".
static u32 fits_artist(const so_library *l, u32 kind, u32 id, so_str folded) {
    char room[SO_FOLD_ROOM(300)], *who = room, title[SO_FOLD_ROOM(300)];
    so_str a = text_of(l, name(l, kind == I_TRACKS ? track(l, id)->name : album(l, id)->who)->text), t = name_in(l, kind, id);
    u32 n = so_text_fold((so_str){ a.at, SO_MIN(a.size, 300u) }, room, sizeof room, NULL);
    for (u32 the = 0; the < 2 && n; the++) {
        so_str rest = folded;
        if (rest.size > n + 1 && !memcmp(rest.at, who, n) && rest.at[n] == ' ') rest = (so_str){ rest.at + n + 1, rest.size - n - 1 };
        else if (rest.size > n + 1 && !memcmp(rest.at + rest.size - n, who, n) && rest.at[rest.size - n - 1] == ' ') rest.size -= n + 1;
        if (rest.size < folded.size) {
            for (u32 part_ = 0; part_ < 2; part_++) {
                u32 end = SO_MIN(t.size, 300u);
                for (u32 i = 1; i + 1 < end && part_; i++) if (t.at[i] == ':' || (t.at[i] == ' ' && strchr("([", t.at[i + 1]))) end = i;
                if (so_str_same((so_str){ title, so_text_fold((so_str){ t.at, end }, title, sizeof title, NULL) }, rest))
                    return part_ ? ARTIST_TITLE : ARTIST_WHOLE;
            }
        }
        if (n <= 4 || memcmp(who, "the ", 4)) break;
        who += 4;
        n -= 4;
    }
    return 0;
}
// Puts a single artist before the joint names that contain it, however much those are played.
static void alone_first(const so_library *l, so_hit *hit, u32 count) {
    char room[2][SO_FOLD_ROOM(300)];
    for (u32 j = 1; j < SO_MIN(count, 32u); j++) {
        so_str one = name_in(l, I_ARTISTS, hit[j].doc);
        if (one.size > 300 || is_joint(one)) continue;
        room[0][0] = ' ';
        u32 n = 1 + so_text_fold(one, room[0] + 1, sizeof room[0] - 2, NULL);
        room[0][n++] = ' ';
        for (u32 i = 0; i < j; i++) {
            so_str all = name_in(l, I_ARTISTS, hit[i].doc);
            if (all.size > 300 || !is_joint(all)) continue;
            room[1][0] = ' ';
            u32 m = 1 + so_text_fold(all, room[1] + 1, sizeof room[1] - 2, NULL), at = 0;
            room[1][m++] = ' ';
            while (at + n <= m && memcmp(room[1] + at, room[0], n)) at++;
            if (at + n > m) continue;
            so_hit x = hit[j];
            memmove(hit + i + 1, hit + i, (j - i) * sizeof *hit);
            hit[i] = x;
            break;
        }
    }
}

static u8 its_weight(const so_library *l, u32 kind, u32 id) {
    return kind == I_TRACKS ? track_weight(l, id) : kind == I_ALBUMS ? album_weight(l, id) : artist_weight(l, id);
}

// Chooses the best match of one kind for one way of fitting a name; so_library_search tries the ways from WHOLE down to
// BEGINS. A whole name beats artist and title together, which beats the last name of an artist (only if nothing has the
// typed name). What merely begins with the typed text must be well ahead of the others that do. Among artists, single
// ones come before joint ones, then the most played, then those with the most tracks. An artist is preferred to an
// album and an album to a track, unless the track is played at least twice as much as the album.
enum { WELL_AHEAD = 24 }; // the difference in weight when something is played twice as much
static u32 best_of(const so_library *l, u32 kind, const so_hit *hit, u32 count, so_str folded, u32 wanted, bool *any) {
    u32 best = 0, others = 0;
    u8 first = 0, second = 0;
    bool whole = wanted > BEGINS, together = wanted == ARTIST_TITLE || wanted == ARTIST_WHOLE, joint = false;
    for (u32 i = 0; i < SO_MIN(count, 32u); i++) {
        u32 id = hit[i].doc, fits = together ? fits_artist(l, kind, id, folded) : fits_name(name_in(l, kind, id), folded);
        if (whole ? fits != wanted : !fits || fits == LAST_NAME) continue;
        *any = true;
        u8 w = its_weight(l, kind, id);
        if (kind == I_ARTISTS) {
            bool several = is_joint(name_in(l, kind, id));
            if (best && several && !joint) continue;
            if (!best || (joint && !several)) { best = others = 0; joint = several; }
            if (best && w == first && artist(l, id)->tracks > artist(l, best)->tracks) { best = id; second = w; others++; continue; }
        }
        if (!best || w > first) { second = best ? SO_MAX(first, second) : 0; first = w; others += best != 0; best = hit[i].doc; }
        else { second = SO_MAX(second, w); others++; }
    }
    if (whole && (together || kind != I_TRACKS)) return best;
    if (!others) return folded.size >= 2 || whole ? best : 0;
    // With five songs called "Hello", none is the best match unless one is played twice as much as the others.
    if (whole) return first >= second + WELL_AHEAD ? best : 0;
    return folded.size >= 3 && (first >= second + WELL_AHEAD || others < 3) ? best : 0;
}

// The results are one block: sotto_results, the texts of the lines, then eight arrays of numbers: the ids of five kinds, the
// lines, their times, and the matches of the playlists. so_library_found_lines puts the letters of the texts behind them.
enum { OF_LYRICS = 4, LINES, TIMES, MATCHES, ARRAYS };
static size_t size_of(u32 limit) { return sizeof(sotto_results) + (size_t)limit * (sizeof(char *) + ARRAYS * 4); }
static const char **texts_of(sotto_results *r) { return (const char **)(void *)(r + 1); }
static u32 *numbers_of(sotto_results *r, u32 limit, u32 array) { return (u32 *)(void *)(texts_of(r) + limit) + (size_t)array * limit; }
static void set_pointers(sotto_results *r, u32 limit) {
    sotto_list *list[5] = { &r->tracks, &r->albums, &r->artists, &r->playlists, &r->lyrics };
    for (u32 k = 0; k < 5; k++) list[k]->ids = numbers_of(r, limit, k);
    r->lines = numbers_of(r, limit, LINES);
    r->times = numbers_of(r, limit, TIMES);
    r->matches = numbers_of(r, limit, MATCHES);
    r->texts = texts_of(r);
}
sotto_results *so_library_found_lines(sotto_results *r) {
    u32 count = r ? r->lyrics.count : 0, limit = r ? (u32)(r->albums.ids - r->tracks.ids) : 0;
    if (!count) return r;
    so_lyrics *y = so_alloc(count, sizeof *y);
    size_t size = 0;
    for (u32 i = 0; y && i < count; i++) {
        if (so_lyrics_parse(so_str_of(r->texts[i]), &y[i])) y[i] = (so_lyrics){ 0 };
        size += (r->lines[i] < y[i].count ? strlen(y[i].lines[r->lines[i]]) : 0) + 1;
    }
    sotto_results *all = y ? so_resize(r, size_of(limit) + size, 1) : NULL;
    if (!all) so_free(r);
    else set_pointers(all, limit);
    char *to = all ? (char *)all + size_of(limit) : NULL;
    for (u32 i = 0; y && i < count; i++) {
        if (all) {
            bool known = all->lines[i] < y[i].count;
            const char *s = known ? y[i].lines[all->lines[i]] : "";
            size = strlen(s) + 1;
            texts_of(all)[i] = memcpy(to, s, size);
            numbers_of(all, limit, TIMES)[i] = known && y[i].timed ? y[i].times[all->lines[i]] : UINT32_MAX;
            to += size;
        }
        so_free(y[i].lines);
    }
    so_free(y);
    return all;
}
sotto_results *so_library_search(so_library *l, const char *text_, u32 limit) {
    while (!l->early && so_library_work(l)) {}
    so_settle(l);
    limit = limit ? SO_MIN(limit, 1000u) : 50;
    char words[256], folded_room[SO_FOLD_ROOM(256)];
    so_str q = { words, so_text_clean(so_str_of(text_), words, sizeof words) }, folded = { folded_room, 0 };
    folded.size = so_text_fold(q, folded_room, sizeof folded_room, NULL);
    sotto_results *r = so_alloc(1, size_of(limit));
    so_hit *hit = so_alloc((size_t)limit * 4, sizeof *hit), *held = hit + (hit ? limit * 3 : 0); // held: for playlists, how many of the found tracks they hold
    so_line_hit *line = so_alloc(limit, sizeof *line);
    u32 *in = so_alloc(so_count(l, TRACKS) / 32 + 1, 4), *ids, n[5] = { 0 };
    if (!r || !hit || !line || !in) { so_free(r); r = NULL; goto end; }
    ids = numbers_of(r, limit, 0);
    if (l->lines && folded.size) {
        u32 lines = so_lines_find(l->lines, l->scratch, q, line, limit), found = 0;
        // The second round allows a missing word. It only runs when nothing has all of them.
        for (u32 less = 0; less < 2 && !(less && found + lines); less++) for (u32 k = 0; k < 4; k++) {
            found += n[k] = (less ? so_index_find_less : so_index_find)(l->index[k], l->scratch, q, hit + k * limit, limit);
            if (k == I_ARTISTS) alone_first(l, hit + k * limit, n[k]);
            for (u32 i = 0; i < n[k]; i++) ids[k * limit + i] = hit[k * limit + i].doc;
        }
        bool any = false;
        for (u32 wanted = WHOLE; wanted && !r->best; wanted--) {
            u32 best[3] = { 0 }, k = I_ARTISTS;
            bool of_artists = wanted == LAST_NAME, of_music = wanted == ARTIST_TITLE || wanted == ARTIST_WHOLE;
            // any: several things have this name, and none of them stands out.
            if ((of_artists && any) || (of_music && !memchr(folded.at, ' ', folded.size))) continue;
            for (u32 i = 0; i < 3; i++) if (i == I_ARTISTS ? !of_music : !of_artists) best[i] = best_of(l, i, hit + i * limit, n[i], folded, wanted, &any);
            if (!best[k]) k = best[I_ALBUMS] ? I_ALBUMS : I_TRACKS;
            if (k == I_ALBUMS && best[I_TRACKS]
                && its_weight(l, I_TRACKS, best[I_TRACKS]) >= its_weight(l, I_ALBUMS, best[I_ALBUMS]) + WELL_AHEAD) k = I_TRACKS;
            if ((r->best = best[k])) r->best_kind = SOTTO_TRACK + k;
        }
        for (u32 i = 0; i < n[I_TRACKS]; i++) in[ids[i] / 32] |= 1u << ids[i] % 32;
        // Playlists with these words in the title come first, then those that hold the most of the tracks found.
        u32 *to = ids + 3 * limit, titles = n[3];
        for (u32 p = L_LIKED; p < l->list_count; p++) {
            u32 inside = 0, i = 0;
            if (!so_visible(l, SOTTO_PLAYLIST, p)) continue;
            while (i < titles && to[i] != p) i++;
            if (i < titles) continue;
            for (u32 e = 0; e < l->lists[p].count; e++) { const so_entry *x = &l->lists[p].entry[e]; inside += !x->dead && in[x->id / 32] >> x->id % 32 & 1; }
            if (!inside) continue;
            for (i = n[3]; i > titles && held[i - 1].score < (float)inside; i--) if (i < limit) { held[i] = held[i - 1]; to[i] = to[i - 1]; }
            if (i < limit) { held[i] = (so_hit){ p, (float)inside }; to[i] = p; n[3] = SO_MIN(n[3] + 1, limit); }
        }
        for (u32 i = 0; i < lines; i++) if (!(in[line[i].doc / 32] >> line[i].doc % 32 & 1)) {
            texts_of(r)[n[OF_LYRICS]] = text(l, more(l, line[i].doc)->lyrics);
            numbers_of(r, limit, OF_LYRICS)[n[OF_LYRICS]] = line[i].doc;
            numbers_of(r, limit, LINES)[n[OF_LYRICS]++] = line[i].line;
        }
        for (u32 i = titles; i < n[3]; i++) numbers_of(r, limit, MATCHES)[i] = (u32)held[i].score;
    }
    static const u8 kinds[5] = { SOTTO_TRACK, SOTTO_ALBUM, SOTTO_ARTIST, SOTTO_PLAYLIST, SOTTO_TRACK };
    sotto_list *list[5] = { &r->tracks, &r->albums, &r->artists, &r->playlists, &r->lyrics };
    for (u32 k = 0; k < 5; k++) *list[k] = (sotto_list){ .kind = kinds[k], .count = n[k] };
    set_pointers(r, limit);
end:
    so_free(hit);
    so_free(line);
    so_free(in);
    return r;
}

sotto_list *so_library_recent_searches(so_library *l) { return so_list_entries(l, L_SEARCHES, true, 20); }
