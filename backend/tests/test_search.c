// Tests the search index and the matching of words, including inputs that once made the fuzzer fail.
#include "test.h"
#include "../fuzz/fuzz_search.c"
#include <dirent.h>
#include <pthread.h>

// Title, artist, album. The number of a song is its position in this table.
static const char *const library[][SO_INDEX_FIELDS] = {
    { "Yesterday", "The Beatles", "Help!" }, { "Yesterday Once More", "Carpenters", "Now & Then" }, { "Help!", "The Beatles", "Help!" },
    { "Thunderstruck", "AC/DC", "The Razors Edge" },
    { "Californication", "Red Hot Chili Peppers", "Californication" }, { "Get Lucky", "Daft Punk", "Random Access Memories" },
    { "So What", "P!nk", "Funhouse" },
    { "Billie Jean", "Michael Jackson", "Thriller" }, { "Hoppípolla", "Sigur Rós", "Takk..." }, { "Losing My Religion", "R.E.M.", "Out of Time" },
    { "Sweet Child o' Mine", "Guns N' Roses", "Appetite for Destruction" }, { "晴天", "周杰倫", "葉惠美" }, { "夜に駆ける", "YOASOBI", "THE BOOK" },
    { "봄날", "방탄소년단", "You Never Walk Alone" },
    { "Группа крови", "Кино", "Группа крови" }, { "Lạc Trôi", "Sơn Tùng M-TP", "" }, { "The Sound of Silence", "Simon & Garfunkel", "Sounds of Silence" },
    { "The The", "The The", "Dusk" },
    { "Another Brick in the Wall, Pt. 2", "Pink Floyd", "The Wall" }, { "Goldberg Variations", "Johann Sebastian Bach", "" }, { "Love", "Nobody", "" },
    { "Lover", "Taylor Swift", "Lover" },
    { "Glove", "Nobody", "" },
};
static const struct { const char *asked; i32 first; } best[] = { // first: the best hit; -1: nothing is found
    { "yes", 0 }, { "yesterday", 0 }, { "yesterday once", 1 }, { "beatles help", 2 }, { "help beatles", 2 }, { "acdc", 3 }, { "ac dc", 3 },
    { "ac/dc thunder", 3 }, { "rhcp", 4 },
    { "californicatoin", 4 }, { "daftpunk", 5 }, { "daft lucky", 5 }, { "luky", 5 }, { "pink so what", 6 }, { "p!nk", 6 }, { "billy jean", 7 },
    { "bilie jean", 7 }, { "sigur ros", 8 },
    { "hoppipolla", 8 }, { "rem", 9 }, { "r.e.m.", 9 }, { "guns and roses", 10 }, { "guns n roses", 10 }, { "晴", 11 }, { "周杰伦", 11 }, { "駆ける", 12 },
    { "방탄ㅅ", 13 }, { "보", 13 },
    { "кино", 14 }, { "lac troi", 15 }, { "son tung", 15 }, { "simon and garfunkel", 16 }, { "simon & garfunkel", 16 }, { "sound silence", 16 },
    { "the the", 17 }, { "brick part two", 18 },
    { "berg", 19 }, { "love", 20 }, { "lover", 21 }, { "glove", 22 }, { "xyzzy", -1 }, { "", -1 }, { "   ", -1 }, { "beatles xyzzy", -1 },
    { "anotherbrickinthewall", 18 }, { "beatles xyzzy yesterday", -1 }, { "michael jackson bli", -1 }, { "lucky daft", 5 },
};

static u32 seed = 1;
static u32 below(u32 n) { seed = seed * 1664525 + 1013904223; return (u32)((u64)(seed >> 4) * n >> 28); }

static so_index *indexed(void) {
    so_index *x = so_index_new();
    for (u32 i = 0; i < SO_LEN(library); i++) {
        so_str field[SO_INDEX_FIELDS];
        for (u32 k = 0; k < SO_INDEX_FIELDS; k++) field[k] = so_str_of(library[i][k]);
        CHECK(so_index_put(x, i, field, 0));
    }
    return x;
}

