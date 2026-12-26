// What is searched for. The field is in the sidebar of a wide window, and on the page itself in a smaller one.
import { Kind } from 'sotto';
import { router } from './router.svelte';

/** Which results are shown: those of one kind, or some of all. */
export type Scope = Kind;
export const ALL = Kind.NOTHING, LYRICS = Kind.MIXED;

let text = $state.raw('');
let scope = $state.raw<Scope>(ALL);
let field: HTMLInputElement | undefined;
/** The field takes the focus as soon as it is there. */
let asked = false;

const here = () => router.shown?.page.within === '/search';
function focus() { asked = false; field!.focus(); field!.select(); }

export const search = {
  /** One of its pages is shown. */
  get here() { return here(); },
  get text() { return text; },
  get scope() { return scope; },
  set scope(kind: Scope) { scope = kind; },
  /** What the field says. On the page of a genre or a decade that is its name. */
  get value(): string { return !here() ? '' : router.shown!.path === '/search' ? text : router.title; },
  type(value: string): void {
    text = value;
    scope = ALL;
    if (router.shown?.path !== '/search') router.go('/search');
  },
  /** Goes to the page, with the focus in the field. */
  open(): void {
    if (!here()) { text = ''; router.go('/search'); }
    asked = true;
    if (field) focus();
  },
  attach(input: HTMLInputElement) {
    field = input;
    if (asked) focus();
    const key = (event: KeyboardEvent) => {
      const first = event.key === 'ArrowDown' && here() && document.querySelector<HTMLElement>('main .page :is(a, button, [role="radio"][aria-checked="true"]):not([tabindex="-1"])');
      if (first) { event.preventDefault(); first.focus(); }
      if (event.key === 'Enter') input.blur(); // takes the keyboard of a phone away
    };
    input.addEventListener('keydown', key);
    return () => { input.removeEventListener('keydown', key); if (field === input) field = undefined; };
  },
};
