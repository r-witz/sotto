// HTTP requests through the host, the text helpers they need, and a JSON reader. Answers come in order on the thread
// that calls so_net_turn: the core thread, or the one of sotto_pump.
// Every function may be called from any thread. The host must not follow redirects: that is done here, so that a token
// never reaches another server.
#ifndef SO_NET_H
#define SO_NET_H
#include "base.h"
#include "../include/sotto.h"

typedef struct so_net so_net;
so_net *so_net_new(const sotto_host *host, void (*wake)(void *user), void *user); // wake: called when so_net_turn has something to do
void so_net_free(so_net *n);
typedef struct so_answer {
    // Also set from the status: 401 SOTTO_SIGN_IN, 403 SOTTO_NOT_ALLOWED, 404 SOTTO_NOT_FOUND, 429 and 502 or higher
    // SOTTO_NO_CONNECTION, any other failure SOTTO_SERVER.
    i32 problem;
    i32 status;                                 // 0: no answer came
    const char *body;
    size_t size;
    const char *const *headers;                 // never NULL
    const char *url;                            // where it came from, after redirects
} so_answer;
typedef void (*so_answered)(void *user, const so_answer *a);
// For small answers (metadata). Tries again up to twice, waiting longer each time, when the connection fails or the
// server says 429, 502, 503 or 504. Returns the id of the request, 0 when out of memory.
u64 so_net_get(so_net *n, const char *url, const char *const *headers, so_answered done, void *user);
// Gets large answers (music, pictures) piece by piece. Returning false stops the request, and done then gets SOTTO_OK.
// Only called for a successful status. Until its first call the request is tried again as above.
typedef bool (*so_part)(void *user, i32 status, const char *const *headers, const void *bytes, size_t size);
// A request with all options. Only url and done are needed; everything else may be 0.
typedef struct so_ask {
    const char *method, *url;
    const char *const *headers;
    const void *body;
    size_t size;
    bool background;
    // part is called inside so_net_body, on the thread of the host, and nothing is copied or queued. It must not call
    // so_net_*.
    bool direct;
    bool again;                                 // the request may be sent twice without harm
    bool once;                                  // never tried again
    u32 patience;                               // ms without any data until the request has failed; 0: a minute
    so_part part;
    so_answered done;
    void *user;
} so_ask;
u64 so_net_ask(so_net *n, const so_ask *ask);
u64 so_net_later(so_net *n, u32 ms, void (*run)(void *user), void *user);     // calls run on the thread of so_net_turn. so_net_cancel stops it
// When this returns, neither part nor done is running, and neither is called again. Only a cancel from inside such a
// call returns before that call has ended.
void so_net_cancel(so_net *n, u64 id);
i32 so_net_turn(so_net *n);                     // makes the calls that are due; returns the ms until the next thing to do, -1: nothing
// Uses sotto_host.http_now; SOTTO_NOT_SUPPORTED if the host has none.
i64 so_net_now(so_net *n, const char *url, const char *const *headers, void *buffer, size_t size);
bool so_net_can_now(const so_net *n);            // does the host have http_now?
void so_net_head(so_net *n, u64 id, i32 status, const char *const *headers); // these three are sotto_http_head, _body and _done
void so_net_body(so_net *n, u64 id, const void *bytes, size_t size);
void so_net_done(so_net *n, u64 id, i32 problem);
const char *so_header(const char *const *headers, const char *name); // "" when there is no such header
// Does this answer come from a music server? A 404 may also come from a proxy whose server is stopped.
bool so_from_server(const so_answer *a);

// Passwords and tokens must not stay in memory after it was freed. so_forget clears a block and then calls so_free; p
// may be NULL. net.c does this with the body, the headers and the address of every request, with the answers that it
// keeps, and with the old block of an so_line that grew.
// This does not cover the host: curl copies the body and builds the headers in buffers of its own, and frees both
// without clearing them. Other hosts may do the same.
static inline void so_clear(void *p, size_t size) { // the assembler line keeps the compiler from leaving out the memset
    if (size) memset(p, 0, size);
    __asm__ volatile("" : : "r"(p) : "memory");
}
void so_forget(void *p, size_t size);
static inline void so_forget_text(char *text) { so_forget(text, text ? strlen(text) : 0); }
#if defined(SO_TEST)
extern void (*so_test_forget)(const char *bytes, size_t size, bool cleared); // called before and after it is cleared
#endif

