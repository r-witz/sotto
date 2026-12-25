// The player: the queue, the audio engine (audio.h), an output, and the rules of play that join them. It has its own
// lock and threads, but no threads in manual mode. Any function may be called from any thread and returns at once,
// except so_player_settle and so_player_free, which may wait. The player knows tracks by id only.
//
// queue.c   the order of play: no threads and no sound, and the same result for the same calls
// player.c  opening tracks, joining them, outputs, equaliser, volume, errors
#ifndef SO_PLAYER_H
#define SO_PLAYER_H
#include "base.h"
#include "queue.h"
#include "../include/sotto.h"
#include "audio.h"

// A track that something else plays. Some services, such as Spotify, give their sound to nobody: only a program of
// their own plays it, and we tell that program what to do. The queue, what counts as played, what is shown and what
// cannot be played stay with us. Output, equaliser, crossfade, same_volume and gapless joins are up to that program.
// There is one so_elsewhere for each track, made by so_player_env.open. open is also called for the next track while
// the current one is still heard, so it must make no sound until play(true). It begins paused, at 0.
typedef struct so_elsewhere_state {
    double position;                                      // ms, where it is now. Right after a seek: the position asked for
    u32 length;                                           // ms. 0: not known, and the length from the library is shown
    i32 problem;                                          // SOTTO_OK: none. Otherwise it cannot go on, and the next track follows
    bool waiting;                                         // it was asked to play, but nothing is heard yet
    bool ended;                                           // it was heard to its end
    bool taken;                                           // since the last play(true), somebody else paused it or moved it to another device
} so_elsewhere_state;
typedef struct so_elsewhere {                             // state NULL: this track is not played elsewhere
    // Called from any thread, one at a time, with the player's lock held. They must return at once and must not call
    // the player.
    void (*play)(void *user, bool on);
    void (*seek)(void *user, u32 ms);
    void (*volume)(void *user, float volume);             // 0 to 1, as the slider shows it. Called before the first play and on every change
    void (*state)(void *user, so_elsewhere_state *out);
    void (*close)(void *user);                            // stop the sound. This is the last call
    void *user;
} so_elsewhere;

typedef struct so_sound_in {
    ae_source *source;                                    // either this or elsewhere
    so_elsewhere elsewhere;
    float gain_track, gain_album, peak_track, peak_album; // dB, NAN: not known
    sotto_format format;
    bool converted;                                       // the server sent a smaller copy instead of the file
    bool remote;                                          // comes over a network, so a failed read means no connection
} so_sound_in;
#define SO_OPEN_NOT_YET 1
// event, played and save are called one at a time and in order, never with a lock held. They may call the player.
typedef struct so_player_env {
    void *user;
    // Opens a track. Called on a thread of the player without a lock; it may take long, and up to three calls run at
    // once. *stop becomes true when the track is no longer wanted; do not use stop after open has returned. Closing the
    // source must not call the player.
    // In manual mode nothing may wait: open returns SO_OPEN_NOT_YET while the track is still loading, and is called
    // again after 50 ms if the track is still wanted.
    i32 (*open)(void *user, sotto_id track, const volatile bool *stop, so_sound_in *out);
    u32 (*length)(void *user, sotto_id track);                                  // ms, known before the track is open
    sotto_id (*album)(void *user, sotto_id track);                              // for same_volume, and for no crossfade within an album
    void (*event)(void *user, u32 type, sotto_id id, i32 problem);              // type: sotto_event_type
    // A track that counts as played has ended or was left: at least half of it was really heard, or 4 minutes (the rule
    // of ListenBrainz and Last.fm).
    void (*played)(void *user, sotto_id track, u32 heard_ms, u32 from_kind, sotto_id from);
    void (*save)(void *user);                                                   // a good moment to call so_player_save
    // The next two may be NULL.
    so_groups groups;                                                           // artists and albums of tracks, for shuffle. NULL: a plain shuffle
    double (*now)(void *user);                                                  // a clock for tests, ms. NULL: so_now
} so_player_env;
typedef struct so_player so_player;
// Tells the player that the state of a so_elsewhere has changed in a way that time alone does not explain: call it
// whenever waiting, ended, taken, problem or length changes, or the position jumps. From any thread, but not from
// inside one of the so_elsewhere calls, and not while so_player_free runs. In manual mode, call so_player_pump
// afterwards.
void so_player_news(so_player *p);
i32 so_player_new(const so_player_env *env, bool manual, bool silent, so_player **out);
void so_player_free(so_player *p);
i32 so_player_pump(so_player *p); // manual mode: ms until it wants to be called again, -1: only after another call
// Manual mode without silent: the caller plays the sound and takes it here, 48,000 frames a second in two channels.
// Returns how many frames are music. Calls no callback.
size_t so_player_render(so_player *p, float *out, size_t frames);
// The same, when the caller knows in how many seconds the last of these frames will be heard, so that the position
// shown is what is heard. rate: frames a second.
size_t so_player_render_at(so_player *p, float *out, size_t frames, double delay, double rate);

