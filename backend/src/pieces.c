// Manifests of Tidal, see pieces.h. There are two kinds:
// - DASH, an XML text: a header and many pieces of about 4 seconds, all in MP4. While the size of such a file is unknown,
//   nobody can seek in it. So the frames of FLAC are taken out of the MP4, which gives a normal FLAC file. AAC is
//   small, so it is passed on at the end, when its size is known.
// - BTS, a JSON text with the address of one normal file.
#include "pieces.h"
#include "tags_in.h"
#include <stdio.h>
#include <stdlib.h>

#define MOST_PIECES 20000u

struct so_pieces {
    so_net *net;
    so_part part;
    so_answered done;
    void *user;
    bool background, flac;
    u64 request;
    char **url; u32 count, room, next; // the first is the header
    u64 length, scale;                 // the music lasts length / scale seconds; 0: unknown
    so_line whole;                     // what was collected, if it is not FLAC
};

static void free_pieces(so_pieces *p) {
    for (u32 i = 0; i < p->count; i++) so_forget_text(p->url[i]);
    so_free(p->url);
    so_free(so_line_take(&p->whole));
    so_free(p);
}
static void over(so_pieces *p, i32 problem, const so_answer *a) { // p is gone afterwards
    so_answered done = p->done;
    void *user = p->user;
    so_answer out = *a;
    out.problem = problem;
    // A link that has expired. The next try gets new ones. 429: this says nothing about the music server.
    if (p->next && problem && a->problem) { out.problem = SOTTO_NO_CONNECTION; out.status = 429; }
    free_pieces(p);
    done(user, &out);
}

// ---- The manifest ----
static const char *element(const char *at, const char *name) { // behind the name of the next element "<name"; NULL: none
    size_t n = strlen(name);
    while ((at = strstr(at, name))) { at += n; if (*at && strchr(" \t\r\n/>", *at)) return at; }
    return NULL;
}
static so_str attribute(const char *at, const char *name) {
    size_t n = strlen(name);
    for (; at && *at && *at != '>'; at++) {
        if (!strchr(" \t\r\n", *at) || strncmp(at + 1, name, n) || at[n + 1] != '=' || at[n + 2] != '"') continue;
        const char *from = at + n + 3, *end = strchr(from, '"');
        return end ? (so_str){ from, (u32)(end - from) } : SO_STR("");
    }
    return SO_STR("");
}
static u64 number(so_str t, u64 other) { return t.size && *t.at >= '0' && *t.at <= '9' ? strtoull(t.at, NULL, 10) : other; }

static bool add_url(so_pieces *p, so_str text, u64 piece) { // with the number of the piece in place of $Number$
    so_line l = { 0 };
    for (u32 i = 0; i < text.size; i++) {
        so_str left = { text.at + i, text.size - i };
        if (left.size >= 8 && !memcmp(left.at, "$Number$", 8)) { so_line_int(&l, (i64)piece); i += 7; }
        else if (left.size >= 5 && !memcmp(left.at, "&amp;", 5)) { so_line_add(&l, "&"); i += 4; }
        else so_line_str(&l, (so_str){ left.at, 1 });
    }
    char *url = so_line_take(&l);
    if (!url || !so_reserve(&p->url, &p->room, (u64)p->count + 1)) { so_forget_text(url); return false; }
    p->url[p->count++] = url;
    return true;
}

static i32 read_dash(so_pieces *p, const char *text) {
    const char *form = element(text, "<Representation"), *template = element(text, "<SegmentTemplate"), *end = strstr(text, "</SegmentTimeline");
    so_str first = attribute(template, "initialization"), media = attribute(template, "media");
    if (!first.size || !media.size || !end || !element(text, "<SegmentTimeline") || element(text, "<ContentProtection")) return SOTTO_NOT_SUPPORTED;
    p->flac = so_str_same(attribute(form, "codecs"), SO_STR("flac")) || so_str_same(attribute(element(text, "<AdaptationSet"), "codecs"), SO_STR("flac"));
    p->scale = number(attribute(template, "timescale"), 1);
    u64 piece = number(attribute(template, "startNumber"), 1);
    if (!add_url(p, first, 0)) return SOTTO_NO_MEMORY;
    for (const char *s = template; (s = element(s, "<S")) && s < end;) {
        u64 length = number(attribute(s, "d"), 0), times = number(attribute(s, "r"), 0) + 1;
        if (times > MOST_PIECES - p->count || length > 1ull << 40) return SOTTO_SERVER;
        p->length += length * times;
        while (times--) if (!add_url(p, media, piece++)) return SOTTO_NO_MEMORY;
    }
    return p->count > 1 ? SOTTO_OK : SOTTO_SERVER;
}

