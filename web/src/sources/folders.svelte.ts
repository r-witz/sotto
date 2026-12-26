// Adding and removing folders.
import { pick, type Folder, type FolderState } from 'sotto';
import { router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { messageCannotUndo, messageFolderRemoved, problemFolderNotAllowed } from '$/shared/texts';
import { toastLongTime } from '$/shared/tokens';
import { say } from '$/ui/overlay.svelte';

/** Off the screen already. The library forgets it when the message with Undo has gone, so that taking it back reads nothing again. */
let leaving = $state.raw('');
let timer = 0;

export const folders = {
  get shown(): readonly FolderState[] { return library.folders.filter(({ name }) => name !== leaving); },
};

export async function add(chosen: readonly Folder[]): Promise<void> {
  if (!chosen.length) return;
  router.go('/');
  for (const folder of chosen) {
    if (folder.name === leaving) keep();
    await library.api.addFolder(folder).catch(() => say(problemFolderNotAllowed));
  }
}

/** Lets the user choose a folder. Call it from a click. */
export async function choose(): Promise<void> {
  const folder = await pick().catch(() => say(problemFolderNotAllowed));
  if (folder) await add([folder]);
}

function keep(): void { clearTimeout(timer); leaving = ''; }

export function remove(name: string): void {
  void forget();
  leaving = name;
  timer = window.setTimeout(forget, toastLongTime);
  say(messageFolderRemoved(name), () => { if (leaving === name) keep(); else say(messageCannotUndo); });
}

async function forget(): Promise<void> {
  clearTimeout(timer);
  const name = leaving;
  if (!name) return;
  await library.api.removeFolder(name);
  if (leaving === name) leaving = '';
}
addEventListener('pagehide', () => void forget());
