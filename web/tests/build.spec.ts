// What the built files must be like.
import { readdirSync, readFileSync } from 'node:fs';
import { homedir, userInfo } from 'node:os';
import path from 'node:path';
import { brotliCompressSync } from 'node:zlib';
import { expect, test } from '@playwright/test';

const folder = path.resolve(import.meta.dirname, '../dist');
const files = readdirSync(folder, { recursive: true, encoding: 'utf8' }).filter((name) => /\.\w+$/.test(name));
const read = (form: RegExp) => files.filter((name) => form.test(name)).map((name) => readFileSync(path.join(folder, name)));

test('the app is less than 50 KB of compressed JavaScript', () => {
  // Everything together, also what is loaded on demand and the service worker (worker.js). Without the backend's files: their names are backend, worker and worklet.
  const size = read(/(^|\/)(?!(?:backend|worker|worklet)-)[^/]*\.js$/).reduce((sum, file) => sum + brotliCompressSync(file).length, 0);
  console.log(`${(size / 1000).toFixed(1)} KB with Brotli`);
  expect(size).toBeGreaterThan(1000);
  expect(size).toBeLessThan(50_000);
});

test('the frosted glass survives in the style sheet', () => {
  const css = read(/\.css$/).join('\n');
  // Vite's minifier drops the standard property when it comes before the one with the prefix. Firefox knows only the standard one.
  const count = (form: RegExp) => css.match(form)?.length ?? 0;
  expect(count(/[;{]backdrop-filter:(?!none)/g)).toBeGreaterThan(3);
  expect(count(/[;{]backdrop-filter:/g)).toBe(count(/-webkit-backdrop-filter:/g));
});

test('nothing tells on whose computer it was built', () => {
  for (const name of files) {
    const text = readFileSync(path.join(folder, name), 'latin1');
    for (const secret of [homedir(), userInfo().username]) expect(text.includes(secret), `${secret} in ${name}`).toBe(false);
  }
});
