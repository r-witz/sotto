// The order of play: queue, shuffle, repeat and undo. Pure data: no threads, no lock, no sound. The same calls give the
// same result, because the random numbers come from the seed given to so_queue_init.
//
// Rules the listener can rely on
// - item[] is the order that will be heard, with what was played first. Everything after `current` is still to come.
// - "Play next" puts its tracks right after the current one. The latest request is heard first, as in Apple Music: the
//   app says "will play next", and that has to be true. A group such as an album keeps its own order.
// - Shuffle mixes what is to come and leaves the rest alone. Turning it off restores the original order. There too,
//   tracks added with "play next" stand behind the current one, and tracks added last stand at the end.
// - Repeat one repeats a track that ends by itself. A press on next goes on to the next track, which is then the one
//   repeated.
// - Repeat all with shuffle mixes again for each round. The track just heard does not come first.
// - When the current entry is removed, the one after it takes its place. When the current entry is moved, playback goes
//   on from its new place.
#ifndef SO_QUEUE_H
#define SO_QUEUE_H
#include "base.h"

#define SO_QUEUE_MOST (1u << 26)       // the most entries a queue can hold
#define SO_ANY UINT32_MAX              // SOTTO_ANY

typedef struct so_item { u32 entry, track; } so_item; // entry: a unique number within the queue, never 0
typedef struct so_change so_change;
typedef struct so_queue {
    so_item *item;                     // the order of play
    so_item *own;                      // the order without shuffle, kept while shuffle is on
    so_item *round;                    // repeat all with shuffle: the next round, once it is mixed
    u32 count, current;                // current == count: no current entry
    u32 repeat;                        // sotto_repeat. Set it directly
    bool shuffle;
    u32 loose;                         // the last `loose` entries still wait for mixing. All other places are final
    u32 stamp;                         // changes whenever the entries or their order change, except through mixing
    u32 room, own_room, last_entry, last_change;
    u64 seed;
    so_change *undo;                   // the last SO_UNDOS changes, by number
} so_queue;
#define SO_UNDOS 32

void so_queue_init(so_queue *q, u64 seed);
void so_queue_free(so_queue *q);

// false or 0 means that nothing was changed: there was nothing to do, or no memory. A number other than 0 identifies
// the change for so_queue_undo.

// Replaces everything, also if count is 0. start: an index, or SO_ANY for the first track, with shuffle a random one.
bool so_queue_play(so_queue *q, const u32 *tracks, u32 count, u32 start, bool shuffle);
u32 so_queue_add(so_queue *q, const u32 *tracks, u32 count, bool next);                 // without a current entry, the first new one becomes it
u32 so_queue_remove(so_queue *q, u32 entry);
u32 so_queue_move(so_queue *q, u32 entry, u32 before);                                  // before 0: to the end
u32 so_queue_clear(so_queue *q);                                                        // removes everything to come
// Exact if nothing else was changed since. Otherwise as close as possible, and what was to come is to come again.
bool so_queue_undo(so_queue *q, u32 change);
void so_queue_forget(so_queue *q, const u32 *tracks, u32 count);                        // the tracks are gone for good, also from the undo steps
bool so_queue_set_shuffle(so_queue *q, bool on);

u32 so_queue_find(const so_queue *q, u32 entry);                  // index, or count if it is not there
// The next three stop before the first loose entry.
bool so_queue_next(const so_queue *q, bool pressed, so_item *out); // what follows the current entry, after a press on next or by itself
bool so_queue_peek(const so_queue *q, u32 steps, so_item *out);   // what `steps` presses on next would reach, at most one round ahead
bool so_queue_step(so_queue *q, bool pressed);                    // moves on to that entry
bool so_queue_back(so_queue *q);
bool so_queue_go(so_queue *q, u32 entry);

// Mixing. 100,000 tracks take milliseconds, so it can be done in steps and without holding the lock of the queue: take,
// step until it is done, put. Two threads may do this at once. If `few` is given and more than 8 times as many entries
// are loose, only that many places are decided, with tracks drawn from all loose ones. That costs little.
// Stepping through the queue does not disturb a mix. Changing the queue does: the mix no longer fits, and everything to
// come is loose again.
// The result is an even spread. The tracks of an artist, and among them those of an album, lie at about even distances
// from each other. Every track is equally likely in every place. An artist comes twice in a row only as often as cannot
// be avoided. O(n).
typedef void (*so_groups)(void *user, const u32 *tracks, u32 count, u32 *artists, u32 *albums); // 0: not known
typedef struct so_mix { so_item *item; u32 count, from, stamp; u64 random; bool round; u32 stage, at, kinds[2], first, cut, *block; } so_mix;
bool so_queue_mix_wanted(const so_queue *q);
bool so_queue_mix_take(so_queue *q, so_mix *m, u32 few);          // few 0: all. false: not wanted, or no memory
bool so_mix_step(so_mix *m, so_groups groups, void *user);        // true: done. 100,000 tracks take 33 steps. groups may be NULL
bool so_queue_mix_fits(const so_queue *q, const so_mix *m);       // whether the queue is unchanged since the mix was taken
bool so_queue_mix_put(so_queue *q, so_mix *m);                    // frees m. false: it did not fit; take it again if still wanted
void so_mix_drop(so_mix *m);                                      // frees m
// Mixes everything that is loose, with a plain shuffle if there is no memory. Afterwards at most the next round is
// still to be mixed.
void so_queue_mix(so_queue *q, so_groups groups, void *user);

// Saving and loading. Loaded entries get new numbers. Do not save while anything is loose.
bool so_queue_save(const so_queue *q, u8 **out, size_t *size);    // so_free(*out)
bool so_queue_load(so_queue *q, const u8 *bytes, size_t size);    // checks the bytes. false: damaged or no memory, nothing was changed

// Variable-length numbers: 1 to 5 bytes, fewer for small values.
u8 *so_varint_put(u8 *to, u32 v);
bool so_varint_get(const u8 **at, const u8 *end, u32 *v);
#endif
