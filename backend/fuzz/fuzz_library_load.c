// Damaged and invented data for the loading code of the library. A good snapshot and good records are changed in
// places, cut short, mixed and invented. Then the library is opened, read completely, changed, saved and opened again.
// Nothing may crash or hang; damaged data may be lost.
// The store finds damage by its checksums before the library sees it, so this covers data written by a later version, a
// bug or an attacker.
#include "../tests/library_store.h"

unsigned long load_opens, load_kept; // statistics: how often a library was opened, and how often its snapshot was still accepted
static disk good[4];
static disk_part second[4]; // second copies
static u32 goods;

static const char *const paths[] = { "m/X", "m/X/CD2", "m/Y", "n/Hits", "n", "content://t/root%2FA" };
static void scan_files(so_library *l, u32 from, u32 to, bool server) {
    static const char *const titles[] = { "One", "Two (feat. B)", "\xc3\x96ne", "Intro", "" }, *const artists[] = { "A", "B feat. A", "The A", "", "C" },
        *const albums[] = { "X", "X (Disc 2)", "Hits", "", "Y" };
    so_import *m = so_import_begin(l, true);
    for (u32 i = from; i < to; i++) {
        char key[80], album_key[16];
        snprintf(key, sizeof key, "%s/%02u.flac", paths[i / 4 % SO_LEN(paths)], i);
        so_track_in t = track_in(key, titles[i % 5], artists[i / 3 % 5], albums[i / 4 % 5]);
        t.genre = SO_STR("Rock\x1f" "Jazz");
        t.year = 1960 + i;
        t.number = i;
        t.length_ms = 100000 + i * 1013;
        if (server) { snprintf(album_key, sizeof album_key, "k%u", i / 4); t.album_key = so_str_of(album_key); }
        so_import_track(m, &t);
    }
    if (server) so_import_playlist(m, SO_STR("pl"), SO_STR("Theirs"), (so_str[]){ SO_STR("m/X/01.flac"), SO_STR("m/X/02.flac") }, 2, true);
    so_import_end(m, true, NULL);
}
static void live(so_library *l) { // does what a user does
    u32 p = so_library_new_playlist(l, "p");
    for (u32 i = 1; i < 8; i++) so_library_playlist_add(l, p, i % 3 ? SOTTO_TRACK : SOTTO_ALBUM, i);
    u32 c = so_library_playlist_move(l, p, 0, 3);
    so_library_playlist_remove(l, p, 1, 2);
    so_library_undo(l, c);
    so_library_like(l, SOTTO_TRACK, 3, true);
    so_library_like(l, SOTTO_ALBUM, 1, true);
    so_library_pin(l, SOTTO_ALBUM, 2, true);
    so_library_pin(l, SOTTO_ARTIST, 1, true);
    so_library_played(l, 2, 1750000000, true);
    so_library_set_note(l, "k", "v");
    so_library_rename_playlist(l, p, "q");
}
static void make_good(void) {
    for (goods = 0; goods < SO_LEN(good); goods++) {
        disk *d = &good[goods];
        so_library *l = library_open(d, goods & 1);
        scan_files(l, 0, 12 + goods * 9, goods & 1);
        live(l);
        if (goods < 3) library_save(l); // the last one has only records
        scan_files(l, 4, 16 + goods * 9, goods & 1);
        live(l);
        so_library_save *w = so_library_mine_begin(l);
        if (!w || so_library_mine_write(w, &second[goods].bytes, &second[goods].size)) abort();
        so_library_mine_end(l, w, false);
        so_store_commit(l->store, true);
        library_crash(l);
    }
}

size_t load_bytes; // the sum makes sure that every text is read to its end
static void seen(size_t n) { load_bytes += n; }
static void read_list(so_library *l, sotto_list *x) {
    for (u32 i = 0; x && i < x->count; i++) {
        u32 kind = x->kinds ? x->kinds[i] : x->kind;
        union { sotto_track t; sotto_album a; sotto_artist r; sotto_playlist p; } row;
        if (kind == SOTTO_TRACK && so_library_tracks(l, &x->ids[i], 1, &row.t))
            seen(strlen(row.t.title) + strlen(row.t.artist_name) + strlen(row.t.album_title));
        if (kind == SOTTO_ALBUM && so_library_albums(l, &x->ids[i], 1, &row.a)) seen(strlen(row.a.title) + strlen(row.a.artist_name) + strlen(row.a.genre));
        if (kind == SOTTO_ARTIST && so_library_artists(l, &x->ids[i], 1, &row.r)) seen(strlen(row.r.name) + strlen(row.r.genres));
        if (kind == SOTTO_PLAYLIST && so_library_playlists(l, &x->ids[i], 1, &row.p)) seen(strlen(row.p.title));
    }
    so_free(x);
}
static void read_all(so_library *l) {
    for (u32 what = SOTTO_TRACK; what <= SOTTO_PLAYLIST; what++) for (u32 sort = SOTTO_SORT_OWN; sort <= SOTTO_SORT_COUNT; sort++)
        read_list(l, so_library_list(l, what, SOTTO_EVERYTHING, 0, sort, 0, ""));
    for (u32 i = 0; i < SO_MIN(so_count(l, ALBUMS), 64u); i++) {
        read_list(l, so_library_list(l, SOTTO_TRACK, SOTTO_ALBUM, i, 0, 0, ""));
        read_list(l, so_library_similar(l, SOTTO_ALBUM, i, 5));
    }
    for (u32 i = 0; i < SO_MIN(so_count(l, ARTISTS), 64u); i++) for (u32 what = SOTTO_TRACK; what <= SOTTO_ALBUM; what++)
        read_list(l, so_library_list(l, what, SOTTO_ARTIST, i, 0, 0, ""));
    for (u32 i = 0; i < SO_MIN(l->list_count, 64u); i++) read_list(l, so_library_list(l, SOTTO_TRACK, SOTTO_PLAYLIST, i, 0, 0, ""));
    for (u32 i = 0; i < SOTTO_HOME_SECTIONS; i++) read_list(l, so_library_home(l, i, 8, 0));
    read_list(l, so_library_pins(l));
    read_list(l, so_library_recent(l, 0));
    read_list(l, so_library_recent_searches(l));
    so_free(so_library_search(l, "one", 5));
    so_library_note(l, "k");
}

