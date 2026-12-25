// Decides which tracks form an album, and who the artist of an album is.
//
// The rules for files (a server says itself which tracks belong together):
//   1. Only the tags and the folder of a track count, never the order in which files were found.
//   2. A folder "CD1" or "Side B" counts as the folder above it, and "Title (Disc 2)" as "Title". Both give the disc
//      number when the tags do not. A folder with the name of its album is no disc folder: there is an album "LP3".
//   3. A track without an album tag is in no album. It is found under its artist and in search.
//   4. Tracks with the same title in the same folder are one album unless their album artists or MusicBrainz releases
//      differ. When the folder also holds other albums, tracks without an album artist need the same artist too.
//   5. A second copy of tracks that are already there (another codec, another year) is a separate album: no album holds
//      its tracks twice.
//   6. Tracks in different folders are one album when they complete each other (no number twice) and have the same
//      release, or the same album artist and year, or are marked as a compilation with the same year and codec. Two
//      complete copies stay two albums.
//   7. The album artist is the one in the tags; otherwise whoever made more than half of the tracks ("feat." left out);
//      otherwise several artists, which is number 0.
#include "library_data.h"

#define LONGEST 1000u // how much of a title or a name is compared, in bytes
static inline char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool begins(const char *at, const char *end, const char *word) {
    while (*word && at < end && lower(*at) == *word) { at++; word++; }
    return !*word;
}
static so_str cut(so_str s, u32 from, u32 to) { // without the spaces at both ends
    while (from < to && s.at[from] == ' ') from++;
    while (to > from && s.at[to - 1] == ' ') to--;
    return (so_str){ s.at + from, to - from };
}
static inline bool opens(char c) { return c == '(' || c == '[' || c == '{'; }

// ---- Reading names ----
// Finds where the guests begin. In a title only "(feat. B)" and "feat. B" are certain; in an artist a lower-case "A ft
// B" is too. "Little Feat" is not a guest.
static u32 find_guests(so_str s, bool title, so_str *guests) {
    static const char *const word[] = { "featuring ", "feat. ", "feat ", "ft. ", "ft ", "feat.", "ft." };
    for (u32 i = 1; i + 4 < s.size; i++) {
        bool open = opens(s.at[i - 1]);
        if (!open && s.at[i - 1] != ' ') continue;
        if (lower(s.at[i]) != 'f') continue;
        for (u32 w = 0; w < SO_LEN(word); w++) {
            u32 size = (u32)strlen(word[w]), end = s.size;
            bool dot = strchr(word[w], '.') != NULL;
            if (!begins(s.at + i, s.at + s.size, word[w]) || (!dot && !open && (title || (w && s.at[i] != 'f')))) continue;
            if (open) for (u32 j = i; j < s.size; j++) if (strchr(")]}", s.at[j])) { end = j; break; }
            *guests = cut(s, i + size, end);
            u32 before = cut(s, 0, open ? i - 1 : i).size;
            if (before && guests->size && !strchr("&,", guests->at[0])) return before;
        }
    }
    *guests = (so_str){ s.at, 0 };
    return s.size;
}
u32 so_first_artist(so_str artist, so_str *guests) { return find_guests(artist, false, guests); }

// The part before "&", "and", "," and so on. It only serves to see that "A & B" goes with "A", never to split a name.
so_str so_before_joint(so_str s) {
    static const char *const joint[] = { " & ", " and ", ", ", " x ", " vs", " with ", "/", " + ", ";", " y ", " und ", " et " };
    for (u32 i = 1; i < s.size; i++) if (strchr(" ,/;", s.at[i]))
        for (u32 j = 0; j < SO_LEN(joint); j++) if (begins(s.at + i, s.at + s.size, joint[j])) return cut(s, 0, i);
    return s;
}

// Reads "CD 2", "disc-02" or "Disk2: The Rest": returns the number, and in after the place where it ends. records:
// "LP", "vinyl", "DVD" and "side" count too.
static u32 disc_word(const char *at, const char *end, bool records, const char **after) {
    static const char *const word[] = { "cd", "disc", "disk", "disque", "lp", "vinyl", "dvd", "side" };
    for (u32 w = records ? SO_LEN(word) : 4; w-- > 0;) if (begins(at, end, word[w])) {
        const char *p = at + strlen(word[w]);
        while (p < end && strchr(" ._#-", *p)) p++;
        u32 n = 0, digits = 0;
        static const char *const number[] = { "one", "two", "three", "four", "five", "six" };
        for (u32 i = 0; i < SO_LEN(number); i++)
            if (begins(p, end, number[i]) && (p + strlen(number[i]) == end || !((p[strlen(number[i])] | 32) >= 'a' && (p[strlen(number[i])] | 32) <= 'z'))) {
                *after = p + strlen(number[i]);
                return i + 1;
            }
        if (*word[w] == 's' && p > at + 4 && p < end && lower(*p) >= 'a' && lower(*p) <= 'z' && (p + 1 == end || strchr(" -_:.,()[]", p[1]))) {
            *after = p + 1;
            return (u32)(lower(*p) - 'a') + 1;
        }
        for (; p < end && *p >= '0' && *p <= '9'; p++) { n = n * 10 + (u32)(*p - '0'); if (++digits > 3) return 0; } // some box sets have 330 discs
        *after = p;
        return n;
    }
    return 0;
}
u32 so_disc_of(so_str *name) {
    so_str s = cut(*name, 0, name->size);
    if (!s.size) return 0;
    const char *end = s.at + s.size, *after;
    if (strchr(")]}", end[-1])) {
        const char *open = end - 1;
        while (open > s.at && !opens(*open)) open--;
        u32 n = opens(*open) ? disc_word(open + 1, end, true, &after) : 0;
        if (!n || !strchr(")]} :-,/", *after)) return 0;
        s = cut(s, 0, (u32)(open - s.at));
        if (s.size) *name = s;
        return s.size ? n : 0;
    }
    for (u32 i = s.size; i-- > 1;) {
        if (!strchr(" -_,:.", s.at[i - 1])) continue;
        u32 n = disc_word(s.at + i, end, false, &after);
        if (!n || after != end) continue;
        while (i && strchr(" -_,:.", s.at[i - 1])) i--;
        if (!i) return 0;
        *name = (so_str){ s.at, i };
        return n;
    }
    return 0;
}

// Splits a path into the folder and the name of the file. Android writes the "/" of a document as "%2F".
void so_folder_of(so_str path, so_str *in, so_str *file) {
    u32 i = path.size, step = 1;
    while (i-- > 0) {
        if (path.at[i] == '/' || path.at[i] == '\\') break;
        if (path.at[i] == '%' && path.size - i > 2 && path.at[i + 1] == '2' && lower(path.at[i + 2]) == 'f') { step = 3; break; }
    }
    if (i == UINT32_MAX) { *in = (so_str){ path.at, 0 }; *file = path; return; }
    *in = (so_str){ path.at, i };
    *file = (so_str){ path.at + i + step, path.size - i - step };
}
static bool same_name(so_str a, so_str b) {
    for (u32 i = 0; i < a.size && a.size == b.size; i++) if (lower(a.at[i]) != lower(b.at[i])) return false;
    return a.size == b.size;
}
u32 so_disc_folder(so_str name) {
    const char *end = name.at + name.size, *after;
    u32 n = disc_word(name.at, end, true, &after);
    return n && (after == end || strchr(" -_:.,([", *after)) ? n : 0;
}
// The folder of the album, without that of the disc.
static so_str album_folder(so_str path, so_str title, u32 *disc) {
    so_str in, file, above, last;
    so_folder_of(path, &in, &file);
    so_folder_of(in, &above, &last);
    if (!last.size) return in;
    if (same_name(last, title)) return in;
    u32 n = so_disc_folder(last);
    if (n) { *disc = n; return above; }
    so_str cut_off = last;
    if ((n = so_disc_of(&cut_off))) { *disc = n; return (so_str){ in.at, (u32)(cut_off.at + cut_off.size - in.at) }; }
    return in;
}

static bool is_one_of(so_str folded, const char *const *words, u32 count) {
    for (u32 i = 0; i < count; i++) if (strlen(words[i]) == folded.size && !memcmp(words[i], folded.at, folded.size)) return true;
    return false;
}
static bool means_many(so_str folded) {
    static const char *const word[] = { "various artists", "various", "va", "v a", "various artist", "varios artistas", "varios", "varios interpretes",
        "artistes divers", "artistes varies", "divers", "multi interpretes", "verschiedene interpreten", "verschiedene", "diverse", "diverse interpreten",
        "diverse artister", "diverse artiesten", "vari artisti", "artisti vari", "aa vv", "vv aa", "blandade artister", "varios artistas interpretes" };
    return is_one_of(folded, word, SO_LEN(word));
}
// What Windows and iTunes write for an unknown artist, in the language of the computer.
static bool unknown_artist(so_str s, so_str folded) {
    static const char *const word[] = { "unknown artist", "unbekannter kunstler", "unbekannter interpret", "artiste inconnu", "artista desconocido",
        "artista sconosciuto", "artista desconhecido", "onbekende artiest", "nieznany wykonawca", "okand artist", "неизвестныи исполнитель",
        "不明なあーてぃすと", "未知艺术家", "未知艺人" };
    return is_one_of(folded, word, SO_LEN(word)) || so_str_same(s, SO_STR("<unknown>"));
}
static const char many_release[] = "89ad4ac3-39f7-470e-963a-56509c546377"; // "Various Artists" at MusicBrainz

// ---- Rows found by their contents ----
typedef struct fold { char at[SO_FOLD_ROOM(LONGEST)]; u32 size; } fold;
static so_str fold_of(so_str s, fold *f) {
    f->size = so_text_fold((so_str){ s.at, SO_MIN(s.size, LONGEST) }, f->at, sizeof f->at, NULL);
    return (so_str){ f->at, f->size };
}

static void mark(so_library *l, so_u32s *queue, u32 *flags, u32 bit, u32 id) {
    if (*flags & bit) return;
    if (so_push(l, queue, id)) *flags |= bit;
}
static void family_dirty(so_library *l, u32 f) { if (f && !family(l, f)->dirty) mark(l, &l->families, &family_edit(l, f)->dirty, 1, f); }
static void album_dirty(so_library *l, u32 a) {
    if (a && !(album(l, a)->flags & B_DIRTY)) { so_album *b = album_edit(l, a); u32 f = b->flags; mark(l, &l->albums, &f, B_DIRTY, a); b->flags = (u16)f; }
}
static void artist_dirty(so_library *l, u32 a) { if (a && !(artist(l, a)->flags & A_DIRTY)) mark(l, &l->artists, &artist_edit(l, a)->flags, A_DIRTY, a); }

