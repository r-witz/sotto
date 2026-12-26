// Checks that the three apps write times, lengths and sound formats in the same way, and that the generated code compiles.
//   node test.mjs    needs rustc and dart (with Flutter) on the path
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { absolute } from './build/svg.mjs';
import { shared } from './build/read.mjs';

const cases = JSON.parse(fs.readFileSync(path.join(shared, 'formats', 'cases.json'), 'utf8'));
const apps = path.resolve(shared, '..', '..');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'sotto-shared-'));
const equal = (got, expected, what) => { if (got !== expected) throw new Error(what + ': ' + got + ' instead of ' + expected); };
const text = s => JSON.stringify(s).replace(/\$/g, '\\$');

try {
  // Web
  for (const name of ['texts', 'format', 'tokens']) fs.writeFileSync(path.join(work, name + '.ts'), fs.readFileSync(path.join(apps, 'web/src/shared', name + '.ts'), 'utf8').replace("'./texts'", "'./texts.ts'"));
  const web = await import(pathToFileURL(path.join(work, 'format.ts')).href), words = await import(pathToFileURL(path.join(work, 'texts.ts')).href);
  await import(pathToFileURL(path.join(work, 'tokens.ts')).href);
  for (const name of ['time', 'timeLeft', 'length', 'decibels', 'kilohertz']) for (const [value, expected] of cases[name]) equal(web[name](value), expected, 'web ' + name);
  for (const q of cases.quality) { equal(web.quality(q), q.short, 'web'); equal(web.qualityLong(q), q.long, 'web'); }
  equal(words.countTracks(1), '1 track', 'web'); equal(words.countTracks(12345), '12,345 tracks', 'web');

  // Desktop
  fs.writeFileSync(path.join(work, 'gpui.rs'), '#[derive(Clone, Copy, Debug, PartialEq)]\npub struct Rgba { pub r: f32, pub g: f32, pub b: f32, pub a: f32 }\n');
  const check = (call, expected) => '    assert_eq!(' + call + ', ' + JSON.stringify(expected) + ');';
  const quality = q => 'Quality { codec: ' + JSON.stringify(q.codec) + ', bits: ' + q.bits + ', rate: ' + q.rate + ', kbps: ' + q.kbps + ' }';
  fs.writeFileSync(path.join(work, 'main.rs'), '#[path = ' + JSON.stringify(path.join(apps, 'desktop/src/shared/mod.rs')) + ']\nmod shared;\nuse shared::{format::{self, Quality}, texts, tokens};\nfn main() {\n'
    + ['time', 'timeLeft', 'length', 'decibels', 'kilohertz'].flatMap(name => cases[name].map(([v, e]) => check('format::' + (name === 'timeLeft' ? 'time_left' : name) + '(' + v + ')', e))).join('\n') + '\n'
    + cases.quality.flatMap(q => [check('format::quality(' + quality(q) + ')', q.short), check('format::quality_long(' + quality(q) + ')', q.long)]).join('\n') + '\n'
    + [check('texts::count_tracks(1)', '1 track'), check('texts::count_tracks(12345)', '12,345 tracks')].join('\n')
    + '\n    assert_eq!(tokens::columns::home_section(1200.0), 6);\n    assert_eq!(tokens::columns::covers(1200.0), 6);\n    assert_eq!(tokens::columns::covers(844.0), 4);\n}\n');
  const rustc = (...args) => execFileSync('rustc', ['--edition', '2024', '-D', 'warnings', '--out-dir', work, ...args], { stdio: 'inherit' });
  rustc('--crate-type', 'rlib', '--crate-name', 'gpui', path.join(work, 'gpui.rs'));
  rustc('--crate-name', 'check', '--extern', 'gpui=' + path.join(work, 'libgpui.rlib'), path.join(work, 'main.rs'));
  execFileSync(path.join(work, 'check'), { stdio: 'inherit' });

  // Mobile. Colours need dart:ui, so only texts and formats run; the analyser reads all files.
  const lib = path.join(apps, 'mobile/lib/shared');
  for (const name of ['texts', 'format', 'icons']) fs.copyFileSync(path.join(lib, name + '.dart'), path.join(work, name + '.dart'));
  const expect = (call, expected) => '  check(' + call + ', ' + text(expected) + ');';
  const args = q => '(' + JSON.stringify(q.codec) + ', bits: ' + q.bits + ', rate: ' + q.rate + ', kbps: ' + q.kbps + ')';
  fs.writeFileSync(path.join(work, 'main.dart'), "import 'format.dart';\nimport 'icons.dart';\nimport 'texts.dart';\nvoid check(String got, String expected) { if (got != expected) throw StateError('mobile: $got instead of $expected'); }\nvoid main() {\n"
    + ['time', 'timeLeft', 'length', 'decibels', 'kilohertz'].flatMap(name => cases[name].map(([v, e]) => expect('Format.' + name + '(' + v + ')', e))).join('\n') + '\n'
    + cases.quality.flatMap(q => [expect('Format.quality' + args(q), q.short), expect('Format.qualityLong' + args(q), q.long)]).join('\n') + '\n'
    + [expect('Texts.countTracks(1)', '1 track'), expect('Texts.countTracks(12345)', '12,345 tracks')].join('\n') + '\n  if (SottoIcons.all.length < 40) throw StateError("icons are missing");\n}\n');
  execFileSync('dart', ['run', path.join(work, 'main.dart')], { stdio: 'inherit', cwd: work });
  execFileSync('dart', ['analyze', '--fatal-infos', lib], { stdio: 'inherit', cwd: path.join(apps, 'mobile') });

  equal(absolute('M1 2h3v4q1 1 2 0').length, 4, 'svg');
  console.log('all good');
} finally {
  fs.rmSync(work, { recursive: true, force: true });
}
