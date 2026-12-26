// What lies over the page: one menu or dialog at a time, and one message.
import type { Component } from 'svelte';
import type { Change, Id, Playlist } from 'sotto';
import type { IconName } from '$/shared/icons';
import { more } from '$/app/more.svelte';
import { library } from '$/backend/library.svelte';
import { messageCannotUndo, messageUndo, problemNoConnection } from '$/shared/texts';
import { toastLongTime, toastShortTime } from '$/shared/tokens';

export interface MenuItem {
  text: string;
  detail?: string;
  icon?: IconName;
  /** Its cover, in the place of the icon. */
  playlist?: Playlist;
  /** Chosen: a tick, or the accent colour on a large button. */
  on?: boolean;
  /** One of the buttons side by side at the top. */
  large?: boolean;
  /** Removes something. */
  danger?: boolean;
  run(): void;
}
/** A line of text above some items: small, or as the title of the menu. */
export interface MenuHeading { heading: string; title?: boolean }
/** A thin line between two groups. */
export interface MenuLine { line: true }
export interface MenuContent {
  /** For screen readers. */
  label: string;
  /** What the menu is about. */
  head?: { cover: Id; title: string; detail: string; round?: boolean; playlist?: Playlist };
  /** Something longer to read above the items. */
  intro?: Component;
  items: readonly (MenuItem | MenuHeading | MenuLine)[];
}
/** Where a menu opens: next to an element, or at the pointer. */
export type Place = Element | { x: number; y: number };

export interface DialogOptions {
  /** Narrower, for a question or a few fields. */
  small?: boolean;
  /** What the component gets as its property `data`. */
  data?: unknown;
  /** Runs when it closes, for whatever reason. */
  onclose?(): void;
}
type Dialog = DialogOptions & { component: Component<{ data: any }>; label: string };

let menu = $state.raw<{ place: Place; content: MenuContent } | null>(null);
let dialog = $state.raw<Dialog | null>(null);
let message = $state.raw<{ text: string; action: string; run?: () => void } | null>(null);
let timer = 0;
/** Takes back the last change, also when its message has gone. */
let undoLast: (() => void) | null = null;
/** Gets the focus back when the menu closes. */
let before: HTMLElement | null = null;

export const overlay = {
  get menu() { return menu; },
  get dialog() { return dialog; },
  get message() { return message; },
};

const opens = () => { if (!menu && !dialog) before = document.activeElement as HTMLElement | null; };

/** Takes away the dialog that is open. */
function drop(): void {
  const was = dialog;
  dialog = null;
  was?.onclose?.();
}

export function openMenu(place: Place, content: MenuContent): void {
  opens();
  more.load().then(() => { drop(); menu = { place, content }; }, () => say(problemNoConnection)); // what draws it is not in the first file
}
export function openDialog(component: Component<{ data: any }>, label: string, { small, data, onclose }: DialogOptions = {}): void {
  opens();
  drop();
  menu = null;
  dialog = { component, label, small, data, onclose };
}
export function closeOverlay(): void {
  if (!menu && !dialog) return;
  menu = null;
  drop();
  before?.focus({ preventScroll: true });
  before = null;
}

/** Tells what happened. `run` takes it back. With `action`, the name of a button, it is something else that helps. */
export function say(text: string, run?: () => void, action?: string): void {
  clearTimeout(timer);
  if (run && !action) undoLast = run;
  message = { text, action: action ?? messageUndo, run: run && (action ? () => { hush(); run(); } : undo) };
  timer = window.setTimeout(hush, run ? toastLongTime : toastShortTime);
}
function hush(): void { clearTimeout(timer); message = null; }

export function undo(): void {
  const run = undoLast;
  undoLast = null;
  hush();
  run?.();
}

/** The same for a change that the backend can undo. A change of 0 means that nothing changed. */
export async function sayChange(text: string, change: Promise<Change>): Promise<void> {
  const back = noteChange(change);
  if (await change) say(text, back);
}

/** For a change that everybody can see without words: Ctrl+Z takes it back, also before the backend has answered. Returns how. */
export function noteChange(change: Promise<Change>): () => void {
  hush(); // the button of an older message would now undo this change
  return (undoLast = async () => {
    const number = await change;
    if (number) library.api.undo(number).catch(() => say(messageCannotUndo));
  });
}
