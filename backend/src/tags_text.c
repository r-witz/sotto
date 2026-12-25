// Detects and converts the text encodings found in tags, decodes base64, and names the ID3 genres. The tables for
// Japanese, Chinese and Korean are in tags_cjk.c.
#include "tags_in.h"

int so_utf8_check(const u8 *p, size_t size) {
    size_t i = 0;
    for (; i + 8 <= size && !(so_l64(p + i) & 0x8080808080808080u); i += 8) {}
    u32 good = 0, broken = 0;
    bool sure = false;
    while (i < size) {
        if (p[i] < 0x80) { i++; continue; }
        const char *at = (const char *)p + i;
        so_utf8_next(&at, (const char *)p + size);
        size_t n = (size_t)(at - (const char *)p) - i, rest = 1;
        while (i + rest < size && (p[i + rest] & 0xc0) == 0x80) rest++;
        sure |= n > 2;
        if (n > 1) good++;
        else if (i + rest < size || p[i] < 0xc2 || p[i] > 0xf4 || !good) broken++; // otherwise the last character is only cut off
        i += n;
    }
    return good && good >= broken * 8 ? sure ? 2 : 1 : broken ? -1 : 0;
}

bool so_utf16_is_big(const u8 *p, size_t size) { // Latin letters have a zero as their high byte
    size_t first = 0, second = 0;
    for (size_t i = 0; i + 1 < size && i < 256; i += 2) { first += !p[i]; second += !p[i + 1]; }
    return first > second;
}

u32 so_from_utf16(const u8 *p, size_t size, bool *big, char *out) {
    u32 n = 0;
    for (size_t i = 0; i + 1 < size; i += 2) {
        u32 c = *big ? so_b16(p + i) : so_l16(p + i);
        if (!n && (c == 0xfeff || c == 0xfffe)) { *big ^= c == 0xfffe; continue; }
        if (c >= 0xd800 && c < 0xdc00 && i + 3 < size) {
            u32 d = *big ? so_b16(p + i + 2) : so_l16(p + i + 2);
            if (d >= 0xdc00 && d < 0xe000) { c = 0x10000 + ((c & 0x3ff) << 10 | (d & 0x3ff)); i += 2; }
        }
        n += so_utf8_put(out + n, c);
    }
    return n;
}

// Most old text is Windows-1252, so another encoding is only chosen when nearly all of the text looks like it. A
// Cyrillic word consists of bytes from 0xc0 up alone, and is all in capitals or has one at most, at its start. In
// Western text such bytes stand alone between ASCII letters.
so_code_page so_guess_page(const u8 *p, size_t size) {
    u32 words = 0, others = 0, letters = 0;
    for (size_t i = 0; i < size;) {
        u32 high = 0, low = 0, small = 0, capitals = 0;
        bool turns = false; // a capital after a small letter
        for (; i < size; i++) {
            u8 c = p[i];
            // Cyrillic letters. Those below 0xc0 are the Russian yo and the extra letters of Ukrainian.
            if (c >= 0xc0 || c == 0xa8 || c == 0xb8 || c == 0xaa || c == 0xba || c == 0xaf || c == 0xbf || c == 0xb2 || c == 0xb3) {
                bool capital = c >= 0xc0 ? c < 0xe0 : c == 0xa8 || c == 0xaa || c == 0xaf || c == 0xb2;
                turns |= capital && small;
                if (capital) capitals++; else small++;
                high++;
            } else if ((c | 32) >= 'a' && (c | 32) <= 'z') low++;
            else if (c >= 0x80) others += 2;
            else break;
        }
        i++;
        if (!high) continue;
        letters += high;
        if (low || turns || (small && capitals > 1)) others += high;
        else if (high >= 2) words += high;
    }
    return words >= 4 && words >= others * 6 && words * 4 >= letters * 3 ? SO_WINDOWS_1251 : so_guess_east(p, size);
}

size_t so_from_page(so_code_page page, const u8 *p, size_t size, char *out) {
    // From 0x80 on, as far as the encodings are irregular. Latin-1 has control characters at 0x80 to 0x9f, but no tag
    // means those.
    static const u16 w1252[32] = { 0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
        0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178 };
    static const u16 w1251[64] = { 0x402, 0x403, 0x201a, 0x453, 0x201e, 0x2026, 0x2020, 0x2021, 0x20ac, 0x2030, 0x409, 0x2039, 0x40a, 0x40c, 0x40b, 0x40f,
        0x452, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x98, 0x2122, 0x459, 0x203a, 0x45a, 0x45c, 0x45b, 0x45f,
        0xa0, 0x40e, 0x45e, 0x408, 0xa4, 0x490, 0xa6, 0xa7, 0x401, 0xa9, 0x404, 0xab, 0xac, 0xad, 0xae, 0x407,
        0xb0, 0xb1, 0x406, 0x456, 0x491, 0xb5, 0xb6, 0xb7, 0x451, 0x2116, 0x454, 0xbb, 0x458, 0x405, 0x455, 0x457 };
    size_t n = 0;
    if (page > SO_WINDOWS_1251) return so_from_east(page, p, size, out);
    for (size_t i = 0; i < size; i++) {
        u32 c = p[i];
        if (c >= 0x80) c = page == SO_WINDOWS_1251 ? (c >= 0xc0 ? c - 0xc0 + 0x410 : w1251[c - 0x80]) : c < 0xa0 ? w1252[c - 0x80] : c;
        n += so_utf8_put(out + n, c);
    }
    return n;
}