// When a server has two artists with the same name, a name that came without an id goes to the one whose id sorts
// first, whichever came first.
static void take_names(so_library *l, u32 from, u32 to) {
    u32 kept_ = 0, moved = 0;
    for (u32 n = artist(l, from)->names, next; n; n = next) {
        next = name(l, n)->artist_next;
        u32 *to_chain = name(l, n)->key ? &kept_ : &moved;
        name_edit(l, n)->artist_next = *to_chain;
        *to_chain = n;
        if (to_chain == &moved) name_edit(l, n)->artist = to;
    }
    artist_edit(l, from)->names = kept_;
    artist_edit(l, to)->names = moved;
    if (!moved) return;
    for (u32 p = 1; p < so_count(l, PARTS); p++) if (part(l, p)->who && name(l, part(l, p)->who)->artist == to) album_dirty(l, part(l, p)->album);
    for (u32 n = moved; n; n = name(l, n)->artist_next) for (u32 t = name(l, n)->first; t; t = more(l, t)->name_next)
        album_dirty(l, part(l, track(l, t)->part)->album);
    artist_dirty(l, from);
    artist_dirty(l, to);
}

// Finds or adds the artist of a name. Case, accents and "The" make no difference. Two artists of a server with the same
// name stay two, because their ids differ.
static u32 artist_of(so_library *l, so_str text_, u32 key) {
    fold f;
    so_str s = fold_of(text_, &f);
    if (s.size > 4 && !memcmp(s.at, "the ", 4)) s = (so_str){ s.at + 4, s.size - 4 };
    u32 folded = so_text_intern(l, s), by_name = so_mix(folded, 1), by_key = so_mix(key, 2), found = 0, same = 0;
    if (key) for (u32 at = 0, a; (a = so_map_next(&l->map[MAP_ARTIST], by_key, &at));) if (artist(l, a)->key == key) return a;
    for (u32 at = 0, a; (a = so_map_next(&l->map[MAP_ARTIST], by_name, &at));)
        if (artist(l, a)->folded == folded && (!same || so_by_text(l, artist(l, a)->key, artist(l, same)->key) < 0)) same = a;
    if (same && (!key || !artist(l, same)->key)) found = same;
    if (!found) {
        if (!(found = so_add_row(l, ARTISTS))) return 0;
        *artist_edit(l, found) = (so_artist){ .folded = folded };
        so_map_put(l, MAP_ARTIST, by_name, found);
    }
    if (key) { artist_edit(l, found)->key = key; so_map_put(l, MAP_ARTIST, by_key, found); }
    if (same && same != found && so_by_text(l, key, artist(l, same)->key) < 0) take_names(l, same, found);
    return found;
}
static u32 find_name(const so_library *l, u32 t, u32 key) {
    for (u32 at = 0, n; (n = so_map_next(&l->map[MAP_NAME], so_mix(t, key), &at));) if (name(l, n)->text == t && name(l, n)->key == key) return n;
    return 0;
}
static u32 name_of(so_library *l, so_str s, so_str key) {
    if (!s.size) return 0;
    u32 t = so_text_intern(l, s), k = so_text_intern(l, key), n = find_name(l, t, k), a;
    if (n) return n;
    if (!(a = artist_of(l, s, k)) || !(n = so_add_row(l, NAMES))) return 0;
    *name_edit(l, n) = (so_name){ .text = t, .key = k, .artist = a, .artist_next = artist(l, a)->names };
    artist_edit(l, a)->names = n;
    so_map_put(l, MAP_NAME, so_mix(t, k), n);
    return n;
}
u32 so_put_name(so_library *l, u32 a, so_str s, so_str key) {
    if (!s.size) return a;
    u32 t = so_text_intern(l, s), k = so_text_intern(l, key), n = find_name(l, t, k);
    if (n) return name(l, n)->artist;
    bool there = a && a < so_count(l, ARTISTS);
    fold f;
    so_str folded = fold_of(s, &f);
    if (folded.size > 4 && !memcmp(folded.at, "the ", 4)) folded = (so_str){ folded.at + 4, folded.size - 4 };
    // This number already belongs to another artist.
    if (there && artist(l, a)->names && !(k && artist(l, a)->key == k) && !so_str_same(text_of(l, artist(l, a)->folded), folded)) there = false;
    if (there && !artist(l, a)->names) {
        *artist_edit(l, a) = (so_artist){ .folded = so_text_intern(l, folded) };
        so_map_put(l, MAP_ARTIST, so_mix(artist(l, a)->folded, 1), a);
    }
    if (!there) return name(l, name_of(l, s, key))->artist;
    if (k && !artist(l, a)->key) { artist_edit(l, a)->key = k; so_map_put(l, MAP_ARTIST, so_mix(k, 2), a); }
    if (!(n = so_add_row(l, NAMES))) return 0;
    *name_edit(l, n) = (so_name){ .text = t, .key = k, .artist = a, .artist_next = artist(l, a)->names };
    artist_edit(l, a)->names = n;
    so_map_put(l, MAP_NAME, so_mix(t, k), n);
    return a;
}
static u32 genres_of(so_library *l, so_str s) {
    if (!s.size) return 0;
    u32 t = so_text_intern(l, s), hash = so_mix(t, 0), size = 0;
    for (u32 at = 0, g; (g = so_map_next(&l->map[MAP_GENRES], hash, &at));) if (genres(l, g)->text == t) return g;
    while (size < s.size && s.at[size] != '\x1f' && s.at[size] != ';') size++;
    u32 first = so_text_intern(l, cut(s, 0, size)), g = so_add_row(l, GENRES);
    if (!g) return 0;
    *genres_edit(l, g) = (so_genres){ t, first, so_genre_families(s) };
    so_map_put(l, MAP_GENRES, hash, g);
    return g;
}
static u16 format_of(so_library *l, const sotto_format *f) {
    so_format n = { f->rate, (u8)SO_MIN(f->codec, 255u), (u8)SO_MIN(f->bits, 255u), (u8)SO_MIN(f->channels, 255u), f->lossless != 0 };
    u32 hash = so_hash_of((so_str){ (const char *)&n, sizeof n });
    for (u32 at = 0, i; (i = so_map_next(&l->map[MAP_FORMAT], hash, &at));) if (!memcmp(format(l, i), &n, sizeof n)) return (u16)i;
    u32 i = so_count(l, FORMATS) < UINT16_MAX ? so_add_row(l, FORMATS) : 0;
    if (!i) return 0;
    *format_edit(l, i) = n;
    so_map_put(l, MAP_FORMAT, hash, i);
    return (u16)i;
}
// When a library is rebuilt, a track says which album it was on, and its part (one title in one folder) takes that
// number.
static void take_album(so_library *l, u32 p, u32 was) {
    if (!was || was >= so_count(l, ALBUMS) || part(l, p)->album) return;
    const so_album *b = album(l, was);
    u32 f = set(l, part(l, p)->set)->family;
    if (b->family ? b->family != f : b->first || b->flags & B_LOOSE) return;
    album_edit(l, was)->family = f;
    part_edit(l, p)->album = was;
}
static bool is_free(const so_library *l, u32 a) {
    return a && a < so_count(l, ALBUMS) && !album(l, a)->family && !album(l, a)->first && !(album(l, a)->flags & B_LOOSE);
}
static u32 new_album(so_library *l, u32 family_) {
    u32 a = so_add_row(l, ALBUMS);
    if (a) *album_edit(l, a) = (so_album){ .family = family_ };
    return a;
}

static u32 set_of(so_library *l, so_str path, so_str title) {
    fold f;
    u32 folded = so_text_intern(l, fold_of(title, &f)), where = so_text_intern(l, path), family_ = 0, folder_ = 0;
    for (u32 at = 0, i; !family_ && (i = so_map_next(&l->map[MAP_FAMILY], so_mix(folded, 0), &at));) if (family(l, i)->title == folded) family_ = i;
    if (!family_) {
        if (!(family_ = so_add_row(l, FAMILIES))) return 0;
        *family_edit(l, family_) = (so_family){ .title = folded };
        so_map_put(l, MAP_FAMILY, so_mix(folded, 0), family_);
    }
    for (u32 at = 0, i; !folder_ && (i = so_map_next(&l->map[MAP_FOLDER], so_mix(where, 0), &at));) if (folder(l, i)->path == where) folder_ = i;
    if (!folder_) {
        if (!(folder_ = so_add_row(l, FOLDERS))) return 0;
        *folder_edit(l, folder_) = (so_folder){ .path = where };
        so_map_put(l, MAP_FOLDER, so_mix(where, 0), folder_);
    }
    u32 hash = so_mix(folder_, family_);
    for (u32 at = 0, i; (i = so_map_next(&l->map[MAP_SET], hash, &at));) if (set(l, i)->folder == folder_ && set(l, i)->family == family_) return i;
    u32 s = so_add_row(l, SETS);
    if (!s) return 0;
    *set_edit(l, s) = (so_set){ .folder = folder_, .family = family_, .family_next = family(l, family_)->first, .folder_next = folder(l, folder_)->first };
    family_edit(l, family_)->first = folder_edit(l, folder_)->first = s;
    so_map_put(l, MAP_SET, hash, s);
    return s;
}

bool so_is_no_album(so_str title) {
    fold f;
    so_str folded = fold_of(title, &f);
    static const char *const word[] = { "unknown album", "unbekanntes album", "album inconnu", "album desconocido", "album sconosciuto", "album desconhecido",
        "onbekend album", "nieznany album", "okant album", "неизвестныи альбом", "不明なあるばむ", "未知专辑" };
    return !folded.size || is_one_of(folded, word, SO_LEN(word)) || so_str_same(title, SO_STR("<unknown>"));
}

static void count_name(so_library *l, u32 n, u32 by) {
    if (!n) return;
    name_edit(l, n)->count += by;
    artist_dirty(l, name(l, n)->artist);
}

