// Folders that the browser does not open by itself: some browsers ask again after every start, others forget the folder altogether. Both need a click.
import { Source, type FolderState, type Id } from 'sotto';
import { library } from '$/backend/library.svelte';
import { choose } from './folders.svelte';

/** Tracks that are missed within this time, in ms, belong to one press: the player goes through its whole queue at once. */
const TOGETHER = 1000;

/** Put off until something in one of them is to be played. */
let later = $state.raw(false);
/** The track that shall play once its folder is open, and when a track was missed last. */
let wanted: Id = 0, missed = 0;

const first = (): FolderState | undefined =>
  library.source.type === Source.LOCAL ? library.folders.find(({ state }) => state === 'waits' || state === 'choose') : undefined;

export const closed = {
  /** The folder to ask for. */
  get folder(): FolderState | undefined { return later ? undefined : first(); },
  putOff(): void { later = true; wanted = 0; },
};

/** Opens a folder. Call it from a click. */
export async function open({ name, state }: FolderState): Promise<void> {
  if (state !== 'waits') return choose(true);
  await library.api.allowFolder(name);
  if (first()?.state === 'waits') wanted = 0; // the user said no
}

/** Called for a track that cannot be found. True if the reason is a closed folder: that is asked for then, and the track plays when it is open. */
export function miss(id: Id): boolean {
  const folder = first(), again = Date.now() - missed < TOGETHER;
  if (!folder) return false;
  missed = Date.now();
  if (again) return true;
  wanted = id;
  later = false;
  void library.api.setPlaying(false);
  // A press on Play is enough for this browser to ask. To choose a folder it wants a press on the notice.
  if (folder.state === 'waits') void open(folder);
  return true;
}

library.onOpen(() => library.api.on('folders', async () => {
  const { api } = library, id = wanted;
  if (!id || !library.folders.some(({ state }) => state === 'ready') || first()) return;
  wanted = 0;
  const at = (await api.queue()).tracks.indexOf(id);
  if (at < 0) return;
  await api.queueGo(at);
  await api.setPlaying(true);
}));
