// The search index: finds documents by the words in them.
//
// The vocabulary holds every different word once. Every different text (a list of words) is stored once too, and a
// document is three texts and a weight. Lists lead from a word to the texts that contain it, and from a text to its
// documents.
//
// A query becomes a few patterns, and each is compared with the whole vocabulary: one pass over half a megabyte for
// 100,000 tracks. Every word that matches gets a row, which says how well it stands for each word of the query. The
// rows of its words give the fit of a text; the fits of its three texts and the weight give the score of a document.
// Most documents are skipped before that, thanks to an upper bound that is quick to compute and never too low.
// so_text_match applies the same rules to the words of a single text, so what is highlighted is what was found.
#include "search.h"
#include "text.h"

enum {
    WORDS = 16,         // of a query; the rest is ignored
    PIECES = 200,       // words of a text; the rest is ignored
    ROOM = 2048,        // bytes of a folded text; the rest is ignored
    ERRORS = 32,        // letters of the longest word in which errors are forgiven
    INITIALS = 8,       // words of the longest name that can be found by its initials
    LEAST = 80          // lowest quality of a match without errors
};

#ifndef SO_TUNE
#define SO_TUNE static const
#endif
// How much each thing counts, in points, tuned on a set of judged queries. Qualities and the shares in field are out of
// 256.
SO_TUNE struct {
    i32 words, title, title_start, artist, artist_start, album, order, weight, title_whole, artist_whole, field[3];
    i32 cut_last, cut, inside, inside_unspaced, joined, same, initials, split, one, two, first, open, few;
} P = {
    .words = 400, .title = 120, .title_start = 60, .artist = 92, .artist_start = 20, .album = 16, .order = 108, .weight = 192,
    .title_whole = 50, .artist_whole = 190, .field = { 256, 256, 130 },
    .cut_last = 215, .cut = 144, .inside = 90, .inside_unspaced = 170, .joined = 221, .same = 120, .initials = 200,
    .split = 78, .one = 110, .two = 32, .first = 20, .open = 35, .few = 20 };

// ---- Texts cut into words ----

// After the words of a text come its extra words: each run of words without spaces between them, written as one
// ("acdc"), and the initials of a name.
typedef struct piece { u16 at, size; u8 first, last; bool joint, initials; } piece; // joint: no space before the next word
typedef struct pieces { u32 count, all; piece of[PIECES * 3 / 2 + 1]; char text[2 * ROOM + 4 * INITIALS]; } pieces;

static void cut(pieces *p, so_str text, u32 *from, bool initials) {
    u32 size = so_text_fold_joints(text, p->text, ROOM, from), n = 0, end = size;
    for (u32 i = 0, start = 0; i <= size && n < PIECES; i++) {
        if (i < size && p->text[i] != ' ' && p->text[i] != SO_JOINT) continue;
        if (i > start) { p->of[n] = (piece){ (u16)start, (u16)(i - start), (u8)n, (u8)n, i < size && p->text[i] == SO_JOINT, false }; n++; }
        start = i + 1;
    }
    p->count = p->all = n;
    if (n) p->of[n - 1].joint = false;
    for (u32 i = 0; i < n; i++) {
        if (!p->of[i].joint) continue;
        u32 first = i, start = end;
        for (;; i++) {
            memcpy(p->text + end, p->text + p->of[i].at, p->of[i].size);
            end += p->of[i].size;
            if (!p->of[i].joint) break;
        }
        p->of[p->all++] = (piece){ (u16)start, (u16)(end - start), (u8)first, (u8)i, false, false };
    }
    if (!initials || n < 3 || n > INITIALS) return;
    u32 start = end;
    for (u32 i = 0; i < n; i++) {
        const char *c = p->text + p->of[i].at;
        end += so_utf8_put(p->text + end, so_utf8_next(&c, c + p->of[i].size));
    }
    p->of[p->all++] = (piece){ (u16)start, (u16)(end - start), 0, (u8)(n - 1), false, true };
}

// Words that say little. A query matches without them, unless they are its last word, and they hardly add to the length
// of a text.
static bool is_small(const char *w, u32 size) {
#define W(a, b, c, d) ((u32)(a) | (u32)(b) << 8 | (u32)(c) << 16 | (u32)(d) << 24)
    if (size > 4) return false; // too long to be one
    u32 word = 0;
    memcpy(&word, w, size);
    return word == 'a' || word == 'n' || word == 'o' || word == W('a', 'n', 0, 0) || word == W('o', 'f', 0, 0) || word == W('f', 't', 0, 0) ||
        word == W('t', 'h', 'e', 0) || word == W('a', 'n', 'd', 0) || word == W('f', 'e', 'a', 't');
#undef W
}
static u32 length_of(const char *w, u32 size) { return is_small(w, size) ? 1 : size; }

// How many bytes a query has to match to cover the whole text. A guest at the end does not count: "Umbrella (feat.
// JAY-Z)".
static u32 length_of_text(const pieces *p) {
    u32 sum = 0;
    for (u32 i = 0; i < p->count; i++) {
        const char *w = p->text + p->of[i].at;
        u32 size = p->of[i].size;
        if (i && ((size == 2 && !memcmp(w, "ft", 2)) || (size == 4 && !memcmp(w, "feat", 4)) || (size == 9 && !memcmp(w, "featuring", 9)))) break;
        sum += length_of(w, size);
    }
    return sum;
}

// ---- The query ----

static u32 letters_of(const char *at, u32 size, u32 *out, u32 most) {
    u32 n = 0;
    for (const char *p = at, *end = at + size; p < end && n < most;) out[n++] = (u8)*p < 0x80 ? (u8)*p++ : so_utf8_next(&p, end);
    return n;
}

// Three short descriptions of a word, used to skip most words without comparing letters: a set of the letters in it
// (one bit for each Latin letter; other letters share those bits), a set of its pairs of neighbouring bytes, and its
// first two characters.
static u32 letters_in(const char *w, u32 size) {
    u32 kinds = 0;
    for (const char *p = w, *end = w + size; p < end;) kinds |= 1u << (so_utf8_next(&p, end) & 31);
    return kinds;
}
static u32 pairs_in(const char *w, u32 size) {
    u32 pairs = 0;
    for (u32 i = 1; i < size; i++) pairs |= 1u << ((u8)w[i - 1] * 7u + (u8)w[i]) % 31;
    return pairs;
}
static u16 begin_of(const char *w, u32 size) { // ASCII characters stand for themselves, all others become values above 0x7f
    u32 first[2] = { 0 };
    letters_of(w, size, first, 2);
    for (u32 i = 0; i < 2; i++) if (first[i] > 0x7f) first[i] = 0x80 | (first[i] & 0x7f);
    return (u16)(first[0] | first[1] << 8);
}

typedef struct pattern {
    const char *at;
    u16 size, characters;
    u16 bits;           // the words of the query that it stands for
    u16 quality;        // out of 256
    bool exact;         // matches only the whole word
    bool last;          // the last word of the query: it is still being typed, so it may be cut short
    bool inside;        // may match anywhere inside a word
    bool unspaced;
    u8 errors;          // how many errors are forgiven
    u32 pairs;          // pairs_in of the pattern
    // The fields below are set only when errors are forgiven.
    u32 letters, rest;  // letters_in of the pattern, and of the pattern without its first letter
    u32 others;         // letters that count as errors when a word has them
    u32 rest_pairs;     // pairs_in of the pattern without its first two letters
    u8 least, most;     // how many characters a matching word can have
    bool open;          // may match the beginning of a word, with errors
    u32 letter[ERRORS];
    const u32 *where;   // for each ASCII character: bit i is set when letter i is that character
} pattern;
typedef struct query {
    bool forgiving;
    u32 spare;          // how many of the needed words may be missing
    u32 count, patterns;
    u32 needed, letters; // a bit for each word that must be found; the bytes of all words, as length_of counts them
    u32 shares;
    u8 share[WORDS];
    pattern pattern[7 * WORDS];
    u32 where[WORDS][128];
    u32 used;
    char text[7 * ROOM]; // the texts of the patterns
    pieces words;
} query;

static u32 characters(const char *at, u32 size) {
    u32 n = 0;
    for (u32 i = 0; i < size; i++) n += ((u8)at[i] & 0xc0) != 0x80;
    return n;
}

static void add_pattern(query *q, const char *at, u32 size, u32 bits, i32 quality, bool exact, bool last) {
    if (q->patterns == SO_LEN(q->pattern) || size > sizeof q->text - q->used) return;
    char *to = q->text + q->used;
    memcpy(to, at, size);
    q->used += size;
    const char *p = to;
    bool unspaced = so_text_unspaced(so_utf8_next(&p, to + size));
    q->pattern[q->patterns++] = (pattern){ .at = to, .size = (u16)size, .characters = (u16)characters(to, size), .bits = (u16)bits, .quality = (u16)quality,
        .exact = exact, .last = last, .inside = unspaced && !exact && !(bits & (bits - 1)), .unspaced = unspaced, .pairs = pairs_in(to, size) };
}

// Words that stand for each other. Every word ends with a 0; an empty word ends the list.
static const char *const same[] = { "and\0n\0", "of\0o\0", "feat\0ft\0featuring\0", "pt\0part\0", "vol\0volume\0", "mr\0mister\0", "dr\0doctor\0",
    "st\0saint\0", "vs\0versus\0", "you\0u\0", "are\0r\0", "2\0two\0to\0too\0", "4\0four\0for\0", "1\0one\0i\0", "2\0two\0ii\0", "3\0three\0iii\0",
    "4\0four\0iv\0", "5\0five\0v\0", "6\0six\0vi\0", "7\0seven\0vii\0", "8\0eight\0viii\0", "9\0nine\0ix\0", "10\0ten\0x\0" };

static void add_same(query *q, const char *w, u32 size, u32 bit) {
    for (u32 i = 0; i < SO_LEN(same); i++) {
        bool in = false;
        for (const char *s = same[i]; *s; s += strlen(s) + 1) in = in || (strlen(s) == size && !memcmp(s, w, size));
        for (const char *s = same[i]; in && *s; s += strlen(s) + 1) {
            if (strlen(s) != size || memcmp(s, w, size)) add_pattern(q, s, (u32)strlen(s), bit, P.same, true, false);
        }
    }
}

// Whether this word and the next belong together: no space between them, or both are single letters.
static bool is_tight(const piece *w) { return w[0].joint || (w[0].size == 1 && w[1].size == 1); }
static void add_joined(query *q, u32 first, u32 last) {
    char joined[ROOM];
    u32 size = 0;
    for (u32 i = first; i <= last; i++) { memcpy(joined + size, q->words.text + q->words.of[i].at, q->words.of[i].size); size += q->words.of[i].size; }
    bool loose = last == first + 1 && !is_tight(&q->words.of[first]) && q->words.of[last].size == 1; // "enter s" is hardly Enters
    add_pattern(q, joined, size, (2u << last) - (1u << first), loose ? P.cut : P.joined, last + 1 < q->count, last + 1 == q->count);
}

static void read_query(query *q, so_str text) {
    cut(&q->words, text, NULL, false);
    const piece *w = q->words.of;
    q->forgiving = false;
    q->spare = 0;
    q->count = SO_MIN(q->words.count, (u32)WORDS);
    q->patterns = q->needed = q->letters = q->shares = q->used = 0;
    for (u32 i = 0; i < q->count; i++) {
        const char *at = q->words.text + w[i].at;
        bool last = i + 1 == q->count, small = !last && is_small(at, w[i].size);
        if (!small) q->needed |= 1u << i;
        q->shares += q->share[i] = small ? 1 : 4;
        q->letters += length_of(at, w[i].size);
        add_pattern(q, at, w[i].size, 1u << i, 256, false, last);
        add_same(q, at, w[i].size, 1u << i);
    }
    // Neighbouring words as one, so that "2 pac" finds 2Pac: every pair, and longer runs that have no spaces or are
    // single letters.
    for (u32 i = 1, begin = 0; i < q->count; i++) {
        if (!is_tight(&w[i - 1])) begin = i;
        add_joined(q, i - 1, i);
        if (begin + 1 < i && (i + 1 == q->count || !is_tight(&w[i]))) add_joined(q, begin, i);
    }
}

