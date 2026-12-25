// Any bytes through the JSON reader. Walking, skipping and reading in pieces must agree on what is valid and what it
// contains. With -DRIVAL=1 and yyjson.c it is also compared with yyjson, value by value.
#include "../src/net.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#if defined(RIVAL)
#include "yyjson.h"
#else
typedef void yyjson_val;
#endif
#define MUST(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

static void check_text(so_str s) {
    const char *p = s.at, *end = p + s.size;
    while (p < end) { MUST(*p); const char *from = p; if (so_utf8_next(&p, end) == 0xfffd) MUST(p - from == 3); }
}

// v: what yyjson read there, or NULL.
static void same(so_json *j, yyjson_val *v) {
    char room[64];
    so_str key;
    so_json_type type = so_json_peek(j);
#if defined(RIVAL)
    if (v) MUST(type == (yyjson_is_null(v) ? SO_JSON_NULL : yyjson_is_bool(v) ? SO_JSON_BOOL : yyjson_is_num(v) ? SO_JSON_NUMBER : yyjson_is_str(v) ?
        SO_JSON_STRING :
        yyjson_is_arr(v) ? SO_JSON_ARRAY : SO_JSON_OBJECT));
#endif
    (void)v;
    if (type == SO_JSON_NULL || type == SO_JSON_END) so_json_skip(j);
    else if (type == SO_JSON_BOOL) {
        bool b = so_json_bool(j);
        (void)b;
#if defined(RIVAL)
        if (v) MUST(yyjson_get_bool(v) == b);
#endif
    } else if (type == SO_JSON_NUMBER) {
        so_json again = *j, text = *j;
        double d = so_json_number(j);
        i64 n = so_json_int(&again);
        so_str s = so_json_string(&text, room, sizeof room);
        MUST(j->bad || (j->at == again.at && j->at == text.at && s.size));
        (void)d; (void)n;
#if defined(RIVAL)
        if (v) {
            double e = yyjson_get_num(v);
            MUST(d == e || fabs(d - e) <= fabs(e) * 1e-14 || fabs(e) < 1e-290 || fabs(e) > 1e300);
            if (yyjson_is_sint(v)) MUST(n == yyjson_get_sint(v) || fabs(e) > 1e17);
        }
#endif
    } else if (type == SO_JSON_STRING) {
        so_json again = *j;
        size_t left = (size_t)(j->end - j->at) * 3 + 4;
        char *large = malloc(left);
        so_str a = so_json_string(j, large, left), b = so_json_string(&again, room, sizeof room);
        check_text(a); check_text(b);
        MUST(j->bad == again.bad && j->at == again.at && b.size <= a.size && (!b.size || !memcmp(a.at, b.at, b.size)));
#if defined(RIVAL)
        if (v && !memchr(yyjson_get_str(v), 0, yyjson_get_len(v))) MUST(yyjson_get_len(v) == a.size && !memcmp(yyjson_get_str(v), a.at, a.size));
#endif
        free(large);
    } else if (type == SO_JSON_ARRAY) {
        size_t n = 0;
        MUST(so_json_array(j) || j->bad);
#if defined(RIVAL)
        yyjson_arr_iter it = { 0 };
        if (v) yyjson_arr_iter_init(v, &it);
        while (so_json_item(j)) { yyjson_val *e = v ? yyjson_arr_iter_next(&it) : NULL; MUST(!v || e); same(j, e); n++; }
        if (v) MUST(yyjson_arr_size(v) == n);
#else
        while (so_json_item(j)) same(j, NULL);
        (void)n;
#endif
    } else if (type == SO_JSON_OBJECT) {
        MUST(so_json_object(j) || j->bad);
#if defined(RIVAL)
        yyjson_obj_iter it = { 0 };
        if (v) yyjson_obj_iter_init(v, &it);
        while (so_json_key(j, &key)) { yyjson_val *k = v ? yyjson_obj_iter_next(&it) : NULL; MUST(!v || k); same(j, k ? yyjson_obj_iter_get_val(k) : NULL); }
        if (v) MUST(!yyjson_obj_iter_has_next(&it));
#else
        while (so_json_key(j, &key)) same(j, NULL);
#endif
    }
}

