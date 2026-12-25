// Tests the queue: random operations compared with a simple model, and the shuffle checked with statistics.
#include "test.h"
#include "../fuzz/fuzz_queue.c"
#include <dirent.h>
#include <math.h>

static u32 rnd(u32 n) { static u64 s = 0x1234567; s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (u32)((s >> 32) * n >> 32); }

// ---- Random operations: arguments of every kind, and few fresh starts, so that states grow old ----
static void random_steps(u64 steps)
{
    static const u8 often[] = { 1, 1, 2, 3, 3, 4, 5, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14, 15, 15, 16, 16, 17, 18, 18, 19, 0 };
    u8 in[4000];
    while (queue_steps < steps) {
        u32 n = 0;
        in[n++] = (u8)rnd(256);
        while (n < sizeof in - 16) {
            u32 op = rnd(200) ? often[rnd(sizeof often - 1)] : 0;
            if (!rnd(20)) in[n++] = (u8)(0xe0 + rnd(32));
            in[n++] = (u8)(op + 20 * rnd(11));
            bool none = op == 9 || op == 11 || op == 12 || (op >= 15 && op <= 17), two = op <= 3 || op == 19 || (op >= 6 && op <= 8);
            for (u32 args = op == 0 ? 3 : two ? 2 : none ? 0 : 1; args; args--)
                in[n++] = (u8)(rnd(4) ? rnd(64) : rnd(256));
            in[n++] = (u8)rnd(256);
        }
        LLVMFuzzerTestOneInput(in, n);
    }
}

