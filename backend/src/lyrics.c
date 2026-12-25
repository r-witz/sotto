// Parses lyrics: LRC in all the forms in use, or plain text. It does not look for them: the caller has the text.
#include "tags.h"

typedef struct line { u32 time; const char *text; } line;

// Reads a time such as "[mm:ss.xx]" or "[h:mm:ss.xx]". The fraction has one to three digits, comes after a point, a
// colon or a comma, and may be missing. open is '[' or '<'. Returns the length of the time in bytes, or 0 when there is
// something else.
static u32 time_at(const char *p, const char *end, char open, u32 *ms) {
    const char *at = p;
    u32 part[4], digits, n = 0;
    char mark[4];
    if (at == end || *at++ != open) return 0;
    while (at < end && *at == ' ') at++;
    for (;;) {
        for (digits = 0, part[n] = 0; at < end && *at >= '0' && *at <= '9' && digits < 4; at++, digits++) part[n] = part[n] * 10 + (u32)(*at - '0');
        if (!digits) return 0;
        if (++n == 4 || at == end || (*at != ':' && *at != '.' && *at != ',')) break;
        mark[n - 1] = *at++;
    }
    while (at < end && *at == ' ') at++;
    if (at == end || *at++ != (open == '[' ? ']' : '>') || n < 2 || mark[0] != ':' || (n == 4 && mark[1] != ':') || (n > 2 && digits > 3)) return 0;
    *ms = (n == 4 ? (part[0] * 60 + part[1]) * 60 + part[2] : part[0] * 60 + part[1]) * 1000;
    if (n > 2) *ms += part[n - 1] * (digits == 1 ? 100 : digits == 2 ? 10 : 1);
    return (u32)(at - p);
}

// Whether a line such as "[ar:...]" is about the text and not part of it. "[Chorus]" and "[Verse: Ann]" are part of it.
// If the line gives an offset, it is stored in *offset.
static bool about(const char *p, const char *end, i32 *offset) {
    static const char names[][9] = { "ar", "al", "ti", "au", "by", "re", "ve", "la", "id", "bg", "lr", "length", "offset", "tool", "encoding", "total",
        "sign", "hash", "qq", "kana", "#" };
    u32 n = 1;
    if (end - p < 4 || *p != '[' || end[-1] != ']') return false;
    while (p + n < end && n < 10 && p[n] != ':') n++;
    if (p + n == end || p[n] != ':') return false;
    for (u32 i = 0; i < SO_LEN(names); i++) {
        u32 k = 0;
        while (k < n - 1 && names[i][k] && (p[1 + k] | 32) == (names[i][k] | 32)) k++;
        if (k != n - 1 || names[i][k]) continue;
        if (*names[i] == 'o') {
            const char *at = p + n + 1;
            i32 v = 0;
            while (at < end && *at == ' ') at++;
            bool minus = at < end && *at == '-';
            if (at < end && (*at == '-' || *at == '+')) at++;
            for (; at < end && *at >= '0' && *at <= '9' && v < 10000000; at++) v = v * 10 + (*at - '0');
            *offset = minus ? -v : v;
        }
        return true;
    }
    return false;
}

// Copies a line without word times and control characters. Spaces at both ends are left out, and others become a single
// one. Returns the end of the copy, after its zero.
static char *copy_line(char *to, const char *p, const char *end) {
    char *solid = to, *from = to;
    u32 ms;
    while (p < end && *p == ' ') p++;
    // A mark such as "v1:" says who sings.
    if (end - p > 3 && *p == 'v' && p[1] >= '1' && p[1] <= '9' && p[2] == ':') p += 3;
    while (p < end) {
        u32 skip = *p == '<' || *p == '[' ? time_at(p, end, *p, &ms) : 0;
        if (skip) { p += skip; continue; }
        const char *start = p;
        u32 c = so_utf8_next(&p, end);
        if (c == 0xfeff || (c == 0xfffd && p - start == 1)) continue;
        if (c < 0x21 || c == 0x7f || c == 0xa0) { if (solid > from && to[-1] != ' ') *to++ = ' '; continue; }
        while (start < p) *to++ = *start++;
        solid = to;
    }
    *solid = 0;
    return solid + 1;
}

