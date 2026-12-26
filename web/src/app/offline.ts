// Starts the service worker (src/worker.ts), which keeps the app itself on this device, and changes to a new version at a moment that disturbs nobody.
import { webNewVersion, webStartAgain } from '$/shared/texts';
import { say } from '$/ui/overlay.svelte';

export async function keepApp(): Promise<void> {
  const { serviceWorker } = navigator;
  if (import.meta.env.DEV || !serviceWorker) return;
  const registration = await serviceWorker.register(import.meta.env.BASE_URL + 'worker.js').catch((error: unknown) => console.warn(error));
  if (!registration) return;
  /** The new version takes over, with all of its files. */
  const change = () => {
    serviceWorker.addEventListener('controllerchange', () => location.reload(), { once: true });
    registration.waiting?.postMessage('start');
  };
  // It was fetched during an earlier visit. Nothing plays yet, so nobody is disturbed.
  if (registration.waiting) return change();
  registration.addEventListener('updatefound', () => {
    const { installing } = registration;
    // Without one that works now this is the first, which has nothing to replace.
    if (serviceWorker.controller) installing?.addEventListener('statechange', () => { if (installing.state === 'installed') say(webNewVersion, change, webStartAgain); });
  });
}