// The second attempt also accepts words with errors, matches inside words, and words written together.
static void forgive(query *q) {
    q->forgiving = true;
    for (u32 i = 0, patterns = q->patterns, words = 0; i < patterns; i++) {
        pattern *p = &q->pattern[i];
        if (p->exact || p->quality != 256) continue;
        p->inside = p->inside || p->characters > 2;
        bool number = true;
        for (u32 k = 0; k < p->size; k++) number = number && (u8)p->at[k] <= '9';
        if (number || p->characters < (q->count > 1 ? 3 : 4) || p->characters > ERRORS) continue;
        p->errors = p->characters < 6 ? 1 : 2;
        letters_of(p->at, p->size, p->letter, ERRORS);
        u32 *where = q->where[words++];
        memset(where, 0, sizeof q->where[0]);
        for (u32 k = 0; k < p->characters; k++) if (p->letter[k] < 128) where[p->letter[k]] |= 1u << k;
        p->where = where;
        const char *second = p->at, *end = p->at + p->size;
        so_utf8_next(&second, end);
        const char *third = second;
        so_utf8_next(&third, end);
        p->letters = letters_in(p->at, p->size);
        p->rest = letters_in(second, (u32)(end - second));
        p->rest_pairs = pairs_in(third, (u32)(end - third));
        p->least = (u8)(p->characters - p->errors);
        p->open = p->last && p->characters > 3;
        p->others = p->open ? 0 : ~p->letters;
        p->most = p->open ? 255 : (u8)(p->characters + p->errors);
        char other[ERRORS * 4 + 2]; // "Billy" and "Billie"
        u32 size = p->size;
        memcpy(other, p->at, size);
        if (other[size - 1] == 'y') { memcpy(other + size - 1, "ie", 2); add_pattern(q, other, size + 1, p->bits, P.one, true, false); }
        else if (!memcmp(other + size - 2, "ie", 2)) { other[size - 2] = 'y'; add_pattern(q, other, size - 1, p->bits, P.one, true, false); }
    }
}

// ---- One pattern and one word ----

// quality is 0 (no match) or 1 to 256. at and size are the matching bytes of the word. wrong: matched with errors.
typedef struct match { u32 quality, at, size; bool wrong; } match;

// Counts the errors that turn the pattern into the word (whole) or into some beginning of it (open): a wrong, missing
// or extra letter, or two swapped ones. A result above most only means "too many". This is the bit-parallel form of the
// usual table: two numbers hold one column, bit i for letter i (Myers 1999; the swaps are from Hyyrö 2003).
typedef struct errors { u32 whole, open; } errors;
static errors count_errors(const pattern *p, const char *w, u32 size, u32 most) {
    u32 n = p->characters, equal = 0, was = 0, count = n;
    u32 down = UINT32_MAX, up = 0; // bit i: the value in row i is one more (down) or one less (up) than in the row above
    errors e = { most + 1, most + 1 };
    const char *at = w, *end = w + size;
    for (u32 i = 1; at < end; i++) {
        if (i > n + most) return e; // the word is too long
        u32 c = (u8)*at < 0x80 ? (u8)*at++ : so_utf8_next(&at, end), here = 0;
        if (c < 0x80) here = p->where[c]; else for (u32 k = 0; k < n; k++) here |= (u32)(p->letter[k] == c) << k;
        u32 swapped = ((~equal & here) << 1) & was;
        equal = (((here & down) + down) ^ down) | here | up | swapped;
        u32 right = up | ~(equal | down), left = equal & down;
        count += (right >> (n - 1) & 1) - (left >> (n - 1) & 1);
        right = right << 1 | 1;
        left <<= 1;
        down = left | ~(equal | right);
        up = right & equal;
        was = here;
        e.open = SO_MIN(e.open, count);
        if (count > most * 2 + n - SO_MIN(i, n)) return e; // each letter still to come lowers the count by one at best
    }
    e.whole = count;
    return e;
}

// The first letter may be wrong if nothing else is.
static match with_errors(const pattern *p, const char *w, u32 size, u32 letters) { // letters: letters_in of the word
    const char *second = w, *end = w + size;
    bool first = so_utf8_next(&second, end) == p->letter[0];
    u32 missing = first ? p->letters & ~letters : p->rest & ~letters, most = first ? p->errors : 1;
    if (first) for (u32 i = 0; i < most; i++) missing &= missing - 1;
    if (missing) return (match){ 0 };
    errors e = count_errors(p, w, size, most);
    bool open = p->open && e.open < e.whole;
    u32 count = open ? e.open : e.whole;
    if (count > most) return (match){ 0 };
    i32 q = count == 1 ? P.one : P.two;
    if (!first) {
        const char *third = second;
        bool swapped = second < end && so_utf8_next(&third, end) == p->letter[0] && so_utf8_next(&(const char *){ w }, end) == p->letter[1];
        if (!swapped) q -= P.first;
    }
    if (open) {
        q -= P.open;
        const char *at = w; // only as much of the word as was typed
        for (u32 i = 0; i < p->characters && at < end; i++) so_utf8_next(&at, end);
        size = (u32)(at - w);
    }
    return (match){ (u32)SO_MAX(q, 1), 0, size, true };
}

// For a word that begins with the pattern (at 0) or has it inside.
static match without_errors(const pattern *p, u32 at, u32 size) {
    i32 q = 256;
    if (at) q = p->unspaced ? P.inside_unspaced : P.inside;
    else if (size > p->size) {
        i32 most = p->last ? P.cut_last : P.cut;
        q = most - (most - LEAST) * (i32)(size - p->size) / (i32)(size * 4);
    }
    return (match){ (u32)SO_MAX(q * p->quality / 256, LEAST), at, p->size, false };
}

static match compare(const pattern *p, const char *w, u32 size, u32 letters, u32 pairs) { // letters and pairs: letters_in and pairs_in of the word
    if (size >= p->size && !memcmp(w, p->at, p->size) && (size == p->size || !p->exact)) return without_errors(p, 0, size);
    for (u32 i = 1; p->inside && !(p->pairs & ~pairs) && i + p->size <= size; i++) {
        if (w[i] == *p->at && !memcmp(w + i, p->at, p->size)) return without_errors(p, i, size);
    }
    return p->errors ? with_errors(p, w, size, letters) : (match){ 0 };
}

// ---- Rows, fits, scores ----

typedef u8 quad __attribute__((vector_size(4)));
typedef struct row { // what a word means to the query
    u16 quality[WORDS];
    // Bit i of found: the word stands for word i. Of order: one pattern covers words i - 1 and i. Of exact: the word is
    // all of word i, which has at least three letters.
    u16 found, order, exact;
    u16 cover;               // how many bytes match, as length_of counts them
    quad gain;               // as in struct seen
} row;

static void row_add(row *r, const pattern *p, match m, u32 size, u32 length) {
    for (u32 bits = p->bits; bits; bits &= bits - 1) {
        u32 i = (u32)__builtin_ctz(bits);
        r->quality[i] = (u16)SO_MAX(r->quality[i], m.quality);
    }
    r->found |= p->bits;
    r->order |= p->bits & (u16)(p->bits << 1);
    if (m.quality == 256 && size == p->size && p->characters > 2) r->exact |= p->bits;
    r->cover = (u16)SO_MAX(r->cover, SO_MIN(m.size, length));
}

// A word of a text. row is NULL when it matches nothing in the query.
typedef struct part { const row *row; const char *at; u16 size; u8 first, last; bool initials; } part;
typedef struct fit { u16 quality[WORDS]; u16 found, order, cover; /* of 256 */ bool start, whole; } fit;

// How many words from w on (of count) word k of the query contains, written as one: "letitbe". 0: it does not, or it is
// only two words and one of them would be a single letter.
static u32 written_as_one(const query *q, u32 k, const part *w, u32 count) {
    const char *at = q->words.text + q->words.of[k].at;
    u32 left = q->words.of[k].size, n = 0, size = 0;
    if (left > ERRORS) return 0; // look_up has the same limit
    for (; left && n < count; left -= size, at += size, n++) {
        size = SO_MIN(left, (u32)w[n].size);
        if (memcmp(w[n].at, at, size) || (size < w[n].size && k + 1 < q->count)) return 0;
    }
    return !left && size > 1 && (n > 2 || (n == 2 && w->size > 1)) ? n : 0;
}

static void fit_text(fit *f, const query *q, const part *parts, u32 count, u32 all, u32 total) {
    u16 found[PIECES], cover[PIECES];
    u32 sum = 0;
    memset(f, 0, sizeof *f);
    for (u32 i = 0; i < count; i++) {
        for (u32 k = 0; parts[i].row && k < q->count; k++) f->quality[k] = SO_MAX(f->quality[k], parts[i].row->quality[k]);
    }
    for (u32 i = 0; i < count; i++) {
        const row *r = parts[i].row;
        found[i] = cover[i] = 0;
        // When "tous" is there, a much weaker match such as "nous" next to it does not count.
        for (u32 k = 0; r && k < q->count; k++) if (r->quality[k] * 2 > f->quality[k]) found[i] |= r->found & 1u << k;
        if (!found[i]) continue;
        sum += cover[i] = r->cover;
        f->order |= r->order;
    }
    for (u32 i = count; i < all; i++) {
        const row *r = parts[i].row;
        u32 first = parts[i].first, last = parts[i].last;
        if (!r || (parts[i].initials && !r->exact)) continue;
        if (parts[i].initials) {
            for (u32 k = 0; k < q->count; k++) if (r->exact >> k & 1) f->quality[k] = (u16)SO_MAX(f->quality[k], P.initials);
            found[0] |= r->exact;
            sum = total;
            f->whole = q->count == 1;
            continue;
        }
        for (u32 k = 0; k < q->count; k++) f->quality[k] = (u16)SO_MAX(f->quality[k], r->quality[k]);
        f->order |= r->order;
        found[first] |= r->found;
        found[last] |= r->found;
        u32 alone = 0;
        for (u32 k = first; k <= last; k++) alone += cover[k];
        if (r->cover > alone) sum += r->cover - alone;
    }
    for (u32 i = 0; i < count; i++) f->found |= found[i];
    for (u32 k = 0; q->forgiving && k < q->count; k++) for (u32 i = 0; i < count && !(f->found >> k & 1); i++) {
        u32 n = written_as_one(q, k, &parts[i], count - i);
        if (!n) continue;
        f->quality[k] = (u16)P.split;
        f->found |= 1u << k;
        while (n--) found[i + n] |= 1u << k;
        sum += q->words.of[k].size;
    }
    for (u32 i = 1; i < count; i++) f->order |= found[i] & (u16)(found[i - 1] << 1);
    f->start = count && found[0];
    f->cover = (u16)(total ? SO_MIN(sum * 256 / total, 256u) : 0);
    bool exact = f->start && total == q->letters && f->cover == 256 && f->order == (((1u << q->count) - 1) & ~1u);
    for (u32 k = 0; k < q->count; k++) exact = exact && f->quality[k] > P.one;
    f->whole = f->whole || exact;
}

// The points for a field with this fit, apart from those for the matching words themselves.
static i32 points(u32 field, u32 cover, bool start, bool whole) {
    return field == 0 ? P.title * (i32)cover / 256 + (start ? P.title_start : 0) + (whole ? P.title_whole : 0)
         : field == 1 ? P.artist * (i32)cover / 256 + (start ? P.artist_start : 0) + (whole ? P.artist_whole : 0) : P.album * (i32)cover / 256;
}

