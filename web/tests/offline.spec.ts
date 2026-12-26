import { cpSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import type { Server } from 'node:http';
import type { AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { serve } from '../tools/serve.ts';
import { expect, test } from './app.ts';

const dist = path.resolve(import.meta.dirname, '../dist');

test('the app starts without its server, and changes to a new version when it may', async ({ page }) => {
  const folder = mkdtempSync(path.join(tmpdir(), 'sotto-dist-'));
  cpSync(dist, folder, { recursive: true });
  let server: Server = await serve(0, folder);
  const { port } = server.address() as AddressInfo, address = `http://localhost:${port}/`;
  const stop = () => new Promise((done) => { server.close(done); server.closeAllConnections(); });
  /** Another version: its page can be told apart. */
  const publish = (version: string) => {
    for (const [file, from, to] of [['index.html', /<meta name="version"[^>]*>|(?=<\/head>)/, `<meta name="version" content="${version}">`], ['worker.js', /$/, `\n// ${version}`]] as const) {
      const at = path.join(folder, file);
      writeFileSync(at, readFileSync(at, 'utf8').replace(from, to));
      rmSync(at + '.br', { force: true });
    }
    // In a real build the name of the cache changes with the files.
    const at = path.join(folder, 'worker.js');
    writeFileSync(at, readFileSync(at, 'utf8').replace(/sotto-[\w-]*/, 'sotto-' + version));
  };
  const version = (name: string) => expect(page.locator('meta[name="version"]')).toHaveAttribute('content', name);
  const look = () => page.evaluate(async () => { await (await navigator.serviceWorker.ready).update(); });

  await page.goto(address);
  const welcome = page.getByRole('heading', { name: /Where is/ });
  await expect(welcome).toBeVisible();
  await expect.poll(() => page.evaluate(() => navigator.serviceWorker.controller !== null)).toBe(true);

  await stop();
  await page.goto(address + 'albums');
  await expect(welcome).toBeVisible();
  // The sound needs this, so the headers have to come with the kept page.
  expect(await page.evaluate(() => crossOriginIsolated)).toBe(true);

  // Found while the app runs: it asks.
  publish('two');
  server = await serve(port, folder);
  await look();
  await page.getByRole('button', { name: 'Start again' }).click();
  await version('two');
  await expect(welcome).toBeVisible();

  // Nobody answers. The next start changes by itself.
  publish('three');
  await look();
  await expect(page.getByRole('button', { name: 'Start again' })).toBeVisible();
  await version('two');
  await page.reload();
  await version('three');
  await expect(welcome).toBeVisible();

  await stop();
  rmSync(folder, { recursive: true, force: true });
});
