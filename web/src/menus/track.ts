// The menu of a track.
import { Kind, type Track } from 'sotto';
import { artistOf } from '$/app/names';
import { router } from '$/app/router.svelte';
import { isLiked, toggleLike } from '$/backend/likes.svelte';
import * as text from '$/shared/texts';
import { openMenu, type MenuItem, type Place } from '$/ui/overlay.svelte';
import { addToPlaylist, downloadItems, queueItems } from './actions';

export async function openTrackMenu(place: Place, track: Track, extra: MenuItem[] = []): Promise<void> {
  const thing = { kind: Kind.TRACK, id: track.id, name: track.title }, liked = isLiked(track);
  const go = (path: string) => () => router.go(path);
  openMenu(place, {
    label: track.title,
    head: { cover: track.cover, title: track.title, detail: artistOf(track) },
    items: [
      { large: true, on: liked, icon: liked ? 'heart-fill' : 'heart', text: liked ? text.menuLiked : text.menuLike, run: () => void toggleLike(track) },
      addToPlaylist(place, thing),
      ...(await downloadItems(thing)),
      ...queueItems(thing),
      ...(track.album && (router.playerOpen || router.shown?.path !== '/album/' + track.album) ? [{ icon: 'album' as const, text: text.menuGoToAlbum, run: go('/album/' + track.album) }] : []),
      ...(track.artist ? [{ icon: 'artist' as const, text: text.menuGoToArtist, run: go('/artist/' + track.artist) }] : []),
      ...extra,
    ],
  });
}