static i32 score(const query *q, const fit *const f[SO_INDEX_FIELDS], u32 weight) { // 0: not a match
    u32 found = 0, order = 0;
    i32 words = 0, sum = 1 + P.weight * (i32)weight / 255;
    for (u32 i = 0; i < SO_INDEX_FIELDS; i++) {
        found |= f[i]->found;
        order |= f[i]->order;
        sum += points(i, f[i]->cover, f[i]->start, f[i]->whole);
    }
    if ((u32)__builtin_popcount(q->needed & ~found) > q->spare) return 0;
    for (u32 k = 0; k < q->count; k++) {
        i32 best = 0;
        for (u32 i = 0; i < SO_INDEX_FIELDS; i++) best = SO_MAX(best, f[i]->quality[k] * P.field[i] / 256);
        words += best * q->share[k];
    }
    return sum + P.words * words / (i32)(256 * q->shares) + (q->count > 1 ? P.order * __builtin_popcount(order) / (i32)(q->count - 1) : P.order);
}

// ---- The index ----

// A list of numbers. at is the only number when count is 1, otherwise the place of the numbers in x->number.
typedef struct list { u32 at, count; } list;
// at: where its letters are. texts: its texts, each as number * 4 + the flags FIRST and INITIAL.
typedef struct word { u32 at; list texts; } word;
enum { FIRST = 1, INITIAL = 2 };              // FIRST: the word may be the first of the text. INITIAL: it is the initials
// Two lists: count + extra words, each as number * 2 (+ 1 when the next word is joint, or for initials), and used
// documents.
typedef struct text { u32 words, docs, used; u8 count, extra; } text;
typedef struct doc { u32 number, text[SO_INDEX_FIELDS]; } doc;
typedef struct table { u32 *at, mask, count; } table; // a hash table of numbers + 1; the hash is that of the thing with this number
typedef u32 (*hash_of)(const so_index *x, u32 thing);

struct so_index {
    char *letters; u32 letters_used, letters_room;  // all words, each ending with a 0
    word *word; u32 words, words_room, words_empty; // words has one entry more, for the end. words_empty: words that are in no text
    u32 *letters_in, *pairs_in, letters_in_room, pairs_in_room; u16 *begin_of; u32 begin_of_room; // for each word: the three short descriptions
    u8 *length_in; u32 length_in_room;              // for each word: how many characters, 255 for more
    u32 *number, numbers, numbers_room, free_block[4 * 32]; // the lists; free blocks of one size form a chain
    text *text; u32 texts, texts_room, text_free;   // text 0 is the empty one
    u16 *length; u32 length_room;                   // for each text: how many bytes a query must match, see length_of_text
    doc *doc; u8 *weight; u64 *tie; u32 docs, docs_room, weight_room, tie_room, doc_free;
    table word_table, text_table, doc_table;
    pieces cut;
    u32 item[PIECES * 3 / 2 + 1];
    // The last text of each field as it was given, because the tracks of an album arrive together. text 0: none.
    struct { u32 text, size; bool initials; char at[256]; } recent[SO_INDEX_FIELDS];
};

// Lists grow in steps: 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20... numbers.
static u32 class_of(u32 count) {
    if (count <= 4) return count - 1;
    u32 top = 31u - (u32)__builtin_clz(count - 1);
    return (top - 1) * 4 + ((count - 1) >> (top - 2) & 3);
}
static u32 class_room(u32 class) { return class < 4 ? class + 1 : (5 + (class & 3)) << (class / 4 - 1); }

static u32 *list_of(so_index *x, list *l) { return l->count == 1 ? &l->at : x->number + l->at; }
static const u32 *items(const so_index *x, const u32 *at, u32 count) { return count == 1 ? at : x->number + *at; }

static bool block_new(so_index *x, u32 count, u32 *at) {
    u32 class = class_of(count);
    if (x->free_block[class]) {
        *at = x->free_block[class] - 1;
        x->free_block[class] = x->number[*at];
        return true;
    }
    if (!so_reserve(&x->number, &x->numbers_room, (u64)x->numbers + class_room(class))) return false;
    *at = x->numbers;
    x->numbers += class_room(class);
    return true;
}
static void block_free(so_index *x, u32 at, u32 count) {
    u32 class = class_of(count);
    x->number[at] = x->free_block[class];
    x->free_block[class] = at + 1;
}

static bool list_add(so_index *x, list *l, u32 item) {
    if (l->count == 0) { *l = (list){ item, 1 }; return true; }
    if (l->count == 1 || class_of(l->count) != class_of(l->count + 1)) {
        u32 at;
        if (!block_new(x, l->count + 1, &at)) return false;
        memcpy(x->number + at, list_of(x, l), l->count * 4ull);
        if (l->count > 1) block_free(x, l->at, l->count);
        l->at = at;
    }
    x->number[l->at + l->count++] = item;
    return true;
}

static void list_remove(so_index *x, list *l, u32 item) { // item must be in the list
    if (l->count == 1) { *l = (list){ 0 }; return; }
    u32 *n = x->number + l->at, i = 0, room = class_room(class_of(l->count));
    while (n[i] != item) i++;
    n[i] = n[--l->count];
    if (l->count == 1) {
        u32 only = n[0];
        block_free(x, l->at, room);
        l->at = only;
        return;
    }
    u32 needed = class_room(class_of(l->count));
    if (needed < room) block_free(x, l->at + needed, room - needed); // the part that is cut off has the size of a block too
}

static u32 word_size(const so_index *x, u32 w) { return x->word[w + 1].at - x->word[w].at - 1; }
static u32 hash_word(const so_index *x, u32 w) { return (u32)so_hash(x->letters + x->word[w].at, word_size(x, w), 0); }
static u32 hash_items(const u32 *item, u32 count) { return (u32)so_hash(item, count * 4ull, 0); }
static const u32 *words_of(const so_index *x, const text *t) { return items(x, &t->words, t->count + t->extra); }
static u32 hash_text(const so_index *x, u32 t) { return hash_items(words_of(x, &x->text[t]), x->text[t].count + x->text[t].extra); }
static u32 hash_number(u32 number) { return (u32)(number * 0x9e3779b97f4a7c15ull >> 32); }
static u32 hash_doc(const so_index *x, u32 d) { return hash_number(x->doc[d].number); }

static bool table_room(const so_index *x, table *t, hash_of hash) { // makes room for one more
    if (t->at && t->count < t->mask / 8 * 7) return true;
    if (t->mask >> 31) return false;
    u32 room = t->at ? (t->mask + 1) * 2 : 64, *at = so_alloc(room, sizeof *at);
    if (!at) return false;
    for (u32 i = 0; t->at && i <= t->mask; i++) {
        if (!t->at[i]) continue;
        u32 k = hash(x, t->at[i] - 1) & (room - 1);
        while (at[k]) k = (k + 1) & (room - 1);
        at[k] = t->at[i];
    }
    so_free(t->at);
    t->at = at;
    t->mask = room - 1;
    return true;
}

static void table_remove(const so_index *x, table *t, u32 thing, hash_of hash) {
    u32 hole = hash(x, thing) & t->mask;
    while (t->at[hole] != thing + 1) hole = (hole + 1) & t->mask;
    for (u32 i = (hole + 1) & t->mask; t->at[i]; i = (i + 1) & t->mask) { // moves later entries into the hole where that is allowed
        u32 home = hash(x, t->at[i] - 1) & t->mask;
        if (((i - home) & t->mask) >= ((i - hole) & t->mask)) { t->at[hole] = t->at[i]; hole = i; }
    }
    t->at[hole] = 0;
    t->count--;
}

so_index *so_index_new(void) {
    so_index *x = so_alloc(1, sizeof *x);
    if (!x) return NULL;
    if (!so_reserve(&x->word, &x->words_room, 16) || !so_reserve(&x->text, &x->texts_room, 16) || !so_reserve(&x->length, &x->length_room, 16)) {
        so_index_free(x);
        return NULL;
    }
    x->word[0] = (word){ 0 };
    x->text[0] = (text){ 0 };
    x->texts = 1;
    return x;
}

void so_index_free(so_index *x) {
    if (!x) return;
    so_free(x->letters); so_free(x->word); so_free(x->letters_in); so_free(x->pairs_in); so_free(x->begin_of);
    so_free(x->length_in); so_free(x->number); so_free(x->text); so_free(x->length); so_free(x->doc); so_free(x->weight); so_free(x->tie);
    so_free(x->word_table.at); so_free(x->text_table.at); so_free(x->doc_table.at);
    so_free(x);
}

size_t so_index_bytes(const so_index *x) {
    const table *t[] = { &x->word_table, &x->text_table, &x->doc_table };
    size_t n = sizeof *x + x->letters_room + sizeof(word) * x->words_room + sizeof(text) * x->texts_room + sizeof(doc) * x->docs_room + x->weight_room;
    n += x->length_in_room + 2 * ((size_t)x->begin_of_room + x->length_room);
    n += 4 * ((size_t)x->letters_in_room + x->pairs_in_room + x->numbers_room) + 8 * (size_t)x->tie_room;
    for (u32 i = 0; i < SO_LEN(t); i++) n += t[i]->at ? 4 * ((size_t)t[i]->mask + 1) : 0;
    return n;
}

static u32 word_find(const so_index *x, const char *w, u32 size, u32 hash) { // UINT32_MAX: not found
    const table *t = &x->word_table;
    for (u32 i = hash & t->mask; t->at && t->at[i]; i = (i + 1) & t->mask) {
        u32 k = t->at[i] - 1;
        if (word_size(x, k) == size && !memcmp(x->letters + x->word[k].at, w, size)) return k;
    }
    return UINT32_MAX;
}

static void table_put(table *t, u32 hash, u32 thing) { // the table must have room
    u32 i = hash & t->mask;
    while (t->at[i]) i = (i + 1) & t->mask;
    t->at[i] = thing + 1;
    t->count++;
}

static u32 word_add(so_index *x, const char *w, u32 size) { // UINT32_MAX: no memory
    u32 hash = (u32)so_hash(w, size, 0), k = word_find(x, w, size, hash);
    if (k != UINT32_MAX) return k;
    if (x->words >> 30 || !table_room(x, &x->word_table, hash_word) || !so_reserve(&x->letters, &x->letters_room, (u64)x->letters_used + size + 1) ||
        !so_reserve(&x->word, &x->words_room, (u64)x->words + 2) || !so_reserve(&x->letters_in, &x->letters_in_room, (u64)x->words + 1) ||
        !so_reserve(&x->pairs_in, &x->pairs_in_room, (u64)x->words + 1) || !so_reserve(&x->begin_of, &x->begin_of_room, (u64)x->words + 1) ||
        !so_reserve(&x->length_in, &x->length_in_room, (u64)x->words + 1)) return UINT32_MAX;
    k = x->words++;
    memcpy(x->letters + x->letters_used, w, size);
    x->letters[x->letters_used + size] = 0;
    x->letters_used += size + 1;
    x->word[k + 1] = (word){ .at = x->letters_used };
    x->letters_in[k] = letters_in(w, size);
    x->pairs_in[k] = pairs_in(w, size);
    x->begin_of[k] = begin_of(w, size);
    x->length_in[k] = (u8)SO_MIN(characters(w, size), 255u);
    x->words_empty++;
    table_put(&x->word_table, hash, k);
    return k;
}

static u32 flags_of(const text *t, u32 i, u32 item) { return (i == 0 || i >= t->count ? FIRST : 0) | (i >= t->count && item & 1 ? INITIAL : 0); }

