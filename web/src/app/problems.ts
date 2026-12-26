// Says what went wrong while nobody was looking at a dialog: a track that cannot be played, a server that asks to sign in again, a full disk.
import { Kind, Problem } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import { more } from './more.svelte';
import { say } from '$/ui/overlay.svelte';
import { sourceName } from './names';

/** Asks once per start. Settings says it all the time. */
let asked = false;

async function track(problem: Problem, id: number): Promise<void> {
  const { api } = library;
  // The notice about the folder is on the screen already. If one more press is enough for the browser, ask at once.
  const folder = library.folders.find(({ state }) => state === 'waits' || state === 'choose');
  if (folder) return folder.state === 'waits' ? api.allowFolder(folder.name) : undefined;
  if (problem === Problem.NO_CONNECTION) return gone();
  const [row] = await api.rows(Kind.TRACK, Uint32Array.of(id));
  const name = row?.title ?? '';
  say(problem === Problem.NOT_FOUND ? text.problemFileMissing(name) : text.problemBadFile(name));
}

/** Once per start. */
function signedOut(): void {
  const { type } = library.source;
  if (!asked) say(text.problemSignInAgain(sourceName(type)), async () => (await more.load()).openSignIn(type), text.signInSignIn);
  asked = true;
}

/** So long may a track wait for its server before the app looks whether that is still there, in ms. */
const WAITS = 2000;

/** A track that waits for a server is no problem to the backend: it asks again until there is an answer. */
function watchServer(): void {
  let timer = 0, told = false;
  const look = () => {
    const { playing, waiting } = library.api.player, waits = playing && waiting;
    if (!waits) { clearTimeout(timer); timer = 0; } else timer ||= window.setTimeout(library.ask, WAITS);
    if (library.scan.problem === Problem.SIGN_IN) signedOut();
    if (!library.offline) told = false; else if (waits && !told) { told = true; gone(); }
  };
  library.onChange(['player', 'track', 'scan', 'source'], look);
  look(); // something may have gone wrong already
}
const gone = () => say(text.problemServerGone(sourceName(library.source.type)), () => { library.ask(); void library.api.setPlaying(true); }, text.problemTryAgain);

export function watchProblems(): void {
  watchServer();
  library.api.on('problem', ({ problem, kind, id }) => {
    if (problem === Problem.SIGN_IN) signedOut();
    else if (problem === Problem.NO_SPACE) say(kind === Kind.TRACK ? text.downloadNoSpace : text.problemDiskFull);
    else if (kind === Kind.TRACK) void track(problem, id);
  });
}