u32 so_part_hash(const so_part *p) {
    if (p->flags & P_SERVER) return so_mix(p->key, 1);
    return so_mix(so_mix(p->set, p->who), so_mix(p->mb, (u32)p->year << 16 | (u32)p->codec << 8 | p->flags));
}

// Finds or adds the part a track belongs to. disc is set from the folder or the title when the tags have none. was is
// the album the track was on, for a row that waited for its track.
static u32 part_of(so_library *l, const so_track_in *t, u32 first_artist, u32 *disc, u32 was) {
    so_part p = { .year = (u16)SO_MIN(t->year, 9999u) };
    so_str title = t->album, guests, by = t->album_artist;
    fold f;
    so_str folded = fold_of(by, &f);
    bool none = so_is_no_album(title);
    if (unknown_artist(by, folded)) by.size = 0;
    else if (means_many(folded) || so_str_same(t->mb_album_artist, so_str_of(many_release))) p.flags = P_ARTIST | P_MANY;
    if (by.size && !(p.flags & P_MANY)) {
        p.flags = P_ARTIST;
        p.artist = so_text_intern(l, by);
        for (u32 i = 0; i < by.size; i++) if (by.at[i] == ';' || by.at[i] == '\x1f') by.size = i;
        by.size = so_first_artist(by, &guests);
        // The key that a server gives is that of the artist of the track. It is also right for the album artist when
        // the names are the same.
        so_str key = first_artist && so_str_same(text_of(l, name(l, first_artist)->text), by) ? text_of(l, name(l, first_artist)->key) : SO_STR("");
        p.who = name_of(l, by, key);
    } else if (!(p.flags & P_MANY)) p.who = first_artist;
    if (none && !t->album_key.size) {
        p = (so_part){ .year = p.year, .who = first_artist, .flags = P_LOOSE };
    } else {
        u32 from_title = 0, from_folder = 0;
        if (t->compilation) p.flags |= P_COMPILATION;
        if (t->album_key.size) {
            p.flags |= P_SERVER;
            p.key = so_text_intern(l, t->album_key);
            p.year = 0;
            if (!(p.flags & P_ARTIST)) p.who = 0;
        } else {
            so_str path = album_folder(t->key, title, &from_folder);
            from_title = so_disc_of(&title);
            if (!(p.set = set_of(l, path, title))) return 0;
            p.mb = so_text_intern(l, t->mb_album);
            p.codec = (u8)t->format.codec;
        }
        p.title = so_text_intern(l, title);
        if (!*disc) *disc = from_folder ? from_folder : from_title;
    }
    p.sort_title = so_text_intern(l, t->sort_album);
    bool server = p.flags & P_SERVER;
    u32 hash = so_part_hash(&p);
    for (u32 at = 0, i; (i = so_map_next(&l->map[MAP_PART], hash, &at));) {
        const so_part *q = part(l, i);
        if (server ? q->key != p.key || !(q->flags & P_SERVER)
                   : q->set != p.set || q->who != p.who || q->mb != p.mb || q->title != p.title || q->year != p.year || q->codec != p.codec
                       || q->artist != p.artist || q->sort_title != p.sort_title || q->flags != p.flags) continue;
        // The key of the server tells its albums apart; the other fields are what it said last.
        if (p.sort_title && p.sort_title != q->sort_title) { part_edit(l, i)->sort_title = p.sort_title; album_dirty(l, q->album); }
        // The artist of an album only has an id when a track is by the same artist. A name with an id wins over one
        // without, and of two ids the one that sorts first wins.
        if (server && p.who && q->who && p.who != q->who && name(l, p.who)->text == name(l, q->who)->text && name(l, q->who)->key
            && (!name(l, p.who)->key || so_by_text(l, name(l, q->who)->key, name(l, p.who)->key) < 0)) p.who = q->who;
        if (server && (p.title != q->title || p.who != q->who || p.artist != q->artist || p.flags != q->flags)) {
            so_part *e = part_edit(l, i);
            if (e->flags & P_ARTIST) count_name(l, e->who, 0u - e->count);
            if (p.flags & P_ARTIST) count_name(l, p.who, e->count);
            e->title = p.title; e->who = p.who; e->artist = p.artist; e->flags = p.flags;
            album_dirty(l, q->album);
        }
        if (q->set) take_album(l, i, was);
        return i;
    }
    u32 i = so_add_row(l, PARTS);
    if (!i) return 0;
    if (p.set) {
        p.set_next = set(l, p.set)->first;
        set_edit(l, p.set)->first = i;
    } else {
        if (!(p.album = is_free(l, was) ? was : new_album(l, 0))) return 0;
        so_album *b = album_edit(l, p.album);
        b->first = i;
        if (p.flags & P_LOOSE) b->flags = B_LOOSE;
        if (l->recovering && p.album != was) b->flags |= B_GUESS;
    }
    *part_edit(l, i) = p;
    so_map_put(l, MAP_PART, hash, i);
    if (p.set) take_album(l, i, was);
    return i;
}

// ---- Tracks ----
static void credit_drop(so_library *l, u32 t) {
    for (u32 c = track(l, t)->credits, next; c; c = next) {
        next = credit(l, c)->next;
        *credit_edit(l, c) = (so_credit){ .next = l->free_credit };
        l->free_credit = c;
    }
    track_edit(l, t)->credits = 0;
}
static void credit_add(so_library *l, u32 t, so_str who) {
    u32 n = name_of(l, who, SO_STR("")), c, last = 0;
    // The same name without an id means the artist of the track, not another one with that name.
    if (!n || artist(l, name(l, n)->artist)->folded == artist(l, so_track_artist(l, t))->folded) return;
    for (c = track(l, t)->credits; c; last = c, c = credit(l, c)->next) if (name(l, credit(l, c)->name)->artist == name(l, n)->artist) return;
    if ((c = l->free_credit)) l->free_credit = credit(l, c)->next;
    else if (!(c = so_add_row(l, CREDITS))) return;
    *credit_edit(l, c) = (so_credit){ .track = t, .name = n };
    if (last) credit_edit(l, last)->next = c; else track_edit(l, t)->credits = c;
}
// "A feat. B" adds both. credit_add() leaves out whoever is already the artist of the track.
static void credit_artist(so_library *l, u32 t, so_str who) {
    so_str guests;
    who = cut(who, 0, who.size);
    who.size = so_first_artist(who, &guests);
    if (track(l, t)->name) credit_add(l, t, who);
    if (guests.size) credit_add(l, t, guests);
}

static so_str next_of(so_str *list) { // takes the first entry from a list separated by \x1f or ;
    u32 i = 0;
    while (i < list->size && list->at[i] != '\x1f' && list->at[i] != ';') i++;
    so_str one = cut(*list, 0, i);
    i = SO_MIN(i + 1, list->size);
    *list = (so_str){ list->at + i, list->size - i };
    return one;
}

// Who made a track, without guests: the first of its artists, otherwise the album artist if that is a single one.
// given: it was the first of its artists.
so_str so_main_artist(const so_track_in *t, bool *given) {
    fold f;
    so_str list = t->artists.size ? t->artists : t->artist, first = next_of(&list), guests;
    if (!first.size) first = cut(t->artist, 0, t->artist.size);
    *given = first.size && !unknown_artist(first, fold_of(first, &f));
    if (!*given) {
        list = t->album_artist;
        first = next_of(&list);
        if (means_many(fold_of(first, &f)) || unknown_artist(first, fold_of(first, &f))) first.size = 0;
    }
    if (first.size) first.size = so_first_artist(first, &guests);
    return first;
}

static i16 decibels(float v) { return v != v ? INT16_MIN : (i16)(SO_MIN(SO_MAX(v, -300.0f), 300.0f) * 100 + (v < 0 ? -0.5f : 0.5f)); }
static u16 peak(float v) { return v != v || v < 0 ? UINT16_MAX : (u16)(SO_MIN(v, 3.9f) * 16384 + 0.5f); }

static void vote(u32 *into, u32 *votes, u32 for_, u32 weight) { // a majority vote on what takes the place of something
    if (*into == for_) *votes += weight;
    else if (*votes > weight) *votes -= weight;
    else { *into = for_; *votes = weight; }
}

// Reports that a cover which may be on the screen has a new picture. When that is not certain, it is reported anyway.
static void picture_changed(so_library *l, u32 row, const so_track *was, const so_more *had, const so_track *a, const so_more *m) {
    if (l->replaying || !was->cover || !a->shown) return;
    bool sure = had->picture && m->picture;
    if (was->cover == a->cover && (sure ? had->picture == m->picture : had->stamp == m->stamp)) return;
    if (l->pictures_lost || l->pictures.count >= 4096 || !so_reserve(&l->pictures.at, &l->pictures.room, (u64)l->pictures.count + 1)) l->pictures_lost = true;
    else l->pictures.at[l->pictures.count++] = row;
}

