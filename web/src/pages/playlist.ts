import { Kind, type Playlist, type Track } from 'sotto';
import { page } from '$/app/page';
import { playlistTitle } from '$/app/names';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import Component from './Playlist.svelte';

export interface PlaylistData { playlist: Playlist; tracks: Rows<Track> }

export default page<PlaylistData>({
  component: Component,
  within: '/playlists',
  refresh: ['library', 'source', 'likes', 'playlists', 'downloads'],
  async load(id, old) {
    const { api } = library;
    const [[playlist], list] = await Promise.all([api.rows(Kind.PLAYLIST, Uint32Array.of(id)), api.list(Kind.TRACK, { of: Kind.PLAYLIST, id })]);
    return playlist?.id ? { playlist, tracks: await new Rows(list).inPlaceOf(old?.tracks) } : null;
  },
  title: ({ playlist }) => playlistTitle(playlist),
  cover: ({ playlist }) => playlist.cover[0] ?? 0,
});
