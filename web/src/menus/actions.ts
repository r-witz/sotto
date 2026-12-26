// What the menus of albums, playlists, artists and tracks have in common.
import { Kind, LIKED, type Id } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import { allPlaylists, makePlaylist } from './playlist.svelte';
import { openMenu, say, sayChange, type MenuItem, type Place } from '$/ui/overlay.svelte';

export interface Thing { kind: Kind; id: Id; name: string }

/** The buttons side by side that all of them have. */
export const addToPlaylist = (place: Place, thing: Thing): MenuItem => ({ large: true, icon: 'plus', text: text.menuPlaylist, run: () => void choosePlaylist(place, thing) });

/** Only a server has something to download. */
export async function downloadItems({ kind, id, name }: Thing): Promise<MenuItem[]> {
  if (!library.source.canDownload) return [];
  const { api } = library, { tracks, done, running } = await api.downloadState(kind, id), here = tracks > 0 && done === tracks;
  return [{
    large: true, on: here, icon: here ? 'downloaded' : 'download', text: here ? text.menuDownloaded : running ? text.downloadProgress(done, tracks) : text.menuDownload,
    run: () => {
      // While it is still on the way, this stops it.
      if (here || running) return void sayChange(text.messageRemovedFromDevice, api.download(kind, id, false));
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
  const all = await allPlaylists();
  const add = (playlist: Id, title: string) => sayChange(text.messageAddedToPlaylist(title), library.api.playlistAdd(playlist, kind, id));
  openMenu(place, {
    label: text.playlistAddTo,
    items: [
      { heading: text.playlistAddTo, title: true },
      { icon: 'plus', text: text.menuNewPlaylist, run: async () => { const made = await makePlaylist(all); if (made.id) await add(made.id, made.title); } },
      { line: true },
      // To like something there is the heart.
      ...all.filter((playlist) => playlist.canEdit && playlist.id !== LIKED)
        .map((playlist) => ({ playlist, text: playlist.title, detail: text.countTracks(playlist.tracks), run: () => void add(playlist.id, playlist.title) })),
    ],
  });
}
