// Tests the text functions: folding for search, sorting as in a list, and inputs that once made the fuzzer fail.
#include "test.h"
#include "../fuzz/fuzz_text.c"
#include <dirent.h>

typedef struct pair { const char *given, *wanted; } pair;

// "_" stands for a joint: two words with no space between them in the text.
static const pair folds[] = {
    { "P!nk", "pink" }, { "Ke$ha", "kesha" }, { "A$AP Rocky", "asap rocky" }, { "$100", "100" }, { "AC/DC", "ac_dc" }, { "Guns N' Roses", "guns n roses" },
    { "Guns N’ Roses", "guns n roses" }, { "rock'n'roll", "rock_n_roll" }, { "R.E.M.", "rem" }, { "don't", "dont" }, { "Beyoncé", "beyonce" },
    { "Beyonce\xcc\x81", "beyonce" },
    { "Sigur Rós", "sigur ros" }, { "Mötley Crüe", "motley crue" }, { "deadmau5", "deadmau5" }, { "Simon & Garfunkel", "simon and garfunkel" },
    { "!!!", "!!!" },
    { "", "" }, { "   ", "" }, { "ß", "ss" }, { "Ænima", "aenima" }, { "Œuvre", "oeuvre" }, { "MØ", "mo" }, { "Đàm Vĩnh Hưng", "dam vinh hung" },
    { "Łódź", "lodz" },
    { "İstanbul ıIi", "istanbul iii" }, { "Кино", "кино" }, { "ガギ", "がぎ" }, { "周杰倫", "周杰伦" }, { "\xff\xfe", "" },
    { "a\xef\xa3\xbf" "b", "a_b" }, { "\xee\xbf\xbd", "\xee\xbf\xbd" }, // private characters: the tables use their code points
};

static const pair cleans[] = {
    { "  a \t\n b  ", "a b" }, { "a\x01\x7f" "b", "ab" }, { "a\xc2\xa0\xe3\x80\x80" "b", "a b" }, { "", "" },
};

// in the order of a list
static const char *const sorted[] = { "2", "The 3", "010", "11", "100", "A", "ABBA", "The Beatles", "Björk", "Björk 2", "Björk 10", "Z" };

// Calls each function with every buffer size from 0 to more than it needs. It must end, stay inside the buffer, and
// return the beginning of the full result.
static void every_size(so_str in) {
    static char whole[8192];
    static u32 from[8193];
    MUST(SO_FOLD_ROOM(in.size) <= sizeof whole);
    folder fold[] = { so_text_fold, so_text_fold_joints };
    for (u32 f = 0; f < 2; f++) for (u32 n = fold[f](in, whole, sizeof whole, from), size = 0; size <= n + 2; size++) {
        char *out = room(size);
        u32 *at = room((size + 1) * 4ull), k = fold[f](in, out, size, at);
        CHECK(k <= size && !memcmp(out, whole, k) && !memcmp(at, from, k * 4ull) && (size < n || k == n), "fold %u, size %u", f, size);
        free(out); free(at);
    }
    for (u32 n = so_text_clean(in, whole, sizeof whole), size = 0; size <= n + 2; size++) {
        char *out = room(size);
        u32 k = so_text_clean(in, out, size);
        CHECK(k <= size && !memcmp(out, whole, k) && (size < n || k == n), "clean, size %u", size);
        free(out);
    }
    for (u32 article = 0; article < 2; article++) for (u32 n = so_text_sort_key(in, article, (u8 *)whole, sizeof whole), size = 0; size <= n + 2; size++) {
        u8 *out = room(size);
        u32 k = so_text_sort_key(in, article, out, size);
        CHECK(k == SO_MIN(size, n) && !memcmp(out, whole, k), "sort key, size %u", size);
        free(out);
    }
}

static void replay(void) { // inputs that once failed
    char dir[1000], path[1300];
    snprintf(dir, sizeof dir, "%.*s/crashes/text", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__);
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

int main(void) {
    char out[600];
    replay();
    for (u32 i = 0; i < SO_LEN(folds); i++) {
        u32 n = so_text_fold_joints(so_str_of(folds[i].given), out, sizeof out - 1, NULL);
        out[n] = 0;
        for (u32 k = 0; k < n; k++) if (out[k] == SO_JOINT) out[k] = '_';
        CHECK(!strcmp(out, folds[i].wanted), "%s: %s, not %s", folds[i].given, out, folds[i].wanted);
        every_size(so_str_of(folds[i].given));
    }
    for (u32 i = 0; i < SO_LEN(cleans); i++) {
        out[so_text_clean(so_str_of(cleans[i].given), out, sizeof out - 1)] = 0;
        CHECK(!strcmp(out, cleans[i].wanted), "%s, not %s", out, cleans[i].wanted);
        every_size(so_str_of(cleans[i].given));
    }
    for (u32 i = 0; i < SO_LEN(sorted); i++) {
        every_size(so_str_of(sorted[i]));
        for (u32 k = i + 1; k < SO_LEN(sorted); k++) {
            u8 a[100], b[100];
            u32 n = so_text_sort_key(so_str_of(sorted[i]), true, a, sizeof a), m = so_text_sort_key(so_str_of(sorted[k]), true, b, sizeof b);
            int c = memcmp(a, b, SO_MIN(n, m));
            CHECK(c < 0 || (!c && n < m), "%s before %s", sorted[i], sorted[k]);
        }
    }
    every_size(SO_STR("Song number 1"));
    every_size(SO_STR("The 1000 and 0002 songs of 123456789012345678901234567890123456789012345678901234567890"));
    static char longer[1300]; // longer than the part that a sort key uses, with digits at the cut
    for (u32 at = 1010; at < 1026; at += 5) {
        memset(longer, 'a', sizeof longer);
        memcpy(longer + at, "1234567890", 10);
        every_size((so_str){ longer, sizeof longer });
    }
    return test_end("text");
}
