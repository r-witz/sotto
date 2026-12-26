// Which tracks are liked. Rows say it too, but they are as old as their list; what changed since is kept here.
import { SvelteMap } from 'svelte/reactivity';
import { Kind, type Change, type Id, type Track } from 'sotto';
import { library } from './library.svelte';

const changed = new SvelteMap<Id, boolean>();

library.onOpen(() => {
  library.api.on('source', () => changed.clear());
  // Also when a server or an undo changed it.
  library.api.on('likes', async ({ id }) => {
    if (!id) return changed.clear();
    const [row] = await library.api.rows(Kind.TRACK, Uint32Array.of(id));
    if (row?.id) changed.set(id, row.liked);
  });
});

export const isLiked = (track: Track): boolean => changed.get(track.id) ?? track.liked;

export function toggleLike(track: Track): Promise<Change> {
  const liked = !isLiked(track);
  changed.set(track.id, liked);
  return library.api.like(Kind.TRACK, track.id, liked);
}
