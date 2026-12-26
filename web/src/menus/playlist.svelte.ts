// What can be done with a playlist as a whole.
import { Kind, type Id, type Playlist } from 'sotto';
import { router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { messagePlaylistDeleted, playlistNewName, playlistNewNameNumbered } from '$/shared/texts';
import { sayChange } from '$/ui/overlay.svelte';

/** The playlist whose page is in edit mode. */
let edited = $state.raw<Id>(0);
export const editing = {
  get id() { return edited; },
  set id(id: Id) { edited = id; },
  /** It was just made: the name waits to be typed. */
  fresh: false,
};

/** All playlists, the last changed first. */
export async function allPlaylists(): Promise<Playlist[]> {
  const list = await library.api.list(Kind.PLAYLIST);
  await list.load(0, list.count);
  return Array.from({ length: list.count }, (_, i) => list.row(i)!);
}

/** Makes one with the first name that is free. 0: it could not be made. */
export async function makePlaylist(playlists: readonly Playlist[]): Promise<{ id: Id; title: string }> {
  let title = playlistNewName;
  for (let n = 2; playlists.some((one) => one.title === title); n++) title = playlistNewNameNumbered(n);
  return { id: await library.api.newPlaylist(title), title };
}

export function editPlaylist(id: Id, fresh = false): void {
  editing.id = id;
  editing.fresh = fresh;
  if (router.shown?.path !== '/playlist/' + id) router.go('/playlist/' + id);
}

export async function newPlaylist(): Promise<void> {
  const { id } = await makePlaylist(await allPlaylists());
  if (id) editPlaylist(id, true);
}

export function deletePlaylist({ id, title }: Playlist): void {
  if (router.shown?.path === '/playlist/' + id) router.go('/playlists', { replace: true });
  void sayChange(messagePlaylistDeleted(title), library.api.deletePlaylist(id));
}
