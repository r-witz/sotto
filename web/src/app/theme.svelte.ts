// Light or dark. index.html sets it before the first picture is drawn, from the same place.
import { MediaQuery } from 'svelte/reactivity';

export type Choice = 'light' | 'dark' | 'system';
const KEY = 'sotto.theme';

const system = new MediaQuery('(prefers-color-scheme: light)');
let choice = $state<Choice>((localStorage.getItem(KEY) as Choice | null) ?? 'system');

export const theme = {
  get choice(): Choice { return choice; },
  set choice(next: Choice) { choice = next; localStorage.setItem(KEY, next); },
  get light(): boolean { return choice === 'system' ? system.current : choice === 'light'; },
};
