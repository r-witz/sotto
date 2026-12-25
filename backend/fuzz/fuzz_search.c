// Puts, removals, weights and searches in any order on a search index and a lyrics index, compared with a slow, simple
// model. Checked:
// - an index that went through all this answers like one built at once
// - the bound that saves time changes no result
// - a document is found exactly when so_text_match says so
// - matching through the index and one by one gives the same documents
// - the lyrics found are those that a plain walk through all lines finds
// - running out of memory changes nothing
// tests/test_search.c runs this with random input.
#include "../src/search.h"
#include "../src/text.h"
#include <stdio.h>
#include <stdlib.h>

#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

extern bool so_search_plain;
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t bytes);

enum { DOCS = 40, LINES = 6, SIZE = 120 };
typedef struct reader { const u8 *at, *end; } reader;
typedef struct song { bool there; u8 weight, tie; char field[SO_INDEX_FIELDS][SIZE]; } song;
typedef struct lyrics { bool there; u8 tie; u32 count; char line[LINES][SIZE]; } lyrics;

static u32 next(reader *r) { return r->at < r->end ? *r->at++ : 0; }

static void read_text(reader *r, char out[SIZE]) { // related words, or any bytes
    static const char *const words[] = { "a", "the", "and", "of", "ac", "dc", "AC/DC", "acdc", "don't", "R.E.M.", "rem", "love", "lover", "Glove", "loev",
    "Daft", "Punk",
        "daftpunk", "two", "2", "to", "pt", "part", "ii", "Straße", "stra", "夜に", "駆ける", "ける", "사랑", "사", "ab", "abc", "abcd", "abcde", "abcdef", "abdcef",
        "bacdef", "billy",
        "Billie", "Red", "Hot", "Chili", "Peppers", "rhcp", "!!!", "P!nk", "&", "l'amour", "supercalifragilisticexpialidocious", "e", "x", "é", "ﬁnd",
        "周杰倫", "杰伦" };
    u32 n = 0, count = next(r) % 6;
    for (u32 i = 0; i < count; i++) {
        u32 k = next(r);
        if (k >= 240) { // bytes
            for (u32 bytes = k - 239; bytes && n + 1 < SIZE; bytes--) if (!(out[n++] = (char)next(r))) n--;
            continue;
        }
        const char *w = words[k % SO_LEN(words)];
        u32 size = (u32)strlen(w);
        if (k >= 180 && size > 2) size -= 1 + k % 2; // cut short, perhaps within a character
        if (n + size + 2 > SIZE) break;
        memcpy(out + n, w, size);
        n += size;
        out[n++] = k % 7 ? ' ' : '-';
    }
    out[n] = 0;
}

// Folds a text and splits it into words. In scripts without spaces each character is a word. whole: the last word must
// not be a mere beginning.
static u32 words_of(const char *given, char words[SIZE * 5][8 * SIZE], bool *whole) {
    static char folded[SO_FOLD_ROOM(SIZE)];
    u32 size = so_text_fold(so_str_of(given), folded, sizeof folded, NULL), n = 0;
    for (u32 at = 0; at < size;) {
        const char *p = folded + at;
        if (*p == ' ') { at++; continue; }
        bool one = so_text_unspaced(so_utf8_next(&p, folded + size));
        while (!one && p < folded + size && *p != ' ') p++;
        u32 k = (u32)(p - folded) - at;
        memcpy(words[n], folded + at, k);
        words[n++][k] = 0;
        at += k;
        if (whole) *whole = one;
    }
    return n;
}

static bool in_line(const char *line, char asked[][8 * SIZE], u32 count, bool whole) {
    static char has[SIZE * 5][8 * SIZE];
    u32 n = words_of(line, has, NULL);
    for (u32 i = 0; i + count <= n; i++) {
        u32 k = 0;
        while (k + 1 < count && !strcmp(has[i + k], asked[k])) k++;
        if (k + 1 == count && (whole ? !strcmp(has[i + k], asked[k]) : !strncmp(has[i + k], asked[k], strlen(asked[k])))) return true;
    }
    return false;
}

static bool same_hits(const so_hit *a, u32 n, const so_hit *b, u32 m) {
    for (u32 i = 0; n == m && i < n; i++) if (a[i].doc != b[i].doc || a[i].score != b[i].score) return false;
    return n == m;
}

static void must_be_ranges(const char *given, const u32 *pairs, u32 count) {
    u32 end = 0, size = (u32)strlen(given);
    for (u32 i = 0; i < count; i++) {
        MUST(pairs[i * 2 + 1] && pairs[i * 2] >= end && (!i || pairs[i * 2] > end) && pairs[i * 2 + 1] <= size - pairs[i * 2]);
        end = pairs[i * 2] + pairs[i * 2 + 1];
        const char *p = given;
        while (p < given + pairs[i * 2]) so_utf8_next(&p, given + size);
        MUST(p == given + pairs[i * 2]);
        while (p < given + end) so_utf8_next(&p, given + size);
        MUST(p == given + end);
    }
}

