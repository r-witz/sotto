// Adding and removing folders.
import { pick, type Folder, type FolderState } from 'sotto';
import { library } from '$/backend/library.svelte';
import { messageCannotUndo, messageFolderRemoved, problemFolderNotAllowed } from '$/shared/texts';
import { toastLongTime } from '$/shared/tokens';
import { say } from '$/ui/overlay.svelte';

const LEAVING = 'sotto.leaving';
/** Off the screen already. The library forgets it when the message with Undo has gone, so that taking it back reads nothing again. Or at the next start, if the app is closed before. */
let leaving = $state.raw(localStorage.getItem(LEAVING) ?? '');
let timer = 0;
function leave(name: string): void { leaving = name; localStorage.setItem(LEAVING, name); }

export const folders = {
  get shown(): readonly FolderState[] { return library.folders.filter(({ name }) => name !== leaving); },
};

export async function add(chosen: readonly Folder[]): Promise<void> {
  for (const folder of chosen) {
    if (folder.name === leaving) keep();
    await library.api.addFolder(folder).catch(() => say(problemFolderNotAllowed));
  }
}

/** Lets the user choose a folder. Call it from a click. `every`: with the dialog that leaves no file out, but whose folder has to be chosen again after a reload. */
export async function choose(every = false): Promise<void> {
  const folder = await pick(every).catch(() => say(problemFolderNotAllowed));
  if (folder) await add([folder]);
}

function keep(): void { clearTimeout(timer); leave(''); }

export function remove(name: string): void {
  void forget();
  leave(name);
  timer = window.setTimeout(forget, toastLongTime);
  say(messageFolderRemoved(name), () => { if (leaving === name) keep(); else say(messageCannotUndo); });
}

async function forget(): Promise<void> {
  clearTimeout(timer);
  const name = leaving;
  if (!name) return;
  await library.api.removeFolder(name);
  if (leaving === name) leave('');
}
library.onOpen(() => void forget());
