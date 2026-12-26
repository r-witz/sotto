// Puts the icons into index.html, so that they are there with the first picture and cost no request.
import { readFileSync } from 'node:fs';
import path from 'node:path';
import type { Plugin } from 'vite';

export function icons(): Plugin {
  const file = path.resolve(import.meta.dirname, '../src/shared/icons.svg');
  const hidden = '<svg width="0" height="0" style="position:absolute" aria-hidden="true"';
  return { name: 'icons', transformIndexHtml: (html) => html.replace('<!-- icons -->', () => readFileSync(file, 'utf8').replace(/<!--.*?-->/s, '').trim().replace('<svg', hidden)) };
}