int LLVMFuzzerTestOneInput(const u8 *in, size_t size);
int LLVMFuzzerTestOneInput(const u8 *in, size_t size) {
    if (!goods) make_good();
    if (size < 2) return 0;
    disk d = disk_copy(&good[in[0] % SO_LEN(good)], in[1] & 1 ? UINT32_MAX : in[1] >> 1);
    if (in[0] & 16 && meta_of(&d)) meta_of(&d)[0]++; // only the plain sections can be read then
    if (in[0] & 64) rows_of_3(&d);
    d.lost = in[0] >> 5 & 1;
    const u8 *end = in + size, *from = in + 2;
    const size_t size_ = size;
    for (in += 2; end - in >= 10; in += 10) { // what to do, where, how far in, and with which value
        bool records = in[0] & 1;
        disk_part **list = records ? &d.record : &d.section;
        u32 *count = records ? &d.records : &d.sections, at, by;
        memcpy(&at, in + 3, 3); at &= 0xffffff;
        memcpy(&by, in + 6, 4);
        if (*count) {
            disk_part *p = &(*list)[(in[1] | in[2] << 8) % *count], *q = &(*list)[by % *count];
            u32 *words = (u32 *)(void *)p->bytes, n = (u32)(p->size / 4);
            switch (in[0] >> 1 & 15) {
            case 0: case 1: if (p->size) p->bytes[at % p->size] = (u8)by; break;
            case 2: if (p->size) p->bytes[at % p->size] ^= (u8)(1 << by % 8); break;
            case 3: case 4: if (n) words[at % n] = by; break;
            case 5: case 6: if (n) words[at % n] = by % 64; break;                 // most ids here are small
            case 7: if (n) words[at % n] += by % 5 - 2; break;
            case 8: if (n) words[at % n] = words[by % n]; break;
            case 9: p->size = at % (p->size + 1); break;
            case 10: if (records) p->type = by % 40; else p->name = by & 1 ? q->name : by; break;
            case 11: { disk_part x = *p; *p = *q; *q = x; if (!records) { u32 name_ = p->name; p->name = q->name; q->name = name_; } break; }
            case 12: if (!records) p->name = UINT32_MAX; else p->size = 0; break;  // the section or record is missing
            case 13: { disk_part x = part_new(p->name, p->type, p->bytes, p->size); part_add(list, count, x); break; }
            default: break;
            }
        }
        if ((in[0] >> 1 & 15) >= 14) { // an invented record
            u32 n = SO_MIN(in[1] % 64u, (u32)(end - in - 3));
            part_add(&d.record, &d.records, part_new(0, in[2] % 40, in + 3, n));
            in += n > 7 ? n - 7 : 0;
        }
    }
    d.committed = d.records;
    u8 *copy = NULL; // the second copy, damaged too, with the correct checksum
    size_t copy_size = 0;
    if (d.lost) {
        disk_part x = second[size_ % SO_LEN(good)];
        copy = memcpy(malloc(x.size), x.bytes, copy_size = x.size);
        for (const u8 *p = from; end - p >= 10; p += 10) if (p[0] & 64) copy[32 + (p[3] | p[4] << 8) % (copy_size - 32)] = p[6];
        u64 hash = so_hash(copy, 24, 1);
        hash = so_hash(copy + 32, copy_size - 32, hash);
        memcpy(copy + 24, &hash, 8);
    }
    for (u32 round = 0; round < 2; round++) {
        made_up = true;
        the_disk = &d;
        so_library *l;
        so_store_report r;
        i32 problem = so_library_open("", false, &l, &r);
        if (problem) { fprintf(stderr, "open: %d\n", problem); abort(); } // whatever is on the disk, a library must open
        load_opens++;
        if (copy && !round) so_library_mine_restore(l, copy, copy_size);
        load_kept += !r.snapshot_lost;
        read_all(l);
        if (!round) {
            scan_files(l, 2, 20, false);
            live(l);
            for (u32 c = l->changes; c && c + 40 > l->changes; c--) so_library_undo(l, c);
            read_all(l);
            library_save(l);
        } else if (r.snapshot_lost) { // the snapshot with the invented data was refused: after a scan everything must be right again
            scan_files(l, 2, 20, false);
            made_up = false;
            library_save(l);
        }
        made_up = false;
        so_library_close(l);
    }
    disk_free(&d);
    old_sections_free();
    free(copy);
    return 0;
}
