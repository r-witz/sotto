// What the menus of albums, playlists, artists and tracks have in common.
import { Kind, type Id, type Playlist } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import { openMenu, say, sayChange, type MenuItem, type Place } from '$/ui/overlay.svelte';

export interface Thing { kind: Kind; id: Id; name: string }

/** The buttons side by side that all of them have. */
export const addToPlaylist = (place: Place, thing: Thing): MenuItem => ({ large: true, icon: 'plus', text: text.menuPlaylist, run: () => void choosePlaylist(place, thing) });

/** Only a server has something to download. */
export async function downloadItems({ kind, id, name }: Thing): Promise<MenuItem[]> {
  if (!library.source.canDownload) return [];
  const { api } = library, state = await api.downloadState(kind, id), here = state.tracks > 0 && state.done === state.tracks;
  return [{
    large: true, on: here, icon: here ? 'downloaded' : 'download', text: here ? text.menuDownloaded : text.menuDownload,
    run: () => {
      if (here) return void sayChange(text.messageRemovedFromDevice, api.download(kind, id, false));
      void api.download(kind, id, true);
      say(text.messageDownloading(name));
    },
  }];
}

export const queueItems = ({ kind, id, name }: Thing): MenuItem[] => [
  { icon: 'next', text: text.menuPlayNext, run: () => void sayChange(text.messageWillPlayNext(name), library.api.playNext(kind, id)) },
  { icon: 'queue', text: text.menuAddToQueue, run: () => void sayChange(text.messageAddedToQueue(name), library.api.playLast(kind, id)) },
];

async function choosePlaylist(place: Place, { kind, id }: Thing): Promise<void> {
  const { api } = library, list = await api.list(Kind.PLAYLIST, { first: 1000 });
  const playlists: Playlist[] = [];
  for (let i = 0; i < list.count; i++) { const playlist = list.row(i); if (playlist?.canEdit) playlists.push(playlist); }
  const add = (playlist: Id, title: string) => sayChange(text.messageAddedToPlaylist(title), api.playlistAdd(playlist, kind, id));
  openMenu(place, {
    label: text.playlistAddTo,
    items: [
      { heading: text.playlistAddTo },
      { icon: 'plus', text: text.menuNewPlaylist, run: async () => { const title = text.playlistNewName; await add(await api.newPlaylist(title), title); } },
      ...playlists.map(({ id: playlist, title, tracks }) => ({ icon: 'list' as const, text: title, detail: text.countTracks(tracks), run: () => void add(playlist, title) })),
    ],
  });
}
