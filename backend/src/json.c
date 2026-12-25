// The JSON reader declared in net.h: so_json for a complete text, and so_json_rows for long answers that come in
// pieces.
#include "net.h"

#define DEEPEST 64
#define ALL(byte) (0x0101010101010101u * (byte))
#define ZERO_IN(x) (((x) - ALL(1)) & ~(x) & ALL(0x80)) // only the lowest bit that is set is reliable

so_json so_json_open(const void *bytes, size_t size) { return (so_json){ .at = bytes, .end = (const char *)bytes + size }; }

static void fail(so_json *j) { j->bad = true; j->at = j->end; }

static inline const char *space(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
    return p;
}

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static i32 hex4(const char *p, const char *end) {
    if (end - p < 4) return -1;
    i32 v = 0;
    for (int i = 0; i < 4; i++) { int h = hex(p[i]); if (h < 0) return -1; v = v << 4 | h; }
    return v;
}

// p is just after the opening quote. Returns the place of the closing one, or NULL. *odd: there are escapes or bytes
// over 127.
static inline const char *text_end(const char *p, const char *end, bool *odd) {
    for (;;) {
        while (end - p >= 8) {
            u64 x = so_l64(p), stop = ZERO_IN(x ^ ALL('"')) | ZERO_IN(x ^ ALL('\\')) | ((x - ALL(0x20)) & ~x & ALL(0x80));
            u64 before = stop ? (stop & (0 - stop)) - 1 : ~(u64)0;
            if (x & before & ALL(0x80)) *odd = true;
            if (stop) { p += __builtin_ctzll(stop) >> 3; break; }
            p += 8;
        }
        while (p < end && *p != '"' && *p != '\\' && (u8)*p >= 0x20) if ((u8)*p++ & 0x80) *odd = true;
        if (p == end || (u8)*p < 0x20) return NULL;
        if (*p == '"') return p;
        *odd = true;
        if (end - p < 2) return NULL;
        if (p[1] == 'u') { if (hex4(p + 2, end) < 0) return NULL; p += 6; }
        else if (p[1] && strchr("\"\\/bfnrt", p[1])) p += 2;
        else return NULL;
    }
}

static inline bool digit(const char *p, const char *end) { return p < end && (u8)(*p - '0') < 10; }

// Reads the number at p. Returns its end, or NULL if there is no number. The value is exact with up to 15 digits and a
// small exponent, otherwise correct to about 15 digits.
static const char *number_end(const char *p, const char *end, double *value, i64 *whole) {
    bool minus = p < end && *p == '-';
    p += minus;
    if (!digit(p, end)) return NULL;
    u64 v = 0;
    i32 shift = 0;
    if (*p == '0') p++;
    else for (; digit(p, end); p++) { if (v < 100000000000000000u) v = v * 10 + (u64)(*p - '0'); else if (shift < 9999) shift++; }
    i32 whole_shift = shift;
    u64 whole_part = v;
    if (p < end && *p == '.') {
        if (!digit(++p, end)) return NULL;
        for (; digit(p, end); p++) if (v < 100000000000000000u) { v = v * 10 + (u64)(*p - '0'); shift--; }
    }
    bool has_exponent = p < end && (*p | 32) == 'e';
    if (has_exponent) {
        p++;
        bool down = p < end && *p == '-';
        if (p < end && (*p == '-' || *p == '+')) p++;
        if (!digit(p, end)) return NULL;
        i32 e = 0;
        for (; digit(p, end); p++) if (e < 9999) e = e * 10 + (*p - '0');
        shift += down ? -e : e;
    }
    double d = (double)v;
    if (v) {
        static const double ten[] = { 1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21,
            1e22 };
        i32 left = shift < 0 ? -shift : shift;
        for (; left > 0 && d > 0 && d < 1e300; left -= 22) d = shift < 0 ? d / ten[SO_MIN(left, 22)] : d * ten[SO_MIN(left, 22)];
        if (left > 0 && shift > 0) d = __builtin_inf();
    }
    if (value) *value = minus ? -d : d;
    if (whole) {
        i64 n = (i64)whole_part;
        if (has_exponent || whole_shift) n = d >= 9.2e18 ? INT64_MAX : (i64)d;
        *whole = minus ? -n : n;
    }
    return p;
}

static const char *word_end(const char *p, const char *end) {
    size_t left = (size_t)(end - p);
    if (left >= 4 && (!memcmp(p, "true", 4) || !memcmp(p, "null", 4))) return p + 4;
    return left >= 5 && !memcmp(p, "false", 5) ? p + 5 : NULL;
}

so_json_type so_json_peek(so_json *j) {
    j->at = space(j->at, j->end);
    if (j->at == j->end) return SO_JSON_END;
    switch (*j->at) {
    case '"': return SO_JSON_STRING;
    case '[': return SO_JSON_ARRAY;
    case '{': return SO_JSON_OBJECT;
    case 't': case 'f': return SO_JSON_BOOL;
    case 'n': return SO_JSON_NULL;
    case '-': case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9': return SO_JSON_NUMBER;
    default: fail(j); return SO_JSON_END;
    }
}