static void judged(void) {
    so_index *x = indexed();
    so_scratch *s = so_scratch_new();
    for (u32 i = 0; i < SO_LEN(best); i++) {
        so_hit hit[3] = { { 0 } };
        u32 n = so_index_find(x, s, so_str_of(best[i].asked), hit, 3);
        CHECK(best[i].first < 0 ? !n : n && hit[0].doc == (u32)best[i].first, "%s: %u hits, first %u", best[i].asked, n, hit[0].doc);
    }
    so_hit hit[3];
    CHECK(so_index_find_less(x, s, SO_STR("beatles xyzzy yesterday"), hit, 3) && hit[0].doc == 0); // one word matches nothing
    CHECK(!so_index_find_less(x, s, SO_STR("beatles xyzzy"), hit, 3) && !so_index_find_less(x, s, SO_STR("beatles xyzzy yzzyx"), hit, 3));
    CHECK(so_index_find_less(x, s, SO_STR("michael jackson bli"), hit, 3) && hit[0].doc == 7);
    CHECK(!so_index_find_less(x, s, SO_STR(""), hit, 3) && !so_index_find_less(x, s, SO_STR("michael jackson bli"), hit, 0));
    so_str same[3] = { SO_STR("Yesterday"), SO_STR("The Beatles"), SO_STR("Help!") };
    CHECK(so_index_put(x, 1000000000, same, 0)); // the numbers of documents may have gaps
    CHECK(so_index_find(x, s, SO_STR("yesterday"), hit, 3) == 3 && hit[0].score == hit[1].score && hit[0].doc == 0, "%f", (double)hit[0].score);
    so_index_tie(x, 0, 2);
    so_index_tie(x, 1000000000, 1);
    CHECK(so_index_find(x, s, SO_STR("yesterday"), hit, 3) == 3 && hit[0].doc == 1000000000);
    so_index_tie(x, 0, 0);
    so_index_weight(x, 1000000000, 200);
    CHECK(so_index_find(x, s, SO_STR("yesterday"), hit, 3) == 3 && hit[0].doc == 1000000000); // the one that is played more
    so_index_free(x);
    so_scratch_free(s);
}

static void filtered(void) { // returns every match; tolerates typing errors only on request
    static const struct { const char *asked; bool forgive; u32 bits; } filters[] = {
        { "lov", false, 1 << 20 | 1 << 21 }, { "lov", true, 1 << 20 | 1 << 21 | 1 << 22 }, { "beatles", false, 1 << 0 | 1 << 2 }, { "beatels", false, 0 },
        { "beatels", true, 1 << 0 | 1 << 2 }, { "the", false, 1 << 0 | 1 << 1 | 1 << 2 | 1 << 3 | 1 << 12 | 1 << 16 | 1 << 17 | 1 << 18 },
        { "the b", false, 1 << 0 | 1 << 2 | 1 << 12 | 1 << 18 | 1 << 19 | 1 << 7 },
        { "!!!", true, 0 }, { "", false, 0 } };
    so_index *x = indexed();
    so_scratch *s = so_scratch_new();
    for (u32 i = 0; i < SO_LEN(filters); i++) {
        u32 bits = 0, n = so_index_match(x, s, so_str_of(filters[i].asked), filters[i].forgive, &bits, 32);
        CHECK(bits == filters[i].bits && n == (u32)__builtin_popcount(bits), "%s: %x", filters[i].asked, bits);
    }
    // Words that the index holds one by one are also found when they are typed as one word, up to 32 bytes.
    so_str field[SO_INDEX_FIELDS] = { SO_STR("abcdefgh ijklmnop qrstuvwx yzabcdef ghi") };
    CHECK(so_index_put(x, 31, field, 0));
    static const struct { const char *asked; bool is; } runs[] = { { "abcdefghijklmnop", true }, { "abcdefghijklmnopqrstuvwxyzabcdef", true },
        { "abcdefghijklmnopqrstuvwxyzabcdefghi", false }, { "jklmnopqrstuvwx", false } };
    for (u32 i = 0; i < SO_LEN(runs); i++) {
        u32 bits = 0, n = so_index_match(x, s, so_str_of(runs[i].asked), true, &bits, 32);
        CHECK(n == runs[i].is && bits == (u32)runs[i].is << 31, "%s", runs[i].asked);
        CHECK(so_match_begin(s, so_str_of(runs[i].asked), true) && so_match(s, field) == runs[i].is, "%s", runs[i].asked);
    }
    so_index_free(x);
    so_scratch_free(s);
}