u32 so_put_track(so_library *l, u32 row, const so_track_in *t, u32 added) {
    bool fresh = !row;
    if (fresh && (!(row = so_add_row(l, TRACKS)) || so_add_row(l, MORE) != row)) { l->broken = true; return 0; }
    if (so_there(l, row)) so_unlink(l, row);
    so_track a = *track(l, row);
    so_more m = *more(l, row);
    u32 old_part = a.part, old_name = a.name, key = a.key, was = 0;
    bool waited = !fresh && so_waits(l, row);
    if (waited) {
        was = m.record;
        so_map_remove(l, MAP_KEY, m.size, row);
        m.record = 0;
    }
    const so_track before = a;
    const so_more had = m;
    const so_album *on = album(l, part(l, a.part)->album);
    if (a.cover && (on->flags & B_LOOSE || on->cover == row)) a.shown = 1;
    credit_drop(l, row);
    a.credits = 0;

    // The key. Another track may have had it, when files changed places.
    u32 hash = so_hash_of(t->key);
    if (!key || !so_str_same(text_of(l, key), t->key)) {
        for (u32 at = 0, r; (r = so_map_next(&l->map[MAP_KEY], hash, &at));) if (so_str_same(text_of(l, track(l, r)->key), t->key)) {
            if (so_there(l, r)) so_unlink(l, r);
            so_map_remove(l, MAP_KEY, hash, r);
            so_track *other = track_edit(l, r);
            key = other->key;
            other->key = 0;
            other->flags |= T_GONE;
            break;
        }
        u32 waits = so_row_waiting(l, t->key);
        if (waits && waits != row) { // in a rebuilt library: this row now has the key that the other one waited for
            so_map_remove(l, MAP_KEY, hash, waits);
            so_more *w = more_edit(l, waits);
            w->size = w->stamp = 0;
        }
        if (a.key) so_map_remove(l, MAP_KEY, so_hash_of(text_of(l, a.key)), row);
        if (!key || key == a.key) key = so_text_add(l, t->key);
        l->unused += a.key && key != a.key ? text_of(l, a.key).size + 1 : 0;
        a.key = key;
        so_map_put(l, MAP_KEY, hash, row);
    }

    bool given;
    so_str first = so_main_artist(t, &given), list, guests;
    // Without the guests, the id may be the wrong one: some servers have "A feat. B" as an artist of its own.
    bool all = first.at == t->artist.at ? first.size == t->artist.size : so_str_same(first, t->artist);
    a.name = name_of(l, first, all ? t->artist_key : SO_STR(""));
    so_str reading = a.name ? text_of(l, name(l, a.name)->sort) : t->sort_artist; // always the one that sorts first, whichever file came first
    if (a.name && t->sort_artist.size && (!reading.size || strcmp(t->sort_artist.at, reading.at) < 0)) {
        name_edit(l, a.name)->sort = so_text_intern(l, t->sort_artist);
        artist_dirty(l, name(l, a.name)->artist);
    }
    a.artist = so_text_intern(l, given && t->artist.size ? t->artist : given || !first.size ? first : t->album_artist);
    a.disc = 0;
    u32 disc = SO_MIN(t->disc, DISCS - 1);
    a.part = part_of(l, t, a.name, &disc, was);
    a.disc = (u16)disc;
    if (!so_str_same(text_of(l, a.title), t->title)) {
        l->unused += text_of(l, a.title).size;
        a.title = so_text_add(l, t->title);
    }
    a.cover = so_text_intern(l, t->cover);
    bool timed = a.flags & T_TIMED && (waited || (m.file_length == t->length_ms && format(l, a.format)->codec == t->format.codec)); // still the same sound
    if (!timed) a.length = t->length_ms;
    if (a.flags & T_MEASURED && !waited && (m.file_length != t->length_ms || format(l, a.format)->codec != t->format.codec)) { // another sound: measure again
        a.flags &= (u8)~T_MEASURED;
    }
    m.file_length = t->length_ms;
    a.genres = genres_of(l, t->genre);
    a.year = (u16)SO_MIN(t->year, 9999u);
    a.number = (u16)SO_MIN(t->number, 65535u);
    a.kbps = (u16)SO_MIN(t->format.kbps, 65535u);
    a.format = format_of(l, &t->format);
    a.flags = (u8)((a.flags & (T_LIKED | T_HERE | T_MEASURED)) | (timed ? T_TIMED : 0) | (t->here ? T_HERE : 0) | (t->lyrics_elsewhere ? T_LYRICS_ELSEWHERE : 0)
        | (so_str_same(t->cover, SO_STR("in")) ? T_COVER_INSIDE : 0));
    if (fresh || !a.added || added < a.added) a.added = added; // an earlier time: the clock was ahead before
    if (t->plays > 0) a.plays = m.record ? (u32)t->plays : SO_MAX(a.plays, (u32)t->plays); // in a rebuilt library: the server may not have been told yet
    a.last = SO_MAX(a.last, (u32)SO_MIN(SO_MAX(t->last_played, 0), (i64)UINT32_MAX));

    m.size = (u32)t->size;
    m.stamp = so_stamp_of(t->size, t->modified);
    m.picture = t->picture;
    m.mb = t->mb_track.size ? so_hash_of(t->mb_track) | 1 : 0;
    m.label = so_text_intern(l, t->label);
    m.sort_title = so_text_intern(l, t->sort_title);
    m.start = so_start_of(t->sort_title.size ? t->sort_title : t->title, true);
    if (t->lyrics.size != text_of(l, m.lyrics).size || !so_str_same(text_of(l, m.lyrics), t->lyrics)) {
        if (t->lyrics.size || !(m.lyrics && t->lyrics_elsewhere)) { // fetched lyrics stay
            l->unused += text_of(l, m.lyrics).size;
            m.lyrics = so_text_add(l, t->lyrics);
        }
    }
    bool gain = t->track_gain == t->track_gain;
    if (gain || !(a.flags & T_MEASURED)) {
        m.track_gain = decibels(t->track_gain);
        m.track_peak = peak(t->track_peak);
        a.flags &= (u8)~T_MEASURED;
    }
    m.album_gain = decibels(t->album_gain);
    m.album_peak = peak(t->album_peak);
    if (l->broken) return 0;
    *track_edit(l, row) = a;
    *more_edit(l, row) = m;
    picture_changed(l, row, &before, &had, &a, &m);

    // Everyone else on the track.
    list = t->artists.size ? t->artists : t->artist;
    while (given && list.size) credit_artist(l, row, next_of(&list));
    find_guests(t->title, true, &guests);
    if (guests.size) credit_add(l, row, guests);

    if (was && was < so_count(l, ALBUMS)) so_home(l, a.part, was);
    if (was && was < so_count(l, ALBUMS) && part(l, a.part)->album != was) { so_album *b = album_edit(l, was); vote(&b->into, &b->votes, a.part, 1); }
    if (old_part && old_part != a.part && part(l, old_part)->album) {
        so_album *b = album_edit(l, part(l, old_part)->album);
        vote(&b->into, &b->votes, a.part, 1);
    }
    if (old_name && old_name != a.name) { so_artist *b = artist_edit(l, name(l, old_name)->artist); vote(&b->into, &b->votes, a.name, 1); }
    so_link(l, row);
    if (t->liked >= 0 && (t->liked != 0) != ((track(l, row)->flags & T_LIKED) != 0)) so_set_member(l, L_LIKED, SOTTO_TRACK, row, t->liked != 0);
    return l->broken ? 0 : row;
}

static void folder_changed(so_library *l, u32 f, bool more_) {
    u32 live = folder_edit(l, f)->live += more_ ? 1 : UINT32_MAX;
    // Once a folder holds a second album, it no longer says that its tracks belong together.
    if (live == (more_ ? 2 : 1)) for (u32 s = folder(l, f)->first; s; s = set(l, s)->folder_next) if (set(l, s)->live) family_dirty(l, set(l, s)->family);
}
static void part_changed(so_library *l, u32 p, bool more_) { // a track came (more_) or went
    u32 s = part(l, p)->set, count = part(l, p)->count;
    if (s) {
        u32 f = set(l, s)->family;
        family_edit(l, f)->tracks += more_ ? 1 : UINT32_MAX;
        if (count == (more_ ? 1 : 0)) {
            u32 live = set_edit(l, s)->live += more_ ? 1 : UINT32_MAX;
            if (live == (more_ ? 1 : 0)) folder_changed(l, set(l, s)->folder, more_);
        }
        family_dirty(l, f);
    }
    album_dirty(l, part(l, p)->album);
}

void so_link(so_library *l, u32 t) {
    so_track *a = track_edit(l, t);
    so_more *m = more_edit(l, t);
    so_part *p = part_edit(l, a->part);
    a->flags &= (u8)~T_GONE;
    a->next = 0;
    m->before = p->last;
    if (p->last) track_edit(l, p->last)->next = t; else p->first = t;
    p->last = t;
    p->count++;
    p->in_row = 0;
    part_changed(l, a->part, true);
    if (a->name) {
        so_name *n = name_edit(l, a->name);
        m->name_before = 0;
        m->name_next = n->first;
        if (n->first) more_edit(l, n->first)->name_before = t;
        n->first = t;
        count_name(l, a->name, 1);
    }
    if (p->flags & P_ARTIST) count_name(l, p->who, 1);
    for (u32 c = a->credits; c; c = credit(l, c)->next) {
        so_credit *e = credit_edit(l, c);
        so_name *n = name_edit(l, e->name);
        e->name_before = 0;
        e->name_next = n->credits;
        if (n->credits) credit_edit(l, n->credits)->name_before = c;
        n->credits = c;
        count_name(l, e->name, 1);
    }
    if (p->flags & P_LOOSE) so_order_put(l, TRACK_ADDED, t);
    so_order_put(l, TRACK_NAME, t);
    so_index_track(l, t, true);
    l->epoch++;
    l->redo++;
}

void so_unlink(so_library *l, u32 t) {
    so_index_track(l, t, false);
    if (so_is_loose(l, t)) so_order_remove(l, TRACK_ADDED, t);
    so_order_remove(l, TRACK_NAME, t);
    so_track *a = track_edit(l, t);
    so_more *m = more_edit(l, t);
    so_part *p = part_edit(l, a->part);
    if (m->before) track_edit(l, m->before)->next = a->next; else p->first = a->next;
    if (a->next) more_edit(l, a->next)->before = m->before; else p->last = m->before;
    a->next = m->before = 0;
    p->count--;
    p->in_row = 0;
    part_changed(l, a->part, false);
    if (a->name) {
        if (m->name_before) more_edit(l, m->name_before)->name_next = m->name_next; else name_edit(l, a->name)->first = m->name_next;
        if (m->name_next) more_edit(l, m->name_next)->name_before = m->name_before;
        m->name_next = m->name_before = 0;
        count_name(l, a->name, UINT32_MAX);
    }
    if (p->flags & P_ARTIST) count_name(l, p->who, UINT32_MAX);
    for (u32 c = a->credits; c; c = credit(l, c)->next) {
        so_credit *e = credit_edit(l, c);
        if (e->name_before) credit_edit(l, e->name_before)->name_next = e->name_next; else name_edit(l, e->name)->credits = e->name_next;
        if (e->name_next) credit_edit(l, e->name_next)->name_before = e->name_before;
        e->name_next = e->name_before = 0;
        count_name(l, e->name, UINT32_MAX);
    }
    a->flags |= T_GONE;
    l->epoch++;
    l->redo++;
}

// ---- Which parts with the same title are one album ----
typedef struct so_group { // of parts; it becomes an album
    u32 folder, first, last /* candidates */, tracks, artist, mb, into /* another group */;
    u16 year; u8 codec;
    bool given, many, mixed, compilation, numbered, alone /* nothing else in the folder */;
} so_group;
typedef struct so_candidate { u32 part, next, artist, main /* hash of so_before_joint(name) << 1; the last bit: the name is longer than that */; } so_candidate;
typedef struct so_places { u64 *at; u32 mask; } so_places; // the track numbers of each group: (group + 1) << 32 | disc << 16 | number