static void text_unlink(so_index *x, u32 t, u32 count) { // takes the text out of the lists of its first count words
    for (u32 i = 0; i < count; i++) {
        u32 item = words_of(x, &x->text[t])[i];
        word *w = &x->word[item >> 1];
        list_remove(x, &w->texts, t * 4 + flags_of(&x->text[t], i, item));
        x->words_empty += !w->texts.count;
    }
}

static void text_drop(so_index *x, u32 t) { // no document may use it
    text *a = &x->text[t];
    table_remove(x, &x->text_table, t, hash_text);
    text_unlink(x, t, a->count + a->extra);
    if (a->count + a->extra > 1) block_free(x, a->words, a->count + a->extra);
    *a = (text){ .words = x->text_free };
    x->text_free = t;
    for (u32 i = 0; i < SO_INDEX_FIELDS; i++) if (x->recent[i].text == t) x->recent[i].text = 0;
}

// Returns the number of the text, which is added when it is new. UINT32_MAX: no memory.
static u32 text_add(so_index *x, u32 field, so_str given, bool initials) {
    if (x->recent[field].text && x->recent[field].size == given.size && x->recent[field].initials == initials &&
        !memcmp(x->recent[field].at, given.at, given.size)) return x->recent[field].text;
    pieces *c = &x->cut;
    cut(c, given, NULL, initials);
    if (!c->count) return 0;
    for (u32 i = 0; i < c->all; i++) {
        const char *w = c->text + c->of[i].at;
        u32 k = word_add(x, w, c->of[i].size);
        if (k == UINT32_MAX) return k;
        x->item[i] = k * 2 + (c->of[i].joint || c->of[i].initials);
    }
    u32 hash = hash_items(x->item, c->all), t = UINT32_MAX;
    const table *known = &x->text_table;
    for (u32 i = hash & known->mask; known->at && known->at[i] && t == UINT32_MAX; i = (i + 1) & known->mask) {
        const text *a = &x->text[known->at[i] - 1];
        if (a->count == c->count && a->count + a->extra == c->all && !memcmp(words_of(x, a), x->item, c->all * 4ull)) t = known->at[i] - 1;
    }
    if (t == UINT32_MAX) {
        if (!table_room(x, &x->text_table, hash_text)) return UINT32_MAX;
        if (!x->text_free && (x->texts >> 29 || !so_reserve(&x->text, &x->texts_room, (u64)x->texts + 1) ||
            !so_reserve(&x->length, &x->length_room, (u64)x->texts + 1))) return UINT32_MAX;
        u32 at = x->item[0];
        if (c->all > 1) {
            if (!block_new(x, c->all, &at)) return UINT32_MAX;
            memcpy(x->number + at, x->item, c->all * 4ull);
        }
        t = x->text_free ? x->text_free : x->texts;
        u32 next = x->text_free ? x->text[t].words : 0;
        x->text[t] = (text){ .words = at, .count = (u8)c->count, .extra = (u8)(c->all - c->count) };
        x->length[t] = (u16)length_of_text(c);
        for (u32 i = 0; i < c->all; i++) {
            word *w = &x->word[x->item[i] >> 1];
            if (!list_add(x, &w->texts, t * 4 + flags_of(&x->text[t], i, x->item[i]))) {
                text_unlink(x, t, i);
                if (c->all > 1) block_free(x, at, c->all);
                x->text[t].words = next;
                return UINT32_MAX;
            }
            x->words_empty -= w->texts.count == 1;
        }
        if (x->text_free) x->text_free = next; else x->texts++;
        table_put(&x->text_table, hash, t);
    }
    if (given.size <= sizeof x->recent[field].at) {
        memcpy(x->recent[field].at, given.at, given.size);
        x->recent[field].size = given.size;
        x->recent[field].initials = initials;
        x->recent[field].text = t;
    }
    return t;
}

static u32 doc_find(const so_index *x, u32 number) { // UINT32_MAX: not found
    const table *t = &x->doc_table;
    for (u32 i = hash_number(number) & t->mask; t->at && t->at[i]; i = (i + 1) & t->mask) if (x->doc[t->at[i] - 1].number == number) return t->at[i] - 1;
    return UINT32_MAX;
}

// The texts of a document, each once and without the empty one. The same text can be both title and album.
static u32 texts_of(const u32 given[SO_INDEX_FIELDS], u32 out[SO_INDEX_FIELDS]) {
    u32 n = 0;
    for (u32 i = 0; i < SO_INDEX_FIELDS; i++) {
        bool again = !given[i] || given[i] == UINT32_MAX;
        for (u32 k = 0; k < n; k++) again = again || out[k] == given[i];
        if (!again) out[n++] = given[i];
    }
    return n;
}

static void docs_unlink(so_index *x, u32 d, const u32 *t, u32 count) {
    for (u32 i = 0; i < count; i++) {
        list l = { x->text[t[i]].docs, x->text[t[i]].used };
        list_remove(x, &l, d);
        x->text[t[i]].docs = l.at;
        x->text[t[i]].used = l.count;
    }
}
static void drop_unused(so_index *x, const u32 *t, u32 count) { for (u32 i = 0; i < count; i++) if (!x->text[t[i]].used) text_drop(x, t[i]); }

// Unused words and lines are cleared out when they are half of all and at least this many. Tests use small limits.
#ifdef SO_TEST
enum { KEEP_WORDS = 8, KEEP_BYTES = 64 };
#else
enum { KEEP_WORDS = 1024, KEEP_BYTES = 1 << 16 };
#endif

// Forgets the words that are in no text.
static void forget_words(so_index *x) {
    if (x->words_empty < KEEP_WORDS || x->words_empty < x->words / 2) return;
    u32 *now = so_alloc(x->words, sizeof *now), *texts = so_alloc(x->text_table.mask + 1ull, sizeof *texts), n = 0;
    if (!now || !texts) { so_free(now); so_free(texts); return; } // the next call tries again
    x->letters_used = 0;
    for (u32 w = 0; w < x->words; w++) {
        if (!x->word[w].texts.count) continue;
        u32 at = x->word[w].at, size = word_size(x, w);
        memmove(x->letters + x->letters_used, x->letters + at, size + 1);
        x->letters_in[n] = x->letters_in[w];
        x->pairs_in[n] = x->pairs_in[w];
        x->begin_of[n] = x->begin_of[w];
        x->length_in[n] = x->length_in[w];
        x->word[n] = (word){ x->letters_used, x->word[w].texts };
        x->letters_used += size + 1;
        now[w] = n++;
    }
    x->words = n;
    x->words_empty = 0;
    x->word[n] = (word){ .at = x->letters_used };
    memset(x->word_table.at, 0, (x->word_table.mask + 1ull) * 4);
    x->word_table.count = 0;
    for (u32 w = 0; w < n; w++) table_put(&x->word_table, hash_word(x, w), w);
    table old = x->text_table;
    x->text_table = (table){ texts, old.mask, 0 };
    for (u32 i = 0; old.at && i <= old.mask; i++) {
        if (!old.at[i]) continue;
        text *t = &x->text[old.at[i] - 1];
        u32 all = t->count + t->extra, *item = all == 1 ? &t->words : x->number + t->words;
        for (u32 k = 0; k < all; k++) item[k] = now[item[k] >> 1] * 2 + (item[k] & 1);
        table_put(&x->text_table, hash_items(item, all), old.at[i] - 1);
    }
    so_free(old.at);
    so_free(now);
}

// Whether field i is a name: the artist, or the title of a document that has nothing else (an artist).
static bool has_initials(const so_str field[SO_INDEX_FIELDS], u32 i) { return i == 1 || (i == 0 && !field[1].size && !field[2].size); }

bool so_index_put(so_index *x, u32 number, const so_str field[SO_INDEX_FIELDS], u8 weight) {
    u32 old = doc_find(x, number), d = x->doc_free ? x->doc_free - 1 : x->docs, t[SO_INDEX_FIELDS], done = 0;
    if (!table_room(x, &x->doc_table, hash_doc) || !so_reserve(&x->doc, &x->docs_room, (u64)d + 1) ||
        !so_reserve(&x->weight, &x->weight_room, (u64)d + 1) || !so_reserve(&x->tie, &x->tie_room, (u64)d + 1)) return false;
    doc new = { .number = number };
    bool ok = true;
    for (u32 i = 0; i < SO_INDEX_FIELDS; i++) ok = (new.text[i] = ok ? text_add(x, i, field[i], has_initials(field, i)) : 0) != UINT32_MAX && ok;
    u32 count = texts_of(new.text, t);
    for (; ok && done < count; done++) {
        list l = { x->text[t[done]].docs, x->text[t[done]].used };
        if (!list_add(x, &l, d)) { ok = false; break; }
        x->text[t[done]].docs = l.at;
        x->text[t[done]].used = l.count;
    }
    if (!ok) {
        docs_unlink(x, d, t, done);
        drop_unused(x, t, count);
        return false;
    }
    if (d == x->docs) x->docs++; else x->doc_free = x->doc[d].number;
    if (old != UINT32_MAX) so_index_remove(x, number);
    x->doc[d] = new;
    x->weight[d] = weight;
    x->tie[d] = 0;
    table_put(&x->doc_table, hash_number(number), d);
    return true;
}

void so_index_weight(so_index *x, u32 number, u8 weight) {
    u32 d = doc_find(x, number);
    if (d != UINT32_MAX) x->weight[d] = weight;
}

void so_index_tie(so_index *x, u32 number, u64 tie) {
    u32 d = doc_find(x, number);
    if (d != UINT32_MAX) x->tie[d] = tie;
}

void so_index_remove(so_index *x, u32 number) {
    u32 d = doc_find(x, number), t[SO_INDEX_FIELDS];
    if (d == UINT32_MAX) return;
    u32 count = texts_of(x->doc[d].text, t);
    table_remove(x, &x->doc_table, d, hash_doc);
    docs_unlink(x, d, t, count);
    drop_unused(x, t, count);
    x->doc[d] = (doc){ .number = x->doc_free };
    x->doc_free = d + 1;
    forget_words(x);
}

// ---- Finding ----

// What the lists say about a text. Kept small, because tens of thousands of these are read and written in random order.
typedef struct seen {
    u16 found;           // the words of the query that are in the text
    // At first: how many of its bytes match, plus START when one of the words is its first. After share_covers: the
    // matching share in 32nds, plus STARTS and WHOLE.
    u16 cover;
    // Half the points for the first, second and third word of the query, and for all other words together. Never too
    // low.
    quad gain;
} seen;
enum { START = 0x8000, FULL = 0x4000, STARTS = 64, WHOLE = 128 };
typedef struct found { i32 score; u32 doc; } found;
struct so_scratch {
    // row_of: the row of each word, 0 for none. hit: the words that have a row.
    u32 *row_of, row_of_room, *hit, hits, hits_room;
    u16 *stands_for; u32 stands_for_room;                 // for each hit: its words of the query, set when all rows are complete
    row *row; u32 rows, rows_room;                        // used from 1 on
    seen *seen; u32 seen_room, *text, texts, texts_room;  // seen: for each text. text: the texts in which something was found
    u32 *fit_of, fit_of_room; fit *fit; u32 fits, fits_room; // fit_of: for each text the fit, 0 while it was not needed
    u32 *maybe, maybe_room; u16 *bound; u32 bound_room;   // documents that may be among the best, and the most points each can have
    found *best; u32 best_room;
    query query;
    pieces cut;
};
so_scratch *so_scratch_new(void) { return so_alloc(1, sizeof(so_scratch)); }
void so_scratch_free(so_scratch *s) {
    if (!s) return;
    so_free(s->row_of); so_free(s->hit); so_free(s->stands_for); so_free(s->row); so_free(s->seen); so_free(s->text); so_free(s->fit_of); so_free(s->fit);
    so_free(s->maybe); so_free(s->bound); so_free(s->best);
    so_free(s);
}