// The text with [ and ] around each match.
static const struct { const char *given, *asked, *marked; } marks[] = {
    { "AC/DC", "acdc", "[AC/DC]" }, { "AC/DC", "ac d", "[AC/D]C" }, { "Red Hot Chili Peppers", "rhcp", "[R]ed [H]ot [C]hili [P]eppers" },
    { "Red Hot Chili Peppers", "chilli pep", "Red Hot [Chili] [Pep]pers" }, { "Daft Punk", "daftpunk", "[Daft] [Punk]" },
    { "Love, Glove & Lover", "love", "[Love], Glove & [Love]r" },
    { "Straße", "stra", "[Stra]ße" }, { "Straße", "stras", "[Straß]e" }, { "P!nk", "pink", "[P!nk]" },
    { "Goldberg Variations", "berg", "Gold[berg] Variations" },
    { "周杰倫 晴天", "杰伦", "周[杰倫] 晴天" }, { "방탄소년단", "방탄ㅅ", "[방탄소]년단" }, { "Björk", "bjrok", "[Björk]" }, { "Part Two", "pt 2", "[Part] [Two]" },
};
static void marked(void) {
    for (u32 i = 0; i < SO_LEN(marks); i++) {
        const char *given = marks[i].given;
        char out[200];
        u32 pairs[16], count = 0, at = 0, n = 0;
        CHECK(so_text_match(so_str_of(given), so_str_of(marks[i].asked), pairs, 8, &count) && count, "%s in %s", marks[i].asked, given);
        for (u32 k = 0; k < count; at = pairs[k * 2] + pairs[k * 2 + 1], k++) {
            n += (u32)sprintf(out + n, "%.*s[%.*s]", (int)(pairs[k * 2] - at), given + at, (int)pairs[k * 2 + 1], given + pairs[k * 2]);
        }
        sprintf(out + n, "%s", given + at);
        CHECK(!strcmp(out, marks[i].marked), "%s: %s", marks[i].asked, out);
    }
    u32 pairs[2], count = 9;
    CHECK(!so_text_match(SO_STR("Yesterday"), SO_STR("beatles yest"), pairs, 1, &count)); // not every word matches, but those that do are marked
    CHECK(count == 1 && pairs[0] == 0 && pairs[1] == 4);
}

// A textbook edit distance to compare with: a wrong, missing or extra letter, or two swapped. open: b may continue
// after the match.
static u32 distance(const char *a, u32 n, const char *b, u32 m, bool open) {
    u32 d[12][24], least = 99;
    for (u32 i = 0; i <= n; i++) for (u32 j = 0; j <= m; j++) {
        d[i][j] = !i ? j : !j ? i : SO_MIN(SO_MIN(d[i - 1][j], d[i][j - 1]) + 1, d[i - 1][j - 1] + (a[i - 1] != b[j - 1]));
        if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = SO_MIN(d[i][j], d[i - 2][j - 2] + 1);
        if (i == n && j) least = SO_MIN(least, d[i][j]);
    }
    return open ? least : d[n][m];
}
static void errors_counted(void) {
    u32 matches = 0;
    for (u32 i = 0; i < 60000; i++) {
        char asked[12], word[24];
        u32 n = 4 + below(6), m = 0;
        for (u32 k = 0; k < n; k++) asked[k] = (char)('b' + below(4) * 2); // random letters that do not form a known word
        for (u32 k = 0; k < n; k++) { // the same word with a few changes
            u32 what = below(12);
            if (what == 0) continue;
            word[m++] = what == 1 ? (char)('b' + below(4) * 2) : asked[k];
            if (what == 2) word[m++] = (char)('b' + below(4) * 2);
        }
        if (m < 3) continue;
        bool first = asked[0] == word[0], inside = memmem(word, m, asked, n);
        u32 allowed = n < 6 || !first ? 1 : 2, d = distance(asked, n, word, m, true);
        bool must = inside || d <= allowed, is = so_text_match((so_str){ word, m }, (so_str){ asked, n }, NULL, 0, NULL);
        if (!first && !inside && is != must) { // when the first letter is one of the errors, some matches may be missed, but none may be wrong
            CHECK(!is || d <= 2, "%.*s %.*s", (int)n, asked, (int)m, word);
            continue;
        }
        CHECK(is == must, "%.*s %.*s: %u errors", (int)n, asked, (int)m, word, d);
        matches += is;
    }
    CHECK(matches > 1000);
}

