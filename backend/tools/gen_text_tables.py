#!/usr/bin/env python3
"""Writes src/text_tables.h: what each character becomes when text is folded for search.

  python3 tools/gen_text_tables.py UnicodeData.txt CaseFolding.txt Unihan_Variants.txt > src/text_tables.h

The input files come from https://www.unicode.org/Public/18.0.0/ucd/ (Unihan_Variants.txt is in Unihan.zip). The tests check the
result against the same rules, so moving to a newer Unicode version only takes a new run.

An optional fourth argument names a file that receives every character and its folded form, for the tests.
"""
import sys

NOTHING, GAP, APOSTROPHE, TEXT = 0xE000, 0xE001, 0xE002, 0xE100  # as in text.c
SAME, COUNT, PAIRS, HIGH = 0, 1, 2, 3

data, folding = {}, {}
first = None
for line in open(sys.argv[1], encoding="ascii"):
    f = line.split(";")
    c = int(f[0], 16)
    if f[1].endswith(", First>"):
        first = c
        continue
    for k in range(c if first is None else first, c + 1):
        data[k] = (f[2], f[5], f[6])  # category, decomposition, digit
    first = None
for line in open(sys.argv[2], encoding="utf-8"):
    f = line.split("#")[0].split(";")
    if len(f) > 2 and f[1].strip() in "CF":
        folding[int(f[0], 16)] = [int(x, 16) for x in f[2].split()]

# Letters that Unicode does not decompose, but that people type as the plain letter when their keyboard lacks the key.
plain = {}
for pairs in ("æae œoe øo đd ðd ɖd ɗd þth łl ƚl ɫl ħh ıi ɨi ŋn ɲn ŧt ƭt ƀb ɓb ƈc ƙk ĸk ƥp ƴy ƶz ɛe əe ɔo ʉu ǥg ƒf ȷj ʀr ⱥa ȼc ɇe ɉj ɍr ɏy "
              "ґг ғг қк ҡк ңн ұу үу өо ҳх һх ҷч әа ٱا ىي یي ےي کك ةه ہه ھه").split():
    plain[ord(pairs[0])] = [ord(x) for x in pairs[1:]]
apostrophes = {ord(x) for x in "'`´’‘ʼʻʹʽ′‛ꞌ"}
nothing = {ord(x) for x in "©®™℗℠♮ـ"}
whole = {ord("♯"): " sharp ", ord("♭"): " flat ", ord("&"): " and ", ord("№"): " no "}


def within(c, *ranges):
    return any(a <= c <= b for a, b in ranges)


def is_mark(c):
    """Marks that people leave out when they type. The vowel signs of Thai, Hindi and similar scripts count as letters and stay."""
    return data[c][0] in ("Mn", "Me") and within(
        c, (0x300, 0x36F), (0x483, 0x489), (0x591, 0x5C7), (0x610, 0x61A), (0x64B, 0x65F), (0x670, 0x670), (0x6D6, 0x6ED), (0x8CA, 0x8FF),
        (0xE47, 0xE4E), (0xEC8, 0xECE), (0x1AB0, 0x1AFF), (0x1DC0, 0x1DFF), (0x20D0, 0x20FF), (0x302A, 0x302F), (0xFE00, 0xFE0F), (0xFE20, 0xFE2F))


def is_symbol(c):
    """Symbols that are kept as words, because a title can consist of one. text.c has the same test."""
    return within(c, (0x2190, 0x2BFF), (0x1F000, 0x1FFFF)) or c in (0xD7, 0xF7)


def is_kana(c):
    return within(c, (0x3041, 0x30FF))


def apart(c):
    """Full compatibility decomposition, except that voiced kana stay whole and Hangul is left to text.c."""
    kind, parts, _ = data.get(c, ("Cn", "", ""))
    if not parts or is_kana(c) or within(c, (0xAC00, 0xD7A3)):
        return [c]
    if parts.startswith("<"):
        parts = parts.split(" ", 1)[1]
    return [y for x in parts.split() for y in apart(int(x, 16))]