static bool enter(so_json *j, so_json_type type) {
    if (so_json_peek(j) != type) { so_json_skip(j); return false; }
    if (j->depth == DEEPEST) { fail(j); return false; }
    j->depth++;
    j->at++;
    return j->fresh = true;
}

bool so_json_array(so_json *j) { return enter(j, SO_JSON_ARRAY); }
bool so_json_object(so_json *j) { return enter(j, SO_JSON_OBJECT); }

// Goes to the next entry: over the comma, or out through the closing bracket.
static inline bool next(so_json *j, char last) {
    const char *p = space(j->at, j->end);
    bool fresh = j->fresh;
    j->fresh = false;
    if (p < j->end && *p == last && j->depth) { j->depth--; j->at = p + 1; return false; }
    if (!fresh) {
        if (p == j->end || *p != ',') { fail(j); return false; }
        p = space(p + 1, j->end);
    }
    j->at = p;
    if (p == j->end) { fail(j); return false; }
    return true;
}

bool so_json_item(so_json *j) { return next(j, ']'); }

bool so_json_key(so_json *j, so_str *key) {
    *key = SO_STR("");
    if (!next(j, '}')) return false;
    bool odd;
    const char *from = j->at + 1, *to = *j->at == '"' ? text_end(from, j->end, &odd) : NULL, *p = to ? space(to + 1, j->end) : NULL;
    if (!p || p == j->end || *p != ':' || (u64)(to - from) > UINT32_MAX) { fail(j); return false; }
    *key = (so_str){ from, (u32)(to - from) };
    j->at = p + 1;
    return true;
}

void so_json_skip(so_json *j) {
    const char *p = j->at, *const end = j->end;
    u64 objects = 0; // one bit for each open bracket: 1 if it is {
    u32 depth = 0, most = DEEPEST - j->depth;
    bool odd;
value:
    p = space(p, end);
    if (p == end) goto bad;
    if (*p == '"') {
        if (!(p = text_end(p + 1, end, &odd))) goto bad;
        p++;
    } else if (*p == '{' || *p == '[') {
        if (depth == most) goto bad;
        bool object = *p == '{';
        depth++;
        objects = objects << 1 | object;
        p = space(p + 1, end);
        if (p == end) goto bad;
        if (*p != (object ? '}' : ']')) { if (object) goto key; goto value; }
    } else if (!(p = *p == '-' || digit(p, end) ? number_end(p, end, NULL, NULL) : word_end(p, end))) goto bad;
    while (depth) {
        p = space(p, end);
        if (p == end) goto bad;
        if (*p == ',') { p++; if (objects & 1) goto key; goto value; }
        if (*p != (objects & 1 ? '}' : ']')) goto bad;
        p++;
        depth--;
        objects >>= 1;
    }
    j->at = p;
    return;
key:
    p = space(p, end);
    if (p == end || *p != '"' || !(p = text_end(p + 1, end, &odd))) goto bad;
    p = space(p + 1, end);
    if (p < end && *p == ':') { p++; goto value; }
bad:
    fail(j);
}

static void read_number(so_json *j, double *value, i64 *whole) {
    so_json_type type = so_json_peek(j);
    if (type == SO_JSON_NUMBER) {
        const char *p = number_end(j->at, j->end, value, whole);
        if (p) j->at = p; else fail(j);
        return;
    }
    const char *from = j->at;
    so_json_skip(j);
    if (type != SO_JSON_STRING || j->bad) return;
    double d;
    i64 n;
    if (number_end(from + 1, j->at - 1, &d, &n) == j->at - 1) { if (value) *value = d; if (whole) *whole = n; }
}

double so_json_number(so_json *j) { double d = 0; read_number(j, &d, NULL); return d; }
i64 so_json_int(so_json *j) { i64 n = 0; read_number(j, NULL, &n); return n; }

bool so_json_bool(so_json *j) {
    bool yes = so_json_peek(j) == SO_JSON_BOOL && *j->at == 't';
    so_json_skip(j);
    return yes && !j->bad;
}

static so_str open_text(const char *p, const char *end, char *room, size_t size) {
    size_t used = 0;
    while (p < end) {
        u32 c;
        if (*p != '\\') c = so_utf8_next(&p, end);
        else if (p[1] == 'u') {
            c = (u32)hex4(p + 2, end);
            p += 6;
            if (c >= 0xd800 && c < 0xdc00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') { // the second half of the character
                i32 low = hex4(p + 2, end);
                if (low >= 0xdc00 && low < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + ((u32)low - 0xdc00); p += 6; }
            }
        } else {
            static const char from[] = "bfnrt", to[] = "\b\f\n\r\t";
            const char *at = strchr(from, p[1]);
            c = (u8)(at ? to[at - from] : p[1]);
            p += 2;
        }
        char u[4];
        u32 n = so_utf8_put(u, c ? c : 0xfffd);
        if (size - used < n) break;
        memcpy(room + used, u, n);
        used += n;
    }
    return (so_str){ room, (u32)used };
}

static bool good_utf8(const char *p, const char *end) {
    while (p < end) {
        if (end - p >= 8 && !(so_l64(p) & ALL(0x80))) { p += 8; continue; }
        const char *from = p;
        if (so_utf8_next(&p, end) == 0xfffd && p - from == 1) return false;
    }
    return true;
}