static void replay(void) { // inputs that once failed
    char dir[1000], path[1300];
    snprintf(dir, sizeof dir, "%.*s/crashes/search", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__);
    DIR *d = opendir(dir);
    u32 files = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (*e->d_name == '.') continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        static u8 data[5000];
        FILE *f = fopen(path, "rb");
        size_t n = f ? fread(data, 1, sizeof data, f) : 0;
        if (f) fclose(f);
        CHECK(n);
        LLVMFuzzerTestOneInput(data, n);
        files++;
    }
    if (d) closedir(d);
    CHECK(files);
}

static void histories(void) {
    for (u32 i = 0; i < 300; i++) {
        static u8 data[900];
        u32 n = 20 + below(sizeof data - 20);
        for (u32 k = 0; k < n; k++) data[k] = (u8)below(i % 3 ? 256 : 180);
        LLVMFuzzerTestOneInput(data, n);
    }
    test_checks += 300;
}

static void *read_index(void *x) { // several readers at once
    so_scratch *s = so_scratch_new();
    so_hit hit[5];
    for (u32 round = 0; round < 20; round++) for (u32 i = 0; i < SO_LEN(best); i++) {
        u32 n = so_index_find(x, s, so_str_of(best[i].asked), hit, 5);
        CHECK(best[i].first < 0 ? !n : n && hit[0].doc == (u32)best[i].first);
    }
    so_scratch_free(s);
    return NULL;
}
static void readers(void) {
    so_index *x = indexed();
    pthread_t thread[4];
    for (u32 i = 0; i < 4; i++) CHECK(!pthread_create(&thread[i], NULL, read_index, x));
    for (u32 i = 0; i < 4; i++) pthread_join(thread[i], NULL);
    so_index_free(x);
}

static void many_lyrics(void) { // the same documents are replaced until removed lines are cleaned up
    so_lines *l = so_lines_new();
    so_scratch *s = so_scratch_new();
    char text[2][400];
    const char *line[2] = { text[0], text[1] };
    for (u32 i = 0; i < 6000; i++) {
        sprintf(text[0], "first line of %u", i % 200);
        for (u32 k = 0, n = 0; k < 40; k++) n += (u32)sprintf(text[1] + n, "word%u ", (i * 7 + k * k) % 3000);
        CHECK(so_lines_put(l, i % 200, line, 2));
        so_lines_tie(l, i % 200, 200 - i % 200);
    }
    CHECK(so_lines_bytes(l) < 2000000, "%zu", so_lines_bytes(l));
    so_line_hit hit[300];
    CHECK(so_lines_find(l, s, SO_STR("first line of"), hit, 300) == 200 && hit[0].line == 0);
    for (u32 i = 0; i < 200; i++) CHECK(hit[i].doc == 199 - i); // the tie order survives the cleanup
    CHECK(so_lines_find(l, s, SO_STR("LINE of 17"), hit, 300) == 11); // 17 and 170 to 179
    so_lines_free(l);
    so_scratch_free(s);
}

int main(void) {
    judged();
    filtered();
    marked();
    errors_counted();
    replay();
    histories();
    readers();
    many_lyrics();
    return test_end("search");
}