static bool put(so_index *x, u32 number, const song *s) {
    so_str field[SO_INDEX_FIELDS];
    for (u32 i = 0; i < SO_INDEX_FIELDS; i++) field[i] = so_str_of(s->field[i]);
    if (!so_index_put(x, number, field, s->weight)) return false;
    so_index_tie(x, number, s->tie);
    return true;
}

// Finds everything that matches, through the index and one by one. Returns a bit for each match, with typing
// errors allowed.
static u64 check_match(const so_index *x, so_scratch *s, const song *songs, const char *asked, bool alone) {
    u64 all[2] = { 0 };
    for (u32 forgive = 0; forgive < 2; forgive++) {
        u32 bits[2] = { 0 }, few[2] = { 0 }, count = 0;
        u32 n = so_index_match(x, s, so_str_of(asked), forgive, bits, DOCS);
        MUST(so_index_match(x, s, so_str_of(asked), forgive, few, 9) <= n && few[0] == (bits[0] & 511) && !few[1]);
        bool words = so_match_begin(s, so_str_of(asked), forgive);
        for (u32 d = 0; d < DOCS; d++) {
            so_str field[SO_INDEX_FIELDS];
            for (u32 i = 0; i < SO_INDEX_FIELDS; i++) field[i] = so_str_of(songs[d].field[i]);
            bool is = songs[d].there && so_match(s, field);
            MUST(is == (bits[d / 32] >> d % 32 & 1) && (!is || words));
            count += is;
        }
        MUST(count == n);
        all[forgive] = bits[0] | (u64)bits[1] << 32;
    }
    MUST(!(all[0] & ~all[1]));
    for (u32 d = 0; alone && d < DOCS; d++) {
        if (songs[d].there) MUST(so_text_match(so_str_of(songs[d].field[0]), so_str_of(asked), NULL, 0, NULL) == (all[1] >> d & 1));
    }
    return all[1];
}

typedef u32 (*find_with)(const so_index *x, so_scratch *scratch, so_str query, so_hit *out, u32 most);
// all: a bit for each match, with typing errors allowed
static void check_find(const so_index *x, so_scratch *s, const song *songs, const char *asked, u64 all, find_with find) {
    so_hit hit[DOCS + 1], other[DOCS + 1];
    u32 n = find(x, s, so_str_of(asked), hit, DOCS), words = 1;
    bool less = find == so_index_find_less;
    bool found[DOCS] = { 0 };
    char folded[SO_FOLD_ROOM(SIZE)];
    u32 size = so_text_fold_joints(so_str_of(asked), folded, sizeof folded, NULL);
    for (u32 i = 0; i < size; i++) words += folded[i] == ' ' || folded[i] == SO_JOINT;
    MUST(n <= DOCS);
    for (u32 i = 0; i < n; i++) {
        MUST(hit[i].doc < DOCS && songs[hit[i].doc].there && !found[hit[i].doc] && hit[i].score > 0 && hit[i].score <= 1);
        found[hit[i].doc] = true;
        MUST(less || all >> hit[i].doc & 1);
        if (!i || hit[i].score != hit[i - 1].score || hit[i].score == 1) continue;
        const song *a = &songs[hit[i - 1].doc], *b = &songs[hit[i].doc];
        MUST(a->weight > b->weight || (a->weight == b->weight && (a->tie < b->tie || (a->tie == b->tie && hit[i - 1].doc < hit[i].doc))));
    }
    so_search_plain = true;
    u32 m = find(x, s, so_str_of(asked), other, DOCS);
    so_search_plain = false;
    MUST(same_hits(hit, n, other, m));
    for (u32 most = 1; most < 4; most++) { // the first ones are the same however many are requested
        m = find(x, s, so_str_of(asked), other, most);
        MUST(m == SO_MIN(n, most) && same_hits(hit, m, other, m));
    }
    if (less) {
        for (u32 d = 0; d < DOCS; d++) MUST(!n || !(all >> d & 1) || found[d]);
        MUST(words > 2 || !n);
        return;
    }
    for (u32 d = 0; d < DOCS; d++) {
        if (!songs[d].there) continue;
        u32 pairs[2 * SIZE], count = 0;
        bool match = so_text_match(so_str_of(songs[d].field[0]), so_str_of(asked), pairs, SIZE, &count);
        must_be_ranges(songs[d].field[0], pairs, count);
        MUST(!match || count);
    }
    // with this many exact matches, those with errors are left out
    for (u32 d = 0; d < DOCS; d++) MUST(!(all >> d & 1) || found[d] || n >= SO_MAX(20 / words, 1u));
}