def fold(c):
    """The text that c becomes, or one of the codes NOTHING, GAP and APOSTROPHE. None: c stays as it is."""
    kind = data.get(c, ("Cn", "", ""))[0]
    if c in whole:
        return whole[c]
    if c in apostrophes:
        return APOSTROPHE
    if c in nothing or kind == "Cf":
        return NOTHING
    if kind in ("Cn", "Co", "Cs") or c in (0xE33, 0xEB3):  # the Thai and Lao vowel "am" is typed as one letter
        return None
    if is_symbol(c) and kind[0] == "S" and apart(c) == [c]:
        return None
    if kind[0] in "ZC" or (kind[0] == "P" and apart(c) == [c]) or (kind[0] == "S" and apart(c) == [c]):
        return GAP
    if kind == "No" and "<fraction>" in data[c][1]:
        return " " + "".join(chr(x) if chr(x).isdigit() else " " for x in apart(c)) + " "
    out, todo = [], apart(c)
    while todo:
        x = todo.pop(0)
        k = data[x]
        if x in folding or x in plain:
            todo = [z for y in (folding.get(x) or plain[x]) for z in apart(y)] + todo
        elif k[0] == "Nd":
            out.append(chr(ord("0") + int(k[2])))
        elif is_mark(x) or x in nothing or x in apostrophes:
            pass
        elif within(x, (0x30A1, 0x30F6)):
            out.append(chr(x - 0x60))
        elif within(x, (0x1100, 0x11FF)):
            out.append(jamo(x))
        elif x in chinese:
            out.append(chr(chinese[x]))
        elif k[0][0] in "PZC" or (k[0][0] == "S" and not is_symbol(x)):
            out.append(" ")
        else:
            out.append(chr(x))
    text = "".join(out)
    if text == chr(c):
        return None
    if not text.strip():
        return GAP if " " in text else NOTHING
    return text


# Korean is folded to the letters in the order they are typed: compounds are taken apart, and a consonant has the same code at the
# beginning and at the end of a syllable. So a half-typed syllable is a prefix of the finished one.
JAMO = {"ㄳ": "ㄱㅅ", "ㄵ": "ㄴㅈ", "ㄶ": "ㄴㅎ", "ㄺ": "ㄹㄱ", "ㄻ": "ㄹㅁ", "ㄼ": "ㄹㅂ", "ㄽ": "ㄹㅅ", "ㄾ": "ㄹㅌ", "ㄿ": "ㄹㅍ", "ㅀ": "ㄹㅎ", "ㅄ": "ㅂㅅ",
        "ㅘ": "ㅗㅏ", "ㅙ": "ㅗㅐ", "ㅚ": "ㅗㅣ", "ㅝ": "ㅜㅓ", "ㅞ": "ㅜㅔ", "ㅟ": "ㅜㅣ", "ㅢ": "ㅡㅣ"}
LEAD = "ㄱㄲㄴㄷㄸㄹㅁㅂㅃㅅㅆㅇㅈㅉㅊㅋㅌㅍㅎ"
VOWEL = "ㅏㅐㅑㅒㅓㅔㅕㅖㅗㅘㅙㅚㅛㅜㅝㅞㅟㅠㅡㅢㅣ"
TAIL = "ㄱㄲㄳㄴㄵㄶㄷㄹㄺㄻㄼㄽㄾㄿㅀㅁㅂㅄㅅㅆㅇㅈㅊㅋㅌㅍㅎ"


def jamo(c):
    for start, letters in ((0x1100, LEAD), (0x1161, VOWEL), (0x11A8, TAIL)):
        if start <= c < start + len(letters):
            x = letters[c - start]
            return JAMO.get(x, x)
    return chr(c)


# Traditional characters are folded to the simplified ones, so either form finds the other.
chinese = {}
for line in open(sys.argv[3], encoding="utf-8"):
    f = line.split("\t")
    if len(f) == 3 and f[1] == "kSimplifiedVariant":
        c, to = int(f[0][2:], 16), [int(x[2:], 16) for x in f[2].split()]
        if c not in to and within(c, (0x4E00, 0x9FFF)) and within(to[0], (0x4E00, 0x9FFF)):
            chinese[c] = to[0]
for c in list(chinese):
    seen = {c}
    while chinese[c] in chinese and chinese[c] not in seen:
        seen.add(chinese[c])
        chinese[c] = chinese[chinese[c]]
for c in [c for c in chinese if chinese[c] in chinese]:  # pairs that name each other: keep one direction
    if c in chinese and chinese[c] in chinese:
        del chinese[chinese[c]]

# Han characters have a table of their own: one bit per character says whether it changes, and the replacements follow in order.
han = dict(chinese)
for c in list(range(0xF900, 0xFB00)):
    x = apart(c)
    if x != [c] and x[0] < 0x10000:
        han[c] = chinese.get(x[0], x[0])

# These are left alone, because they are many and do not occur in names: squared units and months, Kangxi radicals, Arabic ligatures of
# whole words, Arabic mathematical letters, squared ideographs, and everything above 0x1ffff.
LIMIT = 0x20000
table = {}
for c in range(0x80, LIMIT):
    if within(c, (0xAC00, 0xD7A3), (0xFF01, 0xFF5E), (0x4E00, 0x9FFF), (0xF900, 0xFAFF)) or c in (0x3099, 0x309A, 0x309B, 0x309C, 0xFF9E, 0xFF9F):
        continue  # handled in text.c
    if within(c, (0x3200, 0x33FF), (0x2F00, 0x2FDF), (0xFBEA, 0xFDFF), (0x1EE00, 0x1EEFF), (0x1F200, 0x1F2FF)):
        continue
    x = JAMO.get(chr(c)) or fold(c)
    if x is not None:
        table[c] = x