static inline u32 place_of(const so_track *t) { return t->number ? (u32)SO_MAX(t->disc, 1) << 16 | t->number : 0; }
static bool has_place(const so_places *s, u32 group, u32 place) {
    u64 v = (u64)(group + 1) << 32 | place;
    for (u32 i = so_mix(group, place) & s->mask; s->at[i]; i = (i + 1) & s->mask) if (s->at[i] == v) return true;
    return false;
}
static void add_places(const so_library *l, so_places *s, u32 group, u32 p) {
    u32 n = part(l, p)->count;
    for (u32 t = part(l, p)->first; n--; t = track(l, t)->next) {
        u32 place = place_of(track(l, t));
        if (!place || has_place(s, group, place)) continue;
        u32 i = so_mix(group, place) & s->mask;
        while (s->at[i]) i = (i + 1) & s->mask;
        s->at[i] = (u64)(group + 1) << 32 | place;
    }
}
static u32 same_places(const so_library *l, const so_places *s, u32 group, u32 p, bool *numbered) {
    u32 n = part(l, p)->count, same = 0;
    for (u32 t = part(l, p)->first; n--; t = track(l, t)->next) {
        u32 place = place_of(track(l, t));
        if (!place) *numbered = false; else same += has_place(s, group, place);
    }
    return same;
}

// Uses only what the files say, so that the albums do not depend on what was found first.
static int compare_parts(const so_library *l, const void *none, u32 a, u32 b) {
    (void)none;
    const so_part *p = part(l, a), *q = part(l, b);
    int c = so_by_text(l, folder(l, set(l, p->set)->folder)->path, folder(l, set(l, q->set)->folder)->path);
    if (c) return c;
    DIFFERS(q->count, p->count);
    DIFFERS(q->flags & P_ARTIST, p->flags & P_ARTIST);
    if ((c = so_by_text(l, name(l, p->who)->text, name(l, q->who)->text)) || (c = so_by_text(l, p->artist, q->artist))) return c;
    DIFFERS(p->codec, q->codec);
    DIFFERS(p->year, q->year);
    if ((c = so_by_text(l, p->mb, q->mb)) || (c = so_by_text(l, p->title, q->title)) || (c = so_by_text(l, p->sort_title, q->sort_title))) return c;
    DIFFERS(p->flags, q->flags);
    DIFFERS(a, b);
    return 0;
}

static bool goes_with(const so_library *l, u32 a, u32 b) { // "A" with "A & B"
    if (!a || !b) return false;
    if (name(l, a)->artist == name(l, b)->artist) return true;
    so_str x = text_of(l, name(l, a)->text), y = text_of(l, name(l, b)->text), x0 = so_before_joint(x), y0 = so_before_joint(y);
    if ((x0.size == x.size) == (y0.size == y.size)) return false;
    fold f, g;
    return so_str_same(fold_of(x0, &f), fold_of(y0, &g));
}

// The same, but it rarely has to read the names: a folder may have thousands of parts.
static bool go_together(const so_library *l, const so_candidate *a, const so_candidate *b) {
    u32 x = part(l, a->part)->who, y = part(l, b->part)->who;
    return x && y && (a->artist == b->artist || ((a->main ^ b->main) == 1 && goes_with(l, x, y)));
}

// How well a part fits a group of the same folder; 0: not at all.
static u32 fits(const so_library *l, const so_group *g, u32 group, const so_candidate *c, const so_candidate *own, const so_places *places) {
    u32 p_ = own->part;
    const so_part *p = part(l, p_);
    bool given = p->flags & P_ARTIST, many = p->flags & P_MANY, together = g->alone || g->compilation || p->flags & P_COMPILATION, ignore = false;
    if (g->mb && p->mb && g->mb != p->mb) return 0;
    bool who = given && g->given ? many == g->many && (many || own->artist == g->artist)
        : !g->mixed && !many && !g->many && go_together(l, &c[g->first], own);
    who |= p->mb && p->mb == g->mb; // the same release, however its artist is written
    if (given && g->given ? !who : !who && !together) return 0;
    // Numbers that are already there mean another copy, or a compilation that kept the numbers of the original albums.
    // Three tracks each are no longer a compilation of single songs, but for example the best of two artists.
    if (who || !g->alone || SO_MIN(p->count, g->tracks) >= 3) {
        u32 same = same_places(l, places, group, p_, &ignore), smaller = SO_MIN(p->count, g->tracks);
        if (same * 2 >= smaller && same && (smaller >= 3 || p->count == g->tracks) && (p->codec != g->codec || p->year != g->year || !who)) return 0;
    }
    return 1 + 8 * (p->mb && p->mb == g->mb) + 4 * who + 2 * (p->codec == g->codec) + (p->year == g->year);
}

static void join(const so_library *l, so_group *g, u32 group, so_candidate *c, u32 i, so_places *places) {
    const so_part *p = part(l, c[i].part);
    if (!g->tracks) *g = (so_group){ .folder = set(l, p->set)->folder, .first = i, .codec = p->codec, .numbered = true, .into = UINT32_MAX };
    else c[g->last].next = i;
    g->last = i;
    c[i].next = UINT32_MAX;
    u32 artist_ = c[i].artist;
    if (p->flags & P_ARTIST) {
        if (!g->given) { g->artist = artist_; g->many = p->flags & P_MANY; g->mixed = false; }
        g->given = true;
    } else if (!g->given) {
        if (!g->tracks) g->artist = artist_;
        else if (g->artist != artist_ && !go_together(l, &c[g->first], &c[i])) g->mixed = true;
    }
    g->compilation |= (p->flags & P_COMPILATION) != 0;
    if (!g->mb) g->mb = p->mb;
    if (!g->year) g->year = p->year;
    g->tracks += p->count;
    same_places(l, places, group, c[i].part, &g->numbered);
    add_places(l, places, group, c[i].part);
}

// Groups in different folders are one album only when they complete each other.
static bool one_album(const so_library *l, const so_group *a, u32 ai, const so_group *b, const so_candidate *c, const so_places *places) {
    if (a->mb && b->mb && a->mb != b->mb) return false;
    if (!a->mb || !b->mb) {
        if (!a->numbered || !b->numbered) return false;
        bool many = (a->many || (a->mixed && a->compilation)) && (b->many || (b->mixed && b->compilation));
        // Marked as a compilation, with one folder for each artist. Many a best-of has that mark too, so year and codec
        // must be the same.
        many |= a->compilation && b->compilation && !a->given && !b->given && a->year && a->year == b->year && a->codec == b->codec;
        if (!many && (a->many || b->many || a->mixed || b->mixed || !a->artist || a->artist != b->artist)) return false;
        if (!many && a->year && b->year && a->year != b->year) return false;
    }
    bool numbered;
    for (u32 i = b->first; i != UINT32_MAX; i = c[i].next) if (same_places(l, places, ai, c[i].part, &numbered)) return false;
    return true;
}

static bool by_itself(const so_library *l, u32 a) { // one part without a folder
    u32 p = album(l, a)->first;
    return p && !part(l, p)->set && part(l, p)->album == a;
}
u32 so_album_free(so_library *l, u32 id) { return is_free(l, id) ? id : new_album(l, 0); }
u32 so_album_row(so_library *l, u32 id) {
    if (!id || (id < so_count(l, ALBUMS) && !(album(l, id)->flags & B_GUESS))) return id;
    return new_album(l, 0);
}
// Puts part p on album a. Also used when records are applied; decide() then makes the chains of both albums again.
void so_assign(so_library *l, u32 p, u32 a) {
    u32 old = part(l, p)->album;
    if (!part(l, p)->set && old) { // it got an album of its own at once: now it takes the right number, if that is free
        if (old == a || !is_free(l, a)) { if (old == a && album(l, a)->flags & B_GUESS) album_edit(l, a)->flags &= (u16)~B_GUESS; return; }
        album_edit(l, a)->flags |= album(l, old)->flags & B_LOOSE;
        album_edit(l, a)->first = p;
        so_album *b = album_edit(l, old);
        b->flags &= (u16)~(B_LOOSE | B_GUESS);
        b->first = 0;
        b->into = p;
        b->votes = 1;
        part_edit(l, p)->album = a;
        album_dirty(l, old);
        album_dirty(l, a);
        return;
    }
    // When the album is taken, the records do not fit together, and decide() finds another one.
    if (old == a || (l->replaying && by_itself(l, a))) return;
    if (l->replaying) family_dirty(l, album(l, a)->family);          // whoever had it until now finds another
    if (old) {
        so_album *b = album_edit(l, old);
        vote(&b->into, &b->votes, p, part(l, p)->count);
        if (l->replaying) b->first = 0;
        album_dirty(l, old);
    }
    part_edit(l, p)->album = a;
    u32 left = part(l, p)->count; // their artists may now be on more albums, or on fewer
    for (u32 t = part(l, p)->first; t && left--; t = track(l, t)->next) {
        artist_dirty(l, name(l, track(l, t)->name)->artist);
        for (u32 c = track(l, t)->credits; c; c = credit(l, c)->next) artist_dirty(l, name(l, credit(l, c)->name)->artist);
    }
    if (!l->replaying) return;
    album_edit(l, a)->first = 0;
    album_edit(l, a)->family = set(l, part(l, p)->set)->family;
    family_dirty(l, set(l, part(l, p)->set)->family);
}
static void set_album(so_library *l, u32 p, u32 a) {
    if (part(l, p)->album == a) return;
    so_assign(l, p, a);
    if (!l->record_type) so_record(l, R_ASSIGN);
    so_record_number(l, p);
    so_record_number(l, a);
    so_record_number(l, part(l, p)->first); // a rebuilt library numbers its parts differently
}

static int compare_groups(const so_library *l, const void *groups, u32 a, u32 b) {
    const so_group *g = (const so_group *)groups + a, *h = (const so_group *)groups + b;
    DIFFERS(g->many | (g->mixed && g->compilation), h->many | (h->mixed && h->compilation));
    DIFFERS(g->mixed, h->mixed);
    if (g->artist != h->artist) { // by name: the row numbers follow the order in which the files came
        int c = so_by_text(l, artist(l, g->artist)->folded, artist(l, h->artist)->folded);
        if (c || (c = so_by_text(l, artist(l, g->artist)->key, artist(l, h->artist)->key))) return c;
    }
    DIFFERS(h->tracks, g->tracks);
    DIFFERS(a, b);
    return 0;
}

