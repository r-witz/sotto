// Installing the app from its own page. Chromium offers that with an event; in Firefox and Safari it is only in the menu of the browser.
import { library } from '$/backend/library.svelte';
import { pathOf, router } from './router.svelte';

interface Offer extends Event { prompt(): Promise<unknown> }

let offer = $state.raw<Offer | null>(null);
addEventListener('beforeinstallprompt', (event) => { event.preventDefault(); offer = event as Offer; });
addEventListener('appinstalled', () => { offer = null; });

/** What starts an installed app, in Chromium. */
declare const launchQueue: { setConsumer(run: (launch: { targetURL?: string }) => void): void };
// A shortcut of its icon opens its page in the window that is there already, so that the music goes on. The icon itself only brings that window to the front.
if ('launchQueue' in window) library.onOpen(() => launchQueue.setConsumer(({ targetURL }) => {
  const path = pathOf(new URL(targetURL ?? location.href));
  if (path !== '/') router.go(path);
}));

export const install = {
  get possible(): boolean { return offer !== null; },
  run(): void { void offer?.prompt(); offer = null; },
};
