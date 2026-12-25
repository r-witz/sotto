// Text as people compare it: without accents, case and punctuation. Pure functions, for any thread.
#ifndef SO_TEXT_H
#define SO_TEXT_H
#include "base.h"

// Makes valid UTF-8 without control characters. Runs of spaces become one space; leading and trailing ones go. Returns
// the number of bytes written, at most size (cut at a whole character). out may be the input. Broken bytes become one
// "?"; a character cut off at the very end is dropped.
u32 so_text_clean(so_str in, char *out, u32 size);
// Folds text for search:
// - lower case, no accents; ligatures and wide forms are opened: ß ss, æ ae, ﬁ fi, Ａ a
// - punctuation is dropped or becomes a space: "R.E.M." rem, "AC/DC" "ac dc", "don't" dont
// - words are separated by one space
// - half width kana become full width, and katakana becomes hiragana
// - a Hangul syllable becomes its letters as they are typed, so an unfinished syllable is the beginning of the finished
//   one
// - traditional Chinese becomes simplified; all digits become 0-9
// - & is "and", ♯ "sharp" ("C#" too), ♭ "flat"; "P!nk" is pink, "Ke$ha" kesha
// - symbols stay, as words of their own: "÷", "★"
// Text made only of punctuation stays as it is ("!!!"). Folding a folded text changes nothing.
// from may be NULL. Otherwise it gets, for every byte written, the offset in the input of the character it came from,
// and one more entry for the end: it needs size + 1 entries.
u32 so_text_fold(so_str in, char *out, u32 size, u32 *from);
#define SO_FOLD_ROOM(bytes) ((bytes) * 5 + 1) // always enough for so_text_fold
// The same, but with SO_JOINT instead of a space where the input has no space: "AC/DC", "Jay-Z", "l'amour", "夜a".
#define SO_JOINT '\x1f'
u32 so_text_fold_joints(so_str in, char *out, u32 size, u32 *from);
bool so_text_unspaced(u32 character); // of a script written without spaces between words: Chinese, Japanese, Thai...
// Makes a key that memcmp puts in the order of a list. Accents and case count last; numbers sort by value ("2" before
// "10"). With article set, a leading "The", "A", "An", "Le", "La", "Les", "L'", "Der", "Die", "Das", "El", "Los", "Las"
// or "Il" is skipped if something follows it. Digits come first, then Latin letters, then other scripts; names with
// none of these come last.
u32 so_text_sort_key(so_str in, bool article, u8 *out, u32 size);
#endif