void so_home(so_library *l, u32 p, u32 a) {
    while (l->homes.count <= p && so_push(l, &l->homes, 0)) {}
    if (p < l->homes.count && !l->homes.at[p]) l->homes.at[p] = a;
}
// After damage two families may have the same album. It belongs to the one that the album names.
static bool is_ours(const so_library *l, u32 p, u32 f) {
    u32 a = part(l, p)->album;
    return a && (album(l, a)->family == f || (!album(l, a)->family && !by_itself(l, a)));
}
static void decide(so_library *l, u32 f) {
    family_edit(l, f)->dirty = 0;
    u32 n = 0, only = 0, tracks = family(l, f)->tracks;
    for (u32 s = family(l, f)->first; s; s = set(l, s)->family_next) if (set(l, s)->live)
        for (u32 p = set(l, s)->first; p; p = part(l, p)->set_next) if (part(l, p)->count) { n++; only = p; }
    if (!n) return;
    if (n == 1 && is_ours(l, only, f)) {
        const so_album *b = album(l, part(l, only)->album);
        if (b->first == only && !part(l, only)->album_next) return;
    }
    u32 room = 16;
    while (room < tracks * 2) room *= 2;
    so_candidate *c = so_alloc(n, sizeof *c);
    so_group *g = so_alloc(n, sizeof *g);
    so_places places = { so_alloc(room, sizeof(u64)), room - 1 };
    u32 *order = so_alloc(n, 2 * sizeof *order), groups = 0, i = 0;
    if (!c || !g || !places.at || !order) { l->broken = true; goto end; }
    for (u32 s = family(l, f)->first; s; s = set(l, s)->family_next) if (set(l, s)->live)
        for (u32 p = set(l, s)->first; p; p = part(l, p)->set_next) if (part(l, p)->count) order[i++] = p;
    so_sort(l, NULL, order, n, order + n, compare_parts);
    for (i = 0; i < n; i++) {
        const so_name *who = name(l, part(l, order[i])->who);
        so_str all = text_of(l, who->text), main = so_before_joint(all);
        fold f_;
        c[i] = (so_candidate){ .part = order[i], .artist = who->artist, .main = so_hash_of(fold_of(main, &f_)) << 1 | (main.size != all.size) };
    }

    // Within each folder.
    for (u32 begin = i = 0; i < n; i++) {
        u32 where = set(l, part(l, c[i].part)->set)->folder, best = 0, to = groups;
        if (begin < groups && g[begin].folder != where) begin = groups;
        for (u32 k = begin; k < groups && k - begin < 1024; k++) {
            if (k - begin >= 64 && g[k].artist != c[i].artist) continue;
            u32 points = fits(l, &g[k], k, c, &c[i], &places);
            if (points > best) { best = points; to = k; }
        }
        if (to == groups) groups++;
        join(l, &g[to], to, c, i, &places);
        g[to].alone = folder(l, where)->live == 1;
    }

    // Between folders: each group is compared with a few before it, beginning with those of the same artist.
    bool folders = false; // more than one
    for (i = 0; i < groups; i++) { order[i] = i; folders |= g[i].folder != g[0].folder; }
    if (folders) so_sort(l, g, order, groups, order + n, compare_groups);
    for (i = 1; i < groups && folders; i++) for (u32 k = i, looked = 0, all = 0; k-- > 0 && looked < 64 && all < 1024; all++) {
        u32 a = order[k], b = order[i];
        if (g[a].into != UINT32_MAX || g[a].folder == g[b].folder) continue;
        looked++;
        if (!one_album(l, &g[a], a, &g[b], c, &places)) continue;
        for (u32 j = g[b].first; j != UINT32_MAX; j = c[j].next) add_places(l, &places, a, c[j].part);
        c[g[a].last].next = g[b].first;
        g[a].last = g[b].last;
        g[a].tracks += g[b].tracks;
        if (!g[a].mb) g[a].mb = g[b].mb;
        g[b].into = a;
        break;
    }

    // Each group takes the album of its largest part that no other group took, or a new one.
    for (i = 0; i < n; i++) if (is_ours(l, c[i].part, f)) album_edit(l, part(l, c[i].part)->album)->first = 0;
    for (i = 0; i < groups; i++) {
        if (g[i].into != UINT32_MAX) continue;
        u32 a = 0, most = 0;
        for (u32 j = g[i].first; j != UINT32_MAX; j = c[j].next) {
            const so_part *p = part(l, c[j].part);
            if (is_ours(l, c[j].part, f) && !album(l, p->album)->first
                && (p->count > most || (p->count == most && p->album < a))) { a = p->album; most = p->count; }
        }
        // While the music of a rebuilt library comes in, two albums may be one for a moment. Apart again, each gets its
        // old number.
        for (u32 j = l->homes.count ? g[i].first : UINT32_MAX, best = 0; j != UINT32_MAX; j = c[j].next) {
            u32 p = c[j].part, h = p < l->homes.count ? l->homes.at[p] : 0;
            if (!h || h >= so_count(l, ALBUMS) || !(is_free(l, h) || (album(l, h)->family == f && !album(l, h)->first))) continue;
            if (part(l, p)->count > best || (part(l, p)->count == best && h < a)) { a = h; best = part(l, p)->count; }
        }
        if (a) album_edit(l, a)->family = f;
        if (!a && !(a = new_album(l, f))) break;
        u32 before = 0;
        for (u32 j = g[i].first; j != UINT32_MAX; before = c[j].part, j = c[j].next) {
            set_album(l, c[j].part, a);
            part_edit(l, c[j].part)->album_next = before;
            album_edit(l, a)->first = c[j].part;
        }
        album_dirty(l, a);
    }
    if (l->record_type && !so_record_end(l)) l->broken = true;
end:
    so_free(c);
    so_free(g);
    so_free(places.at);
    so_free(order);
}

// ---- The data of an album, from its tracks ----
typedef struct tally { u32 value[16], count[16], used; } tally; // the most common of the first 16 different values
static void tally_add(tally *y, u32 value, u32 weight) {
    u32 i = 0;
    while (i < y->used && y->value[i] != value) i++;
    if (i == SO_LEN(y->value)) return;
    if (i == y->used) { y->value[i] = value; y->count[i] = 0; y->used++; }
    y->count[i] += weight;
}
static u32 tally_most(const tally *y) {
    u32 best = 0;
    for (u32 i = 1; i < y->used; i++) if (y->count[i] > y->count[best]) best = i;
    return y->used ? y->value[best] : 0;
}

int so_compare_tracks(const so_library *l, const void *none, u32 a, u32 b) {
    (void)none;
    const so_track *x = track(l, a), *y = track(l, b);
    DIFFERS(SO_MAX(x->disc, 1), SO_MAX(y->disc, 1));
    DIFFERS((u16)(x->number - 1), (u16)(y->number - 1)); // no number: last
    if (x->key != y->key) {
        u8 k[256], m[256];
        u32 n = so_text_sort_key(text_of(l, x->key), false, k, sizeof k), o = so_text_sort_key(text_of(l, y->key), false, m, sizeof m);
        int c = memcmp(k, m, SO_MIN(n, o));
        if (c || (c = (n > o) - (n < o)) || (c = strcmp(text(l, x->key), text(l, y->key)))) return c;
    }
    DIFFERS(a, b);
    return 0;
}
u32 so_album_order(so_library *l, u32 a, u32 *out, u32 room) {
    u32 n = 0, parts = 0;
    for (u32 p = album(l, a)->first; p; p = part(l, p)->album_next) {
        u32 left = part(l, p)->count;
        parts += left > 0;
        if (part(l, p)->in_row) {
            u32 t = part(l, p)->first, many = SO_MIN(left, room - n);
            for (u32 i = 0; i < many; i++) out[n + i] = t + i;
            n += many;
        } else for (u32 t = part(l, p)->first; left-- && n < room; t = track(l, t)->next) out[n++] = t;
    }
    if (parts > 1 && n > 1) {
        u32 *aside = so_alloc(n, sizeof *aside);
        if (aside) so_sort(l, NULL, out, n, aside, so_compare_tracks); // without memory: one part after the other
        so_free(aside);
    }
    return n;
}

static void sort_part(so_library *l, u32 p) { // sorts its chain once, so that all lists can take it as it is
    u32 n = part(l, p)->count, t = part(l, p)->first;
    bool right = true, in_row = true;
    if (part(l, p)->in_row) return;
    for (u32 i = 1, next; i < n && right; i++, t = next) {
        next = track(l, t)->next;
        right = so_compare_tracks(l, NULL, t, next) < 0;
        in_row &= next == t + 1;
    }
    if (right) { if (in_row) part_edit(l, p)->in_row = 1; return; }
    u32 *ids = so_work(l, (u64)n * 2);
    if (!ids) return;
    t = part(l, p)->first;
    for (u32 i = 0; i < n; i++, t = track(l, t)->next) ids[i] = t;
    so_sort(l, NULL, ids, n, ids + n, so_compare_tracks);
    in_row = true;
    for (u32 i = 0; i < n; i++) {
        track_edit(l, ids[i])->next = i + 1 < n ? ids[i + 1] : 0;
        more_edit(l, ids[i])->before = i ? ids[i - 1] : 0;
        in_row &= !i || ids[i] == ids[i - 1] + 1;
    }
    so_part *q = part_edit(l, p);
    q->first = ids[0];
    q->last = ids[n - 1];
    q->in_row = in_row;
}

