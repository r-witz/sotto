// What of the player is open: the large player over the page, or the panel next to it. Both have what comes next and the lyrics.
import { layout } from '$/app/layout.svelte';
import { router } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';

export type Side = 'queue' | 'lyrics';

/** In the large player: next to the cover, or on a phone in its place. */
let beside = $state.raw<Side | null>(null);
let panel = $state.raw(false);
/** What the panel shows, or showed last. */
let side = $state.raw<Side>('queue');

export const view = {
  get large(): boolean { return router.playerOpen && player.track !== null; },
  get beside() { return beside; },
  get panel() { return panel && !layout.phone; },
  get side() { return side; },
  set side(next: Side) { side = next; },

  open(what: Side | null = null): void { if (!player.track) return; beside = what; router.openPlayer(); },
  close(): void { router.closePlayer(); },
  /** Without a side: the panel as it was last. */
  togglePanel(what = side): void { panel = !panel || what !== side; side = what; },
  /** For a key: opens and closes it wherever it belongs now. */
  toggle(what: Side): void {
    if (this.large) beside = beside === what ? null : what;
    else if (layout.phone) this.open(what);
    else this.togglePanel(what);
  },
};