static void check_lines(const so_lines *l, so_scratch *s, const lyrics *all, const char *asked) {
    static char words[SIZE * 5][8 * SIZE];
    bool whole = false;
    u32 count = words_of(asked, words, &whole), wanted = 0;
    so_line_hit want[DOCS], hit[DOCS];
    for (u32 d = 0; d < DOCS; d++) for (u32 i = 0; all[d].there && count && i < all[d].count; i++) {
        if (!in_line(all[d].line[i], words, count, whole)) continue;
        u32 at = wanted++;
        for (; at && all[want[at - 1].doc].tie > all[d].tie; at--) want[at] = want[at - 1];
        want[at] = (so_line_hit){ d, i };
        break;
    }
    for (u32 most = DOCS; most; most /= 4) {
        u32 n = so_lines_find(l, s, so_str_of(asked), hit, most);
        MUST(n == SO_MIN(wanted, most));
        for (u32 i = 0; i < n; i++) MUST(hit[i].doc == want[i].doc && hit[i].line == want[i].line);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t bytes) {
    static song songs[DOCS];
    static lyrics texts[DOCS];
    static char asked[SIZE];
    reader r = { data, data + SO_MIN(bytes, 4096) };
    so_index *x = so_index_new(), *again;
    so_lines *l = so_lines_new();
    so_scratch *s = so_scratch_new();
    MUST(x && l && s);
    memset(songs, 0, sizeof songs);
    memset(texts, 0, sizeof texts);
    bool alone = next(&r) & 1; // titles only
    while (r.at < r.end) {
        u32 what = next(&r), d = next(&r) % DOCS, fail = what >= 208 ? 1 + next(&r) % 16 : 0; // sometimes there is no memory
        song new = { .there = true, .weight = (u8)(what * 37) };
        if (what % 8 < 3) {
            for (u32 i = 0; i < (alone ? 1 : SO_INDEX_FIELDS); i++) read_text(&r, new.field[i]);
            so_fail_alloc(fail);
            bool ok = put(x, d, &new);
            so_fail_alloc(0);
            MUST(ok || fail);
            if (ok) songs[d] = new;
        } else if (what % 8 == 3) {
            so_fail_alloc(fail);
            so_index_remove(x, d);
            so_lines_remove(l, d);
            so_fail_alloc(0);
            songs[d].there = false;
            texts[d].there = false;
        } else if (what % 8 == 4) {
            so_index_weight(x, d, new.weight);
            songs[d].weight = new.weight;
            songs[d].tie = texts[d].tie = what / 64;
            so_index_tie(x, d, songs[d].tie);
            so_lines_tie(l, d, texts[d].tie);
        } else if (what % 8 == 5) {
            static lyrics y;
            const char *line[LINES];
            y = (lyrics){ .there = true, .count = next(&r) % (LINES + 1) };
            for (u32 i = 0; i < y.count; i++) { read_text(&r, y.line[i]); line[i] = y.line[i]; }
            so_fail_alloc(fail);
            bool ok = so_lines_put(l, d, line, y.count);
            so_fail_alloc(0);
            MUST(ok || fail);
            if (ok) texts[d] = y;
        } else {
            read_text(&r, asked);
            if (fail) {
                so_hit hit[DOCS];
                so_line_hit in[DOCS];
                u32 pairs[8], count, bits[2] = { 0 };
                so_fail_alloc(fail);
                so_index_find(x, s, so_str_of(asked), hit, DOCS);
                so_index_find_less(x, s, so_str_of(asked), hit, DOCS);
                so_lines_find(l, s, so_str_of(asked), in, DOCS);
                so_index_match(x, s, so_str_of(asked), fail & 1, bits, DOCS);
                so_text_match(so_str_of(songs[d].field[0]), so_str_of(asked), pairs, 4, &count);
                so_fail_alloc(0);
            }
            u64 all = check_match(x, s, songs, asked, alone);
            check_find(x, s, songs, asked, all, so_index_find);
            check_find(x, s, songs, asked, all, so_index_find_less);
            check_lines(l, s, texts, asked);
        }
    }
    MUST((again = so_index_new()));
    for (u32 d = DOCS; d--;) if (songs[d].there) MUST(put(again, d, &songs[d]));
    for (u32 d = 0; d < 8; d++) { // an index built at once gives the same answers
        so_hit a[DOCS], b[DOCS];
        const char *field = d ? songs[d * 5].field[d % 3] : asked;
        u32 n = so_index_find(x, s, so_str_of(field), a, DOCS), m = so_index_find(again, s, so_str_of(field), b, DOCS);
        MUST(same_hits(a, n, b, m));
    }
    so_index_free(x); so_index_free(again); so_lines_free(l); so_scratch_free(s);
    return 0;
}
