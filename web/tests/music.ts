// Makes music for the tests, once: 200 albums of short tones, with covers. The script belongs to the tests of the backend and needs ffmpeg.
import { execFileSync } from 'node:child_process';
import { existsSync, renameSync, writeFileSync } from 'node:fs';
import path from 'node:path';

const root = path.resolve(import.meta.dirname, '..');
export const music = path.join(root, 'node_modules/.cache/music');
export const ALBUMS = 200;

export default function make(): void {
  if (!existsSync(music)) build();
  // The script makes no lyrics.
  writeFileSync(path.join(music, 'River Autumn 0/River Stone 0/03 Light North 2.lrc'), '[00:00.20]Nobody on the stairs\n[00:01.50]The lantern keeps burning\n');
}
function build(): void {
  execFileSync(process.execPath, [path.join(root, '../backend/bindings/web/test/music.mjs'), music + '.new', String(ALBUMS * 10)], { stdio: 'inherit' });
  renameSync(music + '.new', music);
}