// Everything needed to go on after a restart, paused: queue, position, repeat, shuffle, the chosen output, and volume
// and equaliser of each output. Free *out with so_free.
i32 so_player_save(so_player *p, u8 **out, size_t *size);
i32 so_player_load(so_player *p, const void *bytes, size_t size);      // the bytes are checked and may be damaged

// Replaces the whole queue. count 0: an empty queue, and silence. false: no memory, and what was there plays on.
bool so_player_play(so_player *p, const sotto_id *tracks, u32 count, u32 start, bool shuffle, u32 from, sotto_id from_id);
u32 so_player_add(so_player *p, const sotto_id *tracks, u32 count, bool next);
void so_player_forget(so_player *p, const sotto_id *tracks, u32 count); // they are gone from the library for good
// Returns when every event, played and save that was due has been delivered and has returned. After so_player_forget
// and this call, none can come for the forgotten tracks, and their ids may be given to others. Called from inside one
// of these callbacks, it delivers the others that are due and does not wait for the one it is in. Hold no lock that the
// callbacks take. It does not wait for an open that still runs for a forgotten track: *stop is true, and what it
// returns is closed.
void so_player_settle(so_player *p);
void so_player_unheard(so_player *p); // what plays now does not count as played
void so_player_set_playing(so_player *p, bool playing);
void so_player_next(so_player *p);
void so_player_previous(so_player *p);
void so_player_seek(so_player *p, u32 ms);
void so_player_set_repeat(so_player *p, u32 repeat);
void so_player_set_shuffle(so_player *p, bool shuffle);
void so_player_get(so_player *p, sotto_player *out);
// The order that is really played: no entry in it changes its place by itself. Right after more than 512 tracks were
// shuffled, the list can end early, 64 or more tracks ahead; SOTTO_EVENT_QUEUE comes when it is complete. A call that
// changes the queue in that moment waits for the rest to be mixed, which takes milliseconds.
sotto_queue *so_player_queue(so_player *p);
void so_player_go(so_player *p, u32 entry);
u32 so_player_remove(so_player *p, u32 entry);           // these return a number for so_player_undo
u32 so_player_move(so_player *p, u32 entry, u32 before);
u32 so_player_clear(so_player *p);
bool so_player_undo(so_player *p, u32 change);
u32 so_player_output_count(so_player *p);
i32 so_player_output(so_player *p, u32 index, sotto_output *out); // SOTTO_ANY: the one in use
i32 so_player_use_output(so_player *p, const char *id);
void so_player_set_volume(so_player *p, float volume);
void so_player_set_muted(so_player *p, bool muted);
void so_player_equaliser(so_player *p, float db[SOTTO_EQ_BANDS]);
void so_player_set_equaliser(so_player *p, const float db[SOTTO_EQ_BANDS]);
void so_player_set_sound(so_player *p, const sotto_sound *sound);
// SOTTO_DSD_DOP allows DoP for this one output ("": the one the system chooses now). The audio engine alone decides
// whether a track really goes out as DoP.
i32 so_player_set_dsd(so_player *p, const char *output, u32 how);
u32 so_player_dsd(so_player *p, const char *output);
void so_player_path(so_player *p, sotto_path *out);       // exact is 1 only when steps is 0 or SOTTO_PATH_DOP
// The app is in the background: wake up as seldom as possible. Ends with the next play, pause, seek or change of
// volume, among others.
void so_player_rest(so_player *p);
#endif