static bool reserve_zero(void **items, u32 *room, u32 need, size_t size) {
    u32 had = *room;
    if (!so_reserve_(items, room, need, size)) return false;
    if (*room > had) memset((char *)*items + had * size, 0, (*room - had) * size);
    return true;
}

// Finds all words that may match a pattern. Most groups of 32 words have none, which vector instructions show quickly.
typedef u16 eight __attribute__((vector_size(16)));
typedef u32 four __attribute__((vector_size(16)));
typedef u8 half_eight __attribute__((vector_size(8)));
typedef struct hunt { const so_index *x; const pattern *p; u32 first, first_mask, next, from, left; } hunt;

static hunt hunt_for(const so_index *x, const pattern *p) {
    u32 first = begin_of(p->at, p->size);
    return (hunt){ x, p, p->errors ? first & 255 : first, p->errors || !(first >> 8) ? 255 : 0xffff, 0, 0, 0 };
}
static inline bool any(eight v) {
    u64 half[2];
    memcpy(half, &v, 16);
    return half[0] | half[1];
}
static inline u32 bits_of_eight(eight v) { // each number in v is 0 or all ones
    u64 half[2];
    v &= (eight){ 1, 2, 4, 8, 16, 32, 64, 128 };
    memcpy(half, &v, 16);
    half[0] |= half[1];
    half[0] |= half[0] >> 32;
    return (u32)(half[0] | half[0] >> 16) & 255;
}
static inline eight narrow(four low, four high) { // each number is 0 or all ones
    return __builtin_shufflevector((eight)low, (eight)high, 0, 2, 4, 6, 8, 10, 12, 14);
}
static inline four load(const u32 *at) { four v; memcpy(&v, at, 16); return v; }
static inline four few(four bits, u32 most) { // which numbers have at most this many bits set?
    for (u32 i = 0; i < most; i++) bits &= bits - 1;
    return (four)(bits == 0);
}
static u32 fits_32(const hunt *h, u32 at) { // one bit for each of 32 words: may it match?
    const pattern *p = h->p;
    const so_index *x = h->x;
    eight may[4], b;
    for (u32 i = 0; i < 4; i++) { memcpy(&b, x->begin_of + at + i * 8, 16); may[i] = (eight)((b & (u16)h->first_mask) == (u16)h->first); }
    if (!p->inside && !p->errors && !any(may[0] | may[1] | may[2] | may[3])) return 0;
    for (u32 i = 0; i < 4; i++) {
        u32 w = at + i * 8;
        four pairs[2] = { ~load(x->pairs_in + w), ~load(x->pairs_in + w + 4) }; // the pairs that each word does not have
        eight right = narrow(few(p->pairs & pairs[0], 0), few(p->pairs & pairs[1], 0));
        if (!p->inside) right &= may[i];
        if (p->errors) {
            half_eight length;
            memcpy(&length, x->length_in + w, 8);
            eight wide = __builtin_convertvector(length, eight);
            four low = load(x->letters_in + w), high = load(x->letters_in + w + 4);
            right &= narrow(few(p->letters & ~low, 0), few(p->letters & ~high, 0));
            may[i] &= narrow(few(p->letters & ~low, p->errors), few(p->letters & ~high, p->errors));
            may[i] |= narrow(few((p->rest_pairs & pairs[0]) | (p->rest & ~low), 0), few((p->rest_pairs & pairs[1]) | (p->rest & ~high), 0));
            may[i] &= narrow(few(low & p->others, p->errors), few(high & p->others, p->errors));
            right |= may[i] & (eight)(wide >= p->least) & (eight)(wide <= p->most);
        }
        may[i] = right;
    }
    if (!any(may[0] | may[1] | may[2] | may[3])) return 0;
    return bits_of_eight(may[0]) | bits_of_eight(may[1]) << 8 | bits_of_eight(may[2]) << 16 | bits_of_eight(may[3]) << 24;
}
static bool hunt_next(hunt *h, u32 *w) {
    while (!h->left) {
        h->from = h->next;
        if (h->from >= h->x->words) return false;
        h->next += 32;
        if (h->next <= h->x->words) { h->left = fits_32(h, h->from); continue; }
        for (u32 i = h->from; i < h->x->words; i++) { // the last words, fewer than 32
            h->left |= (u32)(h->p->inside || h->p->errors || (h->x->begin_of[i] & h->first_mask) == h->first) << (i - h->from);
        }
    }
    *w = h->from + (u32)__builtin_ctz(h->left);
    h->left &= h->left - 1;
    return true;
}

static part part_of(const so_index *x, u32 w) { return (part){ .at = x->letters + x->word[w].at, .size = (u16)word_size(x, w) }; }

static bool row_share(so_scratch *s, u32 w, u32 r) { // for a word that means the same to the query as another one
    if (!so_reserve(&s->hit, &s->hits_room, (u64)s->hits + 1)) return false;
    s->hit[s->hits++] = w;
    s->row_of[w] = r;
    return true;
}
static u32 row_new(so_scratch *s, u32 w) { // 0: no memory. A word gets a row of its own only when several patterns match it
    if (!so_reserve(&s->row, &s->rows_room, (u64)s->rows + 1)) return 0;
    if (!s->row_of[w] && !so_reserve(&s->hit, &s->hits_room, (u64)s->hits + 1)) return 0;
    if (s->row_of[w]) s->row[s->rows] = s->row[s->row_of[w]]; else { memset(&s->row[s->rows], 0, sizeof(row)); s->hit[s->hits++] = w; }
    return s->row_of[w] = s->rows++;
}

// alike: for each quality, a row shared by the words that match only this pattern.
static bool add_match(const so_index *x, so_scratch *s, const pattern *p, u32 w, match m, u16 alike[257]) {
    u32 size = word_size(x, w), length = length_of(x->letters + x->word[w].at, size);
    bool usual = !s->row_of[w] && length == size;
    if (!x->word[w].texts.count) return true;
    if (usual && alike[m.quality] && s->row[alike[m.quality]].cover == SO_MIN(m.size, length)) return row_share(s, w, alike[m.quality]);
    u32 r = row_new(s, w);
    if (!r) return false;
    row_add(&s->row[r], p, m, size, length);
    if (usual && r <= UINT16_MAX && m.quality != 256) alike[m.quality] = (u16)r;
    return true;
}

// Finds the texts in which word k of the query is written as several words. It starts either from the first of these
// words or from those that may follow it (second), whichever are in fewer texts.
static bool see_run(const so_index *x, so_scratch *s, const query *q, u32 k, const u32 *of_word, u32 words, bool second) {
    for (u32 i = 0; i < words; i++) {
        const list *l = &x->word[of_word[i]].texts;
        const u32 *item = items(x, &l->at, l->count);
        if (!so_reserve(&s->text, &s->texts_room, (u64)s->texts + l->count)) return false;
        for (u32 j = 0; j < l->count; j++) {
            if (j + 8 < l->count) __builtin_prefetch(&x->text[item[j + 8] / 4]);
            const text *t = &x->text[item[j] / 4];
            const u32 *of = words_of(x, t);
            seen *a = &s->seen[item[j] / 4];
            for (u32 from = second; from < t->count && !(a->found >> k & 1); from++) {
                if (of[from] >> 1 != of_word[i]) continue;
                part w[33]; // words of the query are no longer than ERRORS here, so this is enough
                u32 n = SO_MIN(t->count - from + second, SO_LEN(w));
                for (u32 m = 0; m < n; m++) w[m] = part_of(x, of[from - second + m] >> 1);
                if (!written_as_one(q, k, w, n)) continue;
                if (!a->found) s->text[s->texts++] = item[j] / 4;
                a->found |= (u16)(1u << k);
                a->gain[k > 2 && q->count > 4 ? 3 : k] = 255;
            }
        }
    }
    return true;
}
static bool look_up_run(const so_index *x, so_scratch *s, const query *q, const pattern *p) {
    u32 k = (u32)__builtin_ctz(p->bits), w;
    for (u32 size = 1; size + 2 <= p->size; size++) {
        const char *rest = p->at + size;
        u32 left = p->size - size, first = word_find(x, p->at, size, (u32)so_hash(p->at, size, 0)), n = 0, texts = 0;
        if (first == UINT32_MAX || !x->word[first].texts.count) continue;
        for (u32 i = 1; i <= left; i++) { // whole words that may follow
            if ((w = word_find(x, rest, i, (u32)so_hash(rest, i, 0))) == UINT32_MAX) continue;
            if (!so_reserve(&s->maybe, &s->maybe_room, n + 1ull)) return false;
            s->maybe[n++] = w;
            texts += x->word[w].texts.count;
        }
        pattern after = { .at = rest, .size = (u16)left, .pairs = pairs_in(rest, left) };
        if (p->last && left > 1) for (hunt h = hunt_for(x, &after); hunt_next(&h, &w);) {
            if (word_size(x, w) <= left || memcmp(x->letters + x->word[w].at, rest, left)) continue;
            if (!so_reserve(&s->maybe, &s->maybe_room, n + 1ull)) return false;
            s->maybe[n++] = w;
            texts += x->word[w].texts.count;
        }
        bool second = texts < x->word[first].texts.count;
        if (n && !(second ? see_run(x, s, q, k, s->maybe, n, true) : see_run(x, s, q, k, &first, 1, false))) return false;
    }
    return true;
}
static bool look_up(const so_index *x, so_scratch *s, const query *q, const pattern *p) {
    u16 alike[257] = { 0 };
    if (p->exact) {
        u32 w = word_find(x, p->at, p->size, (u32)so_hash(p->at, p->size, 0));
        return w == UINT32_MAX || add_match(x, s, p, w, without_errors(p, 0, p->size), alike);
    }
    u32 w;
    bool known = p->size < 3 && p->size == p->characters && !p->inside; // begin_of has compared the whole pattern already
    for (hunt h = hunt_for(x, p); hunt_next(&h, &w);) {
        match m = known ? without_errors(p, 0, word_size(x, w)) : compare(p, x->letters + x->word[w].at, word_size(x, w), x->letters_in[w], x->pairs_in[w]);
        if (m.quality && !add_match(x, s, p, w, m, alike)) return false;
    }
    return !q->forgiving || p->quality != 256 || p->size > ERRORS || look_up_run(x, s, q, p);
}

static u32 points_of(const query *q, u32 quality) { // quality: times share. Rounded up
    return ((u32)P.words * quality + 256 * q->shares - 1) / (256 * q->shares);
}

static inline quad larger(quad a, quad b) { quad more = (quad)(a > b); return (a & more) | (b & ~more); }

// MANY: when more than one document in MANY has to be looked at, going through all of them in order is quicker than
// picking some. WORTH: looking at one document costs as much as reading WORTH numbers of a list.
enum { MANY = 6, WORTH = 16 };
// Reads the lists of the words that may stand for word k of the query, except those already read for the words in
// known.
static bool see_texts(const so_index *x, so_scratch *s, u32 k, u32 known) {
    for (u32 i = 0; i < s->hits; i++) {
        u32 bits = s->stands_for[i], texts = s->texts;
        if (!(bits >> k & 1) || bits & known) continue;
        if (i + 8 < s->hits) __builtin_prefetch(items(x, &x->word[s->hit[i + 8]].texts.at, x->word[s->hit[i + 8]].texts.count));
        const word *w = &x->word[s->hit[i]];
        const row *r = &s->row[s->row_of[s->hit[i]]];
        u32 count = w->texts.count;
        if (!so_reserve(&s->text, &s->texts_room, (u64)texts + count)) return false;
        const u32 *item = items(x, &w->texts.at, count);
        for (u32 j = 0; j < count; j++) {
            if (j + 8 < count) __builtin_prefetch(&s->seen[item[j + 8] / 4], 1);
            seen *a = &s->seen[item[j] / 4];
            u32 cover = r->cover;
            if (item[j] & INITIAL) { if (!r->exact) continue; cover = FULL; }
            s->text[texts] = item[j] / 4;
            texts += !a->found;
            a->gain = larger(a->gain, r->gain);
            a->found |= (u16)bits;
            a->cover = (u16)((a->cover + cover) | (item[j] & FIRST ? START : 0) | (a->cover & START));
        }
        s->texts = texts;
    }
    return true;
}

