// Pictures: decode, crop to a square, make smaller, write as JPEG, and keep the small ones in a cache on disk. The
// functions for images have no state and may run on any thread.
#ifndef SO_IMAGE_H
#define SO_IMAGE_H
#include "base.h"
#include "../include/sotto.h"

typedef struct so_image { u32 width, height; u8 *rgba; } so_image; // rgba is freed with so_free
bool so_image_size(const void *bytes, size_t size, u32 *width, u32 *height); // reads the header only
// Decodes JPEG (also progressive, CMYK and grey), PNG, WebP, GIF (the first frame) and BMP, and applies the EXIF orientation.
// side: the picture is cropped to the square in its middle and made side pixels large, but never enlarged. 0: the whole
// picture in its own size.
// Transparent parts are laid on black, and alpha is always 255. A file that is cut off is shown as far as it goes.
// Colour profiles are ignored.
// Limits: 100 million pixels, and 50 million for files that must be in memory as a whole (WebP, GIF, BMP, interlaced
// PNG). For lossy WebP, 16 million pixels, and 1024 pixels for each byte of the file: no real file has so few bytes,
// and a false size costs seconds.
i32 so_image_decode(const void *bytes, size_t size, u32 side, so_image *out);
// The same, but gives up soon, with SOTTO_NOT_FOUND, once *stop is true. stop is read atomically during the work. NULL:
// never.
i32 so_image_decode_until(const void *bytes, size_t size, u32 side, const bool *stop, so_image *out);
i32 so_image_shrink(const so_image *in, u32 side, so_image *out); // crops and shrinks in the same way, from pixels
i32 so_image_jpeg(const so_image *in, u32 quality, u8 **out, size_t *size); // quality 1 to 100; 90 for covers

// The picture cache: pictures by key (a cover) and variant (its size), in a few large files in a folder of its own. Any
// thread may use it, but only one process. It holds about `most` bytes; after that, the pictures that were put or read
// longest ago go first.
// A picture comes back exactly as it was put, or not at all, even after a crash or on a full disk. After a power cut,
// or when someone cuts or damages the files, it may be an older one that was put with the same key, but never a broken one.
// so_cache_open reads nothing. The first call after it reads the files, which takes a few ms, so make that call on a worker thread.
typedef struct so_cache so_cache;
i32 so_cache_open(const char *folder, u64 most, so_cache **out);
void so_cache_close(so_cache *c);
bool so_cache_get(so_cache *c, u64 key, u32 variant, u8 **out, size_t *size); // freed with so_free
u32 so_cache_above(so_cache *c, u64 key, u32 variant, u32 most); // the next variant of the key that is there, up to `most`, or 0
// SOTTO_BAD_ARGUMENT when the picture is empty or larger than an eighth of `most`; SOTTO_NO_SPACE when the disk is full.
i32 so_cache_put(so_cache *c, u64 key, u32 variant, const void *bytes, size_t size);
// Gives the path of a file that holds only this picture; false when the picture is not in the cache. The file stays
// until 16 others have been asked for or the cache is opened again. end: the end of its name, such as ".jpg", at most 7
// bytes. This writes to the disk: call it only on a worker thread.
bool so_cache_path(so_cache *c, u64 key, u32 variant, const char *end, char *out, size_t room);
// Gives the same path if so_cache_path has already made the file, it is still there, and the picture has not changed. Writes nothing.
bool so_cache_given(so_cache *c, u64 key, u32 variant, const char *end, char *out, size_t room);
// Removes all variants of a key.
void so_cache_forget(so_cache *c, u64 key);
// Deletes everything, in memory and on disk. Other threads may go on using the cache: they find nothing, and a put that
// began before this call leaves nothing behind. If the program ends in the middle, some of the newest pictures may
// stay. Any result but SOTTO_OK means that a file could not be deleted: nothing is given out, and the next call tries again.
i32 so_cache_clear(so_cache *c);
#endif
