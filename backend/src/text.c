// Text folding for search and sort keys for lists. The Unicode data is in text_tables.h, made by
// tools/gen_text_tables.py.
#include "text.h"
#include "text_tables.h"

// What a character becomes: another character, or one of these. The numbers are private characters, which text never
// keeps.
enum { NOTHING = 0xe000, GAP = 0xe001, APOSTROPHE = 0xe002, TEXT = 0xe100 /* + offset in fold_text */ };
enum { SAME, COUNT, PAIRS, HIGH }; // the kinds of a fold_run

static bool is_space(u32 c) {
    return (c >= 9 && c <= 13) || c == ' ' || c == 0x85 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 ||
        c == 0x202f || c == 0x205f || c == 0x3000;
}
static bool is_letter(u32 c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_digit(u32 c) { return c >= '0' && c <= '9'; }
static bool is_symbol(u32 c) { return (c >= 0x2190 && c <= 0x2bff) || (c >= 0x1f000 && c <= 0x1ffff) || c == 0xd7 || c == 0xf7; }
static bool is_syllable(u32 c) { return c >= 0xac00 && c <= 0xd7a3; }

bool so_text_unspaced(u32 c) {
    return (c >= 0x0e00 && c < 0x1100 && (c < 0x0f00 || c >= 0x1000)) || (c >= 0x1780 && c < 0x1800) || (c >= 0x2e80 && c < 0xa4d0) ||
        (c >= 0xac00 && c < 0xe000) || (c >= 0xf900 && c < 0xfb00) || (c >= 0x20000 && c < 0x40000);
}

static u32 han(u32 c, u32 block) {
    u64 below = fold_han_bits[block] & ((1ull << (c & 63)) - 1);
    return fold_han_bits[block] >> (c & 63) & 1 ? fold_han[fold_han_base[block] + (u32)__builtin_popcountll(below)] : c;
}

// For everything except ASCII and Hangul syllables.
static u32 become(u32 c) {
    if (c >= 0x4e00 && c < 0xa000) return han(c, (c >> 6) - (0x4e00 >> 6));
    if (c >= 0xf900 && c < 0xfb00) return han(c, (c >> 6) - (0xf900 >> 6) + ((0xa000 - 0x4e00) >> 6));
    if (c >= 0xe000 && c < 0xf900) return GAP; // private characters have no meaning, and this file uses their numbers for NOTHING, GAP and so on
    if (c >= FOLD_LIMIT) return c >= 0xe0000 && c < 0xe1000 ? NOTHING : c;
    u32 low = fold_page[c >> 8], high = fold_page[(c >> 8) + 1], first = c & 255;
    while (low < high) { // finds the last run that does not begin after c
        u32 middle = (low + high) / 2;
        if (fold_runs[middle].first <= first) low = middle + 1; else high = middle;
    }
    if (low == fold_page[c >> 8]) return c;
    fold_run r = fold_runs[low - 1];
    u32 i = first - r.first;
    if (i > (r.kind_count & 63u)) return c;
    switch (r.kind_count >> 6) {
    case SAME: return r.value;
    case COUNT: return r.value + i;
    case PAIRS: return i & 1 ? c : c + 1;
    default: return 0x10000u + r.value + i;
    }
}

typedef struct folding {
    char *out;
    u32 *from;
    u32 size, n;
    u32 at, next;     // offsets of the character being read and of the next one
    u32 gap_at, end;  // where the gap began; where the last letter ended, including its marks
    u32 segment;      // letters since the last gap or dot
    u8 gap;           // what came since the last letter. 0: nothing, 1: punctuation, 2: a space
    u8 kind;          // of the last letter: LETTER, WIDE or SYMBOL
    char last;        // the last byte written
    bool full;
    char joint;
} folding;
enum { LETTER, WIDE, SYMBOL };

static void gap(folding *f, u8 what) {
    if (!f->gap) f->gap_at = f->at;
    f->gap = SO_MAX(f->gap, what);
    f->segment = 0;
}

static void put(folding *f, u32 c) {
    char b[5];
    u32 n = 0;
    u8 kind = c < 0x80 ? LETTER : so_text_unspaced(c) ? WIDE : is_symbol(c) ? SYMBOL : LETTER;
    if (f->n && kind != f->kind) gap(f, 1);
    bool split = f->n && f->gap;
    if (split) b[n++] = f->gap == 2 ? ' ' : f->joint;
    if (c < 0x80) b[n++] = (char)c; else n += so_utf8_put(b + n, c);
    if (f->full || n > f->size - f->n) { f->full = true; return; }
    memcpy(f->out + f->n, b, n);
    if (f->from) for (u32 i = 0; i < n; i++) f->from[f->n + i] = split && !i ? f->gap_at : f->at;
    f->n += n;
    f->segment++;
    f->end = f->next;
    f->gap = 0;
    f->kind = kind;
    f->last = b[n - 1];
}

static void put_text(folding *f, const char *text, u32 size) {
    for (const char *p = text, *end = text + size; p < end;) {
        u32 c = so_utf8_next(&p, end);
        if (c == ' ') gap(f, 1); else put(f, c);
    }
}

// Writes the letters of a Hangul syllable in the order they are typed. The numbers are offsets from 0x3131, the block
// of single letters, where compounds become two letters.
static void put_syllable(folding *f, u32 c) {
    static const u8 lead[19] = { 0, 1, 3, 6, 7, 8, 16, 17, 18, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29 };
    static const u8 tail[28] = { 0, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22, 23, 25, 26, 27, 28, 29 };
    c -= 0xac00;
    u32 letters[3] = { lead[c / 588], 30 + c / 28 % 21, tail[c % 28] };
    for (u32 i = 0; i < (c % 28 ? 3 : 2); i++) {
        u32 to = become(0x3131 + letters[i]);
        if (to >= TEXT) put_text(f, (const char *)fold_text + (to - TEXT) + 1, fold_text[to - TEXT]); else put(f, to);
    }
}

// A voice mark that stands alone is joined to the letter before it: か becomes が, は becomes ぱ.
static void put_voice(folding *f, bool half) {
    if (f->gap || f->n < 3 || (u8)f->out[f->n - 3] != 0xe3) return;
    const char *p = f->out + f->n - 3;
    u32 c = so_utf8_next(&p, f->out + f->n), to = 0;
    if (c >= 0x306f && c <= 0x307b && c % 3 == 0) to = c + (half ? 2 : 1);
    else if (half) return;
    else if ((c >= 0x304b && c <= 0x3061 && c % 2) || c == 0x3064 || c == 0x3066 || c == 0x3068 || c == 0x309d) to = c + 1;
    else if (c == 0x3046) to = 0x3094;
    if (to) { so_utf8_put(f->out + f->n - 3, to); f->last = f->out[f->n - 1]; }
}

static bool is_voice(u32 c) { return c == 0x3099 || c == 0x309b || c == 0xff9e; }
static bool is_half_voice(u32 c) { return c == 0x309a || c == 0x309c || c == 0xff9f; }

static u32 next_of(const char **p, const char *end) { // full width forms of ASCII are read as ASCII
    u32 c = so_utf8_next(p, end);
    return c >= 0xff01 && c <= 0xff5e ? c - 0xfee0 : c;
}

// How many letters follow without a break, counting to most. *first: what the first one becomes.
static u32 ahead(const char *p, const char *end, u32 most, u32 *first) {
    u32 n = 0;
    while (p < end && n < most) {
        u32 c = next_of(&p, end);
        if (c >= 0x80 && !is_syllable(c)) c = become(c);
        else if (c < 0x80 && !is_letter(c) && !is_digit(c)) break;
        if (c == NOTHING || is_voice(c) || is_half_voice(c)) continue;
        if (c == GAP || c == APOSTROPHE || c == 0xfffd || is_symbol(c)) break;
        if (!n++) *first = c < 0x80 ? c | 0x20 : c;
    }
    return n;
}
static bool is_apostrophe(const char *p, const char *end) {
    u32 c = p < end ? next_of(&p, end) : 0;
    return c == '\'' || (c >= 0x80 && !is_syllable(c) && become(c) == APOSTROPHE);
}
static bool is_vowel(u32 c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c == 'h'; }

static void punctuation(folding *f, u32 c, const char *p, const char *end) {
    u32 next = 0;
    bool touches = f->n && !f->gap; // directly after a letter
    switch (c) {
    case '\'': // "don't" is one word; "l'amour" and "rock'n'roll" are not
        if (touches && (ahead(p, end, 3, &next) == 3 || (next == 'n' && is_apostrophe(p + 1, end)) ||
            (f->segment == 1 && is_letter((u8)f->last) && !is_vowel((u8)f->last) && next && is_vowel(next)))) gap(f, 1);
        return;
    case '.': // initials such as "R.E.M."
        if (touches && f->segment == 1 && f->kind == LETTER && !is_digit((u8)f->last) && ahead(p, end, 2, &next) == 1 && !is_digit(next)) {
            f->segment = 0;
            return;
        }
        break;
    case '!': case '$': {
        u32 follows = ahead(p, end, 1, &next);
        if (is_digit((u8)f->last) ? touches : is_digit(next) && follows) break;
        if (c == '!' ? touches && follows : touches || follows) { put(f, c == '!' ? 'i' : 's'); return; }
        break; }
    case '#':
        if (touches && f->segment == 1 && f->last >= 'a' && f->last <= 'g' && !ahead(p, end, 1, &next)) { put_text(f, " sharp ", 7); return; }
        break;
    case '&': put_text(f, " and ", 5); return;
    }
    gap(f, 1);
}

// For text without a letter. It is kept as it is, so that a band called "!!!" can be found.
static u32 keep(so_str in, char *out, u32 size, u32 *from) {
    u32 n = 0;
    bool space = false;
    for (const char *p = in.at, *end = in.at + in.size; p < end;) {
        u32 at = (u32)(p - in.at), c = next_of(&p, end);
        if (is_space(c)) { space = n > 0; continue; }
        if (c < 0x20 || c == 0x7f || c == 0xfffd || (c >= 0x80 && become(c) == NOTHING)) continue;
        char b[5] = " ";
        u32 bytes = so_utf8_put(b + space, c) + space;
        if (bytes > size - n) break;
        memcpy(out + n, b, bytes);
        if (from) for (u32 i = 0; i < bytes; i++) from[n + i] = at;
        n += bytes;
        space = false;
        if (from) from[n] = (u32)(p - in.at);
    }
    return n;
}

static u32 fold(so_str in, char *out, u32 size, u32 *from, char joint) {
    folding f = { .out = out, .from = from, .size = size, .joint = joint };
    for (const char *p = in.at, *end = in.at + in.size; p < end && !f.full;) {
        f.at = (u32)(p - in.at);
        u32 c = next_of(&p, end);
        f.next = (u32)(p - in.at);
        if (c < 0x80) {
            if (is_letter(c) || is_digit(c)) put(&f, is_letter(c) ? c | 0x20 : c);
            else if (is_space(c)) gap(&f, 2);
            else if (c == (u8)SO_JOINT) gap(&f, 1);
            else if (c > 0x20 && c < 0x7f) punctuation(&f, c, p, end);
        } else if (is_syllable(c)) put_syllable(&f, c);
        else if (is_voice(c)) put_voice(&f, false);
        else if (is_half_voice(c)) put_voice(&f, true);
        else {
            u32 to = c == 0xfffd ? GAP : become(c);
            if (to == GAP) gap(&f, is_space(c) ? 2 : 1);
            else if (to == APOSTROPHE) punctuation(&f, '\'', p, end);
            else if (to >= TEXT && to < 0xf900) put_text(&f, (const char *)fold_text + (to - TEXT) + 1, fold_text[to - TEXT]);
            else if (to != NOTHING) put(&f, to);
        }
        if (!f.gap && f.n && !f.full) f.end = f.next;
    }
    if (!f.n && !f.full) { if (from) from[0] = 0; return keep(in, out, size, from); }
    if (from) from[f.n] = f.end;
    return f.n;
}

u32 so_text_fold(so_str in, char *out, u32 size, u32 *from) { return fold(in, out, size, from, ' '); }
u32 so_text_fold_joints(so_str in, char *out, u32 size, u32 *from) { return fold(in, out, size, from, SO_JOINT); }

u32 so_text_clean(so_str in, char *out, u32 size) {
    u32 n = 0;
    bool space = false, broken = false;
    for (const char *p = in.at, *end = in.at + in.size; p < end;) {
        const char *at = p;
        u32 c = so_utf8_next(&p, end);
        if (is_space(c)) { space = n > 0; broken = false; continue; }
        bool bad = c == 0xfffd && p == at + 1;
        if (bad) {
            u8 b = (u8)*at;
            i64 need = b >= 0xf0 && b < 0xf5 ? 4 : b >= 0xe0 && b < 0xf0 ? 3 : b >= 0xc2 && b < 0xe0 ? 2 : 0;
            bool cut = end - at < need;
            for (const char *q = p; cut && q < end; q++) cut = ((u8)*q & 0xc0) == 0x80;
            if (cut) break;
            if (broken) continue;
            c = '?';
        } else if (c < 0x20 || (c >= 0x7f && c < 0xa0) || c == 0x200b || (c >= 0x202a && c <= 0x202e) || c == 0x2060 ||
            (c >= 0x2066 && c <= 0x2069) || c == 0xfeff) continue;
        broken = bad;
        char b[5] = " ";
        u32 bytes = so_utf8_put(b + space, c) + space;
        if (bytes > size - n) break;
        memcpy(out + n, b, bytes); // the output never overtakes the input, so out may be the input: a space stands for at least one byte
        n += bytes;
        space = false;
    }
    return n;
}

static u32 skip_article(const char *text, u32 size) {
    static const char articles[] = " the a an le la les der die das el los las il ";
    u32 n = 0;
    while (n < size && text[n] != ' ' && text[n] != SO_JOINT) n++;
    if (n == size) return 0;
    if (text[n] == SO_JOINT) return n == 1 && text[0] == 'l' ? 2 : 0;
    if (n > 3) return 0;
    char word[6] = " ";
    memcpy(word + 1, text, n);
    word[n + 1] = ' ';
    return strstr(articles, word) ? n + 1 : 0;
}

// Bytes of a key: 1 ends the name, 2 is a space, 0x10 + digits begins a number, 0xfe comes before a symbol, 0xff begins
// a name that has no letter first, and letters stand for themselves.
u32 so_text_sort_key(so_str in, bool article, u8 *out, u32 size) {
    char text[1024];
    u32 n = 0, end = so_text_fold_joints(in, text, sizeof text, NULL), i = article ? skip_article(text, end) : 0;
#define PUT(byte) do { if (n < size) out[n++] = (u8)(byte); } while (0)
    for (bool letters = false; i < end;) {
        const char *p = text + i;
        u32 c = so_utf8_next(&p, text + end);
        if (is_digit(c)) {
            while (i < end && text[i] == '0') i++;
            u32 digits = 0;
            while (i + digits < end && is_digit((u8)text[i + digits])) digits++;
            PUT(0x10 + SO_MIN(digits, 31));
            for (; digits; digits--, i++) PUT(text[i]);
            letters = true;
            continue;
        }
        if (c == ' ' || c == (u8)SO_JOINT) PUT(2);
        else if (is_symbol(c) || c < 'a') { if (!letters) { PUT(0xff); letters = true; } PUT(0xfe); }
        if (c != ' ' && c != (u8)SO_JOINT) { letters = true; for (const char *q = text + i; q < p; q++) PUT(*q); }
        i = (u32)(p - text);
    }
    if (!end) PUT(0xff);
    PUT(1);
    for (u32 k = 0; k < in.size && n < size; k++) PUT(in.at[k]);
#undef PUT
    return n;
}