// The place of the fit of text t in s->fit; 0 is the empty fit. UINT32_MAX: no memory.
static u32 fit_of(const so_index *x, so_scratch *s, const query *q, u32 t, bool all_seen) {
    if (s->fit_of[t]) return s->fit_of[t];
    if (!t || (all_seen && !s->seen[t].found)) return 0;
    if (!so_reserve(&s->fit, &s->fits_room, (u64)s->fits + 1) || !so_reserve(&s->text, &s->texts_room, (u64)s->texts + 1)) return UINT32_MAX;
    if (!s->seen[t].found) s->text[s->texts++] = t;
    part parts[PIECES * 3 / 2 + 1];
    const text *b = &x->text[t];
    const u32 *item = words_of(x, b);
    u32 all = b->count + b->extra;
    for (u32 i = 0, next = 0; i < all; i++) {
        u32 r = s->row_of[item[i] >> 1];
        parts[i] = q->forgiving ? part_of(x, item[i] >> 1) : (part){ 0 };
        parts[i].row = r ? &s->row[r] : NULL;
        parts[i].last = (u8)i;
        if (i < b->count) continue;
        if (item[i] & 1) { parts[i].last = (u8)(b->count - 1); parts[i].initials = true; continue; }
        while (!(item[next] & 1)) next++;
        parts[i].first = (u8)next;
        while (item[next] & 1) next++;
        parts[i].last = (u8)next++;
    }
    fit_text(&s->fit[s->fits], q, parts, b->count, all, x->length[t]);
    return s->fit_of[t] = s->fits++;
}

static bool doc_before(const so_index *x, u32 a, u32 b) {
    return x->tie[a] != x->tie[b] ? x->tie[a] < x->tie[b] : x->doc[a].number < x->doc[b].number;
}
static bool comes_before(const so_index *x, found a, found b) {
    if (a.score != b.score) return a.score > b.score;
    if (x->weight[a.doc] != x->weight[b.doc]) return x->weight[a.doc] > x->weight[b.doc];
    return doc_before(x, a.doc, b.doc);
}

#ifdef SO_TEST
bool so_search_plain; // lets tests compare the results with those of a search without bounds
#else
enum { so_search_plain = false };
#endif

static void offer(const so_index *x, so_scratch *s, found h, u32 *count, u32 most) { // keeps the best ones, in order
    u32 place = *count;
    while (place && comes_before(x, h, s->best[place - 1])) place--;
    if (place == most) return;
    *count = SO_MIN(*count + 1, most);
    memmove(&s->best[place + 1], &s->best[place], (*count - 1 - place) * sizeof(found));
    s->best[place] = h;
}

static void weigh_rows(so_scratch *s, const query *q) {
    for (u32 i = 1; i < s->rows; i++) {
        row *r = &s->row[i];
        r->gain = (quad){ 0 };
        for (u32 k = 0; k < q->count; k++) {
            u32 quality = r->quality[k];
            if (quality && k > 2 && q->count > 4) r->gain[3] = 255; // all later words share the last place
            else if (quality) r->gain[k] = (u8)SO_MIN((points_of(q, quality * q->share[k]) + 1) / 2, 255u);
        }
    }
}

// Turns the matching bytes of each text into a share of its length. Only after all lists were read.
static void share_covers(const so_index *x, so_scratch *s, const query *q) {
    u32 inverse[256] = { 256 }, all = (1u << q->count) - 1; // a table is quicker than a division for each text; lengths above 255 count as 255
    for (u32 i = 1; i < 256; i++) inverse[i] = 65535 / i + 1;
    for (u32 i = 0; i < s->texts; i++) {
        seen *a = &s->seen[s->text[i]];
        u32 cover = SO_MIN((a->cover & (START - 1)) * inverse[SO_MIN(x->length[s->text[i]], 255)] >> 8, 256u);
        u32 start = a->cover / START, whole = start & (cover == 256) & (a->found == all); // no branches: they could not be predicted
        a->cover = q->forgiving ? 256 / 8 | STARTS | (a->found == all ? WHOLE : 0) : (u16)((cover + 7) / 8 | start * STARTS | whole * WHOLE);
    }
}

typedef struct search {
    const so_index *x;
    so_scratch *s;
    const query *q;
    u32 most, count, maybe;
    u32 known;          // the words of the query whose lists were read
    bool all;           // the lists of all words were read
    i32 least;          // the points that a document needs to be of interest now
    i16 weight[256];    // the points for each weight
    // The points for everything else, by which of the first eight words were found; far below 0 when too many are
    // missing.
    i16 rest[256];
    // The points for words in the right order, by which of the first eight follow the one before them in the same text.
    i16 order[256];
    i16 title[256], artist[256]; // the points for a text as title and as artist, by cover
    i32 unknown;        // the points for the words whose lists were not read
} search;

static void set_bounds(search *a) { // fills the tables for bound_of
    const query *q = a->q;
    u32 best = q->forgiving ? (u32)P.split : 0, unknown = 0;
    for (u32 i = 1; i < a->s->rows; i++) {
        for (u32 k = 0; k < q->count; k++) best = SO_MAX(best, a->s->row[i].quality[k]);
        if (a->s->row[i].exact) best = SO_MAX(best, (u32)P.initials);
    }
    for (u32 k = 0; k < q->count; k++) if (!(a->known >> k & 1)) unknown += q->share[k];
    a->unknown = (i32)points_of(q, best * unknown);
    i32 other = a->all ? 1 : 1 + P.album + points(0, 256, true, true) + points(1, 256, true, true);
    for (i32 i = 0; i < 256; i++) {
        a->weight[i] = (i16)(P.weight * i / 255);
        a->rest[i] = (i16)((u32)__builtin_popcount(q->needed & a->known & 255 & ~(u32)i) > q->spare ? -20000 : other);
        i32 pairs = __builtin_popcount((u32)i) + (q->count > 8 ? (i32)q->count - 8 : 0);
        a->title[i] = (i16)(a->all ? points(0, SO_MIN((u32)i % 64 * 8, 256u), i & STARTS, i & WHOLE) : 0);
        a->artist[i] = (i16)(a->all ? points(1, SO_MIN((u32)i % 64 * 8, 256u), i & STARTS, i & WHOLE) : 0);
        a->order[i] = (i16)(a->all && q->count > 1 ? P.order * SO_MIN(pairs, (i32)q->count - 1) / (i32)(q->count - 1) : P.order);
    }
}

static inline i32 bound_of(const search *a, u32 d) { // the most points that a document can have. Never too low
    const u32 *t = a->x->doc[d].text;
    const seen *all = a->s->seen, *title = &all[t[0]], *artist = &all[t[1]], *album = &all[t[2]];
    u32 one = title->found, two = artist->found, three = album->found, order = (one & one << 1) | (two & two << 1) | (three & three << 1);
    quad gain = larger(larger(title->gain, artist->gain), album->gain);
    u32 sum;
    memcpy(&sum, &gain, 4);
    sum = (sum & 0xff00ff) + (sum >> 8 & 0xff00ff); // adds the four bytes, two at a time
    i32 words = (i32)((sum >> 16) + (sum & 0xffff)) * 2 + a->unknown;
    return a->weight[a->x->weight[d]] + a->rest[(one | two | three) & 255] + a->order[order & 255] + SO_MIN(words, P.words) +
        a->title[title->cover & 255] + a->artist[artist->cover & 255] + (three ? P.album : 0);
}

static bool consider(search *a, u32 d) { // false: no memory
    u32 f[SO_INDEX_FIELDS];
    for (u32 i = 0; i < SO_INDEX_FIELDS; i++) if ((f[i] = fit_of(a->x, a->s, a->q, a->x->doc[d].text[i], a->all)) == UINT32_MAX) return false;
    const fit *fits[SO_INDEX_FIELDS] = { &a->s->fit[f[0]], &a->s->fit[f[1]], &a->s->fit[f[2]] };
    found h = { score(a->q, fits, a->x->weight[d]), d };
    if (h.score) offer(a->x, a->s, h, &a->count, a->most);
    if (a->count == a->most && !so_search_plain) a->least = a->s->best[a->count - 1].score;
    return true;
}

static inline void promise(search *a, u32 d) { // notes a document that may be among the best
    i32 bound = bound_of(a, d);
    a->s->maybe[a->maybe] = d;
    a->s->bound[a->maybe] = (u16)bound;
    a->maybe += bound >= a->least;
}
// Looks at all noted documents, the most promising ones first, so that few of the others need a look. false: no memory.
static bool consider_all(search *a) {
    const so_scratch *s = a->s;
    u32 by_bound[128] = { 0 }, step = 128;
    u32 some = a->maybe / 4096 + 1; // of many documents, a sample is enough to find where the best ones begin
    for (u32 i = 0; i < a->maybe; i += some) by_bound[SO_MIN(s->bound[i] / 16u, 127u)]++;
    for (u32 n = 0; step && n < a->most * 2; n += by_bound[step] * some) step--;
    for (u32 i = 0; i < a->maybe; i++) if (s->bound[i] >= step * 16 && s->bound[i] >= a->least && !consider(a, s->maybe[i])) return false;
    for (u32 i = 0; i < a->maybe; i++) if (s->bound[i] < step * 16 && s->bound[i] >= a->least && !consider(a, s->maybe[i])) return false;
    a->maybe = 0;
    return true;
}

// When a word of the query is only the beginning of a single word, it may just as well be a typing error: "metalica"
// would only find Metalican.
static bool is_unsure(const so_scratch *s, const query *q) {
    u32 fits[WORDS] = { 0 };
    for (u32 i = 0; i < s->hits; i++) {
        const row *r = &s->row[s->row_of[s->hit[i]]];
        for (u32 k = 0; k < q->count; k++) fits[k] += !!r->quality[k] + (r->quality[k] == 256);
    }
    for (u32 k = 0; k < q->count; k++) if (fits[k] == 1 && q->words.of[k].size > 4) return true;
    return false;
}

static u32 found_in(const so_index *x, const so_scratch *s, u32 d) {
    const u32 *t = x->doc[d].text;
    return s->seen[t[0]].found | s->seen[t[1]].found | s->seen[t[2]].found;
}
static bool lead_to(const so_index *x, so_scratch *s, u32 *count) { // collects the documents of the texts found so far, each once
    u32 n = 0;
    for (u32 i = 0; i < s->texts; i++) {
        u32 t = s->text[i], used = x->text[t].used;
        if (i + 8 < s->texts) __builtin_prefetch(&x->text[s->text[i + 8]]);
        if (!so_reserve(&s->maybe, &s->maybe_room, (u64)n + used)) return false;
        const u32 *docs_of = items(x, &x->text[t].docs, used);
        for (u32 k = 0; k < used; k++) {
            const u32 *has = x->doc[docs_of[k]].text;
            u32 first = 0;
            while (!s->seen[has[first]].found) first++;
            if (has[first] == t) s->maybe[n++] = docs_of[k]; // otherwise another of its texts leads to it
        }
    }
    *count = n;
    return true;
}

