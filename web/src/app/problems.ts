// Says what went wrong while nobody was looking at a dialog: a track that cannot be played, a server that asks to sign in again, a full disk.
import { Kind, Problem } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import { sources } from '$/sources/part';
import { say } from '$/ui/overlay.svelte';
import { sourceName } from './names';

/** Asks once per start. Settings says it all the time. */
let asked = false;

async function track(problem: Problem, id: number): Promise<void> {
  const { api } = library;
  // The notice about the folder is on the screen already. If one more press is enough for the browser, ask at once.
  const folder = library.folders.find(({ state }) => state === 'waits' || state === 'choose');
  if (folder) return folder.state === 'waits' ? api.allowFolder(folder.name) : undefined;
  if (problem === Problem.NO_CONNECTION) return say(text.problemServerGone(sourceName(library.source.type)), () => { void api.scan(); void api.setPlaying(true); }, text.problemTryAgain);
  const [row] = await api.rows(Kind.TRACK, Uint32Array.of(id));
  const name = row?.title ?? '';
  say(problem === Problem.NOT_FOUND ? text.problemFileMissing(name) : text.problemBadFile(name));
}

export function watchProblems(): void {
  library.api.on('problem', ({ problem, kind, id }) => {
    if (problem === Problem.SIGN_IN) {
      const { type } = library.source;
      if (!asked) say(text.problemSignInAgain(sourceName(type)), async () => (await sources.load()).openSignIn(type), text.signInSignIn);
      asked = true;
    } else if (problem === Problem.NO_SPACE) say(kind === Kind.TRACK ? text.downloadNoSpace : text.problemDiskFull);
    else if (kind === Kind.TRACK) void track(problem, id);
  });
}