// The album artist; 0 when there are several.
static u32 album_who(const so_library *l, u32 a, u32 tracks, u32 *written) {
    tally given = { 0 };
    u32 first = 0, votes = 0, leader = 0, same = 0;
    bool one = true;
    *written = 0;
    for (u32 p = album(l, a)->first; p; p = part(l, p)->album_next) {
        const so_part *q = part(l, p);
        if (!q->count) continue;
        if (q->flags & P_ARTIST) tally_add(&given, name(l, q->who)->artist /* 0: several */, q->count);
        if (!first || compare_parts(l, NULL, p, first) < 0) first = p;
    }
    if (given.used) {
        u32 most = tally_most(&given), best = 0;
        for (u32 p = album(l, a)->first; p; p = part(l, p)->album_next)
            if (part(l, p)->count && part(l, p)->flags & P_ARTIST && name(l, part(l, p)->who)->artist == most
                && (!best || compare_parts(l, NULL, p, best) < 0)) best = p;
        *written = part(l, best)->artist;
        return part(l, best)->who;
    }
    if (part(l, first)->flags & P_SERVER) { // one part, whose tracks may be by anybody: find who has more than half
        for (u32 t = part(l, first)->first, n = tracks; n--; t = track(l, t)->next) {
            u32 who = track(l, t)->name;
            if (!votes) { leader = who; votes = 1; } else if (name(l, who)->artist == name(l, leader)->artist) votes++; else votes--;
        }
        for (u32 t = part(l, first)->first, n = tracks; n--; t = track(l, t)->next) same += so_track_artist(l, t) == name(l, leader)->artist;
        return same * 2 > tracks ? leader : 0;
    }
    for (u32 p = album(l, a)->first; p; p = part(l, p)->album_next) if (part(l, p)->count) { // find the one who may have more than half
        one &= name(l, part(l, p)->who)->artist == name(l, part(l, first)->who)->artist;
        if (!votes) leader = p;
        if (goes_with(l, part(l, leader)->who, part(l, p)->who)) votes += part(l, p)->count;
        else votes = votes > part(l, p)->count ? votes - part(l, p)->count : 0;
    }
    if (one) return part(l, first)->who;
    u32 best = 0;
    for (u32 p = album(l, a)->first; p; p = part(l, p)->album_next) if (part(l, p)->count && goes_with(l, part(l, leader)->who, part(l, p)->who)) {
        same += part(l, p)->count;
        so_str s = text_of(l, name(l, part(l, p)->who)->text), t = text_of(l, name(l, part(l, best)->who)->text);
        if (!best || s.size < t.size || (s.size == t.size && memcmp(s.at, t.at, s.size) < 0)) best = p; // "A" rather than "A & B"
    }
    return same * 2 > tracks ? part(l, best)->who : 0;
}

// Sorts the parts by what the files say: of equally common values in an album, the first one counts.
static void sort_parts(so_library *l, u32 a) {
    u32 n = 0, wrong = 0;
    for (u32 p = album(l, a)->first, next; p; p = next, n++) wrong += (next = part(l, p)->album_next) && compare_parts(l, NULL, p, next) > 0;
    u32 *ids = wrong ? so_work(l, (u64)n * 2) : NULL;
    if (!ids) return;
    for (u32 p = album(l, a)->first, i = 0; p; p = part(l, p)->album_next) ids[i++] = p;
    so_sort(l, NULL, ids, n, ids + n, compare_parts);
    for (u32 i = 0; i < n; i++) part_edit(l, ids[i])->album_next = i + 1 < n ? ids[i + 1] : 0;
    album_edit(l, a)->first = ids[0];
}

static bool is_hires(const so_format *f) { return f->codec == SOTTO_CODEC_DSD || (f->bits > 16 && f->rate > 48000); }

static void refresh_album(so_library *l, u32 a) {
    sort_parts(l, a);
    so_album n = *album(l, a);
    const so_album old = n;
    tally title = { 0 }, sorts = { 0 }, year = { 0 }, label = { 0 }, genre = { 0 }, form = { 0 };
    u32 disc_seen[DISCS / 32] = { 0 }, front = 0, here = 0, kbps = 0, kbps_of = 0;
    n.tracks = n.discs = n.plays = n.last = n.likes = n.cover = 0;
    n.length = 0;
    n.added = UINT32_MAX;
    for (u32 p = n.first; p; p = part(l, p)->album_next) {
        const so_part *q = part(l, p);
        if (!q->count) continue;
        sort_part(l, p);
        if (!front || so_compare_tracks(l, NULL, q->first, front) < 0) front = q->first;
        tally_add(&title, q->title, q->count);
        if (q->sort_title) tally_add(&sorts, q->sort_title, q->count);
        if (q->added) n.added = SO_MIN(n.added, q->added);
        u32 left = q->count;
        for (u32 t = q->first; left--; t = track(l, t)->next) {
            const so_track *x = track(l, t);
            n.tracks++;
            n.length += x->length;
            n.plays += x->plays;
            n.last = SO_MAX(n.last, x->last);
            n.likes += x->flags & T_LIKED;
            if (!q->added) n.added = SO_MIN(n.added, x->added);
            here += (x->flags & T_HERE) != 0;
            if (x->year) tally_add(&year, x->year, 1);
            if (more(l, t)->label) tally_add(&label, more(l, t)->label, 1);
            if (x->genres) tally_add(&genre, x->genres, 1);
            tally_add(&form, x->format, 1);
            disc_seen[x->disc / 32] |= 1u << x->disc % 32;
        }
    }
    for (u32 i = 0; i < DISCS / 32; i++) n.discs = (u16)(n.discs + __builtin_popcount(disc_seen[i]));
    if (!n.tracks) n.added = old.added;
    n.title = tally_most(&title);
    n.sort_title = tally_most(&sorts);
    // The year most tracks have. If that is no more than half of them, the years are those of the songs, and the album
    // is as new as the newest.
    n.year = (u16)tally_most(&year);
    u32 with_year = 0, of_year = 0, newest = 0;
    for (u32 i = 0; i < year.used; i++) {
        with_year += year.count[i];
        newest = SO_MAX(newest, year.value[i]);
        if (year.value[i] == n.year) of_year = year.count[i];
    }
    if (of_year * 2 <= with_year) n.year = (u16)newest;
    n.label = tally_most(&label);
    n.genres = tally_most(&genre);
    n.format = (u16)tally_most(&form);
    // An album is in a genre family when a quarter of its tracks are.
    u32 in_family[SO_FAMILIES] = { 0 };
    for (u32 i = 0; i < genre.used; i++) for (u32 k = 0; k < SO_FAMILIES; k++) if (genres(l, genre.value[i])->families >> k & 1) in_family[k] += genre.count[i];
    n.families = 0;
    for (u32 k = 0; k < SO_FAMILIES; k++) if (in_family[k] && in_family[k] * 4 >= n.tracks) n.families = (u16)(n.families | 1u << k);
    // The cover of the first track that has one.
    u32 first = 0;
    for (u32 p = n.first; p; p = part(l, p)->album_next) {
        u32 left = part(l, p)->count;
        for (u32 t = part(l, p)->first; left--; t = track(l, t)->next) {
            if (track(l, t)->format == n.format && track(l, t)->kbps) { kbps += track(l, t)->kbps; kbps_of++; }
            if (track(l, t)->cover && (!first || so_compare_tracks(l, NULL, t, first) < 0)) first = t;
        }
    }
    n.cover = first;
    if (first && !track(l, first)->shown) track_edit(l, first)->shown = 1;
    n.kbps = (u16)(kbps_of ? kbps / kbps_of : 0);
    if (n.tracks) {
        n.who = album_who(l, a, n.tracks, &n.artist);
        if (!n.artist) n.artist = name(l, n.who)->text;
        if (!n.who) n.artist = 0;
    }
    n.artist_id = name(l, n.who)->artist;
    n.tie = track(l, front)->key;
    n.sign = so_mix(so_hash_of(text_of(l, n.title)), so_hash_of(text_of(l, n.artist)));
    n.start = so_start_of(text_of(l, n.sort_title ? n.sort_title : n.title), true);
    n.flags &= B_LOOSE | B_LIKED;
    if (n.tracks && here == n.tracks) n.flags |= B_HERE;
    if (n.tracks && !n.who) n.flags |= B_MANY;
    if (n.tracks && !(n.flags & B_LOOSE)) n.flags |= B_LISTED;
    if (is_hires(format(l, n.format))) n.flags |= B_HIRES;

    // Its place in the orders and among the albums of its artist.
    bool moved = !old.tracks != !n.tracks || old.added != n.added || old.year != n.year || old.title != n.title || old.sort_title != n.sort_title
        || old.artist_id != n.artist_id || old.tie != n.tie;
    if (moved && old.tracks) for (u32 o = ALBUM_ADDED; o <= ALBUM_YEAR; o++) so_order_remove(l, o, a);
    u32 was = old.tracks ? old.artist_id : 0, now = n.tracks ? n.artist_id : 0;
    if (was != now) {
        if (was) {
            if (old.artist_before) album_edit(l, old.artist_before)->artist_next = old.artist_next; else artist_edit(l, was)->first = old.artist_next;
            if (old.artist_next) album_edit(l, old.artist_next)->artist_before = old.artist_before;
        }
        n.artist_before = 0;
        n.artist_next = artist(l, now)->first;
        if (now) {
            if (n.artist_next) album_edit(l, n.artist_next)->artist_before = a;
            artist_edit(l, now)->first = a;
        }
    }
    *album_edit(l, a) = n;
    if (!n.tracks && n.flags & B_LIKED && so_album_now(l, a)) album_edit(l, so_album_now(l, a))->flags |= B_LIKED;
    if (moved && n.tracks) for (u32 o = ALBUM_ADDED; o <= ALBUM_YEAR; o++) so_order_put(l, o, a);
    artist_dirty(l, was);
    artist_dirty(l, now);
    so_index_album(l, a);
    l->epoch++;
}

// ---- The data of an artist, from the albums and tracks ----
static u32 beauty(so_str s) { // decides between equally common spellings: accents, and both upper and lower case, are better
    bool large = false, small = false, wide = false;
    for (u32 i = 0; i < s.size; i++) { char c = s.at[i]; large |= c >= 'A' && c <= 'Z'; small |= c >= 'a' && c <= 'z'; wide |= (u8)c >= 0x80; }
    return (u32)(large && small) * 2 + wide;
}
// How common a spelling is, in steps of a quarter to an eighth, so that only a clear lead counts. Otherwise an artist
// with thousands of albums would change places in every list with each new one, as long as two spellings are about
// equally common. It depends only on what is there, never on what was shown before.
static u32 step_of(u32 count) {
    if (count < 8) return count;
    u32 log = 31 - (u32)__builtin_clz(count);
    return log * 4 + (count >> (log - 2) & 3);
}
static u32 best_name(const so_library *l, u32 a) {
    u32 best = 0, most = 0;
    for (u32 n = artist(l, a)->names; n; n = name(l, n)->artist_next) {
        u32 other = find_name(l, name(l, n)->text, name(l, n)->key ? 0 : artist(l, a)->key), count = name(l, n)->count;
        if (other && other != n && name(l, other)->artist == a) count += name(l, other)->count; // a server may give one spelling with a key and without
        count = step_of(count);
        if (!best || count > most) { best = n; most = count; continue; }
        if (count < most) continue;
        so_str x = text_of(l, name(l, n)->text), y = text_of(l, name(l, best)->text);
        u32 bx = beauty(x), by = beauty(y);
        if (bx > by || (bx == by && strcmp(x.at, y.at) < 0)) best = n;
    }
    return best;
}
static int compare_numbers(const so_library *l, const void *none, u32 a, u32 b) { (void)l; (void)none; return (a > b) - (a < b); }