// Finds the words of the index that stand for words of the query, and gives each a row.
static bool gather(const so_index *x, so_scratch *s, const query *q) {
    s->hits = 0;
    s->rows = 1;
    bool ok = reserve_zero((void **)&s->row_of, &s->row_of_room, x->words, 4) && reserve_zero((void **)&s->seen, &s->seen_room, x->texts, sizeof(seen)) &&
        reserve_zero((void **)&s->fit_of, &s->fit_of_room, x->texts, 4) && so_reserve(&s->row, &s->rows_room, 1);
    for (u32 i = 0; ok && i < q->patterns; i++) ok = look_up(x, s, q, &q->pattern[i]);
    ok = ok && so_reserve(&s->stands_for, &s->stands_for_room, s->hits);
    for (u32 i = 0; ok && i < s->hits; i++) s->stands_for[i] = s->row[s->row_of[s->hit[i]]].found;
    if (ok) weigh_rows(s, q);
    return ok;
}
static void forget_texts(const so_index *x, so_scratch *s) {
    if (s->texts > x->texts / 16) {
        memset(s->seen, 0, x->texts * sizeof(seen));
        memset(s->fit_of, 0, x->texts * 4ull);
    } else for (u32 i = 0; i < s->texts; i++) { s->seen[s->text[i]] = (seen){ 0 }; s->fit_of[s->text[i]] = 0; }
    s->texts = 0;
}
static void forget_rows(so_scratch *s) { for (u32 i = 0; i < s->hits; i++) s->row_of[s->hit[i]] = 0; }

static u32 look(const so_index *x, so_scratch *s, const query *q, u32 most) { // the results are in s->best; returns how many, at most most
    search a = { .x = x, .s = s, .q = q, .most = most, .least = 1 };
    // Every result contains at least one of the first leads words, so their lists lead to all results.
    u32 leads = q->spare + 1, cost[WORDS] = { 0 }, every = (1u << q->count) - 1, count = x->docs;
    bool many = true;   // look at every document, instead of count documents in s->maybe
    s->fits = 1;
    bool ok = so_reserve(&s->fit, &s->fits_room, 1) && so_reserve(&s->best, &s->best_room, (u64)most + 1);
    if (ok) s->fit[0] = (fit){ 0 };
    for (u32 i = 0; i < s->hits; i++) for (u32 bits = s->stands_for[i]; bits; bits &= bits - 1) cost[__builtin_ctz(bits)] += x->word[s->hit[i]].texts.count;
    // Words in the fewest texts come first, for as long as reading lists is quicker than looking at every document
    // found.
    for (u32 n = 0; ok && n < q->count; n++) {
        u32 next = UINT32_MAX;
        for (u32 k = 0; k < q->count; k++) {
            if (!(a.known >> k & 1) && (n >= leads || q->needed >> k & 1) && (next == UINT32_MAX || cost[k] < cost[next])) next = k;
        }
        if (n >= leads && !so_search_plain && cost[next] / WORTH > count) break;
        ok = see_texts(x, s, next, a.known);
        a.known |= 1u << next;
        if (n + 1 == leads) {
            u32 docs = 0;
            for (u32 i = 0; ok && s->texts <= x->docs / MANY && i < s->texts; i++) {
                if (i + 8 < s->texts) __builtin_prefetch(&x->text[s->text[i + 8]]);
                docs += x->text[s->text[i]].used;
            }
            many = s->texts > x->docs / MANY || docs > x->docs / MANY;
            ok = ok && (many || lead_to(x, s, &count));
        } else if (n >= leads && !many) {
            u32 left = 0;
            for (u32 i = 0; i < count; i++) {
                u32 d = s->maybe[i];
                s->maybe[left] = d;
                left += (u32)__builtin_popcount(q->needed & a.known & ~found_in(x, s, d)) <= q->spare;
            }
            count = left;
        }
    }
    a.all = a.known == every;
    if (ok && (many || count > most)) { // otherwise every one is looked at anyway
        if (a.all) share_covers(x, s, q);
        set_bounds(&a);
        ok = so_reserve(&s->maybe, &s->maybe_room, count) && so_reserve(&s->bound, &s->bound_room, count);
        for (u32 i = 0; ok && i < count; i++) promise(&a, many ? i : s->maybe[i]);
        ok = ok && consider_all(&a);
    } else for (u32 i = 0; ok && i < count; i++) ok = consider(&a, s->maybe[i]);
    forget_texts(x, s);
    return ok ? a.count : 0;
}

static u32 give(const so_index *x, so_scratch *s, u32 n, so_hit *out, u32 most) { // copies the results and cleans the scratch
    forget_rows(s);
    forget_texts(x, s); // needed when memory ran out before look()
    n = SO_MIN(n, most);
    for (u32 i = 0; i < n; i++) out[i] = (so_hit){ x->doc[s->best[i].doc].number, SO_MIN((float)s->best[i].score / 1250, 1.0f) };
    return n;
}

u32 so_index_find(const so_index *x, so_scratch *s, so_str typed, so_hit *out, u32 most) {
    query *q = &s->query;
    read_query(q, typed);
    if (!q->count || !most || !x->docs) return 0;
    // A long query says precisely what is wanted, so fewer results are enough.
    u32 few = SO_MAX((u32)P.few / q->count, 1u), n = gather(x, s, q) ? look(x, s, q, SO_MAX(most, few)) : 0;
    if (n < few || is_unsure(s, q)) {
        forget_rows(s);
        forgive(q);
        forget_texts(x, s);
        n = gather(x, s, q) ? look(x, s, q, most) : 0;
    }
    return give(x, s, n, out, most);
}

u32 so_index_find_less(const so_index *x, so_scratch *s, so_str typed, so_hit *out, u32 most) {
    query *q = &s->query;
    read_query(q, typed);
    if (__builtin_popcount(q->needed) < 3 || !most || !x->docs) return 0;
    forgive(q);
    q->spare = 1;
    return give(x, s, gather(x, s, q) ? look(x, s, q, most) : 0, out, most);
}

// ---- One text ----

// The words of the query that are in a text. The lists of an index give the same answer.
static u32 words_in(const query *q, const pieces *c) {
    u32 has = 0, all = (1u << q->count) - 1;
    for (u32 i = 0; i < c->all && has != all; i++) {
        const piece *w = &c->of[i];
        const char *at = c->text + w->at;
        u32 letters = letters_in(at, w->size), pairs = pairs_in(at, w->size);
        for (u32 j = 0; j < q->patterns; j++) {
            const pattern *p = &q->pattern[j];
            if (!(p->bits & ~has)) continue;
            u32 quality = compare(p, at, w->size, letters, pairs).quality;
            if (w->initials ? quality == 256 && p->characters > 2 : quality) has |= p->bits; // initials match only as a whole
        }
    }
    part w[PIECES];
    if (!q->forgiving || has == all) return has;
    for (u32 i = 0; i < c->count; i++) w[i] = (part){ .at = c->text + c->of[i].at, .size = c->of[i].size };
    for (u32 k = 0; k < q->count; k++) for (u32 i = 0; i < c->count && !(has >> k & 1); i++) has |= (u32)!!written_as_one(q, k, w + i, c->count - i) << k;
    return has;
}

typedef struct matcher {
    query q;
    pieces c;
    u32 from[ROOM + 1];
    u8 best[WORDS];     // for each word of the query, its best match: 0 none, 1 to 3 from how_well, 4 as several words
    bool mark[ROOM + 1]; // for each byte of the folded text
} matcher;

static u32 how_well(const pattern *p, match m) { return m.wrong ? 1 : m.at && !p->unspaced ? 2 : 3; } // 1: with errors, 2: inside a word, 3: right

// Marks bytes of a piece. The piece can be several words of the text written as one.
static void mark_range(matcher *m, const piece *w, u32 begin, u32 end) {
    const piece *of = m->c.of;
    u32 first = w->first, last = w->first;
    if (w < of + m->c.count) { memset(m->mark + w->at + begin, true, end - begin); return; }
    while (begin >= of[first].size) begin -= of[first++].size;
    while (end > of[last].size) end -= of[last++].size;
    memset(m->mark + of[first].at + begin, true, of[last].at + end - of[first].at - begin);
}

// Compares every word of the text with every pattern. Without mark, notes the best match for each word of the query;
// with mark, marks the places that match as well as that.
static void match_words(matcher *m, bool mark) {
    const query *q = &m->q;
    for (u32 i = 0; i < m->c.all; i++) {
        const piece *w = &m->c.of[i];
        const char *at = m->c.text + w->at;
        u32 letters = letters_in(at, w->size), pairs = pairs_in(at, w->size);
        for (u32 j = 0; j < q->patterns; j++) {
            const pattern *p = &q->pattern[j];
            match f = compare(p, at, w->size, letters, pairs);
            if (w->initials && (f.quality != 256 || p->characters < 3)) f.quality = 0; // initials match only as a whole
            u32 well = how_well(p, f);
            bool best = false;
            for (u32 k = 0; f.quality && k < q->count; k++) {
                if (!(p->bits >> k & 1)) continue;
                if (!mark) m->best[k] = (u8)SO_MAX(m->best[k], well);
                best = best || m->best[k] == well;
            }
            if (!mark || !best) continue;
            if (!w->initials) mark_range(m, w, f.at, f.at + f.size);
            else for (u32 k = w->first; k <= w->last; k++) {
                const char *c = m->c.text + m->c.of[k].at, *next = c;
                so_utf8_next(&next, c + m->c.of[k].size);
                mark_range(m, &m->c.of[k], 0, (u32)(next - c));
            }
        }
    }
}

static void mark_runs(matcher *m) { // for words of the query that are several words in the text
    part w[PIECES];
    for (u32 i = 0; i < m->c.count; i++) w[i] = (part){ .at = m->c.text + m->c.of[i].at, .size = m->c.of[i].size };
    for (u32 i = 0; i < m->c.count; i++) for (u32 k = 0; k < m->q.count; k++) {
        u32 n = m->best[k] == 2 || m->best[k] == 3 ? 0 : written_as_one(&m->q, k, w + i, m->c.count - i), left = m->q.words.of[k].size;
        if (n) m->best[k] = 4; // better than a word with errors
        for (const piece *at = &m->c.of[i]; n; at++, n--) {
            mark_range(m, at, 0, SO_MIN(left, (u32)at->size));
            left -= SO_MIN(left, (u32)at->size);
        }
    }
}

static u32 ranges_of(const matcher *m, u32 *pairs, u32 most) { // turns the marks into ranges of bytes in the original text
    u32 n = 0, end = 0;
    for (u32 i = 0; i < ROOM && n <= most; i++) {
        if (!m->mark[i]) continue;
        u32 begin = m->from[i];
        while (m->mark[i]) i++;
        while (m->from[i] == m->from[i - 1]) i++; // one character may have become several letters
        if (n && begin <= end) pairs[n * 2 - 1] = m->from[i] - pairs[n * 2 - 2];
        else if (n < most) { pairs[n * 2] = begin; pairs[n * 2 + 1] = m->from[i] - begin; n++; }
        else break;
        end = m->from[i];
        i--;
    }
    return n;
}

bool so_text_match(so_str given, so_str typed, u32 *pairs, u32 most, u32 *count) {
    if (count) *count = 0;
    matcher *m = so_alloc(1, sizeof *m);
    if (!m) return false;
    read_query(&m->q, typed);
    cut(&m->c, given, m->from, true);
    bool all = m->q.count && !(m->q.needed & ~words_in(&m->q, &m->c));
    if (m->q.count && !all) {
        forgive(&m->q);
        all = !(m->q.needed & ~words_in(&m->q, &m->c));
    }
    if (pairs && count) {
        match_words(m, false);
        if (m->q.forgiving) mark_runs(m);
        match_words(m, true);
        *count = ranges_of(m, pairs, most);
    }
    so_free(m);
    return all;
}

// ---- All that match ----