static i32 read_bts(so_pieces *p, const char *text) { // {"encryptionType": "NONE", "urls": ["https://..."]}
    so_json j = so_json_open(text, strlen(text));
    so_str key;
    char room[4096], how[32];
    bool plain = true;
    if (so_json_object(&j)) while (so_json_key(&j, &key)) {
        if (so_str_same(key, SO_STR("encryptionType"))) plain = so_str_same(so_json_string(&j, how, sizeof how), SO_STR("NONE"));
        else if (so_str_same(key, SO_STR("urls")) && so_json_array(&j)) while (so_json_item(&j)) {
            so_str url = so_json_string(&j, room, sizeof room);
            if (!p->count && url.size && !add_url(p, url, 0)) return SOTTO_NO_MEMORY;
        }
        else so_json_skip(&j);
    }
    return !plain ? SOTTO_NOT_SUPPORTED : p->count ? SOTTO_OK : SOTTO_SERVER;
}

static i32 read_manifest(so_pieces *p, const so_answer *a, bool *dash) { // {"data": {"manifestMimeType": "...", "manifest": "base64"}}
    so_json j = so_json_open(a->body, a->size);
    so_str key, type = SO_STR(""), manifest = SO_STR("");
    if (so_json_object(&j)) while (so_json_key(&j, &key)) {
        if (!so_str_same(key, SO_STR("data"))) { so_json_skip(&j); continue; }
        if (so_json_object(&j)) while (so_json_key(&j, &key)) {
            if (so_str_same(key, SO_STR("manifestMimeType"))) type = so_json_string(&j, NULL, 0);
            else if (so_str_same(key, SO_STR("manifest"))) manifest = so_json_string(&j, NULL, 0);
            else so_json_skip(&j);
        }
    }
    if (j.bad || !manifest.size) return SOTTO_SERVER;
    char *text = so_alloc((size_t)manifest.size + 1, 1);
    if (!text) return SOTTO_NO_MEMORY;
    memcpy(text, manifest.at, manifest.size);
    text[so_from_base64((u8 *)text, manifest.size)] = 0;
    *dash = so_str_same(type, SO_STR("application/dash+xml"));
    i32 r = *dash ? read_dash(p, text) : so_str_same(type, SO_STR("application/vnd.tidal.bts")) ? read_bts(p, text) : SOTTO_NOT_SUPPORTED;
    so_forget_text(text);
    for (u32 i = 0; !r && i < p->count; i++) if (strncmp(p->url[i], "https://", 8) && strncmp(p->url[i], "http://", 7)) r = SOTTO_SERVER;
    return r;
}

// ---- The pieces ----
// Without a length and in chunks, so that stream.c takes the end for the real end of the file.
static const char *const of_flac[] = { "Content-Type", "audio/flac", "Transfer-Encoding", "chunked", NULL };
static u32 big(const u8 *b) { return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3]; }

// Each of these two returns SOTTO_OK, a problem, or 1 when nobody wants more.
static i32 give_header(so_pieces *p, const u8 *b, size_t size) { // the box dfLa has all blocks that a FLAC file begins with, after 4 bytes
    size_t at = 4;
    while (at + 4 <= size && memcmp(b + at, "dfLa", 4)) at++;
    u32 box = at + 4 <= size ? big(b + at - 4) : 0;
    if (box < 8 + 4 + 4 + 34 || box > size - (at - 4) || (b[at + 8] & 127) || big(b + at + 8) << 8 != 34u << 8) return SOTTO_NOT_SUPPORTED;
    u32 n = box - 12;
    u8 *out = so_alloc(4 + (size_t)n, 1);
    if (!out) return SOTTO_NO_MEMORY;
    memcpy(out, "fLaC", 4);
    memcpy(out + 4, b + at + 8, n);
    u32 last = 4;
    for (u32 k = 4; k + 4 <= 4 + n; k += 4 + (big(out + k) & 0xffffff)) { out[k] &= 127; last = k; }
    out[last] |= 128;
    // STREAMINFO: rate (20 bits), channels (3), bits (5), and the number of samples (36), which a stream leaves at 0.
    u8 *info = out + 8 + 10;
    u64 rate = big(info) >> 12, samples = p->scale ? (u64)((double)p->length * (double)rate / (double)p->scale + 0.5) : 0;
    if (!(info[3] & 15) && !big(info + 4) && samples < 1ull << 36) {
        info[3] |= (u8)(samples >> 32);
        for (u32 i = 0; i < 4; i++) info[4 + i] = (u8)(samples >> (24 - 8 * i));
    }
    bool more = p->part(p->user, 200, of_flac, out, 4 + (size_t)n);
    so_free(out);
    return more ? SOTTO_OK : 1;
}
static i32 give_frames(so_pieces *p, const u8 *b, size_t size) { // what is in the boxes mdat
    bool any = false;
    for (size_t at = 0; at + 8 <= size;) {
        u64 box = big(b + at), head = 8;
        if (box == 1 && at + 16 <= size) { box = (u64)big(b + at + 8) << 32 | big(b + at + 12); head = 16; }
        if (!box) box = size - at;
        if (box < head || box > size - at) return SOTTO_SERVER;
        if (!memcmp(b + at + 4, "mdat", 4) && box > head) {
            any = true;
            if (!p->part(p->user, 200, of_flac, b + at + head, (size_t)(box - head))) return 1;
        }
        at += (size_t)box;
    }
    return any ? SOTTO_OK : SOTTO_SERVER;
}

