// Music files from a server: played while they load, kept in the cache, or kept for good (downloads).
// Every function may be called from any thread unless its comment says otherwise. None of them waits, except
// so_stream_io and the reads of the ae_io that it gives. Requests are made, and url is called, on the thread of
// so_net_turn.
#ifndef SO_STREAM_H
#define SO_STREAM_H
#include "base.h"
#include "net.h"
#include "audio.h"
#include "stream_disk.h"

typedef struct so_streams so_streams;
// cache: a folder that may be emptied at any time. It holds at most `most` bytes; the least recently used files go
// first. keep: the folder of downloads.
i32 so_streams_open(so_net *net, const char *cache, const char *keep, u64 most, bool manual, so_streams **out);
// disk is not copied and has to outlive the so_streams.
i32 so_streams_open_on(const so_stream_disk *disk, so_net *net, const char *cache, const char *keep, u64 most, bool manual, so_streams **out);
// Close in this order: every ae_io, so_streams_close, so_server_free, so_net_free, so_curl_free. The url and headers of
// an so_stream_from may point into the server.
// so_streams_close is called on the thread of so_net_turn, when no other call is running. Afterwards url is no longer
// called and headers are no longer read.
void so_streams_close(so_streams *s);
// Where a file comes from.
// name: of the file on disk, made from the track and the quality.
// url: called whenever a request is needed.
// size: what the library knows about the size, 0 for nothing. A file of more than 4 times that (but at least 64 MB), or
// of more than 1 GB when nothing is known, is SOTTO_BAD_FILE, so a server that never stops sending cannot fill the
// disk.
// pieces: at url is not the file, but a manifest that tells where its pieces are, see pieces.h.
typedef struct so_stream_from { u64 name; char *(*url)(void *user); const char *const *headers; void *user; u64 size; bool pieces; } so_stream_from;
#define SO_STREAM_NOT_YET 1 // manual mode only: nothing can be played yet, but the file is loading; try again soon
// Opens a file that ae_source can read while it is still loading. A read waits for missing bytes for up to a minute
// without any progress; a seek starts a new request at its place. Setting *stop ends all waiting within 20 ms, and the
// interrupt of the ae_io ends it at once. If the file changes on the server while it is played, all later reads fail.
i32 so_stream_io(so_streams *s, const so_stream_from *from, const volatile bool *stop, ae_io *out);
// Call this once the ae_io of so_stream_io is open: *stop is no longer read, and only interrupt ends the waiting.
void so_stream_opened(const ae_io *io);
// Loads the whole next track of the queue at full speed, as soon as the one that plays is loaded. Then the radio can
// sleep.
void so_stream_prefetch(so_streams *s, const so_stream_from *from);
// Downloads a file. At most two load at a time, and only while nothing that plays needs the connection. After a restart
// they go on once so_stream_keep is called again. A file has its final name only when it is complete.
i32 so_stream_keep(so_streams *s, const so_stream_from *from);
void so_stream_drop(so_streams *s, u64 name);
// The server has another file under this name now. A complete copy here is deleted and will be loaded again; whoever is
// reading it can go on.
void so_stream_stale(so_streams *s, u64 name);
// Is the download here? path gets its place. Also false when that is not known, or when path has no room for all of it.
bool so_stream_kept(so_streams *s, u64 name, char *path, size_t room);
// The problem that a Subsonic server reports as JSON, with status 200, instead of a file or a picture.
i32 so_told_in(const void *bytes, size_t size);
// SOTTO_OK: the download is here. SOTTO_NOT_FOUND: it is not, or the whole folder is missing. Any other problem: not
// known.
i32 so_stream_look(so_streams *s, u64 name);
typedef struct so_stream_state { bool running; u64 size, done; i32 problem; bool kept; } so_stream_state;
// kept: the download is here. so_stream_kept may return true a moment earlier; `changed` (below) is called once both
// agree.
void so_stream_get(so_streams *s, u64 name, so_stream_state *out);
// Called on the thread of so_net_turn when a download has changed.
void so_streams_on_change(so_streams *s, void (*changed)(void *user, u64 name), void *user);
// Called on the thread of so_net_turn after a request: whether the server answered it, and for how many ms it had been
// silent. Not called when that is not clear, for example after a page of a hotel.
void so_streams_on_answer(so_streams *s, void (*answer)(void *user, bool answered, double silent), void *user);
// false: the server cannot be reached for some time already. Until this is called with true, a file that is not here
// fails to open with SOTTO_NO_CONNECTION as soon as one more request fails, instead of waiting for a minute.
void so_streams_connected(so_streams *s, bool on);
void so_streams_ask(so_streams *s); // the user wants to play: the next file is asked for in any case, even if a request failed just now
void so_streams_metered(so_streams *s, bool on);                    // while on, downloads wait
void so_streams_retry(so_streams *s);                               // tries again now what had failed, for example when the connection is back
#if defined(SO_TEST)
extern void (*so_stream_test_wait)(void *user); // called instead of waiting, so a test with one thread can let time pass
extern void *so_stream_test_user;
extern void (*so_stream_test_poke)(void);       // called between the two times that poke takes the lock
extern u32 so_stream_test_k;                    // bytes in a KB for the sizes in stream.c, normally 1024
#endif
#endif
