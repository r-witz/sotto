// The service worker: keeps the app itself on this device, so that it starts without a network and always with files that belong together. The music and the
// library are not its business. build/worker.ts makes it into worker.js and fills in the list of files.
const worker = self as unknown as ServiceWorkerGlobalScope;
declare const FILES: string[];
declare const VERSION: string;

const NAME = 'sotto-' + VERSION, PAGE = './';

/** Files in assets have their contents in their name. Those of the version before are taken over. */
async function keep(cache: Cache, file: string): Promise<void> {
  const old = file.startsWith('assets/') && (await caches.match(file, { ignoreVary: true }));
  await (old ? cache.put(file, old) : cache.add(new Request(file, { cache: file.startsWith('assets/') ? 'default' : 'reload' })));
}

worker.addEventListener('install', (event) => {
  // All of them, or the version before stays.
  event.waitUntil(caches.open(NAME).then((cache) => Promise.all([PAGE, ...FILES].map((file) => keep(cache, file)))));
});

worker.addEventListener('activate', (event) => {
  event.waitUntil(caches.keys().then(async (names) => {
    await Promise.all(names.filter((name) => name.startsWith('sotto-') && name !== NAME).map((name) => caches.delete(name)));
    await worker.clients.claim();
  }));
});

worker.addEventListener('fetch', (event) => {
  const { request } = event;
  // Everything else, such as music from a server, goes its own way.
  if (request.method !== 'GET' || !request.url.startsWith(worker.registration.scope) || request.cache === 'no-store') return;
  const page = request.mode === 'navigate';
  event.respondWith(caches.open(NAME).then((cache) => cache.match(page ? PAGE : request, { ignoreVary: true, ignoreSearch: true })).then((kept) => kept ?? fetch(request)));
});

worker.addEventListener('message', ({ data, ports: [port] }) => {
  if (!port) return void worker.skipWaiting();
  // Whether anything answers at an address. The page cannot find that out itself: see src/sources/explain.ts.
  fetch(data as string, { mode: 'no-cors', cache: 'no-store' }).then(() => port.postMessage(true), () => port.postMessage(false));
});
