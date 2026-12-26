// Installing the app from its own page. Chromium offers that with an event; in Firefox and Safari it is only in the menu of the browser.
interface Offer extends Event { prompt(): Promise<unknown> }

let offer = $state.raw<Offer | null>(null);
addEventListener('beforeinstallprompt', (event) => { event.preventDefault(); offer = event as Offer; });
addEventListener('appinstalled', () => { offer = null; });

export const install = {
  get possible(): boolean { return offer !== null; },
  run(): void { void offer?.prompt(); offer = null; },
};
