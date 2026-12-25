// Makes a folder of music for the tests: FLAC files with tags, ten in each album, and a cover for each album. Needs ffmpeg.
//
// usage: node music.mjs FOLDER TRACKS
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';

const [folder, count] = [path.resolve(process.argv[2]), Number(process.argv[3])];
const ffmpeg = (...a) => execFileSync('ffmpeg', ['-v', 'error', '-y', ...a], { maxBuffer: 1 << 28 });
// ffmpeg makes only a few files, each with its own tone and length. The tags are inserted here, which is a thousand times faster than ffmpeg.
const base = [1, 2, 3].map((n) => {
  const file = path.join(folder, 'base.flac');
  fs.mkdirSync(folder, { recursive: true });
  // Not through a pipe, because the length would then be missing in the file.
  ffmpeg('-f', 'lavfi', '-i', `sine=${220 * n}:r=44100:d=${n}`, '-ac', '2', '-map_metadata', '-1', '-fflags', '+bitexact', file);
  const bytes = fs.readFileSync(file);
  fs.rmSync(file);
  return bytes;
});
const cover = Array.from({ length: 24 }, (_, i) => ffmpeg('-f', 'lavfi', '-i', `testsrc2=s=600x600,hue=h=${i * 15}`, '-frames:v', '1', '-f', 'mjpeg', '-'));
function tagged(file, tags) {
  const parts = [file.subarray(0, 42)]; // "fLaC" and STREAMINFO
  parts[0] = Buffer.from(parts[0]);
  parts[0][4] &= 0x7f;
  const text = (t) => { const b = Buffer.from(t), n = Buffer.alloc(4); n.writeUInt32LE(b.length); return Buffer.concat([n, b]); };
  const n = Buffer.alloc(4), all = Object.entries(tags).map(([k, v]) => text(k + '=' + v));
  n.writeUInt32LE(all.length);
  const body = Buffer.concat([text('music.mjs'), n, ...all]);
  parts.push(Buffer.from([0x84, body.length >> 16, body.length >> 8 & 255, body.length & 255]), body);
  let at = 4;
  for (let last = false; !last; at += 4 + file.readUIntBE(at + 1, 3)) last = (file[at] & 0x80) !== 0;
  parts.push(file.subarray(at));
  return Buffer.concat(parts);
}
const words = 'river stone light autumn glass paper winter north quiet signal garden mirror summer ocean silver window distant morning shadow island thunder velvet copper meadow'.split(' ');
const word = (n) => { const w = words[n % words.length]; return w[0].toUpperCase() + w.slice(1); };
for (let i = 0; i < count; i++) {
  const album = Math.floor(i / 10), artist = Math.floor(album / 4), name = `${word(artist)} ${word(artist * 7 + 3)} ${artist}`, title = `${word(album * 5)} ${word(album * 11 + 1)} ${album}`;
  const at = path.join(folder, name, title);
  if (i % 10 === 0) { fs.mkdirSync(at, { recursive: true }); fs.writeFileSync(path.join(at, 'cover.jpg'), cover[album % cover.length]); }
  const song = `${word(i)} ${word(i * 13 + 5)} ${i}`;
  fs.writeFileSync(path.join(at, `${String(i % 10 + 1).padStart(2, '0')} ${song}.flac`), tagged(base[i % 3], { TITLE: song, ARTIST: name, ALBUMARTIST: name, ALBUM: title, TRACKNUMBER: i % 10 + 1, DATE: 1960 + album % 65, GENRE: ['Rock', 'Jazz', 'Electronic', 'Folk'][artist % 4] }));
}
