// What a page is. Every file in src/pages exports one; src/app/routes.ts lists them.
import type { Component } from 'svelte';
import type { Events, Id } from 'sotto';

export interface Page<Data = unknown> {
  /** Gets everything that the page needs before it is shown, so that nothing jumps. null: it does not exist (any more).
   * `old` is what this page shows now, when it is only read again. */
  load(id: number, old?: Data): Promise<Data | null>;
  /** After these events the page is read again, where it stands. */
  refresh: readonly (keyof Events)[];
  component: Component<{ data: Data }>;
  title(data: Data): string;
  /** The cover that lights the page. Without one, it is that of the track playing. */
  cover?(data: Data): Id;
  /** Which part of the sidebar, or tab on a phone, it belongs to. */
  within: string;
}

/** Only for the types: lets TypeScript find out what a page loads. */
export const page = <Data>(page: Page<Data>): Page<Data> => page;
