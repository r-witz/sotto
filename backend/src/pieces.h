// Music that hifi-api describes in a manifest: a list of pieces that lie on Tidal's own servers. This gets the pieces one
// after the other and passes them on as if they were one file. It is used by stream.c only.
#ifndef SO_PIECES_H
#define SO_PIECES_H
#include "net.h"

typedef struct so_pieces so_pieces;
// Like so_net_ask, without a range: part gets the whole file with status 200, and done is called once at the end. url
// and headers are those of the manifest. The headers hold the key, so they are not sent to the servers of the pieces.
// On the thread of so_net_turn, like both functions here. NULL: no memory, and done is not called.
so_pieces *so_pieces_ask(so_net *n, const char *url, const char *const *headers, bool background, so_part part, so_answered done, void *user);
void so_pieces_cancel(so_pieces *p); // before done was called. Then neither part nor done is called any more
#endif
