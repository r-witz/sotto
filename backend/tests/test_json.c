// Tests the JSON reader: valid and invalid texts, numbers and strings at their limits, and inputs for the fuzzer, which
// does the checking (fuzz/fuzz_json.c).
#include "../fuzz/fuzz_json.c"
#include "inputs.h"

static void any(const u8 *bytes, size_t size) { LLVMFuzzerTestOneInput(bytes, size); }
static bool right(const char *text) { so_json j = so_json_open(text, strlen(text)); so_json_skip(&j); return so_json_done(&j); }

static u8 sample[4000];
static size_t sample_size;
static void damaged(const u8 *chance, size_t size) { // a valid text with some wrong bytes, and cut off
    u8 text[sizeof sample];
    if (size < 2) { any(chance, size); return; }
    memcpy(text, sample, sample_size);
    for (size_t i = 0; i + 2 < size; i += 3)
        text[(size_t)(chance[i] << 8 | chance[i + 1]) % sample_size] = "{}[],:\"\\u0eE+-.tfn \x01\xc3\xff"[chance[i + 2] % 23];
    any(text, sample_size);
    any(text, (size_t)(chance[0] << 8 | chance[1]) % sample_size);
}

static void count_row(void *user, so_str array, so_json *j) { (void)array; so_json_skip(j); CHECK(so_json_done(j)); ++*(u32 *)user; }
static void no_row(void *user, so_str array, so_json *j) { (void)user; (void)array; (void)j; }
int main(void) {
    static const char *const good[] = { "0", "-0", "1.5e-3", "1E+2", "\"\"", "\"\\u00e4\\ud83d\\ude00\\/\"", "[]", " [ 1 , 2 ] ", "{}", "{\"\":{}}", "null",
        "true", "false", "\t\r\n1\t\r\n", "[1e999]", "\"\\ud800\"", "\"\x7f\"" };
    static const char *const bad[] = { "", " ", "01", "-", "+1", "1.", ".5", "1e", "0x1", "[1,]", "[,1]", "[1 2]", "{1:2}", "{\"a\"}", "{\"a\":}",
        "{\"a\":1,}", "{,}", "\"", "\"\\x\"", "\"\\u12\"", "\"\n\"", "nul", "True", "f", "fals", "fxxxx", "falsy", "txxx", "nuts",
        "NaN", "[", "]", "[}", "1 2", "'a'", "//\n1" };
    for (u32 i = 0; i < SO_LEN(good); i++) CHECK(right(good[i]), "%s", good[i]);
    for (u32 i = 0; i < SO_LEN(bad); i++) CHECK(!right(bad[i]), "%s", bad[i]);

    static const struct { const char *text; i64 whole; double number; } numbers[] = {
        { "0", 0, 0 }, { "-1", -1, -1 }, { "9007199254740993", 9007199254740993, 9007199254740992 },
            { "9223372036854775807", INT64_MAX, 9223372036854775807.0 },
        { "1e30", INT64_MAX, 1e30 }, { "-1e30", -INT64_MAX, -1e30 }, { "99999999999999999999", INT64_MAX, 1e20 }, { "2.9", 2, 2.9 }, { "-2.9", -2, -2.9 },
            { "\"12\"", 12, 12 }, { "0.1", 0, 0.1 }, { "123.456e2", 12345, 12345.6 },
    };
    for (u32 i = 0; i < SO_LEN(numbers); i++) {
        so_json j = so_json_open(numbers[i].text, strlen(numbers[i].text)), k = j;
        i64 n = so_json_int(&j);
        double d = so_json_number(&k);
        CHECK(n == numbers[i].whole && fabs(d - numbers[i].number) <= fabs(numbers[i].number) * 1e-15, "%s: %lld, %.17g", numbers[i].text, (long long)n, d);
    }

    static const char texts[] = "[\"abc\\u00e4def\",\"abcdef\xc3\xa4\"]";
    char room[8];
    so_json j = so_json_open(texts, sizeof texts - 1);
    CHECK(so_json_array(&j) && so_json_item(&j));
    so_str s = so_json_string(&j, room, sizeof room);
    CHECK(s.size <= sizeof room && s.size >= 5 && !memcmp(s.at, "abc\xc3\xa4", 5), "%u", s.size);

    static const struct { const char *text, *as; bool there; } strings[] = { { "\"\xef\xbf\xbd\"", "\xef\xbf\xbd", true }, { "\"abc\"", "abc", true },
        { "\"a\xff" "b\"", "a\xef\xbf\xbd" "b", false }, { "\"\xc3\"", "\xef\xbf\xbd", false }, { "\"\\n\"", "\n", false },
        { "\"\\ud83d\\ude00\"", "\xf0\x9f\x98\x80", false },
        { "\"\\u0039\\u00AF\\u00af\"", "9\xc2\xaf\xc2\xaf", false }, { "\"\\ud83d\\u0041\"", "\xef\xbf\xbd" "A", false },
        { "\"\\ud83d\\ue000\"", "\xef\xbf\xbd\xee\x80\x80", false }, { "\"\\t2345678\"", "\t2345678", false }, { "\"\\t234567\xc3\xa4\"", "\t234567", false },
        { "\"\\ud83dx\"", "\xef\xbf\xbdx", false }, { "\"\\ude00\"", "\xef\xbf\xbd", false } };
    for (u32 i = 0; i < SO_LEN(strings); i++) { // strings read in place: nothing is copied
        j = so_json_open(strings[i].text, strlen(strings[i].text));
        s = so_json_string(&j, room, sizeof room);
        CHECK(so_str_same(s, so_str_of(strings[i].as)) && (s.at == strings[i].text + 1) == strings[i].there, "%.*s", (int)s.size, s.at);
    }
    // A value of another type than the requested one is skipped, and what follows can still be read.
    static const char types[] = "[{\"a\":[1]},[2],\"x\",true,7]";
    j = so_json_open(types, sizeof types - 1);
    CHECK(so_json_array(&j) && so_json_item(&j) && !so_json_array(&j) && so_json_item(&j) && !so_json_object(&j) && so_json_item(&j) && !so_json_bool(&j));
    CHECK(so_json_item(&j) && so_json_bool(&j) && so_json_item(&j) && so_json_int(&j) == 7 && !so_json_item(&j) && so_json_done(&j));
    j = so_json_open("tru", 3);
    CHECK(!so_json_bool(&j) && j.bad);
    // List entries as they arrive, in pieces of every size.
    static const struct { const char *text; u32 rows; bool good; } lists[] = {
        { "{\"x\":[]}", 0, true }, { "{\"x\":[ ]}", 0, true }, { "{\"x\":[1]}", 1, true },
        { "{\"x\":[1,2]}", 2, true }, { "{\"x\":[1,]}", 1, false }, { "{\"x\":[,1]}", 0, false }, { "{\"x\":[,]}", 0, false }, { "{\"x\":[1,,2]}", 1, false },
        { "{\"y\":[1,],\"x\":[\"],\",[3,4],{\"x\":[5]}]}", 3, true } };
    for (u32 i = 0; i < SO_LEN(lists); i++) for (size_t size = strlen(lists[i].text), pace = 1; pace <= size; pace++) {
        u32 n = 0;
        so_json_rows r = { .names = "x\0", .each = count_row, .user = &n };
        bool fine = true;
        for (size_t at = 0; fine && at < size; at += pace) fine = so_json_feed(&r, lists[i].text + at, SO_MIN(size - at, pace));
        CHECK(fine == lists[i].good && n == lists[i].rows, "%s in pieces of %zu: %d, %u", lists[i].text, pace, fine, n);
        so_json_rows_free(&r);
    }
    // What stands outside the entries is kept, but only up to a limit.
    so_json_rows rows = { .names = "x\0", .each = no_row };
    static char much[1 << 20];
    memset(much, ' ', sizeof much);
    CHECK(so_json_feed(&rows, "{\"a\":\"", 6));
    u32 taken = 0;
    while (taken < 9 && so_json_feed(&rows, much, sizeof much)) taken++;
    CHECK(taken == 3, "%u MB", taken);
    so_json_rows_free(&rows);

    char deep[400];
    for (u32 most = 0; most < 2; most++) { // 0: the deepest nesting that is accepted; 1: one level more
        u32 n = 64 + most;
        memset(deep, '[', n); memset(deep + n, ']', n); deep[2 * n] = 0;
        CHECK(right(deep) == !most, "%u deep", n);
        j = so_json_open(deep, 2 * n);
        for (u32 i = 0; i < 10; i++) CHECK(so_json_array(&j) && so_json_item(&j));
        so_json_skip(&j);
        CHECK(j.bad == (most == 1));
        j = so_json_open(deep, 2 * n);
        u32 in = 0;
        while (so_json_array(&j)) { in++; if (!so_json_item(&j)) break; }
        CHECK(in == 64 && j.bad == (most == 1), "%u", in);
    }
    memset(deep, '[', 200); memset(deep + 200, ']', 199); deep[399] = 0;
    CHECK(!right(deep), "deeper than we go");

    sample_size = (size_t)snprintf((char *)sample, sizeof sample, "{\"x\":{\"a\":[1,{\"k\":\"v\\u00e4\"},[true,null]],\"song\":[");
    for (u32 i = 0; i < 20; i++) sample_size += (size_t)snprintf((char *)sample + sample_size, sizeof sample - sample_size,
        "%s{\"id\":\"t%u\",\"title\":\"A \\\"b\\\" \xc3\xa4\",\"n\":%u.5e1,\"l\":[],\"o\":{}}", i ? "," : "", i, i);
    sample_size += (size_t)snprintf((char *)sample + sample_size, sizeof sample - sample_size, "]}}");
    CHECK(right((const char *)sample));
    any(sample, sample_size);
    every_input("json", 4000, 24, damaged);
    every_input("json", 0, 0, any);
    return test_end("json");
}
