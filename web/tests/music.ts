// Makes music for the tests, once: 200 albums of short tones, with covers. The script belongs to the tests of the backend and needs ffmpeg.
import { execFileSync } from 'node:child_process';
import { existsSync, renameSync } from 'node:fs';
import path from 'node:path';

const root = path.resolve(import.meta.dirname, '..');
export const music = path.join(root, 'node_modules/.cache/music');
export const ALBUMS = 200;

export default function make(): void {
  if (existsSync(music)) return;
  execFileSync(process.execPath, [path.join(root, '../backend/bindings/web/test/music.mjs'), music + '.new', String(ALBUMS * 10)], { stdio: 'inherit' });
  renameSync(music + '.new', music);
}
