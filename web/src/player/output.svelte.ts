// The menu of the output: the way of the sound from the file to the speakers.
import type { PathState } from 'sotto';
import { library } from '$/backend/library.svelte';
import { playerOutput } from '$/shared/texts';
import { openMenu, type Place } from '$/ui/overlay.svelte';
import SoundPath from './SoundPath.svelte';

let path = $state.raw<PathState>();
const read = async () => { path = await library.api.path(); };

export const output = { get path() { return path; } };

/** Opens when it is known what to show, so that the menu does not grow. */
export async function openOutput(place: Place): Promise<void> {
  await read();
  openMenu(place, { label: playerOutput, intro: SoundPath, items: [] });
}
/** Follows changes while it is open. */
export const followOutput = (): (() => void) => library.onChange(['track', 'player', 'outputs'], read);
