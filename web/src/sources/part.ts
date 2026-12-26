// Everything about where the music comes from: the first start, signing in, Settings. Most days nobody needs it, so it is loaded on demand.
import { Part } from '$/app/part.svelte';

export const sources = new Part(() => import('./index'));
