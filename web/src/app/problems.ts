// Says what went wrong while nobody was looking at a dialog: a track that cannot be played, a server that asks to sign in again, a full disk.
import { Kind, Problem, type Events } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import { more } from './more.svelte';
import { miss } from '$/sources/closed.svelte';
import { say } from '$/ui/overlay.svelte';
import { sourceName } from './names';

/** Asks once per start. Settings says it all the time. */
let asked = false;

async function track(problem: Problem, id: number): Promise<void> {
  if (problem === Problem.NO_CONNECTION) return gone();
  if (problem === Problem.NOT_FOUND && miss(id)) return;
  const [row] = await library.api.rows(Kind.TRACK, Uint32Array.of(id));
  const name = row?.title ?? '';
  say(problem === Problem.NOT_FOUND ? text.problemFileMissing(name) : text.problemBadFile(name));
}

/** Once per start. */
function signedOut(): void {
  const { type } = library.source;
  if (!asked) say(text.problemSignInAgain(sourceName(type)), async () => (await more.load()).openSignIn(type), text.signInSignIn);
  asked = true;
}

const gone = () => say(text.problemServerGone(sourceName(library.source.type)), () => void library.api.setPlaying(true), text.problemTryAgain);

/** What no event says. Runs once the app is there. */
export function watch(): void {
  const look = () => { if (library.scan.problem === Problem.SIGN_IN) signedOut(); };
  library.onChange(['scan'], look);
  look(); // it may have happened already
  let full = false;
  library.onChange(['downloads'], async () => {
    const before = full;
    full = (await library.api.downloadState(Kind.EVERYTHING, 0)).problem === Problem.NO_SPACE;
    if (full && !before) say(text.downloadNoSpace);
  });
}

/** For each problem that the backend tells. */
export function tell({ problem, kind, id }: Events['problem']): void {
  if (problem === Problem.SIGN_IN) signedOut();
  else if (problem === Problem.NO_SPACE) say(kind === Kind.TRACK ? text.downloadNoSpace : text.problemDiskFull);
  else if (kind === Kind.TRACK) void track(problem, id);
}