static void next_piece(so_pieces *p, const so_answer *a);
static void on_piece(void *user, const so_answer *a) {
    so_pieces *p = user;
    p->request = 0;
    i32 r = a->problem;
    if (!r && !p->flac) { so_line_str(&p->whole, (so_str){ a->body, (u32)a->size }); r = p->whole.bad ? SOTTO_NO_MEMORY : SOTTO_OK; }
    else if (!r) r = p->next == 1 ? give_header(p, (const u8 *)a->body, a->size) : give_frames(p, (const u8 *)a->body, a->size);
    if (r) over(p, r == 1 ? SOTTO_OK : r, a); else next_piece(p, a);
}
static void next_piece(so_pieces *p, const so_answer *a) {
    if (p->next < p->count) {
        p->request = so_net_ask(p->net, &(so_ask){ .url = p->url[p->next++], .again = true, .background = p->background, .patience = 12000, .done = on_piece, .user = p });
        if (!p->request) over(p, SOTTO_NO_MEMORY, a);
        return;
    }
    if (p->whole.size) {
        char size[16];
        snprintf(size, sizeof size, "%u", p->whole.size);
        p->part(p->user, 200, (const char *const[]){ "Content-Type", "audio/mp4", "Content-Length", size, NULL }, p->whole.at, p->whole.size);
    }
    over(p, SOTTO_OK, a);
}

static bool on_file(void *user, i32 status, const char *const *headers, const void *bytes, size_t size) { // on the thread of the host
    so_pieces *p = user;
    const char *length = so_header(headers, "Content-Length");
    (void)status;
    return p->part(p->user, 200, *length ? (const char *const[]){ "Content-Type", "audio/mp4", "Content-Length", length, NULL } : of_flac, bytes, size);
}
static void on_file_done(void *user, const so_answer *a) { over(user, a->problem, a); }

static void on_manifest(void *user, const so_answer *a) {
    so_pieces *p = user;
    bool dash = false;
    p->request = 0;
    if (a->problem) {
        // 401 stands for a wrong key, and also for a track that Tidal does not let this account play.
        bool refused = a->problem == SOTTO_SIGN_IN && a->size && strstr(a->body, "Upstream API error");
        over(p, refused ? SOTTO_NOT_FOUND : a->problem, a);
        return;
    }
    i32 r = read_manifest(p, a, &dash);
    if (r) { over(p, r, a); return; }
    if (dash) { next_piece(p, a); return; }
    p->next = 1;
    p->request = so_net_ask(p->net, &(so_ask){ .url = p->url[0], .direct = true, .once = true, .background = p->background, .patience = 12000,
        .part = on_file, .done = on_file_done, .user = p });
    if (!p->request) over(p, SOTTO_NO_MEMORY, a);
}

so_pieces *so_pieces_ask(so_net *n, const char *url, const char *const *headers, bool background, so_part part, so_answered done, void *user) {
    so_pieces *p = so_alloc(1, sizeof *p);
    if (!p) return NULL;
    *p = (so_pieces){ .net = n, .part = part, .done = done, .user = user, .background = background };
    p->request = so_net_ask(n, &(so_ask){ .url = url, .headers = headers, .once = true, .background = background, .patience = 20000, .done = on_manifest, .user = p });
    if (p->request) return p;
    free_pieces(p);
    return NULL;
}
void so_pieces_cancel(so_pieces *p) {
    if (p->request) so_net_cancel(p->net, p->request);
    free_pieces(p);
}
