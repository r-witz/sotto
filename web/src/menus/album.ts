// The menu of an album, a playlist or an artist: they share one.
import { Kind, LIKED, type Album, type Artist, type Playlist } from 'sotto';
import { albumArtist, albumTitle, playlistTitle } from '$/app/names';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import { openMenu, sayChange, type MenuContent, type MenuItem, type Place } from '$/ui/overlay.svelte';
import { addToPlaylist, downloadItems, queueItems, type Thing } from './actions';

async function pinItem({ kind, id, name }: Thing): Promise<MenuItem> {
  const { api } = library, pins = await api.pins();
  const on = pins.ids.some((pin, i) => pin === id && pins.kinds![i] === kind);
  return { large: true, on, icon: 'pin', text: on ? text.menuPinned : text.menuPin, run: () => void sayChange(on ? text.messageUnpinned(name) : text.messagePinned(name), api.pin(kind, id, !on)) };
}

export async function openThingMenu(place: Place, thing: Thing, head: MenuContent['head'], extra: MenuItem[] = []): Promise<void> {
  openMenu(place, { label: thing.name, head, items: [await pinItem(thing), addToPlaylist(place, thing), ...(await downloadItems(thing)), ...queueItems(thing), ...extra] });
}

export const openAlbumMenu = (place: Place, album: Album): Promise<void> =>
  openThingMenu(place, { kind: Kind.ALBUM, id: album.id, name: albumTitle(album) }, { cover: album.cover, title: albumTitle(album), detail: albumArtist(album) });

export const openArtistMenu = (place: Place, artist: Artist): Promise<void> => {
  const name = artist.name || text.unknownArtist;
  return openThingMenu(place, { kind: Kind.ARTIST, id: artist.id, name }, { cover: artist.cover, title: name, detail: text.kindArtist, round: true });
};

export const openPlaylistMenu = (place: Place, playlist: Playlist): Promise<void> => {
  const name = playlistTitle(playlist);
  return openThingMenu(place, { kind: Kind.PLAYLIST, id: playlist.id, name }, { cover: playlist.cover[0] ?? 0, title: name, detail: text.kindPlaylist, liked: playlist.id === LIKED });
};