so_str so_json_string(so_json *j, char *room, size_t size) {
    so_json_type type = so_json_peek(j);
    const char *from = j->at, *to;
    bool odd = false;
    if (type != SO_JSON_STRING) {
        so_json_skip(j);
        return type != SO_JSON_NUMBER || j->bad ? SO_STR("") : (so_str){ from, (u32)SO_MIN(j->at - from, 4096) };
    }
    if (!(to = text_end(++from, j->end, &odd)) || (u64)(to - from) > UINT32_MAX) { fail(j); return SO_STR(""); }
    j->at = to + 1;
    if (odd && (memchr(from, '\\', (size_t)(to - from)) || !good_utf8(from, to))) return open_text(from, to, room, SO_MIN(size, (size_t)UINT32_MAX));
    return (so_str){ from, (u32)(to - from) };
}

bool so_json_done(so_json *j) { return so_json_peek(j) == SO_JSON_END && !j->bad && !j->depth; }

// ---- Rows ----
#define MOST_KEPT (4u << 20)

static bool keep(char **to, u32 *used, u32 *room, const char *from, const char *end) {
    size_t n = (size_t)(end - from);
    if (!n) return true;
    if (n > MOST_KEPT - *used || !so_reserve(to, room, (u64)*used + n)) return false;
    memcpy(*to + *used, from, n);
    *used += (u32)n;
    return true;
}

// Returns the name if the text before a [ ends with "name": for one of the wanted names.
static so_str name_before(const so_json_rows *r) {
    const char *p = r->rest, *end = p + r->rest_size;
    #define BACK while (end > p && (u8)end[-1] <= ' ') end--;
    BACK if (end == p || *--end != ':') return SO_STR("");
    BACK if (end == p || *--end != '"') return SO_STR("");
    #undef BACK
    for (const char *name = r->names; *name; name += strlen(name) + 1) {
        size_t n = strlen(name);
        const char *quote = (size_t)(end - p) > n ? end - n - 1 : p; // with a \ before it, the quote is inside a longer name
        if (*quote == '"' && !memcmp(quote + 1, name, n) && (quote == p || quote[-1] != '\\')) return (so_str){ name, (u32)n };
    }
    return SO_STR("");
}

// Passes on an entry. from..to is its last part; earlier parts are in r->row.
static bool give(so_json_rows *r, const char *from, const char *to, bool last) {
    if (r->row_size) {
        if (!keep(&r->row, &r->row_size, &r->row_room, from, to)) return false;
        from = r->row;
        to = from + r->row_size;
        r->row_size = 0;
    }
    from = space(from, to);
    bool first = r->first;
    r->first = false;
    if (from == to) return last && first; // [] is right, [1,] and [,1] are not
    so_json j = so_json_open(from, (size_t)(to - from));
    r->each(r->user, r->name, &j);
    return true;
}

bool so_json_feed(so_json_rows *r, const void *bytes, size_t size) {
    const char *p = bytes, *const end = p + size, *from = p; // from: the start of what is not kept or passed on yet
    while (p < end && !r->bad) {
        if (r->text) {
            if (r->escape) { r->escape = false; p++; continue; }
            while (end - p >= 8) {
                u64 x = so_l64(p), stop = ZERO_IN(x ^ ALL('"')) | ZERO_IN(x ^ ALL('\\'));
                if (stop) { p += __builtin_ctzll(stop) >> 3; break; }
                p += 8;
            }
            while (p < end && *p != '"' && *p != '\\') p++;
            if (p == end) break;
            r->text = *p != '"';
            r->escape = r->text;
            p++;
            continue;
        }
        char c = *p++;
        if (c == '"') r->text = true;
        else if (c == '{' || c == '[') {
            r->depth++;
            if (c == '{' || r->inside) continue;
            if (!keep(&r->rest, &r->rest_size, &r->rest_room, from, p - 1)) r->bad = true;
            from = p - 1;
            so_str name = r->bad ? SO_STR("") : name_before(r);
            if (!name.size) continue;
            r->name = name;
            r->inside = r->depth;
            r->first = true;
            if (!keep(&r->rest, &r->rest_size, &r->rest_room, from, p)) r->bad = true;
            from = p;
        } else if (r->inside == r->depth && r->inside && (c == ',' || c == ']' || c == '}')) {
            if (!give(r, from, p - 1, c != ',')) r->bad = true;
            from = p;
            if (c != ',') { from--; r->inside = 0; r->depth--; }
        } else if ((c == '}' || c == ']') && r->depth) r->depth--;
    }
    if (!r->bad && !(r->inside ? keep(&r->row, &r->row_size, &r->row_room, from, end) : keep(&r->rest, &r->rest_size, &r->rest_room, from, end))) r->bad = true;
    return !r->bad;
}

void so_json_rows_free(so_json_rows *r) {
    so_free(r->rest);
    so_free(r->row);
    r->rest = r->row = NULL;
    r->rest_size = r->rest_room = r->row_size = r->row_room = 0;
}