// Inputs that once found a bug.
static void old_bugs(void)
{
    char path[1024];
    snprintf(path, sizeof path, "%.*s/crashes/queue", (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__);
    DIR *d = opendir(path);
    CHECK(d, "%s", path);
    for (struct dirent *e; d && (e = readdir(d));) {
        char name[2048];
        u8 in[4096];
        if (e->d_name[0] == '.') continue;
        snprintf(name, sizeof name, "%s/%s", path, e->d_name);
        FILE *f = fopen(name, "rb");
        CHECK(f);
        if (f) { LLVMFuzzerTestOneInput(in, fread(in, 1, sizeof in, f)); fclose(f); test_checks++; }
    }
    if (d) closedir(d);
}

// ---- Shuffle. Tracks are 1 to n; by[] and on[] give the artist and the album of each ----
#define BIG 20000
static u32 by[BIG + 1], on[BIG + 1];
static void lookup(void *user, const u32 *tracks, u32 count, u32 *artists, u32 *albums)
{
    (void)user;
    for (u32 i = 0; i < count; i++) { artists[i] = by[tracks[i]]; albums[i] = on[tracks[i]]; }
}
static void shuffled(so_queue *q, u32 n, u32 start, u32 few) // few: the entries that are decided first, as the player does it
{
    static u32 tracks[BIG];
    for (u32 i = 0; i < n; i++) tracks[i] = i + 1;
    so_queue_play(q, tracks, n, start, true);
    so_mix m;
    if (few && so_queue_mix_take(q, &m, few)) {
        while (!so_mix_step(&m, lookup, NULL)) {}
        CHECK(so_queue_mix_put(q, &m) && q->loose == n - 1 - few);
    }
    so_queue_mix(q, lookup, NULL);
}
static u32 twice(const so_queue *q, const u32 *of)
{
    u32 r = 0;
    for (u32 i = 1; i < q->count; i++) r += of[q->item[i].track] == of[q->item[i - 1].track];
    return r;
}

// How far a count of equally likely events is from its expected value, in standard deviations.
static double far(const u32 *seen, u32 kinds, double expected)
{
    double chi = 0;
    for (u32 i = 0; i < kinds; i++) chi += (seen[i] - expected) * (seen[i] - expected) / expected;
    return (chi - (kinds - 1)) / sqrt(2.0 * (kinds - 1));
}

static void fair(void)
{
    so_queue q;
    so_queue_init(&q, 7);
    { // different artists: each of the 120 orders of 5 tracks is equally common
        enum { TIMES = 1200000 };
        static u32 seen[3125], all[120];
        u32 kinds = 0;
        for (u32 i = 1; i <= 5; i++) by[i] = on[i] = i;
        for (u32 t = 0; t < TIMES; t++) { shuffled(&q, 5, SO_ANY, 0); u32 k = 0; for (u32 i = 0; i < 5; i++) k = k * 5 + q.item[i].track - 1; seen[k]++; }
        for (u32 i = 0; i < 3125; i++) if (seen[i]) { if (kinds < 120) all[kinds] = seen[i]; kinds++; }
        CHECK(kinds == 120);
        CHECK(fabs(far(all, 120, TIMES / 120.0)) < 5, "%f", far(all, 120, TIMES / 120.0));
    }
    static const u8 shapes[][8] = {
        { 1, 1, 1, 1, 1, 1, 1, 1 }, { 4, 3, 2, 1, 1, 1 }, { 5, 1, 1, 1, 1, 1 }, { 3, 3, 3, 3 }, { 2, 2, 2, 2, 2 }, { 6, 2, 2, 2 }, { 5, 4, 3, 3, 2, 1, 1, 1 },
    };
    double all_worst = 0;
    // Every track is equally often in every place, and each track comes before each other one half of the time.
    for (u32 s = 0; s < SO_LEN(shapes); s++) {
        enum { TIMES = 400000 };
        static u32 place[20][20], before[20][20];
        memset(place, 0, sizeof place);
        memset(before, 0, sizeof before);
        u32 n = 0;
        for (u32 a = 0; a < 8; a++) for (u32 k = 0; k < shapes[s][a]; k++) { n++; by[n] = a + 1; on[n] = a * 2 + k % 2 + 1; }
        for (u32 t = 0; t < TIMES; t++) {
            shuffled(&q, n, SO_ANY, n == 20);
            for (u32 i = 0; i < n; i++) { place[q.item[i].track - 1][i]++; for (u32 j = i + 1; j < n; j++) before[q.item[i].track - 1][q.item[j].track - 1]++; }
        }
        double worst = 0;
        for (u32 x = 0; x < n; x++) for (u32 i = 0; i < n; i++) worst = fmax(worst, fabs(place[x][i] * (double)n / TIMES - 1));
        for (u32 x = 0; x < n; x++) for (u32 y = 0; y < n; y++) if (x != y) {
            double part = before[x][y] / (double)TIMES;
            CHECK(fabs(part - 0.5) < 0.02, "shape %u: %u before %u %f", s, x, y, part);
        }
        CHECK(worst < 0.03, "shape %u: %f", s, worst);
        all_worst = fmax(all_worst, worst);
    }
    printf("queue: 8 to 20 tracks: no track is in any place more than %.1f %% more or less often than others\n", all_worst * 100);
    // A library of 20,000 tracks, with many tracks by few artists and few by many. Follows one track through many
    // shuffles, and measures distances.
    {
        enum { TIMES = 2000, PARTS = 20 };
        static u32 where[PARTS], size[BIG + 1];
        u32 repeats_artist = 0, repeats_album = 0, artist = 0, near = 0, gaps = 0;
        for (u32 t = 1; t <= BIG;) {
            artist++;
            for (u32 k = 0, m = 1 + 1500 / artist + rnd(20); k < m && t <= BIG; k++, t++) { by[t] = artist; on[t] = artist * 1000 + k / 11; size[artist]++; }
        }
        for (u32 t = 0; t < TIMES; t++) {
            shuffled(&q, BIG, SO_ANY, 64);
            repeats_artist += twice(&q, by);
            repeats_album += twice(&q, on);
            u32 last = UINT32_MAX;
            for (u32 i = 0; i < BIG; i++) {
                if (q.item[i].track == 3) where[i / (BIG / PARTS)]++;
                if (by[q.item[i].track] != 5) continue;
                if (last != UINT32_MAX) { gaps++; near += i - last < BIG / size[5] / 3; }
                last = i;
            }
        }
        CHECK(!repeats_artist && !repeats_album, "%u %u", repeats_artist, repeats_album);
        CHECK(fabs(far(where, PARTS, (double)TIMES / PARTS)) < 5, "%f", far(where, PARTS, (double)TIMES / PARTS));
        CHECK(near * 100 < gaps, "%u of %u", near, gaps);
        printf("queue: 20,000 tracks, %u artists, %u shuffles: %u times an artist twice in a row. Two of the same artist nearer than a third of the mean "
            "distance: "
            "%.2f %% (by chance %.0f %%)\n", artist, TIMES, repeats_artist, near * 100.0 / gaps, (1 - exp(-1.0 / 3)) * 100);
    }
    so_queue_free(&q);
}

// The number of neighbours by the same artist is the smallest possible, whatever the shares of the artists are.
static void fewest_repeats(void)
{
    so_queue q;
    so_queue_init(&q, 11);
    static u32 size[BIG + 1];
    u64 tried = 0;
    for (u32 t = 0; t < 40000; t++) {
        u32 n = 3 + rnd(t % 100 ? 40 : 5000), artists = 2 + rnd(t & 1 ? 5 : n), heavy = rnd(101);
        memset(size, 0, sizeof size);
        for (u32 i = 1; i <= n; i++) { by[i] = rnd(100) < heavy ? 1 : 1 + rnd(artists); on[i] = by[i] * 100 + rnd(3); size[by[i]]++; }
        shuffled(&q, n, SO_ANY, 0);
        u32 first = by[q.item[0].track], most = 0, kinds = 0;
        for (u32 a = 1; a <= n; a++) {
            u32 k = size[a] - (a == first), need = 2 * k + (a == first) > n ? 2 * k + (a == first) - n : 0; // counted over the n - 1 tracks after the first
            most = SO_MAX(most, need);
            kinds += size[a] > 0;
        }
        if (kinds < 2) continue;
        tried++;
        CHECK(twice(&q, by) == most, "n %u: %u, not %u", n, twice(&q, by), most);
    }
    CHECK(tried > 30000);
    // With a single artist, the albums are spread instead.
    for (u32 i = 1; i <= 120; i++) { by[i] = 1; on[i] = 1 + i / 12; }
    for (u32 t = 0; t < 1000; t++) { shuffled(&q, 120, SO_ANY, 0); CHECK(!twice(&q, on)); }
    so_queue_free(&q);
}

// Limits of counters and sizes.
static void edges(void)
{
    so_queue q;
    so_item x;
    so_queue_init(&q, 1);
    u32 t[3] = { 5, 6, 7 };
    CHECK(so_queue_play(&q, t, 0, 0, false) && !q.count && !so_queue_next(&q, true, &x));
    CHECK(!so_queue_step(&q, true) && !so_queue_back(&q) && !so_queue_clear(&q));
    CHECK(!so_queue_undo(&q, 0) && !so_queue_undo(&q, 1) && !so_queue_remove(&q, 1) && !so_queue_move(&q, 1, 0) && !so_queue_mix_wanted(&q));
    u8 *bytes; size_t size;
    CHECK(so_queue_save(&q, &bytes, &size) && so_queue_load(&q, bytes, size) && !q.count);
    so_free(bytes);
    CHECK(so_queue_play(&q, t, 3, 99, false) && q.current == 0);
    q.last_entry = UINT32_MAX - 2; // the entry numbers run out: adding is refused, and play starts again from 1
    CHECK(!so_queue_add(&q, t, 3, true) && so_queue_play(&q, t, 3, 1, false) && q.item[0].entry == 1);
    q.last_change = UINT32_MAX;
    u32 c = so_queue_add(&q, t, 1, true);
    CHECK(c == 1 && so_queue_undo(&q, c) && q.count == 3);
    // "Play next" twice: the last request comes first, and each group keeps its order.
    u32 a[2] = { 10, 11 }, b[2] = { 20, 21 }, want[] = { 5, 6, 20, 21, 10, 11, 7 };
    so_queue_add(&q, a, 2, true);
    so_queue_add(&q, b, 2, true);
    for (u32 i = 0; i < 7; i++) CHECK(q.item[i].track == want[i]);
    so_queue_free(&q);
    for (u32 i = 0; i < 40; i++) { // numbers of variable length
        u32 v = i < 32 ? 1u << i : UINT32_MAX - (i - 32), got;
        u8 text[8];
        const u8 *at = text, *end = so_varint_put(text, v);
        CHECK(so_varint_get(&at, end, &got) && got == v && at == end);
        at = text;
        CHECK(!so_varint_get(&at, end - 1, &got));
    }
    const u8 big[] = { 0xff, 0xff, 0xff, 0xff, 0x1f }, *at = big;
    u32 got;
    CHECK(!so_varint_get(&at, big + 5, &got));
}

int main(int argc, char **argv)
{
    u64 steps = argc > 1 ? strtoull(argv[1], NULL, 10) : 1000000;
    edges();
    old_bugs();
    fewest_repeats();
    fair();
    random_steps(steps);
    printf("queue: %lu random operations the same as in the model, %lu mixes\n", queue_steps, queue_mixes);
    return test_end("queue");
}