typedef struct seen { u64 hash; u32 rows; bool bad; } seen;
static void row(void *user, so_str array, so_json *j) {
    seen *s = user;
    const char *from = j->at;
    so_json_skip(j);
    if (!so_json_done(j)) s->bad = true;
    s->hash = so_hash(from, (size_t)(j->end - from), s->hash + array.size);
    s->rows++;
}

// The same rows, found by walking through everything.
static void rows_of(so_json *j, const u8 *bytes, size_t size, seen *s) {
    so_json_type type = so_json_peek(j);
    so_str key;
    if (type == SO_JSON_ARRAY && so_json_array(j)) while (so_json_item(j)) rows_of(j, bytes, size, s);
    else if (type == SO_JSON_OBJECT && so_json_object(j)) while (so_json_key(j, &key)) {
        bool plain = (uintptr_t)key.at - (uintptr_t)bytes < size; // contains no backslash
        bool wanted = plain && (so_str_same(key, SO_STR("a")) || so_str_same(key, SO_STR("song"))) && so_json_peek(j) == SO_JSON_ARRAY;
        if (!wanted) { rows_of(j, bytes, size, s); continue; }
        so_json_array(j);
        while (so_json_item(j)) {
            so_json_peek(j); // skips the space before it
            const char *from = j->at, *to;
            so_json_skip(j);
            for (to = j->at; *to != ',' && *to != ']'; to++) {}
            s->hash = so_hash(from, (size_t)(to - from), s->hash + key.size);
            s->rows++;
        }
    }
    else so_json_skip(j);
}

static seen in_pieces(const u8 *bytes, size_t size, size_t pace) {
    seen s = { 0 };
    so_json_rows r = { .names = "a\0song\0", .each = row, .user = &s };
    size_t at = 0;
    while (at < size && so_json_feed(&r, bytes + at, SO_MIN(size - at, pace))) { at += SO_MIN(size - at, pace); if (pace < 20) pace = pace * 7 % 19 + 1; }
    so_json j = so_json_open(r.rest, r.rest_size);
    so_json_skip(&j);
    if (at < size || r.inside || !so_json_done(&j)) s.bad = true;
    so_json_rows_free(&r);
    return s;
}

#if defined(RIVAL)
static u32 deepest(const u8 *bytes, size_t size) {
    u32 depth = 0, most = 0;
    bool text = false;
    for (size_t i = 0; i < size; i++) {
        u8 c = bytes[i];
        if (text) { if (c == '\\') i++; else if (c == '"') text = false; }
        else if (c == '"') text = true;
        else if (c == '[' || c == '{') most = SO_MAX(most, ++depth);
        else if (c == ']' || c == '}') depth--;
    }
    return most;
}
#endif

int LLVMFuzzerTestOneInput(const uint8_t *bytes, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *bytes, size_t size) {
    so_json j = so_json_open(bytes, size);
    so_json_skip(&j);
    bool right = so_json_done(&j);
    yyjson_val *root = NULL;
#if defined(RIVAL)
    yyjson_read_err err = { 0 };
    yyjson_doc *loose = size ? yyjson_read_opts((char *)(uintptr_t)bytes, size, YYJSON_READ_ALLOW_INVALID_UNICODE, NULL, &err) : NULL;
    yyjson_doc *strict = size ? yyjson_read((const char *)bytes, size, 0) : NULL;
    // so_json accepts half a surrogate pair as U+FFFD, and a number that is too large as infinity.
    if (right) MUST(loose || strstr(err.msg, "surrogate") || strstr(err.msg, "inf"));
    if (strict && !right) MUST(deepest(bytes, size) > 64);
    if (strict && right) root = yyjson_doc_get_root(strict);
#endif
    j = so_json_open(bytes, size);
    same(&j, root);
    MUST(so_json_done(&j) == right);
#if defined(RIVAL)
    yyjson_doc_free(loose);
    yyjson_doc_free(strict);
#endif
    seen whole = in_pieces(bytes, size, SIZE_MAX), pieces = in_pieces(bytes, size, 1 + (size ? bytes[size - 1] % 18 : 0));
    MUST(whole.bad == pieces.bad);
    if (!whole.bad) MUST(whole.hash == pieces.hash && whole.rows == pieces.rows);
    if (!right || size >= 4000000) return 0;
    seen walked = { 0 };
    j = so_json_open(bytes, size);
    rows_of(&j, bytes, size, &walked);
    MUST(!whole.bad && walked.hash == whole.hash && walked.rows == whole.rows);
    return 0;
}
