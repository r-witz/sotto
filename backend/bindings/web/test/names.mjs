// Compares the constants, fields and functions of names.js, sotto.js and sotto.d.ts with the header of the library.
//
// usage: node names.mjs
import fs from 'node:fs';
import * as api from '../sotto.js';

const read = (name) => fs.readFileSync(new URL(name, import.meta.url), 'utf8'), { values, structs, calls } = JSON.parse(read('../../../include/sotto.wasm32.json')), types = read('../sotto.d.ts');
let bad = 0;
const same = (what, a, b) => { [a, b] = [[...a].sort().join(' '), [...b].sort().join(' ')]; if (a !== b) { bad++; console.log(`BAD ${what}\n  page:   ${a}\n  header: ${b}`); } };
const camel = (name) => name.replace(/_(.)/g, (_, c) => c.toUpperCase());
const pairs = (all) => Object.entries(all).map(([name, value]) => name + '=' + value);

// ---- Constants ----
const PREFIX = { Problem: '', Kind: '', Event: 'EVENT_', Source: 'SOURCE_', Sort: 'SORT_', Filter: 'FILTER_', Codec: 'CODEC_', Home: 'HOME_', Repeat: 'REPEAT_', Path: 'PATH_', Dsd: 'DSD_' };
const header = Object.fromEntries(Object.entries(values).map(([name, value]) => [name.replace('SOTTO_', ''), value])), known = new Set();
// This enum has no name, so it is not in the table.
for (const [, name, bit] of read('../../../include/sotto.h').matchAll(/SOTTO_(PATH_\w+) = 1 << (\d+)/g)) header[name] = 1 << bit;
for (const [name, prefix] of Object.entries(PREFIX)) {
  for (const key of Object.keys(api[name])) known.add(prefix + key);
  same(name, pairs(api[name]), Object.keys(api[name]).map((key) => key + '=' + header[prefix + key]));
  const typed = new RegExp(`const ${name}: \\{([^}]*)\\}`).exec(types)[1];
  same(name + ' in sotto.d.ts', pairs(api[name]), [...typed.matchAll(/readonly (\w+): (-?\d+)/g)].map(([, key, value]) => key + '=' + value));
}
same('LIKED ANY MOST_PINS', [api.LIKED, api.ANY >>> 0, api.MOST_PINS], [header.LIKED, header.ANY >>> 0, header.MOST_PINS]);
const others = Object.keys(header).filter((name) => !known.has(name) && !['LIKED', 'ANY', 'MOST_PINS'].includes(name));
console.log('not given to a page:', others.join(' '));

// ---- Fields ----
const fields = (type) => [...new RegExp(`interface ${type} \\{([^}]*)\\}`).exec(types)[1].replace(/\/\*.*?\*\//g, '').matchAll(/(\w+)\??:/g)].map(([, name]) => name);
for (const type of ['Format', 'Track', 'Album', 'Artist', 'Playlist', 'Tile', 'Row', 'Mark', 'SourceState', 'ScanState', 'SignInState', 'PlayerState', 'SoundState', 'PathState', 'DownloadState', 'EventInfo']) {
  const struct = { SourceState: 'source', PlayerState: 'player', SoundState: 'sound', PathState: 'path', EventInfo: 'event' }[type] ?? type.replace(/[A-Z]/g, (c, i) => (i ? '_' : '') + c.toLowerCase());
  same(type, fields(type), Object.keys(structs['sotto_' + struct].fields).map(camel));
}

// ---- Functions ----
const inside = types.slice(types.indexOf('class Sotto {')).split('\n').map((line) => /^  (\w+)(?:<.*?>)?\(/.exec(line)?.[1]).filter((name) => name);
const internal = ['constructor', 'ask', 'askUntil', 'hear', 'end', 'refuse', 'emit', 'openFolders', 'mount', 'listOf'];
same('functions', Object.getOwnPropertyNames(api.Sotto.prototype).filter((name) => !internal.includes(name)), inside);
// These pass their arguments on as they are, and C knows no optional ones.
const passed = inside.filter((name) => /'sotto_' \+ name/.test(api.Sotto.prototype[name]));
same('optional arguments that nobody fills in', passed.filter((name) => new RegExp(`^  ${name}(?:<.*?>)?\\([^)]*\\?:`, 'm').test(types)), []);
const asked = [...read('../sotto.js').matchAll(/'(?:sotto_)?((?:[a-z]+_)*[a-z]+)'/g)].map(([, name]) => 'sotto_' + name).filter((name) => name in calls);
const worker = read('../worker.js'), used = new Set([...asked, ...[...worker.matchAll(/sotto_\w+/g)].map(([name]) => name)]);
console.log('functions no page can reach:', Object.keys(calls).filter((name) => !used.has(name)).join(' '));
console.log(bad ? bad + ' BAD' : 'all right');
process.exit(bad ? 1 : 0);