static void refresh_artist(so_library *l, u32 a) {
    so_artist n = *artist(l, a);
    const so_artist old = n;
    n.flags &= ~(u32)(A_LISTED | A_NAMED);
    n.albums = n.tracks = n.added = n.cover = 0;
    bool loose = false;
    u32 newest = 0, others = 0;
    for (u32 b = n.first; b; b = album(l, b)->artist_next) {
        const so_album *x = album(l, b);
        n.added = SO_MAX(n.added, x->added);
        n.tracks += x->tracks;
        loose |= (x->flags & B_LOOSE) != 0;
        if (!(x->flags & B_LISTED)) continue;
        n.albums++;
        if (x->cover && (!newest || so_compare(l, ALBUM_YEAR, b, newest) < 0)) newest = b;
    }
    if (n.albums || loose) n.flags |= A_LISTED;
    // Tracks on albums of others. Those albums count only when the artist has none of their own.
    u64 most = 0;
    for (u32 m = n.names; m; m = name(l, m)->artist_next) most += name(l, m)->count;
    most = SO_MIN(most, (u64)so_count(l, TRACKS) + so_count(l, CREDITS)); // a wrong number in a damaged file must not ask for too much memory
    u32 *on = n.albums ? NULL : so_work(l, most * 2), last = 0;
    for (u32 m = n.names; m; m = name(l, m)->artist_next) for (u32 kind = 0; kind < 2; kind++)
        for (u32 e = kind ? name(l, m)->credits : name(l, m)->first; e; e = kind ? credit(l, e)->name_next : more(l, e)->name_next) {
            u32 t = kind ? credit(l, e)->track : e, b = part(l, track(l, t)->part)->album;
            if (album(l, b)->artist_id == a) continue;
            n.tracks++;
            if (!newest && track(l, t)->cover && (!n.cover || so_compare(l, TRACK_ADDED, t, n.cover) < 0)) n.cover = t;
            if (on && b != last && others < most) on[others++] = last = b;
        }
    if (on && others) {
        so_sort(l, NULL, on, others, on + others, compare_numbers);
        for (u32 i = 0; i < others; i++) if ((!i || on[i] != on[i - 1]) && album(l, on[i])->flags & B_LISTED) n.albums++;
    }
    if (newest) n.cover = album(l, newest)->cover;
    n.name = best_name(l, a);
    so_str shown = text_of(l, name(l, n.name)->text), sort = { 0 };
    // Latin names are sorted as they are written. The others need the reading that the file gives.
    const char *at = shown.at;
    if (shown.size && so_utf8_next(&at, shown.at + shown.size) >= 0x250)
        for (u32 m = n.names; m; m = name(l, m)->artist_next) {
            so_str one = text_of(l, name(l, m)->sort);
            if (one.size && (!sort.size || strcmp(one.at, sort.at) < 0)) sort = one;
        }
    n.sort = sort.size ? so_text_intern(l, sort) : 0;
    n.start = so_start_of(sort.size ? sort : shown, true);

    n.sign = so_mix(so_hash_of(text_of(l, n.folded)), so_hash_of(text_of(l, n.key)));

    bool renamed = n.name != old.name || n.sort != old.sort || n.sign != old.sign, was = old.flags & A_LISTED, now = n.flags & A_LISTED;
    u32 moving = 0;
    if (renamed) for (u32 b = n.first; b; b = album(l, b)->artist_next) moving++;
    bool many = moving && so_order_ready(l, ALBUM_ADDED, moving); // the other orders hold the same albums
    if (renamed && !many) for (u32 b = n.first; b; b = album(l, b)->artist_next) for (u32 o = ALBUM_ADDED; o <= ALBUM_YEAR; o++) so_order_remove(l, o, b);
    if (was) {
        if (!now || renamed) so_order_remove(l, ARTIST_NAME, a);
        if (!now || renamed || n.added != old.added) so_order_remove(l, ARTIST_ADDED, a);
        if (!now || renamed || n.albums != old.albums) so_order_remove(l, ARTIST_COUNT, a);
    }
    *artist_edit(l, a) = n;
    if (now) {
        if (!was || renamed) so_order_put(l, ARTIST_NAME, a);
        if (!was || renamed || n.added != old.added) so_order_put(l, ARTIST_ADDED, a);
        if (!was || renamed || n.albums != old.albums) so_order_put(l, ARTIST_COUNT, a);
    }
    if (many) for (u32 o = ALBUM_ADDED; o <= ALBUM_YEAR; o++) so_order_again(l, o, a);
    else if (renamed) for (u32 b = n.first; b; b = album(l, b)->artist_next) for (u32 o = ALBUM_ADDED; o <= ALBUM_YEAR; o++) so_order_put(l, o, b);
    so_index_artist(l, a);
}

void so_album_changed(so_library *l, u32 a) { album_dirty(l, a); }

// ---- Cleaning up ----
static u32 next_dirty(so_u32s *v) { u32 id = v->at[0]; v->at[0] = v->at[--v->count]; return id; }
static void clean(so_library *l, u64 *credit_) {
    while (!l->broken) {
        u32 cost;
        if (l->families.count) {
            if ((cost = 8 + family(l, l->families.at[0])->tracks) > *credit_) return;
            decide(l, next_dirty(&l->families));
        } else if (l->albums.count) {
            u32 a = l->albums.at[0];
            if ((cost = 8 + album(l, a)->tracks) > *credit_) return;
            next_dirty(&l->albums);
            album_edit(l, a)->flags &= (u16)~B_DIRTY;
            refresh_album(l, a);
        } else if (l->artists.count) {
            u32 a = l->artists.at[0];
            if ((cost = 8 + artist(l, a)->tracks) > *credit_) return;
            next_dirty(&l->artists);
            artist_edit(l, a)->flags &= ~(u32)A_DIRTY;
            refresh_artist(l, a);
        } else return;
        *credit_ -= cost;
    }
}
void so_settle(so_library *l) {
    if (l->replaying || !(l->families.count | l->albums.count | l->artists.count)) return;
    u64 all = UINT64_MAX;
    clean(l, &all);
}
void so_settle_some(so_library *l, u32 tracks) {
    if (l->replaying) return;
    l->credit = SO_MIN(l->credit + tracks, (u64)1 << 24);
    if (!(l->families.count | l->albums.count | l->artists.count)) l->credit = 0;
    clean(l, &l->credit);
}

// When an album loses all its tracks to copies elsewhere, it is found there, as with tracks that move.
void so_votes_for(so_library *l, u32 from, u32 to) {
    u32 old = track(l, from)->part, now = track(l, to)->part;
    if (!old || !now || !part(l, old)->album || part(l, old)->album == part(l, now)->album) return;
    so_album *b = album_edit(l, part(l, old)->album);
    vote(&b->into, &b->votes, now, 1);
}

u32 so_album_now(const so_library *l, u32 id) {
    for (u32 i = 0; i < 32 && id && id < so_count(l, ALBUMS); i++) {
        if (album(l, id)->tracks) return album(l, id)->flags & B_LOOSE ? 0 : id;
        id = part(l, album(l, id)->into)->album;
    }
    return 0;
}
u32 so_artist_now(const so_library *l, u32 id) {
    for (u32 i = 0; i < 32 && id && id < so_count(l, ARTISTS); i++) {
        if (artist(l, id)->tracks) return id;
        id = name(l, artist(l, id)->into)->artist;
    }
    return 0;
}

void so_rebuild(so_library *l) {
    for (u32 o = 0; o < ORDERS; o++) {
        for (u32 i = 0; i < l->order[o].runs; i++) so_piece_drop(&l->order[o].run[i].ids);
        l->order[o].runs = l->order[o].count = 0;
    }
    l->families.count = l->albums.count = l->artists.count = 0;
    for (u32 i = 1; i < so_count(l, SETS); i++) set_edit(l, i)->live = 0;
    for (u32 i = 1; i < so_count(l, FOLDERS); i++) folder_edit(l, i)->live = 0;
    for (u32 i = 1; i < so_count(l, FAMILIES); i++) family_edit(l, i)->tracks = family_edit(l, i)->dirty = 0;
    for (u32 i = 1; i < so_count(l, NAMES); i++) { so_name *n = name_edit(l, i); n->first = n->credits = n->count = 0; }
    for (u32 i = 1; i < so_count(l, CREDITS); i++) { so_credit *c = credit_edit(l, i); c->name_next = c->name_before = 0; }
    for (u32 i = 1; i < so_count(l, GENRES); i++) genres_edit(l, i)->families = so_genre_families(text_of(l, genres(l, i)->text));
    for (u32 i = 1; i < so_count(l, ARTISTS); i++) {
        so_artist *a = artist_edit(l, i);
        *a = (so_artist){ .folded = a->folded, .key = a->key, .names = a->names, .into = a->into, .votes = a->votes };
    }
    for (u32 i = 1; i < so_count(l, ALBUMS); i++) {
        so_album *a = album_edit(l, i);
        *a = (so_album){ .added = a->added, .family = a->family, .into = a->into, .votes = a->votes, .flags = a->flags & (B_LOOSE | B_LIKED) };
    }
    for (u32 i = 1; i < so_count(l, PARTS); i++) {
        so_part *p = part_edit(l, i);
        p->first = p->last = p->count = p->album_next = p->in_row = 0;
        if (!p->set) album_edit(l, p->album)->first = i;
    }
    for (u32 i = 1; i < so_count(l, TRACKS) && !l->broken; i++) if (so_there(l, i)) so_link(l, i);
}