everything = dict(table)
everything.update((c, chr(x)) for c, x in han.items())
for c, x in everything.items():  # folding must be stable: folding a folded text changes nothing
    for y in x if isinstance(x, str) else "":
        if y != " " and ord(y) >= 0x80 and ord(y) in everything:
            raise SystemExit("not stable: %x -> %x" % (c, ord(y)))
        if ord(y) < 0x80 and not (y.isdigit() or y.islower() or y == " "):
            raise SystemExit("not folded: %x -> %r" % (c, y))

texts, where = bytearray(), {}


def value(x):
    if not isinstance(x, str):
        return x
    if len(x) == 1 and x != " " and ord(x) < 0xE000:
        return ord(x)
    b = x.encode("utf-8")
    b = bytes([len(b)]) + b
    if b not in where:
        where[b] = len(texts)
        texts.extend(b)
    return TEXT + where[b]


def runs():
    """Yields (first character, count, kind, value), always taking the longest run that fits. A run has at most 64 characters and
    does not cross a multiple of 256."""
    todo = sorted(table)
    known = set(todo)
    done = 0x80
    for c in todo:
        if c < done:
            continue
        x, end = table[c], min((c | 0xFF) + 1, c + 64)
        alone = isinstance(x, str) and len(x) == 1 and x != " "
        n = 1
        while c + n < end and table.get(c + n) == x:
            n += 1
        best = (n, SAME, None)
        if alone:
            n = 1
            while c + n < end and table.get(c + n) == chr(ord(x) + n):
                n += 1
            if n > best[0] or ord(x) >= 0x10000:
                best = (n, HIGH if ord(x) >= 0x10000 else COUNT, ord(x) & 0xFFFF)
            n = 0
            while c + n < end and (table.get(c + n) == chr(c + n + 1) if n % 2 == 0 else c + n not in known):
                n += 1
            if n > max(best[0], 2):
                best = (n, PAIRS, 0)
        n, kind, v = best
        yield c, n, kind, value(x) if v is None else v
        done = c + n


all_runs = list(runs())
pages = [sum(1 for r in all_runs if r[0] >> 8 < p) for p in range((LIMIT >> 8) + 1)]
blocks = list(range(0x4E00 >> 6, 0xA000 >> 6)) + list(range(0xF900 >> 6, 0xFB00 >> 6))
bits = [sum(1 << k for k in range(64) if b * 64 + k in han) for b in blocks]
base = [sum(1 for c in han if c >> 6 < b) for b in blocks]
assert TEXT + len(texts) < 0x10000


def show(kind, name, items, form="%d"):
    out = "static const %s %s[%d] = {\n" % (kind, name, len(items))
    line = "   "
    for x in items:
        t = " " + form % x + ","
        if len(line) + len(t) > 158:
            out += line + "\n"
            line = "   "
        line += t
    print(out + line + "\n};")


size = 4 * len(all_runs) + 2 * len(pages) + 10 * len(bits) + 2 * len(han) + len(texts)
print("// Made by tools/gen_text_tables.py from Unicode 18.0. Do not edit.")
print("// %d characters in %d bytes: %d runs, %d Han characters, %d bytes of texts." % (len(everything), size, len(all_runs), len(han), len(texts)))
print("#define FOLD_LIMIT 0x%x" % LIMIT)
print("typedef struct fold_run { u8 first, kind_count; u16 value; } fold_run; // kind << 6 | count - 1")
show("u16", "fold_page", pages)
show("fold_run", "fold_runs", [(c & 255, kind << 6 | (n - 1), v) for c, n, kind, v in all_runs], "{%d,%d,%d}")
show("u64", "fold_han_bits", bits, "0x%xu")
show("u16", "fold_han_base", base)
show("u16", "fold_han", [han[c] for c in sorted(han)])
show("u8", "fold_text", list(texts))
print("%d runs, %d han, %d bytes" % (len(all_runs), len(han), size), file=sys.stderr)
if len(sys.argv) > 4:  # for the tests: NOTHING is written as an empty text, GAP as a space, APOSTROPHE as '
    with open(sys.argv[4], "w", encoding="utf-8") as f:
        for c in range(0x80, LIMIT):
            if not 0xD800 <= c < 0xE000:
                x = everything.get(c, chr(c))
                f.write("%x\t%s\n" % (c, x if isinstance(x, str) else {NOTHING: "", GAP: " ", APOSTROPHE: "'"}[x]))
