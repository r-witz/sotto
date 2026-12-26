// Which tracks are liked. Rows say it too, but they are as old as their list; what changed since is kept here.
import { Kind, type Change, type Id, type Track } from 'sotto';
import { library } from './library.svelte';

let changed = $state.raw<ReadonlyMap<Id, boolean>>(new Map());
const change = (id: Id, liked: boolean) => { changed = new Map(changed).set(id, liked); };
const forget = () => { changed = new Map(); };

library.onOpen(() => {
  library.api.on('source', forget);
  // Also when a server or an undo changed it.
  library.api.on('likes', async ({ id }) => {
    if (!id) return forget();
    const [row] = await library.api.rows(Kind.TRACK, Uint32Array.of(id));
    if (row?.id) change(id, row.liked);
  });
});

export const isLiked = (track: Track): boolean => changed.get(track.id) ?? track.liked;

export function toggleLike(track: Track): Promise<Change> {
  const liked = !isLiked(track);
  change(track.id, liked);
  return library.api.like(Kind.TRACK, track.id, liked);
}
