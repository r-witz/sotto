// An index in memory that finds things by the words in them. It knows nothing about tracks and albums, only documents
// with a number. One writer or many readers at a time; the caller does the locking.
#ifndef SO_SEARCH_H
#define SO_SEARCH_H
#include "base.h"

typedef struct so_index so_index;
#define SO_INDEX_FIELDS 3
so_index *so_index_new(void);
void so_index_free(so_index *x);
size_t so_index_bytes(const so_index *x);
// A document has up to three texts, which the index folds itself. The first counts most (a title), then the second (its
// artist), then the third (its album). weight, 0 to 255, says how much the listener likes it (plays, likes) and decides
// between equally good matches.
// doc is any number; small numbers without gaps are best.
bool so_index_put(so_index *x, u32 doc, const so_str field[SO_INDEX_FIELDS], u8 weight); // replaces the document with this number
void so_index_weight(so_index *x, u32 doc, u8 weight);
// Among equal scores and weights the smaller tie comes first. so_index_put resets it to 0, so call this afterwards.
void so_index_tie(so_index *x, u32 doc, u64 tie);
void so_index_remove(so_index *x, u32 doc);

typedef struct so_hit { u32 doc; float score; } so_hit;   // score is 0 to 1 and can be compared between indexes
// Finds the best documents for a query, best first, at most most. Equal scores are ordered by weight, tie, then number.
//
// Every word of the query must be in one of the texts. The last word may be cut short; so may the others, but that
// counts less. Small words (the, of, and) may be missing. A second attempt also accepts words with errors, matches
// inside words, and words written together. It runs when there are few results (fewer than 20, divided by the number of
// words typed) or when a word is only the beginning of a single other word. Its results rank below the better ones, so
// they do no harm. One error is forgiven in words of 4 letters or more (3 when the query has several words), two in
// words of 6 or more.
//
// Only the first 16 words of a query and the first 200 of a text count. A scratch belongs to one thread and is reused
// between calls.
typedef struct so_scratch so_scratch;
so_scratch *so_scratch_new(void);
void so_scratch_free(so_scratch *s);
u32 so_index_find(const so_index *x, so_scratch *scratch, so_str query, so_hit *out, u32 most);
// The same, but one word of the query may be missing. Only for queries of three words or more, not counting small ones.
// Meant for when nothing has all the words: no title, no name and no line of lyrics.
u32 so_index_find_less(const so_index *x, so_scratch *scratch, so_str query, so_hit *out, u32 most);
// Finds all matching documents, without score or order, and returns how many. Sets bit doc (bits[doc / 32] >> doc % 32
// & 1) for each match below docs; the caller has zeroed the bits. Returns 0 when out of memory.
// forgive also accepts errors, matches inside words, and words written together. Ask for it only when nothing was found
// without it: this function is for lists that are not ordered by score, where a row with an error would stand between
// exact ones. Whether a document matches depends only on its texts, the query and forgive, not on other documents. A
// longer query can match more: "the" alone must be there, but in "the b" it need not be.
u32 so_index_match(const so_index *x, so_scratch *scratch, so_str query, bool forgive, u32 *bits, u32 docs);
// The same test for texts that are in no index. The query is read once and stays in the scratch until its next use.
// false: the query has no word in it.
bool so_match_begin(so_scratch *scratch, so_str query, bool forgive);
bool so_match(so_scratch *scratch, const so_str field[SO_INDEX_FIELDS]);
// The same rules for a single text, used by sotto_highlight. Errors are accepted only when the text does not match
// without them. pairs gets the start and the size in bytes of each matching piece: *count pairs, at most most. They are
// filled even when a word is missing (the result is then false), so that a title can be marked when the other words
// were in the artist. pairs may be NULL.
bool so_text_match(so_str text, so_str query, u32 *pairs, u32 most, u32 *count);

// Whole texts (lyrics), searched by line and small in memory. The words must stand next to each other in the order of
// the query; the last one may be cut short. Errors are not forgiven.
typedef struct so_lines so_lines;
so_lines *so_lines_new(void);
void so_lines_free(so_lines *x);
size_t so_lines_bytes(const so_lines *x);
bool so_lines_put(so_lines *x, u32 doc, const char *const *lines, u32 count);
void so_lines_tie(so_lines *x, u32 doc, u64 tie); // see so_index_tie
void so_lines_remove(so_lines *x, u32 doc);
typedef struct so_line_hit { u32 doc, line; } so_line_hit;
// Gives the first matching line of each document, ordered by tie, then number.
u32 so_lines_find(const so_lines *x, so_scratch *scratch, so_str query, so_line_hit *out, u32 most);
#endif