bool so_match_begin(so_scratch *s, so_str typed, bool forgiving) {
    read_query(&s->query, typed);
    if (forgiving) forgive(&s->query);
    return s->query.count;
}
bool so_match(so_scratch *s, const so_str field[SO_INDEX_FIELDS]) {
    u32 missing = s->query.needed;
    for (u32 i = 0; i < SO_INDEX_FIELDS && missing; i++) {
        if (!field[i].size) continue;
        cut(&s->cut, field[i], NULL, has_initials(field, i));
        missing &= ~words_in(&s->query, &s->cut);
    }
    return s->query.count && !missing;
}

u32 so_index_match(const so_index *x, so_scratch *s, so_str typed, bool forgiving, u32 *bits, u32 docs) {
    const query *q = &s->query;
    if (!so_match_begin(s, typed, forgiving)) return 0;
    u32 n = 0;
    bool ok = gather(x, s, q);
    for (u32 i = 0; ok && i < s->hits; i++) {
        const list *l = &x->word[s->hit[i]].texts;
        const row *r = &s->row[s->row_of[s->hit[i]]];
        const u32 *item = items(x, &l->at, l->count);
        for (u32 j = 0; j < l->count; j++) s->seen[item[j] / 4].found |= item[j] & INITIAL ? r->exact : r->found;
    }
    for (u32 d = 0; ok && d < x->docs; d++) {
        u32 number = x->doc[d].number;
        if (q->needed & ~found_in(x, s, d) || number >= docs) continue;
        bits[number / 32] |= 1u << number % 32;
        n++;
    }
    forget_rows(s);
    if (s->seen_room) memset(s->seen, 0, SO_MIN(x->texts, s->seen_room) * sizeof(seen));
    s->texts = 0;
    return n;
}

// ---- Lyrics, by line ----
//
// Every different word has a number, and a text is stored as UTF-8 in which each word is one character. Frequent words
// tend to come early, so they take one or two bytes. Each line ends with a 0. Finding words in a row is then a search
// for a string. The list of a word names the groups of GROUP documents it is in.
enum { GROUP = 16, NEEDLE = 64 /* words of a query */ };
struct so_lines {
    // The words. In its documents, text[0] and text[1] are the place and size of the document in bytes.
    so_index *x;
    u8 *bytes; u32 used, room, unused; // unused: bytes of documents that were removed
};

so_lines *so_lines_new(void) {
    so_lines *l = so_alloc(1, sizeof *l);
    if (l && !(l->x = so_index_new())) { so_free(l); return NULL; }
    return l;
}
void so_lines_free(so_lines *l) {
    if (!l) return;
    so_index_free(l->x);
    so_free(l->bytes);
    so_free(l);
}
size_t so_lines_bytes(const so_lines *l) { return sizeof *l + so_index_bytes(l->x) + l->room; }

static u32 character_of(u32 w) { return w + 1 < 0xd800 ? w + 1 : w + 1 + 0x800; } // the characters d800 to dfff do not exist
static u32 word_of(u32 character) { return character < 0xd800 ? character - 1 : character - 1 - 0x800; }

static bool lines_add(so_lines *l, const char *at, u32 size) { // appends a word. false: no memory
    so_index *x = l->x;
    u32 group = x->docs / GROUP, w = word_add(x, at, size);
    if (w == UINT32_MAX || character_of(w) > 0x10ffff || !so_reserve(&l->bytes, &l->room, (u64)l->used + 4)) return false;
    list *in = &x->word[w].texts;
    if ((!in->count || list_of(x, in)[in->count - 1] != group) && !list_add(x, in, group)) return false;
    l->used += so_utf8_put((char *)l->bytes + l->used, character_of(w));
    return true;
}
static bool lines_end(so_lines *l) {
    if (!so_reserve(&l->bytes, &l->room, (u64)l->used + 1)) return false;
    l->bytes[l->used++] = 0;
    return true;
}
static bool lines_keep(so_lines *l, u32 number, u32 at) { // makes a document of everything appended since at
    so_index *x = l->x;
    if (!table_room(x, &x->doc_table, hash_doc) || !so_reserve(&x->doc, &x->docs_room, (u64)x->docs + 1) ||
        !so_reserve(&x->tie, &x->tie_room, (u64)x->docs + 1)) return false;
    so_lines_remove(l, number);
    x->tie[x->docs] = 0;
    x->doc[x->docs] = (doc){ .number = number, .text = { at, l->used - at } };
    table_put(&x->doc_table, hash_number(number), x->docs++);
    return true;
}

// The next word of a folded text. In a script without spaces, each character is a word.
static u32 next_word(const char *folded, u32 size, u32 *at) { // returns its size; 0: the end
    while (*at < size && folded[*at] == ' ') ++*at;
    const char *begin = folded + *at, *p = begin, *end = folded + size;
    if (p < end && so_text_unspaced(so_utf8_next(&p, end))) return (u32)(p - begin);
    for (p = begin; p < end && *p != ' ';) p++;
    return (u32)(p - begin);
}

// Leaves out the removed documents when they are half of all bytes.
static void lines_pack(so_lines *l) {
    if (l->unused < KEEP_BYTES || l->unused < l->used / 2) return;
    so_lines *new = so_lines_new();
    bool ok = new;
    for (u32 d = 0; ok && d < l->x->docs; d++) {
        const doc *old = &l->x->doc[d];
        if (!old->text[1]) continue;
        u32 begin = new->used;
        for (const char *p = (const char *)l->bytes + old->text[0], *end = p + old->text[1]; ok && p < end;) {
            u32 c = so_utf8_next(&p, end);
            ok = c ? lines_add(new, l->x->letters + l->x->word[word_of(c)].at, word_size(l->x, word_of(c))) : lines_end(new);
        }
        ok = ok && lines_keep(new, old->number, begin);
        if (ok) new->x->tie[new->x->docs - 1] = l->x->tie[d];
    }
    if (ok) { so_lines old = *l; *l = *new; *new = old; }
    so_lines_free(new);
}

bool so_lines_put(so_lines *l, u32 number, const char *const *lines, u32 count) {
    u32 begin = l->used;
    char *folded = l->x->cut.text;
    bool ok = true;
    for (u32 i = 0; ok && i < count; i++) {
        u32 size = so_text_fold(so_str_of(lines[i]), folded, ROOM, NULL);
        for (u32 at = 0, n; ok && (n = next_word(folded, size, &at)); at += n) ok = lines_add(l, folded + at, n);
        ok = ok && lines_end(l);
    }
    if (ok && l->used - begin == count) so_lines_remove(l, number); // no words in it
    else if (ok && lines_keep(l, number, begin)) begin = l->used;
    else ok = false;
    l->used = begin;
    lines_pack(l);
    return ok;
}

void so_lines_remove(so_lines *l, u32 number) {
    u32 d = doc_find(l->x, number);
    if (d == UINT32_MAX) return;
    table_remove(l->x, &l->x->doc_table, d, hash_doc);
    l->unused += l->x->doc[d].text[1];
    l->x->doc[d].text[1] = 0;
}

void so_lines_tie(so_lines *l, u32 number, u64 tie) { so_index_tie(l->x, number, tie); }

typedef struct phrase { // all words but the last, as characters; the last one may be cut short
    char words[NEEDLE * 4]; u32 size;
    const char *last; u32 last_size;
} phrase;

static const char *find_bytes(const char *at, const char *end, const char *what, u32 size) { // NULL: not found
    typedef u8 sixteen __attribute__((vector_size(16)));
    const sixteen first = (sixteen){ 0 } + (u8)what[0], last = (sixteen){ 0 } + (u8)what[size - 1];
    for (; end - at >= (i64)size + 15; at += 16) {
        sixteen a, b;
        memcpy(&a, at, 16);
        memcpy(&b, at + size - 1, 16);
        u64 both[2];
        a = (sixteen)((a == first) & (b == last));
        memcpy(both, &a, 16);
        if (!(both[0] | both[1])) continue;
        for (u32 i = 0; i < 16; i++) if (at[i] == what[0] && !memcmp(at + i, what, size)) return at + i;
    }
    for (; end - at >= (i64)size; at++) if (*at == what[0] && !memcmp(at, what, size)) return at;
    return NULL;
}

static const char *find_phrase(const so_scratch *s, const phrase *f, const char *at, const char *end) { // its last word: any that has a row
    while (f->size && (at = find_bytes(at, end, f->words, f->size))) {
        const char *next = at + f->size;
        u32 c = f->last_size ? so_utf8_next(&next, end) : 0; // cannot run past the end: every line ends with a 0
        if (!f->last_size || (c && s->row_of[word_of(c)])) return at;
        at++;
    }
    while (!f->size && at < end) {
        const char *here = at;
        u32 c = so_utf8_next(&at, end);
        if (c && s->row_of[word_of(c)]) return here;
    }
    return NULL;
}

// at[group] counts the words found so far. Of the groups that had all words before this step, keeps those that have w
// too.
static void lines_narrow(const so_index *x, u32 *at, u32 w, u32 step) {
    const list *l = &x->word[w].texts;
    const u32 *in = items(x, &l->at, l->count);
    for (u32 i = 0; i < l->count; i++) if (at[in[i]] == step) at[in[i]]++;
}

u32 so_lines_find(const so_lines *l, so_scratch *s, so_str typed, so_line_hit *out, u32 most) {
    const so_index *x = l->x;
    char *folded = s->query.words.text;
    u32 size = so_text_fold(typed, folded, ROOM, NULL), groups = (x->docs + GROUP - 1) / GROUP, steps = 0, n = 0;
    phrase f = { .size = 0 };
    bool ok = groups && most && size && reserve_zero((void **)&s->row_of, &s->row_of_room, x->words, 4) &&
        reserve_zero((void **)&s->fit_of, &s->fit_of_room, groups, 4);
    if (!ok) return 0;
    s->hits = 0;
    for (u32 at = 0, k; ok && (k = next_word(folded, size, &at)); at += k) {
        const char *p = folded + at;
        if (at + k == size && !so_text_unspaced(so_utf8_next(&p, folded + size))) { f.last = folded + at; f.last_size = k; break; }
        u32 w = word_find(x, folded + at, k, (u32)so_hash(folded + at, k, 0));
        ok = steps < NEEDLE && w != UINT32_MAX;
        if (!ok) break;
        lines_narrow(x, s->fit_of, w, steps++);
        f.size += so_utf8_put(f.words + f.size, character_of(w));
    }
    if (ok && f.last_size) { // may be cut short: takes all words that begin with it
        pattern p = { .at = f.last, .size = (u16)f.last_size, .pairs = pairs_in(f.last, f.last_size) };
        u32 w;
        for (hunt h = hunt_for(x, &p); ok && hunt_next(&h, &w);) {
            if (word_size(x, w) < p.size || memcmp(x->letters + x->word[w].at, p.at, p.size)) continue;
            ok = row_share(s, w, 1);
            if (ok) lines_narrow(x, s->fit_of, w, steps);
        }
        steps++;
    }
    for (u32 group = 0; ok && group < groups; group++) {
        if (s->fit_of[group] != steps) continue;
        for (u32 d = group * GROUP; d < SO_MIN((group + 1) * GROUP, x->docs); d++) {
            if (n == most && !doc_before(x, d, out[n - 1].doc)) continue; // most documents are never read because of this
            const char *begin = (const char *)l->bytes + x->doc[d].text[0], *at = find_phrase(s, &f, begin, begin + x->doc[d].text[1]);
            if (!at) continue;
            u32 place = n == most ? n - 1 : n++;
            for (; place && doc_before(x, d, out[place - 1].doc); place--) out[place] = out[place - 1];
            out[place] = (so_line_hit){ d, 0 };
            for (const char *c = begin; c < at; c++) out[place].line += !*c;
        }
    }
    for (u32 i = 0; i < n; i++) out[i].doc = x->doc[out[i].doc].number;
    for (u32 i = 0; i < s->hits; i++) s->row_of[s->hit[i]] = 0;
    memset(s->fit_of, 0, groups * 4ull);
    return n;
}
