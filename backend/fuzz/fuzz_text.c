// Any bytes as text, folded, cleaned and turned into a sort key, into an output of any size. The first two bytes are
// that size; the third says whether articles are skipped. tests/test_text.c runs this on the inputs that once failed.
#include "../src/text.h"
#include <stdio.h>
#include <stdlib.h>

#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

static void *room(size_t bytes) { void *p = malloc(bytes ? bytes : 1); MUST(p); return p; } // exact, so that one byte too many is noticed

static void must_be_text(const char *at, u32 size) { // valid UTF-8 without control characters, never two spaces
    for (const char *p = at, *end = at + size; p < end;) {
        const char *was = p;
        u32 c = so_utf8_next(&p, end);
        MUST(c != 0xfffd || p == was + 3);
        MUST(c != ' ' || (was > at && (p == end || *p != ' ')));
        MUST(c >= 0x20 || c == (u8)SO_JOINT);
    }
}

typedef u32 (*folder)(so_str in, char *out, u32 size, u32 *from);
static void check_fold(folder fold, so_str in, u32 size) {
    u32 most = SO_FOLD_ROOM(in.size), *from = room((most + 1ull) * 4), *from2 = room((size + 1ull) * 4);
    char *out = room(most), *cut = room(size), *again = room(SO_FOLD_ROOM(most)), *more = room(most + 100ull);
    u32 n = fold(in, out, most, from);
    MUST(n <= most);
    must_be_text(out, n);
    MUST(fold(in, more, most + 100, NULL) == n && !memcmp(out, more, n)); // SO_FOLD_ROOM is enough
    for (u32 i = 0; i < n; i++) MUST(from[i] < in.size && from[i] <= from[i + 1]);
    MUST(from[n] <= in.size);
    MUST(fold((so_str){ out, n }, again, SO_FOLD_ROOM(most), NULL) == n && !memcmp(out, again, n)); // folding twice changes nothing
    u32 k = fold(in, cut, size, from2);
    MUST(k <= size && k <= n && !memcmp(out, cut, k) && !memcmp(from, from2, k * 4ull)); // cut short: the beginning of the full result
    MUST(from2[k] <= in.size && (!k || from2[k] >= from2[k - 1]));
    must_be_text(cut, k);
    free(from); free(from2); free(out); free(cut); free(again); free(more);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t bytes);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t bytes) {
    if (bytes < 3 || bytes > 4096) return 0;
    u32 size = (data[0] | (u32)data[1] << 8) % 3000, n = (u32)bytes - 3;
    bool article = data[2] & 1;
    char *given = room(n);
    memcpy(given, data + 3, n);
    so_str in = { given, n };
    check_fold(so_text_fold, in, size);
    check_fold(so_text_fold_joints, in, size);

    char *clean = room(n), *cut = room(size), *again = room(n);
    u32 k = so_text_clean(in, clean, n), j = so_text_clean(in, cut, size);
    must_be_text(clean, k);
    MUST(j <= size && j <= k && !memcmp(clean, cut, j));
    MUST(so_text_clean((so_str){ clean, k }, again, n) == k && !memcmp(clean, again, k));

    u8 *key = room(4096), *key2 = room(size);
    u32 a = so_text_sort_key(in, article, key, 4096), b = so_text_sort_key(in, article, key2, size);
    MUST(a <= 4096 && b == SO_MIN(a, size) && !memcmp(key, key2, b)); // cut short: the beginning of the full result
    free(given); free(clean); free(cut); free(again); free(key); free(key2);
    return 0;
}