size_t so_from_base64(u8 *p, size_t size) {
    u32 bits = 0, have = 0;
    size_t n = 0;
    for (size_t i = 0; i < size && p[i] != '='; i++) {
        u8 c = p[i];
        u32 v = c >= 'A' && c <= 'Z' ? c - 65u : c >= 'a' && c <= 'z' ? c - 71u : c >= '0' && c <= '9' ? c + 4u : c == '+' ? 62u : c == '/' ? 63u : 64u;
        if (v == 64) continue;
        bits = bits << 6 | v;
        if ((have += 6) >= 8) p[n++] = (u8)(bits >> (have -= 8));
    }
    return n;
}

const char *so_genre_name(u32 number) { // 0 to 79 are from ID3v1, the rest are the additions of Winamp
    static const char names[] =
        "Blues\0Classic Rock\0Country\0Dance\0Disco\0Funk\0Grunge\0Hip-Hop\0Jazz\0Metal\0New Age\0Oldies\0Other\0Pop\0R&B\0Rap\0Reggae\0Rock\0Techno\0"
        "Industrial\0Alternative\0Ska\0Death Metal\0Pranks\0Soundtrack\0Euro-Techno\0Ambient\0Trip-Hop\0Vocal\0Jazz+Funk\0Fusion\0Trance\0Classical\0"
        "Instrumental\0Acid\0House\0Game\0Sound Clip\0Gospel\0Noise\0Alternative Rock\0Bass\0Soul\0Punk\0Space\0Meditative\0Instrumental Pop\0"
        "Instrumental Rock\0Ethnic\0Gothic\0Darkwave\0Techno-Industrial\0Electronic\0Pop-Folk\0Eurodance\0Dream\0Southern Rock\0Comedy\0Cult\0Gangsta Rap\0"
        "Top 40\0Christian Rap\0Pop/Funk\0Jungle\0Native American\0Cabaret\0New Wave\0Psychedelic\0Rave\0Showtunes\0Trailer\0Lo-Fi\0Tribal\0Acid Punk\0"
        "Acid Jazz\0Polka\0Retro\0Musical\0Rock & Roll\0Hard Rock\0Folk\0Folk-Rock\0National Folk\0Swing\0Fast Fusion\0Bebop\0Latin\0Revival\0Celtic\0"
        "Bluegrass\0Avantgarde\0Gothic Rock\0Progressive Rock\0Psychedelic Rock\0Symphonic Rock\0Slow Rock\0Big Band\0Chorus\0Easy Listening\0Acoustic\0"
        "Humour\0Speech\0Chanson\0Opera\0Chamber Music\0Sonata\0Symphony\0Booty Bass\0Primus\0Porn Groove\0Satire\0Slow Jam\0Club\0Tango\0Samba\0Folklore\0"
        "Ballad\0Power Ballad\0Rhythmic Soul\0Freestyle\0Duet\0Punk Rock\0Drum Solo\0A Cappella\0Euro-House\0Dancehall\0Goa\0Drum & Bass\0Club-House\0"
        "Hardcore Techno\0Terror\0Indie\0Britpop\0Worldbeat\0Polsk Punk\0Beat\0Christian Gangsta Rap\0Heavy Metal\0Black Metal\0Crossover\0"
        "Contemporary Christian\0Christian Rock\0Merengue\0Salsa\0Thrash Metal\0Anime\0J-Pop\0Synthpop\0Abstract\0Art Rock\0Baroque\0Bhangra\0Big Beat\0"
        "Breakbeat\0Chillout\0Downtempo\0Dub\0EBM\0Eclectic\0Electro\0Electroclash\0Emo\0Experimental\0Garage\0Global\0IDM\0Illbient\0Industro-Goth\0"
        "Jam Band\0Krautrock\0Leftfield\0Lounge\0Math Rock\0New Romantic\0Nu-Breakz\0Post-Punk\0Post-Rock\0Psytrance\0Shoegaze\0Space Rock\0Trop Rock\0"
        "World Music\0Neoclassical\0Audiobook\0Audio Theatre\0Neue Deutsche Welle\0Podcast\0Indie Rock\0G-Funk\0Dubstep\0Garage Rock\0Psybient";
    const char *at = names;
    for (; number && at < names + sizeof names; number--) at += strlen(at) + 1;
    return at < names + sizeof names ? at : NULL;
}
