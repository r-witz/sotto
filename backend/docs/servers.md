# Music servers

Sotto works with Navidrome and other servers that speak Subsonic, with Jellyfin, and with Plex. One source is in use at
a time: local files or one server. Each source keeps its own likes, playlists, pins and history, which are there again
when it is chosen again.

## How syncing works

**Reading.** After signing in, the whole library is read once and kept on the device. From then on lists and search are
as quick as with local files, and work without a connection. Later syncs first ask
whether anything changed there, and read the library again only if it did.

**Writing.** Likes, playlists and plays are changed on the device at once and sent in the background, in order. They wait
when there is no connection, also across a restart.

**Both at once.** When a playlist was changed on both sides, the changes are merged: what either side added is kept, and
what either side removed goes. This works for a playlist of any length.

**Lost answers.** When the app is closed or the connection breaks after a server has done something, Sotto first looks
whether it was done. Where that cannot be seen, it asks again. In 9 of 1,284 simulated cases a new playlist or a play then
exists twice. Nothing is lost.

**Playing.** Tracks play while they arrive, and are kept in the cache. Downloads are kept until they are removed. The
files of a removed download stay for ten more minutes, so that undoing it needs no connection.

**No connection.** When a server has not answered for five seconds, or a sync has failed, `connected` of
`sotto_get_source` becomes 0. The queue then goes on to the next track that is on the device, or stops where it was if
there is none, and one `SOTTO_EVENT_PROBLEM` with `SOTTO_NO_CONNECTION` names the first track that could not be played.
A track that already plays waits up to a minute for more. Sotto looks for the server after 5 seconds, then less and less
often, at least every 5 minutes, and at once when a track is played.

## hifi-api

[hifi-api](https://github.com/r-witz/hifi-api) gives access to Tidal, and is used in a simpler way. Sign in with its address and the key of
this device, one of `HIFI_KEYS`.

- Nothing is synced. A search asks the server too, and what it finds is added to the library. Opening an album or an artist loads the rest.
  So lists and Home show what was found so far.
- Likes, playlists and plays stay on this device. **Signing out deletes them.**
- Only an album that was opened is complete. Played straight from a search, it can have only the tracks that were found.
- Lossless music arrives in pieces and plays at once. Other formats play when all of it is there.
- The key goes only to hifi-api, never to the servers of Tidal that the music and the covers come from.
- Tested with a simulated server, not with a real Tidal account.

## What each server can do

| | Navidrome, Subsonic | Jellyfin | Plex |
|---|---|---|---|
| Written for | Navidrome 0.66 | 12.4; needs 10.9, and 10.10 for playlists | the documented API |
| Tested with a real server | yes | yes | **no**, only simulated |
| Sign in | password | password or code | code |
| Same track twice in a playlist | yes | no | no |
| Tells the server what is playing now | no | no | no |

## Good to know

**All servers**

- When a server refuses a change with an error of its own, the changes behind it wait until four syncs have worked. Then
  the refused one is dropped.
- A file replaced by another of the same size is not noticed if the server sends neither `ETag` nor `Last-Modified`.
- Setting a play count back to 0 on the server has no effect here: it looks the same as a server that does not count.
- A server reached under two addresses, such as `http://host` and `host:4533`, counts as two sources.

**Navidrome**

- After five wrong passwords it refuses every sign-in for 20 seconds, including the right one.

**Jellyfin**

- It only takes whole playlists, and can lose a change that follows another too closely. Sotto checks 1.5 seconds later. A
  track that another app adds in that time can be lost.

**Plex**

- It uses the older way to sign in, and takes the first server that the account owns.

## Adding a server

See [Architecture](architecture.md#adding-a-music-service).
