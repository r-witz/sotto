// Reads the sources and turns them into plain values that every writer can use.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { layers } from './svg.mjs';

export const shared = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const LAYOUTS = ['phone', 'narrow', 'wide'];
export const THEMES = ['dark', 'light'];
// Which colours take the place of others for those who ask the system for more contrast: SCREENS.md, section 11.
export const MORE_CONTRAST = { text2: 'text', text3: 'text2', glass: 'sheet' };

const json = name => JSON.parse(fs.readFileSync(path.join(shared, name), 'utf8'));

// "#rrggbb" or "rgb(r g b / a)" to { r, g, b, a } with r, g, b from 0 to 255.
export function colour(text) {
  const hex = /^#([0-9a-f]{6})$/i.exec(text);
  if (hex) {
    const n = parseInt(hex[1], 16);
    return { r: n >> 16, g: (n >> 8) & 255, b: n & 255, a: 1 };
  }
  const rgb = /^rgb\((\d+) (\d+) (\d+) \/ ([\d.]+)\)$/.exec(text);
  if (!rgb) throw new Error('not a colour: ' + text);
  const [r, g, b, a] = rgb.slice(1).map(Number);
  return { r, g, b, a };
}

// A size is one number, or an object with phone and desktop, or with phone, narrow and wide.
const perLayout = (value, name) => {
  if (typeof value !== 'object') return { phone: value, narrow: value, wide: value };
  const { phone, desktop = null, narrow = desktop, wide = desktop } = value;
  if ([phone, narrow, wide].some(v => v === undefined || v === null)) throw new Error('missing layout: ' + name);
  return { phone, narrow, wide };
};
const each = (object, change) => Object.fromEntries(Object.entries(object).map(([k, v]) => [k, change(v, k)]));

export function readTokens() {
  const t = json('tokens.json');
  return {
    breakpoints: t.breakpoints,
    colours: each(t.colours, v => each(v, colour)),
    shadows: each(t.shadows, v => each(v, list => list.map(s => ({ x: 0, y: 0, blur: 0, spread: 0, inset: false, ...s, colour: colour(s.colour) })))),
    gradients: each(t.gradients, list => list.map(([at, alpha]) => ({ at, alpha }))),
    effects: t.effects,
    durations: t.motion.durations,
    curves: t.motion.curves,
    sizes: each(t.sizes, perLayout),
    columns: t.columns,
    type: each(t.type, (v, name) => {
      const styles = v.size ? { phone: v, narrow: v, wide: v } : perLayout(v, name);
      return each(styles, s => ({ tracking: 0, word: 0, digits: false, ...s }));
    }),
  };
}

export function readTexts() {
  const { texts } = json('texts.json');
  const all = Object.entries(texts).map(([key, value]) => {
    const plural = typeof value === 'object';
    const forms = plural ? value : { other: value };
    if (plural && (!forms.one || !forms.other)) throw new Error('a plural needs one and other: ' + key);
    const names = [...new Set(Object.values(forms).flatMap(f => [...f.matchAll(/\{(\w+)\}/g)].map(m => m[1])))];
    if (plural && !names.includes('n')) names.unshift('n');
    return { key, name: key.replace(/\.(\w)/g, (_, c) => c.toUpperCase()), forms, plural, names };
  });
  const seen = new Set();
  for (const { name } of all) if (seen.has(name)) throw new Error('two texts with the name ' + name); else seen.add(name);
  return all;
}

// The parts of a text: { text } or { name }.
export const parts = form => form.split(/(\{\w+\})/).filter(Boolean).map(p => (/^\{\w+\}$/.test(p) ? { name: p.slice(1, -1) } : { text: p }));
// Placeholders that hold a whole number; all others hold text.
export const isNumber = name => ['n', 'done', 'total', 'bits', 'kbps'].includes(name);

export function readIcons() {
  const folder = path.join(shared, 'icons');
  return fs.readdirSync(folder).filter(f => f.endsWith('.svg')).sort().map(file => {
    const svg = fs.readFileSync(path.join(folder, file), 'utf8').trim();
    const [, , width, height] = /viewBox="([^"]+)"/.exec(svg)[1].split(' ').map(Number);
    const id = file.replace('.svg', '');
    return { id, file, name: id.replace(/-(\w)/g, (_, c) => c.toUpperCase()), svg, width, height, layers: layers(svg) };
  });
}

export const snake = name => name.replace(/[A-Z]/g, c => '_' + c.toLowerCase());
export const kebab = name => name.replace(/[A-Z]/g, c => '-' + c.toLowerCase());
