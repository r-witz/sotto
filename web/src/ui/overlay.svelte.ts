// What lies over the page: one menu or dialog at a time, and one message.
import type { Component } from 'svelte';
import type { Change, Id } from 'sotto';
import type { IconName } from '$/shared/icons';
import { library } from '$/backend/library.svelte';
import { messageCannotUndo } from '$/shared/texts';
import { toastLongTime, toastShortTime } from '$/shared/tokens';

export interface MenuItem {
  text: string;
  detail?: string;
  icon?: IconName;
  /** Chosen: a tick, or the accent colour on a large button. */
  on?: boolean;
  /** One of the buttons side by side at the top. */
  large?: boolean;
  /** Removes something. */
  danger?: boolean;
  run(): void;
}
/** A line above some items. */
export interface MenuHeading { heading: string }
export interface MenuContent {
  /** For screen readers. */
  label: string;
  /** What the menu is about. */
  head?: { cover: Id; title: string; detail: string; round?: boolean; liked?: boolean };
  /** Something longer to read above the items. */
  intro?: Component;
  items: readonly (MenuItem | MenuHeading)[];
}
/** Where a menu opens: next to an element, or at the pointer. */
export type Place = Element | { x: number; y: number };

type Dialog = { component: Component; label: string };

let menu = $state.raw<{ place: Place; content: MenuContent } | null>(null);
let dialog = $state.raw<Dialog | null>(null);
let message = $state.raw<{ text: string; undo?: () => void } | null>(null);
let timer = 0;
/** Gets the focus back when the menu closes. */
let before: HTMLElement | null = null;

export const overlay = {
  get menu() { return menu; },
  get dialog() { return dialog; },
  get message() { return message; },
};

const opens = () => { if (!menu && !dialog) before = document.activeElement as HTMLElement | null; };

export function openMenu(place: Place, content: MenuContent): void { opens(); dialog = null; menu = { place, content }; }
export function openDialog(component: Component, label: string): void { opens(); menu = null; dialog = { component, label }; }
export function closeOverlay(): void {
  if (!menu && !dialog) return;
  menu = dialog = null;
  before?.focus({ preventScroll: true });
  before = null;
}

/** Tells what happened, and lets the user take it back if `undo` says how. */
export function say(text: string, undo?: () => void): void {
  clearTimeout(timer);
  message = { text, undo: undo && (() => { hush(); undo(); }) };
  timer = window.setTimeout(hush, undo ? toastLongTime : toastShortTime);
}
function hush(): void { clearTimeout(timer); message = null; }

/** The same for a change that the backend can undo. A change of 0 means that nothing changed. */
export async function sayChange(text: string, change: Promise<Change>): Promise<void> {
  const number = await change;
  if (number) say(text, () => library.api.undo(number).catch(() => say(messageCannotUndo)));
}