// Builds a text piece by piece. If memory runs out, bad is set and stays set, and so_line_take returns NULL.
typedef struct so_line { char *at; u32 size, room; bool bad; } so_line;
void so_line_add(so_line *l, const char *text);
void so_line_str(so_line *l, so_str text);
void so_line_int(so_line *l, i64 number);
void so_line_url(so_line *l, so_str text);      // encoded as part of an address: %20
void so_line_json(so_line *l, so_str text);     // in quotes, with escapes
char *so_line_take(so_line *l);                 // the text with a zero at its end, to be freed with so_free; the line is empty again
// Resolves a link in an answer that came from base. NULL: not an address, or no memory.
char *so_url_join(const char *base, const char *to);
void so_md5(const void *bytes, size_t size, char hex[33]);

// A host for desktops: WinHTTP on Windows, elsewhere the libcurl of the system, loaded when it is needed. NULL: there is no
// libcurl, or it is older than 7.68.
typedef struct so_curl so_curl;
so_curl *so_curl_new(void);
void so_curl_host(so_curl *c, sotto_host *out); // sets user, http and http_cancel
void so_curl_answers(so_curl *c, so_net *n);    // before the first request
void so_curl_free(so_curl *c);                  // after so_net_free

// A JSON reader that walks through the text once, without building a tree. It never reads outside the input, allows a
// depth of 64, and checks numbers and escapes.
// Servers differ in the types they use. A value of another type than the one asked for is skipped and gives 0, false or
// "". But a number in a string is read as that number, and a number can be read as a string. If the input is not JSON,
// bad becomes true, and from then on every call returns at once.
typedef struct so_json { const char *at, *end; bool bad, fresh; u32 depth; } so_json;
so_json so_json_open(const void *bytes, size_t size);
typedef enum { SO_JSON_END, SO_JSON_NULL, SO_JSON_BOOL, SO_JSON_NUMBER, SO_JSON_STRING, SO_JSON_ARRAY, SO_JSON_OBJECT } so_json_type;
so_json_type so_json_peek(so_json *j);
// Enters an array; then: while (so_json_item(j)) read or skip one value. false: not an array, and it was skipped.
bool so_json_array(so_json *j);
bool so_json_item(so_json *j);
// Enters an object; then: while (so_json_key(j, &key)) read or skip one value. false: not an object, and it was
// skipped.
bool so_json_object(so_json *j);
bool so_json_key(so_json *j, so_str *key);      // the key as written: escapes are not decoded, as the keys we look for have none
double so_json_number(so_json *j); i64 so_json_int(so_json *j); bool so_json_bool(so_json *j);
// Returns a part of the input, or a decoded copy in room if the string has escapes or broken UTF-8. The copy is cut at
// size, between two characters. Always valid UTF-8 without a zero.
so_str so_json_string(so_json *j, char *room, size_t size);
void so_json_skip(so_json *j);
bool so_json_done(so_json *j);                  // all of the input was read, and it was valid

// Reads long answers while they come in, in pieces of any size. Each entry of the arrays with one of the given names is
// passed on as soon as it is complete. Only the rest of the answer is kept, with those arrays empty. An array inside an
// entry belongs to that entry.
typedef void (*so_json_row)(void *user, so_str array, so_json *row);
typedef struct so_json_rows {
    const char *names;                          // "song\0album\0": each name ends with a zero, and one more follows at the end
    so_json_row each;
    void *user;
    char *rest, *row;
    u32 rest_size, rest_room, row_size, row_room, depth, inside; // inside: the depth of the array whose entries are being passed on, or 0
    so_str name;
    bool text, escape, first, bad;
} so_json_rows;
bool so_json_feed(so_json_rows *r, const void *bytes, size_t size); // false: no memory, or an entry or the rest is over 4 MB
void so_json_rows_free(so_json_rows *r);        // read r->rest first
#endif
