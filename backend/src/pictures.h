// Covers at the size they are drawn, and the looks (page colours) made from them. Those used last stay in memory.
// Others are made by worker threads, and the last one asked for comes first.
#ifndef SO_PICTURES_H
#define SO_PICTURES_H
#include "base.h"
#include "image.h"

typedef struct so_picture_ask {
    u64 key;            // of the picture, not of the album: a new picture has a new key, and no two sources share one
    sotto_id cover;     // only passed on to ready
    const char *from;   // a path, or the name the server has for it; copied
    bool inside;        // the picture is inside the music file at that path
    bool remote;        // from a server: fetch is called
    u64 source;         // only passed on to fetch
} so_picture_ask;

typedef struct so_pictures_env {
    void *user;
    const sotto_files *files;
    void *files_user;
    so_cache *cache;                                         // NULL: nothing is kept on disk
    // Both functions are called without any lock held.
    // ready: a picture is ready or has failed, so ask again. cover 0: ask again for all covers on the screen.
    // fetch: get the picture from the server and pass it to so_pictures_give. It should be at least side pixels large,
    // if the server has one.
    void (*ready)(void *user, sotto_id cover);
    void (*fetch)(void *user, const so_picture_ask *ask, u32 side);
} so_pictures_env;

typedef struct so_pictures so_pictures;
// threads 0: nothing is made until so_pictures_step is called.
// keep_bytes: how much memory the pictures may take. most_bytes: the same for a moment, with those that were just asked for.
so_pictures *so_pictures_new(const so_pictures_env *env, u32 threads, size_t keep_bytes, size_t most_bytes);
void so_pictures_free(so_pictures *p);                       // pictures that a caller still holds stay valid
// These three never wait for a picture. They return 1 when it is ready, 0 when it is not ready yet, or a problem. What
// is ready is returned within microseconds.
i32 so_pictures_cover(so_pictures *p, const so_picture_ask *ask, u32 side, sotto_picture *out);
i32 so_pictures_look(so_pictures *p, const so_picture_ask *ask, bool light, sotto_look *out); // ask NULL: the neutral look
i32 so_pictures_file(so_pictures *p, const so_picture_ask *ask, u32 side, char *path, size_t room);
// The answer to fetch. The bytes are copied.
void so_pictures_give(so_pictures *p, u64 key, u32 side, i32 problem, const void *bytes, size_t size);
void so_pictures_drop(so_pictures *p);                       // the source has changed: what was asked for is no longer wanted
void so_pictures_again(so_pictures *p);                      // there is a new token: what was refused can be asked for again
void so_pictures_rest(so_pictures *p);                       // frees the pictures in memory
// Also deletes all pictures on disk, as when an account is removed. Waits for the disk.
void so_pictures_clear(so_pictures *p);
bool so_pictures_step(so_pictures *p);                       // makes one picture on this thread; false: there was nothing to do
#endif