static void sort(line *a, line *spare, u32 n) { // stable: equal times keep their order
    for (u32 width = 1; width < n; width = width > n / 2 ? n : width * 2) {
        for (u32 at = 0; at < n; at += SO_MIN(width * 2, n - at)) {
            u32 i = at, middle = SO_MIN(n, at + width), j = middle, end = SO_MIN(n - middle, width) + middle, to = at;
            while (i < middle || j < end) spare[to++] = j == end || (i < middle && a[i].time <= a[j].time) ? a[i++] : a[j++];
        }
        memcpy(a, spare, n * sizeof *a);
    }
}

i32 so_lyrics_parse(so_str text, so_lyrics *out) {
    *out = (so_lyrics){ 0 };
    const char *end = text.at + text.size;
    u64 most = 1;
    for (const char *p = text.at; p < end; p++) most += *p == '\n' || *p == '\r' || *p == '[';
    if (!text.size) return SOTTO_OK;
    // The result is one block of memory: the lines, their times, the text.
    size_t head = sizeof(char *) + sizeof(u32);
    line *all = so_resize(NULL, (size_t)most, 2 * sizeof(line));
    char *words = so_resize(NULL, (size_t)text.size + most, 1), *to = words;
    if (!all || !words) { so_free(all); so_free(words); return SOTTO_NO_MEMORY; }
    u32 count = 0;
    i32 offset = 0;
    bool timed = false, moves = false;
    // First as LRC. When no line has a time above 0, once more as plain text.
    for (int pass = 0; pass < 2 && !timed; pass++) {
        to = words;
        for (const char *p = text.at, *next; p < end; p = next) {
            const char *stop = p, *skip;
            while (stop < end && *stop != '\n' && *stop != '\r') stop++;
            next = stop < end ? stop + 1 : stop;
            if (next < end && *stop == '\r' && *next == '\n') next++;
            if (stop - p >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) p += 3;
            while (p < stop && (*p == ' ' || *p == '\t')) p++;
            while (stop > p && (u8)stop[-1] <= ' ') stop--;
            if (about(p, stop, &offset)) continue;
            u32 first = count, ms, n;
            for (skip = p; (n = time_at(skip, stop, '[', &ms));) {
                if (!pass) all[count++].time = ms;
                skip += n;
                while (skip < stop && *skip == ' ') skip++;
                moves |= ms > 0;
            }
            if (!pass && first == count) { // a line without a time gets that of the line before
                if (!count || p == stop) continue;
                all[count].time = all[count - 1].time;
                count++;
            } else if (pass && skip == stop && (!count || !*all[count - 1].text)) continue; // no two empty lines in a row, and none at the start
            else if (pass) all[count++].time = 0;
            for (u32 i = first; i < count; i++) all[i].text = to;
            to = copy_line(to, skip, stop);
        }
        timed = count && moves;
        if (!timed && !pass) count = 0;
        if (!timed && pass) while (count && !*all[count - 1].text) count--;
    }
    if (timed) {
        bool sorted = true;
        for (u32 i = 0; i < count; i++) {
            i64 t = (i64)all[i].time - offset;
            all[i].time = (u32)SO_MAX(t, 0);
            sorted &= !i || all[i - 1].time <= all[i].time;
        }
        if (!sorted) sort(all, all + most, count);
    }
    char *block = count ? so_resize(NULL, count * head + (size_t)(to - words), 1) : NULL;
    if (count && block) {
        out->lines = (const char **)(void *)block;
        out->times = (u32 *)(void *)(block + count * sizeof(char *));
        char *copy = block + count * head;
        memcpy(copy, words, (size_t)(to - words));
        for (u32 i = 0; i < count; i++) { out->lines[i] = copy + (all[i].text - words); out->times[i] = all[i].time; }
        out->count = count;
        out->timed = timed;
    }
    so_free(all);
    so_free(words);
    return count && !block ? SOTTO_NO_MEMORY : SOTTO_OK;
}
