// Tests the web binding in real browsers, silently. Needs Playwright, ffmpeg and a sound server without a sound card.
//
// usage: node run.mjs WORK_FOLDER BUILT_FOLDER [BROWSER...]
//   WORK_FOLDER    has many/ with 20,000 tracks, made by music.mjs, and room for everything else
//   BUILT_FOLDER   has sotto.wasm and aeffmpeg.wasm
//
// environment:
//   PLAYWRIGHT     the folder of its package
//   WEBKIT         a WebKit program, where the one of Playwright does not run
//   PULSE_SERVER   the silent sound server
//   ONLY           the names of the tests to run
//   SERVER         'address user password' of a Navidrome that has WORK_FOLDER/exact
//   HIDDEN         how many seconds a tab is hidden, in steps of 66 (default 66)
//   KILLS          how often the browser is killed (default 13)
//   RANDOM, SEED   how many seconds random calls are made (default 15), and the start of their random numbers
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { createRequire } from 'node:module';
import { chromium } from './cdp.mjs';

const [work, built] = process.argv.slice(2, 4).map((p) => path.resolve(p)), which = process.argv.length > 4 ? process.argv.slice(4) : ['chromium', 'firefox', 'webkit'];
const project = path.resolve(import.meta.dirname, '../../..'), playwright = createRequire(path.join(process.env.PLAYWRIGHT || process.cwd(), 'x.js'))('playwright');
const only = process.env.ONLY?.split(','), wants = (name) => !only || only.includes(name);

// ---- Music with known samples, at the 48 kHz of the output, so that nothing is resampled ----
const exact = path.join(work, 'exact'), ffmpeg = (...a) => execFileSync('ffmpeg', ['-v', 'error', '-y', ...a], { maxBuffer: 1 << 28 });
if (!fs.existsSync(exact)) {
  fs.mkdirSync(path.join(exact, 'Noise'), { recursive: true });
  for (const n of [1, 2, 3])
    ffmpeg('-f', 'lavfi', '-i', `anoisesrc=d=${n === 3 ? 60 : 3}:r=48000:c=pink:a=0.4:s=${n}`, '-ac', '2', '-sample_fmt', 's16', '-metadata', 'title=Noise ' + n, '-metadata', 'artist=Nobody', '-metadata', 'album=Noise', '-metadata', 'track=' + n, path.join(exact, 'Noise', n + '.flac'));
  ffmpeg('-f', 'lavfi', '-i', 'color=0x3366cc:s=300x300', '-frames:v', '1', path.join(exact, 'Noise', 'cover.png'));
  fs.writeFileSync(path.join(exact, 'Noise', '1.lrc'), '[00:00.50]first line\n[00:01.50]second line\n');
}
const samples = [1, 2, 3].map((n) => ffmpeg('-i', path.join(exact, 'Noise', n + '.flac'), '-f', 'f32le', '-'));

// ---- The server ----
const types = { '.js': 'text/javascript', '.html': 'text/html', '.wasm': 'application/wasm', '.json': 'application/json', '.css': 'text/css' };
let keep = false, away = null; // { name, times }: a file whose next requests fail, as if the network were down
let unsteady = false; // set the time of day an hour ahead and back again every 1.5 s, on every thread
const SET = '{ const real = Date.now.bind(Date); Date.now = () => real() + (Math.floor(real() / 1500) % 2) * 3600000; }\n';
let fault = null; // { where, name, skip, times }: a storage function that fails in the Worker of the next page
const broken = ({ where, name, skip = 0, times }) => `{
  let n = 0;
  for (const type of [StorageManager, FileSystemDirectoryHandle, FileSystemFileHandle, FileSystemSyncAccessHandle]) {
    const real = type.prototype.${where};
    if (real) type.prototype.${where} = function (...a) {
      if (n++ < ${skip} || n > ${skip + times}) return real.apply(this, a);
      if ('${name}' === 'short') return Math.max(0, real.apply(this, a) - 1);
      const e = new DOMException('on purpose', '${name}');
      if (type === FileSystemSyncAccessHandle) throw e;
      return Promise.reject(e);
    };
  }
}\n`;
function serve(isolated) {
  const server = http.createServer((q, a) => {
    const url = decodeURIComponent(q.url.split('?')[0]), [, top, ...rest] = url.split('/');
    if (top === 'samples') { a.writeHead(200); return a.end(Buffer.concat(rest[0].split('').map((n) => samples[n - 1]))); }
    if (top === 'silent') return; // a sleeping server, which never answers
    const file = top === 'built' ? path.join(built, ...rest) : path.join(project, url, url.endsWith('/') ? 'index.html' : '');
    if (!fs.existsSync(file) || fs.statSync(file).isDirectory() || (away && url.endsWith(away.name) && away.times-- > 0)) { a.writeHead(404); return a.end(); }
    a.writeHead(200, { 'content-type': types[path.extname(file)] || 'application/octet-stream', ...(!keep && { 'cache-control': 'no-store' }),
      ...(isolated && { 'cross-origin-opener-policy': 'same-origin', 'cross-origin-embedder-policy': 'require-corp' }) });
    if (unsteady && /\/(worker|worklet|page)\.js$/.test(url)) return a.end(SET + fs.readFileSync(file, 'utf8'));
    if (fault && url.endsWith('/web/worker.js')) return a.end(broken(fault) + fs.readFileSync(file, 'utf8'));
    fs.createReadStream(file).pipe(a);
  });
  return new Promise((done) => server.listen(0, '127.0.0.1', () => done(server)));
}

let bad = 0;
const say = (ok, ...what) => { if (!ok) bad++; console.log(ok ? '  ok  ' : '  BAD ', ...what); };
const ms = (n) => n.toFixed(n < 10 ? 1 : 0) + ' ms';

// With WebKit, Playwright sometimes never gets here.
const choose = (page, folder) => page.setInputFiles('input', folder, { timeout: 10000 }).catch(async (e) => {
  console.log('  --   choosing the files again:', e.message.split('\n')[0], '| the page answers:', await Promise.race([page.evaluate(() => 'yes'), new Promise((done) => setTimeout(done, 3000, 'no'))]));
  await page.evaluate(() => { const input = document.querySelector('input'); input.replaceWith(input.cloneNode()); });
  return page.setInputFiles('input', folder);
});

// The memory of all child processes in MiB. Memory that several processes share is divided between them.
function memory(id = process.pid) {
  try {
    const own = id === process.pid ? 0 : Number(/^Pss:\s+(\d+)/m.exec(fs.readFileSync(`/proc/${id}/smaps_rollup`, 'latin1'))[1]) / 1024;
    const children = fs.readdirSync(`/proc/${id}/task`).flatMap((t) => fs.readFileSync(`/proc/${id}/task/${t}/children`, 'latin1').split(' ').filter(Boolean));
    return children.reduce((sum, child) => sum + memory(child), own);
  } catch { return 0; } // the process has ended, or is a sandbox that cannot be inspected
}

// Each test gets a new profile. open() gives a page with an open library, tab() a page without one.
const tests = {
  async exact({ open, shared }) { // two tracks play without a gap, sample for sample
    const page = await open();
    await choose(page, exact);
    await page.evaluate(async () => { await sotto.addFolder(chosen()); await scanned(); await sotto.setSound({ sameVolume: false }); });
    const album = await page.evaluate(async () => (await sotto.list(Kind.ALBUM)).ids[0]);
    await page.evaluate((id) => sotto.play(Kind.ALBUM, id, 0, false), album);
    await page.evaluate(() => sleep(500));
    const before = await page.evaluate(() => [sotto.output, sotto.position()]);
    await page.click('button');
    await page.evaluate(() => until(() => sotto.output === 'running'));
    await page.evaluate(() => until(() => sotto.player.track && events.filter(([type, id]) => type === 'TRACK' && id).length >= 3, 30000));
    await page.evaluate(() => sleep(1500));
    await page.evaluate(() => sotto.setPlaying(false));
    const r = await page.evaluate(async () => { const want = new Float32Array(await (await fetch('/samples/123')).arrayBuffer()); return same(want.subarray(0, 48000 * 2 * 7)); });
    say(r.frames >= 48000 * 7 && r.worst === 0, `${r.frames} frames of two tracks and the start of a third, largest difference ${r.worst}`);
    say(before[0] === 'running' || before[1] === 0, `before a click: ${before[0]}, at ${ms(before[1])}`);
    // The position must be that of what is heard, so compare it with the samples that passed the tap.
    const off = await page.evaluate(async () => {
      blocks.length = 0;
      await sotto.setPlaying(true);
      await until(() => blocks.some((b) => b[0].some((v) => v)));
      await sleep(1500); // by then the page has measured the delay of the output a second time
      const a = sotto.position(), t = performance.now();
      await sleep(2000);
      return [sotto.position() - a - (performance.now() - t), sotto.player.playing];
    });
    say(Math.abs(off[0]) < 50 && off[1], `the position runs as the clock does: ${ms(off[0])} off after 2 s`);
    const seek = await page.evaluate(async () => { const t = performance.now(); await sotto.seek(30000); await until(() => sotto.position() >= 30000 && sotto.position() < 40000); return performance.now() - t; });
    say(seek < 1000, 'seek', ms(seek));
  },

  async session({ open }) { // what the media panel is told, and the media keys
    const page = await open();
    await choose(page, exact);
    const r = await page.evaluate(async () => {
      const did = {}, real = navigator.mediaSession.setActionHandler.bind(navigator.mediaSession), { mediaSession: m } = navigator, play = HTMLMediaElement.prototype.play;
      navigator.mediaSession.setActionHandler = (name, f) => { did[name] = f; real(name, f); };
      let silent;
      HTMLMediaElement.prototype.play = function () { silent = this; return play.call(this); };
      await sotto.addFolder(chosen());
      await scanned();
      const end = showPlaying(sotto, { side: 64 }), before = m.playbackState;
      document.querySelector('button').click();
      await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 0, false);
      await until(() => m.metadata?.artwork.length && m.playbackState === 'playing');
      const [{ src, sizes }] = m.metadata.artwork, picture = await createImageBitmap(await (await fetch(src)).blob()), about = [m.metadata.title, m.metadata.artist, m.metadata.album, sizes, picture.width].join();
      await until(() => !silent.paused, 5000).catch(() => {});
      const plays = !silent.paused && silent.duration > 5;
      did.nexttrack();
      await until(() => m.metadata?.title === 'Noise 2');
      did.seekto({ seekTime: 2 });
      await until(() => sotto.position() >= 2000);
      silent.pause(); // as the browser does when the headphones are unplugged
      await until(() => !sotto.player.playing && m.playbackState === 'paused');
      did.play();
      await until(() => sotto.player.playing && !silent.paused);
      did.pause(); did.play(); // the event of the first pause comes after the second call
      await sleep(500);
      const goes = sotto.player.playing;
      end();
      await sleep(100);
      return { before, about, plays, goes, after: [m.metadata, m.playbackState, did.play, silent.paused].join() };
    });
    say(r.before === 'none' && r.plays && r.goes && r.after === ',none,,true' && /^Noise 1,.*,64x64,64$/.test(r.about), 'the media panel and the media keys', JSON.stringify(r));
  },

  // Files that are gone, renamed or changed after the folder was chosen: only these report a problem, and none is read as if it were still the old one. The
  // picked files are joined into blobs, so this also shows that one of them does not spoil the others.
  async changed({ open }) {
    const folder = path.join(work, `changed-${process.pid}`), at = (n) => path.join(folder, n + '.flac'), noise = path.join(exact, 'Noise'), past = Date.now() / 1000 - 86400;
    const make = (n, title, from) => { ffmpeg('-i', path.join(noise, from + '.flac'), '-map', '0:a', '-c', 'copy', '-map_metadata', '-1', '-metadata', 'title=' + title, at(n)); fs.utimesSync(at(n), past, past); };
    fs.rmSync(folder, { recursive: true, force: true });
    fs.mkdirSync(folder);
    try {
      for (let n = 1; n <= 9; n++) make(n, 'Track ' + n, 1);
      fs.writeFileSync(at('empty'), '');
      fs.writeFileSync(at('huge'), ''); // more than C and 32 bits can count, and behind it more files of the same blob
      fs.truncateSync(at('huge'), 5 * 2 ** 30);
      make('z', 'Track z', 2);
      const page = await open();
      await choose(page, folder);
      const scan = await page.evaluate(async () => { await sotto.addFolder(chosen()); return scanned(); });
      say(scan.added === 10 && scan.unreadable === 2, 'ten tracks, an empty file and one of 5 GB without music', JSON.stringify(scan));
      make(3, 'Changed 3', 2);
      fs.utimesSync(at(3), past + 60, past + 60);
      fs.renameSync(at(5), at('renamed'));
      fs.rmSync(at(7));
      const play = () => page.evaluate(async () => { // which tracks can be played, and which report a problem
        const { rows } = await sotto.list(Kind.TRACK, { sort: Sort.NAME, first: 100 }), seen = {};
        for (const { id, title } of rows) {
          const from = events.length, told = () => events.slice(from).some(([type, of]) => type === 'PROBLEM' && of === id);
          await sotto.playTracks([id]);
          await until(() => told() || (sotto.player.track === id && !sotto.player.waiting && sotto.position() > 1000), 15000).catch(() => { seen[title] = 'nothing'; });
          seen[title] ??= told() ? 'problem' : 'plays';
        }
        await sotto.setPlaying(false);
        return Object.entries(seen).map((e) => e.join(': ')).join(', ');
      });
      await page.click('button');
      const want = (bad, names) => names.map((n) => `${n}: ${bad.includes(n) ? 'problem' : 'plays'}`).join(', '), all = [1, 2, 3, 4, 5, 6, 7, 8, 9, 'z'].map((n) => 'Track ' + n);
      const first = await play();
      say(first === want(['Track 3', 'Track 5', 'Track 7'], all), 'one changed, one renamed, one deleted:', first);
      await page.evaluate(() => { const input = document.querySelector('input'); input.replaceWith(input.cloneNode()); });
      await choose(page, folder);
      const again = await page.evaluate(async () => { await sotto.addFolder(chosen()); await until(async () => !sotto.scanState.running && (await sotto.list(Kind.TRACK, { find: 'Changed' })).count === 1, 20000); return sotto.folders.length; });
      const second = await play();
      say(again === 1 && second === want([], ['Changed 3', ...all.filter((n) => !/[37]/.test(n))]), 'after choosing it again:', second);
    } finally { fs.rmSync(folder, { recursive: true, force: true }); }
  },

  async words({ open }) { // pictures, looks, lyrics, playlists, undo
    const page = await open();
    await choose(page, exact);
    const r = await page.evaluate(async () => {
      await sotto.addFolder(chosen());
      await scanned();
      const tracks = await sotto.list(Kind.TRACK, { sort: Sort.NAME }), album = (await sotto.list(Kind.ALBUM)).row(0);
      const cover = await sotto.cover(album.cover, 50), canvas = new OffscreenCanvas(50, 50).getContext('2d');
      canvas.drawImage(cover, 0, 0);
      const look = await sotto.look(album.cover, true), lyrics = await sotto.lyrics(tracks.ids[0]), none = await sotto.lyrics(tracks.ids[1]);
      const found = await sotto.search('second line');
      const letters = await sotto.marks(tracks, Sort.NAME), length = await sotto.lengthOf(tracks.ids.subarray(1)) + tracks.rows[0].length === album.length;
      const list = await sotto.newPlaylist('Mine \u{1f3b5}');
      await sotto.playlistAdd(list, Kind.ALBUM, album.id);
      const change = await sotto.playlistRemove(list, 0, 1), two = (await sotto.list(Kind.TRACK, { of: Kind.PLAYLIST, id: list })).count;
      await sotto.undo(change);
      const three = await sotto.list(Kind.TRACK, { of: Kind.PLAYLIST, id: list }), row = (await sotto.list(Kind.PLAYLIST, { find: 'mine' })).row(0);
      await sotto.pin(Kind.ALBUM, album.id, true);
      const pins = await sotto.pins();
      await sotto.setNote('theme', 'dark');
      const order = await sotto.homeOrder(), other = order.map(({ section, shown }, i) => ({ section, shown: shown !== !i })).reverse();
      await sotto.setHomeOrder(other);
      const given = JSON.stringify(await sotto.homeOrder()) === JSON.stringify(other), short = await problemOf(sotto.setHomeOrder(order.slice(1)));
      return { titles: tracks.rows.map((t) => t.title), found: [found.lyrics.ids[0] === tracks.ids[0], found.lines[0], found.matches.length], letters, length, pin: [pins.kind === Kind.MIXED, pins.row(0).title, album.title], dot: [...canvas.getImageData(25, 25, 1, 1).data], size: [cover.width, cover.height], look: [look.opacity > 0, look.backdrop.width], lyrics, none, two, three: three.count,
        row: [row.title, row.tracks, row.canEdit, row.cover.length], note: await sotto.note('theme'), marks: await sotto.highlight('Élé Noise and more', 'noise'), eq: (await sotto.equaliser()).length,
        bad: await problemOf(sotto.play(Kind.ALBUM, 12345, 0, false)), order: [order.length, given, short].join(), path: (await sotto.path()).exact, unknown: (await sotto.known(Source.PLEX)),
        file: await sotto.trackPath(tracks.ids[0]), dsd: [await sotto.setDsd('', Dsd.CONVERT), await problemOf(sotto.setDsd('', Dsd.DOP)), await sotto.dsd('')] };
    });
    say(r.titles.join() === 'Noise 1,Noise 2,Noise 3' && r.file === '/music/exact/Noise/1.flac', r.titles, r.file);
    say(JSON.stringify(r.found) === '[true,{"index":1,"text":"second line","time":1500},0]', 'a line of the lyrics', JSON.stringify(r.found));
    say(JSON.stringify(r.letters) === '[{"index":0,"value":78}]' && r.length, 'letters for a scroll bar, and the length of some tracks', JSON.stringify(r.letters));
    say(r.pin[0] && r.pin[1] === r.pin[2], 'a row of a list with several kinds', r.pin[1]);
    say(r.size.join() === '50,50' && [0x33, 0x66, 0xcc].every((v, i) => Math.abs(v - r.dot[i]) < 5), 'cover', r.dot);
    say(r.look[0] && r.look[1] === 96 && r.lyrics.lines[1] === 'second line' && r.lyrics.times[1] === 1500 && r.none === null, 'look and lyrics', r.lyrics);
    say(r.two === 2 && r.three === 3 && r.row.join() === 'Mine \u{1f3b5},3,true,6', 'playlist and undo', r.row);
    say(r.note === 'dark' && r.marks.join() === '4,5' && r.eq === 10 && r.bad < 0 && r.order === '4,true,-1' && r.unknown === null, 'notes, highlight, problems', r.bad);
    say(r.dsd.join() === '0,-12,0', 'DSD: converted, and nothing else is taken', r.dsd.join());
  },

  async many({ open, tab }) { // 20,000 tracks
    let page = await open();
    await choose(page, path.join(work, 'many'));
    const scan = await page.evaluate(async () => {
      const t = performance.now(), waits = [];
      const folder = sotto.addFolder(chosen());
      let over = false;
      scanned().then(() => { over = true; });
      while (!over) { const t = performance.now(); await sotto.search('silver'); waits.push(performance.now() - t); await sleep(50); }
      await folder;
      waits.sort((a, b) => a - b);
      return { ms: performance.now() - t, ...sotto.scanState, half: waits[waits.length >> 1], most: waits.at(-1) };
    });
    say(scan.added === 20000 && !scan.unreadable, `scan of ${scan.added} tracks: ${ms(scan.ms)}; a search during it: ${ms(scan.half)}, at most ${ms(scan.most)}`);
    const lists = await page.evaluate(async () => {
      let t = performance.now();
      const tracks = await sotto.list(Kind.TRACK, { sort: Sort.NAME }), list = performance.now() - t;
      t = performance.now();
      await tracks.load(10000, 10060);
      const rows = performance.now() - t;
      t = performance.now();
      await tracks.load(0, tracks.count);
      return { list, rows, all: performance.now() - t, count: tracks.count, sorted: tracks.rows.every((r, i, a) => r?.id === tracks.ids[i] && (!i || a[i - 1].title.localeCompare(r.title, 'en', { numeric: true }) <= 0)) };
    });
    say(lists.count === 20000 && lists.sorted, `list ${ms(lists.list)}, 60 rows in its middle ${ms(lists.rows)}, all rows ${ms(lists.all)}`);
    const mixed = await page.evaluate(async () => { // the queue may be incomplete at first. That part must not change, and one event says when it is complete
      const { ids } = await sotto.list(Kind.TRACK, { sort: Sort.NAME }), told = () => events.filter(([type]) => type === 'QUEUE').length, before = told(), t = performance.now();
      const playing = sotto.playTracks(ids, { start: 5, shuffle: true }), early = await sotto.queue();
      await playing;
      await until(() => told() > before);
      const ms = performance.now() - t, whole = await sotto.queue();
      await sleep(300);
      const later = await sotto.queue(), same = (a, b) => a.every((v, i) => v === b[i]);
      globalThis.order = whole.tracks;
      return { ms, early: early.tracks.length, ahead: early.tracks.length - early.current, stays: same(early.tracks, whole.tracks) && same(early.entries, whole.entries) && same(whole.tracks, later.tracks),
        count: whole.tracks.length, all: same(whole.tracks.slice().sort(), ids.slice().sort()), mixed: !same(whole.tracks, ids), first: whole.tracks[whole.current] === ids[5], told: told() - before };
    });
    say(mixed.count === 20000 && mixed.all && mixed.mixed && mixed.first && mixed.stays && mixed.told === 1 && (mixed.early === 20000 || mixed.ahead >= 64),
      `20,000 tracks shuffled: ${mixed.early} of the queue at once, whole after ${ms(mixed.ms)}`, JSON.stringify(mixed));
    const order = await page.evaluate(() => [...order]);
    const keys = await page.evaluate(async () => { // the time from a key press to the text in the page
      const input = Object.assign(document.createElement('input'), { id: 'find' }), out = document.createElement('ol'), times = [];
      document.body.append(input, out);
      input.oninput = async () => {
        const found = await sotto.search(input.value);
        out.replaceChildren(...found.tracks.rows.map((r) => Object.assign(document.createElement('li'), { textContent: r.title + ' ' + r.artistName })));
        out.offsetHeight;
        times.push(performance.now() - input.pressed);
      };
      input.addEventListener('keydown', (e) => { input.pressed = performance.now(); });
      input.focus();
      globalThis.times = times;
    });
    for (const c of 'silver thunder glass') { await page.keyboard.press(c === ' ' ? 'Space' : c); await page.waitForTimeout(30); }
    const typed = await page.evaluate(async () => { await until(() => times.length === 20); return times.sort((a, b) => a - b); });
    say(typed.length === 20, `from a key to its results in the page: ${ms(typed[10])}, at most ${ms(typed[19])}`);
    // Some browsers do not support it.
    const memory = await page.evaluate(async () => (globalThis.crossOriginIsolated && performance.measureUserAgentSpecificMemory ? performance.measureUserAgentSpecificMemory().then((m) => m.bytes, () => 0) : 0));
    if (memory) say(true, `memory of the page and its Worker: ${(memory / 1048576).toFixed(0)} MiB`);
    await page.evaluate(() => sotto.close());
    await page.close();
    page = await tab();
    const again = await page.evaluate(async () => { const t = performance.now(); await start(); const open = performance.now() - t; const list = await sotto.list(Kind.ALBUM), all = performance.now() - t; return { open, all, count: list.count, order: [...(await sotto.queue()).tracks] }; });
    say(again.order.length === order.length && again.order.every((v, i) => v === order[i]), `the shuffled queue is as it was: ${again.order.length} tracks`);
    say(again.count === 2000, `opened again: ${ms(again.open)}, with the first list ${ms(again.all)}`);
  },

  async reload({ open, tab }) { // the page is closed at any moment while the library is being changed
    const cut = new Set(); // the numbers of the playlists whose three steps were interrupted
    let page = await open(), last = 0, lists = 0, back = 0, wrong = 0;
    for (let round = 0; round < 25; round++) {
      await page.evaluate(async (last) => { // continues until the page is closed
        await files();
        globalThis.said = last;
        (async () => {
          for (let n = last + 1; ; n++) {
            await sotto.setNote('n', String(n));
            const id = await sotto.newPlaylist('List ' + n);
            await sotto.renamePlaylist(id, 'Renamed ' + n);
            if (n % 3 === 0) await sotto.deletePlaylist(id);
            if (n % 7 === 0) await sotto.ask('rest');
            globalThis.said = n;
          }
        })();
      }, last);
      await page.waitForTimeout(Math.random() * 400);
      const said = await page.evaluate(() => globalThis.said);
      if (round % 2) await page.reload(); else { await page.close(); page = await tab(false); }
      await page.waitForFunction(() => globalThis.loaded);
      const r = await page.evaluate(async () => { await own(); return { note: Number(await sotto.note('n')), titles: (await sotto.list(Kind.PLAYLIST, { sort: Sort.NAME, first: 100000 })).rows.map((r) => r.title) }; });
      // All playlists are in one log, so the state after a reload is that of some moment, and every playlist before the last one is complete.
      const titles = new Set(r.titles), n = Math.max(last, ...r.titles.map((t) => Number(t.split(' ').at(-1)) || 0));
      let missing = 0;
      for (let i = 1; i < n; i++) if (!cut.has(i) && (titles.has('List ' + i) || titles.has('Renamed ' + i) !== (i % 3 !== 0))) missing++;
      if (n < last || n < said - 7 || r.note < said - 7 || missing) { wrong++; console.log({ n, last, said, note: r.note, missing }); }
      cut.add(n);
      back += Math.max(0, said - n);
      last = n;
      lists = r.titles.length;
    }
    say(!wrong && last > 0, `25 times gone while writing: ${last} changes, ${lists} playlists, ${wrong} times wrong; ${back} changes made just before were lost`);
  },

  async tabs({ open, tab }) {
    const first = await open(), second = await tab();
    const r = await second.evaluate(async () => { const t = performance.now(); return [await problemOf(start()), performance.now() - t]; });
    say(r[0] === -11, `a second tab is told IN_USE after ${ms(r[1])}`);
    say(await first.evaluate(async () => { await sotto.setNote('a', 'b'); return sotto.note('a'); }) === 'b', 'the first goes on');
    await first.waitForTimeout(500); // a change is written at most 300 ms later
    await first.close();
    say(await second.evaluate(async () => { await start(); return sotto.note('a'); }) === 'b', 'when it is closed, the second can have it');
  },

  async hidden({ name, url, env, profile, shared }) { // a hidden tab keeps playing, and then the whole browser is killed
    if (name !== 'chromium') return console.log('  --   not tested: the tabs of Playwright are never hidden in this browser');
    const turns = Math.max(1, Math.round((process.env.HIDDEN || 66) / 66)), program = playwright.chromium.executablePath();
    let browser = await chromium(program, profile, env);
    try {
      const page = await browser.tab(url), wait = (ms) => new Promise((done) => setTimeout(done, ms));
      await page.front();
      await page.evaluate(() => start());
      await choose(page, exact);
      await page.evaluate(async () => { await sotto.addFolder(chosen()); await scanned(); await sotto.setSound({ sameVolume: false }); await sotto.setRepeat(Repeat.ALL); });
      const other = await browser.tab('about:blank');
      await page.evaluate(async () => { await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 0, false); await until(() => sotto.output === 'running'); });
      await other.front();
      await wait(turns * 66000 + 5000);
      const r = await page.evaluate(async (turns) => {
        const want = new Float32Array(await (await fetch('/samples/' + '123'.repeat(turns))).arrayBuffer()), heard = same(want);
        await sotto.setNote('hidden', 'yes');
        await sleep(1000);
        return { ...heard, state: document.visibilityState, track: sotto.player.track, at: sotto.position() };
      }, turns);
      say(r.state === 'hidden' && r.worst === 0 && r.frames === r.of, `${r.frames} of ${r.of} frames heard while ${r.state}, largest difference ${r.worst}`);
      await browser.kill();
      const copy = path.join(work, `kept-${process.pid}-hidden-${shared}`);
      fs.cpSync(path.join(profile, 'Default', 'File System'), copy, { recursive: true });
      browser = await chromium(program, profile, env);
      const then = await browser.tab(url), back = await then.evaluate(async () => { await start(); return { note: await sotto.note('hidden'), ...(await everything()) }; });
      const ok = back.note === 'yes' && back.queue === 3 && back.tracks === 3 && back.track;
      if (ok) fs.rmSync(copy, { recursive: true }); else console.log('      ', JSON.stringify(back), 'the files are in', copy);
      say(ok, `killed while hidden, opened again: track ${back.track} at ${ms(back.at)}, it was ${r.track} at ${ms(r.at)}`);
    } finally { await browser.kill(); }
  },

  // Kills the whole browser 0 to 600 ms after the first track began. The saved data must be consistent, and the music must come back. Every second time
  // the browser remembers the folder, and no call is needed. Otherwise the page must report that the folder has to be chosen again.
  async killed({ name, url, env, profile, shared }) {
    if (name !== 'chromium') return console.log('  --   not tested: only Chromium is started without Playwright');
    const rounds = Number(process.env.KILLS || 13), program = playwright.chromium.executablePath(), seen = {};
    let wrong = 0;
    for (let i = 0; i < rounds; i++) {
      const remember = i % 2 === 1, after = Math.round(i * 600 / (rounds - 1)), copy = path.join(work, `kept-${process.pid}-${shared}-${i}`);
      fs.rmSync(profile, { recursive: true, force: true });
      let browser = await chromium(program, profile, env), back;
      try {
        const page = await browser.tab(url);
        await page.evaluate(() => start());
        await choose(page, exact);
        await page.evaluate(async (remember) => {
          let folder = chosen();
          if (remember) { // a folder in the private storage, as in the test "remembered"
            const top = await (await navigator.storage.getDirectory()).getDirectoryHandle('My music', { create: true });
            for (const [path, file] of folder.files) {
              const out = await (await top.getFileHandle(path.replaceAll('/', ' '), { create: true })).createWritable();
              await out.write(file);
              await out.close();
            }
            folder = { name: top.name, handle: top };
          }
          await sotto.addFolder(folder); await scanned(); const { ids } = await sotto.list(Kind.ALBUM); await sotto.play(Kind.ALBUM, ids[0], 0, false); await sotto.setNote('after', 'play');
        }, remember);
        await new Promise((done) => setTimeout(done, after));
        await browser.kill();
        fs.cpSync(path.join(profile, 'Default', 'File System'), copy, { recursive: true }); // the private storage of all pages
        browser = await chromium(program, profile, env);
        const again = await browser.tab(url);
        back = await again.evaluate(async () => {
          await start();
          const all = await everything(); // this may run before the scan at the start has ended
          return { note: await sotto.note('after'), ...all, folder: all.folders[0]?.state };
        });
        if (!remember) await choose(again, exact);
        Object.assign(back, await again.evaluate(async (remember) => {
          if (!remember) await sotto.addFolder(chosen());
          const problem = await until(async () => sotto.folders[0]?.state === 'ready' && !sotto.scanState.running && (await sotto.list(Kind.TRACK)).count === 3, 10000).then(() => '', String);
          return { problem, end: (await sotto.list(Kind.TRACK)).count, later: { folders: sotto.folders.map((f) => [f.name, f.state]), scan: sotto.scanState } };
        }, remember));
      } finally { await browser.kill(); }
      // Changes of the last 300 ms may be missing: all of them, or only the first snapshot of the library.
      const all = back.note && back.queue === 3 && back.track && back.tracks === 3, early = after < 500 && !back.queue && !back.track && (!back.note || !back.tracks);
      // In the last case not even the folder was saved.
      const told = remember ? ['waits', 'reads', 'ready'].includes(back.folder) : back.folder === 'choose' || (early && !back.note && !back.tracks);
      const ok = (all || early) && told && !back.problem && back.end === 3 && back.later.folders.length === 1;
      seen[all ? 'all' : ok ? 'nothing yet' : 'wrong'] = (seen[all ? 'all' : ok ? 'nothing yet' : 'wrong'] ?? 0) + 1;
      if (ok) fs.rmSync(copy, { recursive: true }); else { wrong++; console.log('      ', after, 'ms:', JSON.stringify(back), 'the files are in', copy); }
    }
    say(!wrong, `${rounds} times killed 0 to 600 ms after a track began:`, JSON.stringify(seen));
  },

  async faults({ open, tab }) { // the storage fails while the library is opened: it must open completely or not at all, never empty, and overwrite nothing
    let page = await tab();
    await page.evaluate(async () => { await own(); await sotto.setNote('note', 'precious'); await sotto.newPlaylist('Mine'); await sotto.close(); });
    const whole = () => page.evaluate(async () => {
      const problem = await problemOf(start());
      if (problem) return problem;
      await until(() => sotto.source.type, 5000).catch(() => {});
      await sleep(200);
      const r = await Promise.all([sotto.note('note'), sotto.list(Kind.PLAYLIST, { find: 'mine' })]).then(([note, mine]) => (note === 'precious' && mine.count === 1 ? 'whole' : 'EMPTY'), () => 'stopped');
      await sotto.close().catch(() => {});
      return r;
    });
    const names = ['NoModificationAllowedError', 'InvalidStateError', 'NotFoundError', 'UnknownError', 'TimeoutError'], seen = {}, wrong = [];
    const cases = ['getDirectory', 'getDirectoryHandle', 'getFileHandle', 'createSyncAccessHandle', 'getSize'].flatMap((where) => names.map((name) => ({ where, name })));
    // The first two reads are those of the logs.
    for (const skip of [0, 1, 2, 3, 5]) cases.push(...['InvalidStateError', 'NotFoundError', 'short'].map((name) => ({ where: 'read', name, skip })));
    for (const c of cases) for (const times of [1, 1e9]) {
      fault = { ...c, times };
      const with_ = await whole();
      fault = null;
      const after = await whole(), ok = (times === 1 ? with_ === 'whole' || (c.name === 'short' && with_ !== 'EMPTY') : with_ !== 'EMPTY') && after === 'whole';
      seen[(times === 1 ? 'once: ' : 'for ever: ') + with_] = (seen[(times === 1 ? 'once: ' : 'for ever: ') + with_] ?? 0) + 1;
      if (!ok) wrong.push([c.where, c.name, c.skip, times, with_, after].join(' '));
    }
    say(!wrong.length, `${cases.length} ways to fail, once and for ever:`, JSON.stringify(seen), wrong.slice(0, 12));
  },

  async server({ open, tab, shared }) {
    if (!process.env.SERVER) return console.log('  --   not tested: no SERVER');
    const [address, user, password] = process.env.SERVER.split(' ');
    let page = await open();
    const sign = (page, ...a) => page.evaluate(async (a) => { const r = await problemOf(sotto.signIn(Source.NAVIDROME, ...a)); await until(() => !sotto.signInState.running); return r || sotto.signInState.problem; }, a);
    // A server without CORS headers.
    const mute = `http://127.0.0.1:${servers[!shared].address().port}`;
    const problems = [await sign(page, address, user, 'wrong'), await sign(page, mute, user, password), await sign(page, address, user, password)];
    say(problems.join() === '-8,-7,0', 'wrong password, a server without CORS headers, right:', problems.join());
    const r = await page.evaluate(async () => {
      await until(async () => (await sotto.list(Kind.TRACK)).count === 3, 60000);
      await sotto.setSound({ sameVolume: false });
      const tracks = await sotto.list(Kind.TRACK, { sort: Sort.NAME }), album = (await sotto.list(Kind.ALBUM)).row(0), cover = await sotto.cover(album.cover, 50), canvas = new OffscreenCanvas(50, 50).getContext('2d');
      if (cover) canvas.drawImage(cover, 0, 0);
      return { titles: tracks.rows.map((t) => t.title), cover: !!cover, dot: [...canvas.getImageData(25, 25, 1, 1).data], lyrics: await sotto.lyrics(tracks.ids[0]), ids: [...tracks.ids] };
    });
    say(r.titles.join() === 'Noise 1,Noise 2,Noise 3' && r.cover && [0x33, 0x66, 0xcc].every((v, i) => Math.abs(v - r.dot[i]) < 6), 'list and cover', r.titles, r.dot);
    say(r.lyrics?.lines[1] === 'second line', 'lyrics', r.lyrics);
    await page.click('button');
    await page.evaluate((ids) => sotto.playTracks(ids), r.ids);
    await page.evaluate(() => until(() => blocks.reduce((n, b) => n + (b[0].some((v) => v) ? b[0].length : 0), 0) > 48000 * 8));
    const heard = await page.evaluate(async () => same(new Float32Array(await (await fetch('/samples/123')).arrayBuffer()).subarray(0, 48000 * 2 * 7)));
    say(heard.worst === 0 && heard.frames >= 48000 * 7, `streamed: ${heard.frames} frames, largest difference ${heard.worst}`);
    const seek = await page.evaluate(async () => { const t = performance.now(); await sotto.seek(50000); await until(() => !sotto.player.waiting && sotto.position() > 50100); return performance.now() - t; });
    say(seek < 3000, 'seek in a stream, until 100 ms of it were heard', ms(seek));
    await page.evaluate(async (id) => { await sotto.like(Kind.TRACK, id, true); await sotto.close(); }, r.ids[1]);
    await page.close();
    page = await tab();
    const again = await page.evaluate(async (id) => { await start(); await until(() => sotto.source.connected, 20000); const row = (await sotto.rows(Kind.TRACK, Uint32Array.of(id)))[0]; await sotto.like(Kind.TRACK, id, false); return [sotto.source.type, row.liked, row.title]; }, r.ids[1]);
    say(again.join() === '2,true,Noise 2', 'opened again without a password', again);
    await page.evaluate(async () => { await sotto.signOut(Source.NAVIDROME); await sleep(500); });
    say((await page.evaluate(() => sotto.known(Source.NAVIDROME))) === null || !(await page.evaluate(() => sotto.source.type)), 'signed out');
  },

  async gone({ open }) { // a server that disappears and comes back
    const answer = (q, a) => {
      a.writeHead(200, { 'content-type': 'application/json', 'access-control-allow-origin': '*' });
      a.end(JSON.stringify({ 'subsonic-response': { status: 'ok', version: '1.16.1', type: 'navidrome', serverVersion: '0.59.0', openSubsonic: true } })); // an empty library
    };
    let server = http.createServer(answer);
    const listen = (port) => new Promise((done) => server.listen(port, '127.0.0.1', () => done(server.address().port))), port = await listen(0);
    const page = await open(), state = () => page.evaluate(() => sotto.source.connected);
    const problem = await page.evaluate(async (port) => { const r = await problemOf(sotto.signIn(Source.NAVIDROME, 'http://127.0.0.1:' + port, 'me', 'word')); await until(() => !sotto.signInState.running); return r || sotto.signInState.problem; }, port);
    await page.evaluate(() => until(() => sotto.source.connected, 20000));
    const seen = [await state()];
    server.closeAllConnections();
    await new Promise((done) => server.close(done));
    const none = await page.evaluate(async () => { // without an argument, as sotto.d.ts allows
      const r = await problemOf(sotto.scan());
      await until(() => !sotto.source.connected, 30000).catch(() => {});
      return [r, (await sotto.known(Source.NAVIDROME)).connected];
    });
    seen.push(await state());
    server = http.createServer(answer);
    await listen(port);
    await page.evaluate(async () => { await sotto.scan(true); await until(() => sotto.source.connected, 30000).catch(() => {}); });
    seen.push(await state());
    server.closeAllConnections();
    server.close();
    say(!problem && none.join() === '0,false' && seen.join() === 'true,false,true', 'the page knows whether the server is there:', seen.join(), problem, none.join());
  },

  async example({ context, url }) { // the example page, used as a user would
    const page = await context.newPage(), wrong = [];
    page.on('pageerror', (e) => wrong.push(e.message));
    await page.route('**/zig-out/wasm32/*', (route) => route.continue({ url: route.request().url().replace('/zig-out/wasm32/', '/built/') }));
    await page.addInitScript(() => { delete globalThis.showDirectoryPicker; }); // tests cannot control that dialog, so the page uses an <input> instead
    await page.goto(url.replace('test/index.html', 'example/'));
    await page.waitForFunction(() => globalThis.sotto);
    const chooser = page.waitForEvent('filechooser');
    await page.click('#add');
    await (await chooser).setFiles(exact);
    await page.waitForFunction(() => document.querySelectorAll('.row').length === 3);
    await page.locator('.row', { hasText: 'Noise 3' }).click();
    await page.waitForFunction(() => sotto.position() > 500 && document.querySelector('#title').textContent.startsWith('Noise 3'));
    await page.fill('#find', 'noise 2');
    await page.waitForFunction(() => document.querySelector('.row')?.textContent.includes('Noise 2'));
    await page.evaluate(() => { const at = document.querySelector('#at'); at.value = 40000; at.oninput(); return at.onchange(); });
    await page.waitForFunction(() => sotto.position() >= 40000);
    await page.click('#play');
    await page.waitForFunction(() => !sotto.player.playing);
    const painted = await page.evaluate(() => [...document.querySelector('#cover').getContext('2d').getImageData(32, 32, 1, 1).data].join());
    say(!wrong.length && painted.endsWith(',255'), 'choose, list, search, play, seek, pause; the cover is', painted, wrong.join(' '));
    await page.evaluate(() => sotto.close());
  },

  async large({ context, url }) { // the example page with 20,000 tracks: typing, scrolling, a reload
    const page = await context.newPage(), wrong = [], show = async () => {
      await page.goto(url.replace('test/index.html', 'example/'));
      await page.waitForFunction(() => globalThis.sotto);
    };
    page.on('pageerror', (e) => wrong.push(e.message));
    await page.route('**/zig-out/wasm32/*', (route) => route.continue({ url: route.request().url().replace('/zig-out/wasm32/', '/built/') }));
    await page.addInitScript(() => { delete globalThis.showDirectoryPicker; });
    await page.waitForTimeout(1000);
    const none = memory();
    await show();
    await page.waitForTimeout(1000);
    const empty = memory(), chooser = page.waitForEvent('filechooser'), t = performance.now();
    await page.click('#add');
    await (await chooser).setFiles(path.join(work, 'many'));
    const rows = () => page.waitForFunction(() => document.querySelector('#all').style.height === '800000px' && document.querySelector('.row') && !sotto.scanState.running, null, { timeout: 120000 }).catch(async (e) => { console.log('       ', await page.evaluate(() => JSON.stringify([document.querySelector('#all').style.height, document.querySelectorAll('.row').length, sotto.folders.map((f) => f.state), sotto.scanState, document.querySelector('#state').textContent, sotto.crash]))); throw e; });
    await rows();
    const scan = performance.now() - t, most = memory();
    await page.evaluate(() => { // the time from a key press to the first new row, and to the frame that shows it
      globalThis.times = [];
      let pressed;
      document.querySelector('#find').addEventListener('keydown', () => { pressed = performance.now(); }, true);
      new MutationObserver(() => { if (pressed === undefined) return; const from = pressed, rows = performance.now() - from; pressed = undefined; requestAnimationFrame(() => setTimeout(() => times.push([rows, performance.now() - from]))); }).observe(document.querySelector('#all'), { childList: true });
    });
    await page.click('#find');
    for (const c of 'silver') { await page.keyboard.press(c); await page.waitForTimeout(150); }
    const keys = await page.evaluate(() => [0, 1].map((i) => times.map((t) => t[i]).sort((a, b) => a - b))), found = await page.evaluate(() => [...document.querySelectorAll('.row')].map((e) => e.textContent.toLowerCase()));
    say(keys[0].length === 6 && found.length > 5 && found.every((text) => text.includes('silver')), `key to rows ${ms(keys[0][3])}, at most ${ms(keys[0][5])}; to the frame that shows them ${ms(keys[1][3])}, at most ${ms(keys[1][5])}`);
    await page.fill('#find', '');
    await rows();
    const scroll = await page.evaluate(async () => { // 100 jumps through the whole list, one per frame. Then the rows must be there
      const list = document.querySelector('#list'), frame = () => new Promise(requestAnimationFrame), gaps = [], waits = [];
      let last = await frame();
      for (let i = 0; i < 100; i++) { list.scrollTop = (i * 7919 % 100) * 8000; const now = await frame(); gaps.push(now - last); last = now; }
      for (const at of [0, 123456, 400000, 799000]) {
        const t = performance.now(), want = () => { const e = [...document.querySelectorAll('.row')].filter((e) => { const r = e.getBoundingClientRect(), l = list.getBoundingClientRect(); return r.bottom > l.top && r.top < l.bottom; }); return e.length >= Math.floor(Math.min(list.clientHeight, 800000 - list.scrollTop) / 40); };
        list.scrollTop = at;
        while (!want()) await frame();
        waits.push(performance.now() - t);
      }
      return { gap: Math.max(...gaps), wait: Math.max(...waits), rows: document.querySelectorAll('.row').length };
    });
    say(scroll.rows < 100, `100 jumps in the list, longest frame ${ms(scroll.gap)}; at a new place the rows are there after at most ${ms(scroll.wait)}`);
    await page.locator('.row').nth(2).click();
    await page.waitForFunction(() => sotto.position() > 300 && document.querySelector('#title').textContent);
    const title = await page.textContent('#title');
    await page.click('#play');
    await page.waitForTimeout(500);
    const used = memory(), t2 = performance.now();
    await show();
    await rows();
    const again = performance.now() - t2;
    await page.waitForFunction(() => document.querySelector('#title').textContent);
    await page.waitForTimeout(1000);
    say(!wrong.length && await page.textContent('#title') === title, `scan ${ms(scan)}; the page with its list again ${ms(again)}; still at '${title}'`, wrong.join(' '));
    const t3 = performance.now(), chooser2 = page.waitForEvent('filechooser');
    await page.click('#add');
    await (await chooser2).setFiles(path.join(work, 'many'));
    await page.waitForFunction(() => sotto.folders[0]?.state === 'ready' && sotto.scanState.total && !sotto.scanState.running, null, { timeout: 60000 }).catch(async () => console.log('       ', await page.evaluate(() => JSON.stringify([sotto.folders.map((f) => f.state), sotto.scanState, document.querySelector('#state').textContent, sotto.crash]))));
    const second = await page.evaluate(() => sotto.scanState);
    say(second.done === 20000 && !second.added && !second.changed && !second.removed, `the same folder chosen again after the reload: nothing is new, after ${ms(performance.now() - t3)}`, JSON.stringify(second));
    say(true, `memory in MiB: browser ${none.toFixed()}, with the empty library ${empty.toFixed()}, after the scan ${most.toFixed()}, after playing ${used.toFixed()}, after the reload ${memory().toFixed()}`);
    await page.evaluate(() => sotto.close());
  },

  async random({ open }) { // calls any function with random arguments: it may answer or report a problem, but the library must keep running
    const page = await open(), seed = Number(process.env.SEED || Date.now() % 1e9);
    await choose(page, exact);
    const r = await page.evaluate(async ({ seed, seconds }) => {
      await sotto.addFolder(chosen());
      await scanned();
      const next = () => ((seed = Math.imul(seed ^ (seed >>> 15), 0x2c1b3c6d) + 0x9e3779b9 | 0) >>> 0) / 2 ** 32, one = (all) => all[Math.floor(next() * all.length)];
      const odd = [0, 1, 2, 3, 4, 5, 8, 99, -1, 0.5, NaN, Infinity, 2 ** 31, 2 ** 32 - 1, 2 ** 53, null, undefined, true, '', 'noise', 'x'.repeat(70000), 'a\0b', '\u{1f600}', [], [1, 2, 3], {}, { of: 4, id: 1 }, { start: 9 }, new Uint32Array(3), new Float32Array(10)];
      const names = Object.getOwnPropertyNames(Sotto.prototype).filter((name) => !['constructor', 'close', 'end', 'refuse', 'hear', 'emit', 'on', 'ask', 'askUntil', 'openFolders', 'mount', 'addFolder', 'removeFolder', 'allowFolder', 'listOf', 'position', 'useServer', 'signIn', 'persist'].includes(name));
      const errors = {}, end = performance.now() + seconds * 1000;
      let calls = 0, answers = 0, last;
      while (performance.now() < end && !sotto.crash) {
        const batch = Array.from({ length: 20 }, () => { const name = one(names), args = Array.from({ length: Math.floor(next() * 5) }, () => one(odd)); last = [name, ...args.map((a) => String(a).slice(0, 20))].join(' '); calls++; return Promise.resolve().then(() => sotto[name](...args)).then(() => { answers++; }, (e) => { if (!(e instanceof SottoError)) (errors[String(e.message).split('\n')[0].slice(0, 120)] ??= name); }); });
        let slow = true;
        await Promise.race([Promise.all(batch).then(() => { slow = false; }), sleep(10000)]);
        if (slow) { errors['no answer in 10 s'] = last; break; }
      }
      await sotto.setNote('still', 'here');
      return { calls, answers, errors, crash: sotto.crash ?? null, still: await sotto.note('still'), tracks: (await sotto.list(Kind.TRACK)).count };
    }, { seed, seconds: Number(process.env.RANDOM || 15) });
    say(!r.crash && r.still === 'here' && r.tracks === 3 && !r.errors['no answer in 10 s'], `${r.calls} random calls (SEED=${seed}), ${r.answers} answered`, r.crash ?? '', r.errors);
  },

  async lost({ open }) { // a file disappears after its folder was chosen: only that file may be missing
    const page = await open(), copy = path.join(work, 'lost');
    fs.cpSync(exact, copy, { recursive: true });
    await choose(page, copy);
    fs.rmSync(path.join(copy, 'Noise', '2.flac'));
    const r = await page.evaluate(async () => {
      const folder = chosen();
      await sotto.addFolder(folder);
      await scanned();
      const { added, unreadable } = sotto.scanState, titles = (await sotto.list(Kind.TRACK, { sort: Sort.NAME })).rows.map((t) => t.title);
      const again = sotto.addFolder({ ...chosen(), name: 'other' }); // a folder that is removed while it is still being read in
      await sotto.removeFolder('other');
      await again.catch(() => {});
      await sleep(500);
      return { added, unreadable, titles, folders: sotto.folders.length, count: (await sotto.list(Kind.TRACK)).count };
    });
    fs.rmSync(copy, { recursive: true });
    say(r.titles.join() === 'Noise 1,Noise 3' && r.added === 2 && r.unreadable === 1 && r.count === 2 && r.folders === 1, 'a file that is gone:', JSON.stringify(r));
  },

  async closed({ open }) { // calls after close(), or a second close(), get an answer, and nothing of the library keeps running in the page
    const page = await open();
    await choose(page, exact);
    await page.evaluate(() => { globalThis.unheard = []; addEventListener('unhandledrejection', (e) => unheard.push(String(e.reason))); });
    const r = await page.evaluate(async () => {
      await sotto.addFolder(chosen());
      await scanned();
      await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 0, false);
      await until(() => sotto.output === 'running');
      const told = [], soon = (promise) => Promise.race([promise.then(() => 'done', () => 'refused'), sleep(3000).then(() => 'NOTHING')]);
      sotto.on('output', (state) => told.push(state));
      const { cover } = (await sotto.list(Kind.ALBUM)).row(0), before = soon(sotto.cover(cover, 777)), first = soon(sotto.close()), { context } = sotto.speaker;
      const r = { cover: await before, first: await first, second: await soon(sotto.close()), after: await soon(sotto.list(Kind.TRACK)) };
      dispatchEvent(new PointerEvent('pointerdown'));
      await sleep(11000); // the context is suspended after 10 s
      return { ...r, told, context: context.state };
    });
    const unheard = await page.evaluate(() => unheard);
    say(r.cover !== 'NOTHING' && r.first === 'done' && r.second === 'done' && r.after === 'refused' && !r.told.includes('blocked') && r.context === 'closed' && !unheard.length, 'after close:', JSON.stringify(r), unheard);
    const quick = await page.evaluate(async () => { // close the library while the first AudioContext is still being opened
      const made = [], Real = AudioContext;
      globalThis.AudioContext = class extends Real { constructor(...a) { super(...a); made.push(this); } };
      await start();
      await sotto.addFolder(chosen());
      await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 0, false);
      while (!made.length) await sleep(0);
      await sotto.close();
      await sleep(2000);
      globalThis.AudioContext = Real;
      return made.map((c) => c.state);
    });
    say(quick.length > 0 && quick.every((state) => state === 'closed'), 'closed just after play: contexts', JSON.stringify(quick));
  },

  async clock({ open }) { // the time of day changes again and again: the position must stay that of what is heard, even after the context was suspended
    unsteady = true;
    const page = await open();
    await choose(page, exact);
    await page.evaluate(async () => {
      await sotto.addFolder(chosen());
      await scanned();
      await sotto.setSound({ sameVolume: false });
      const want = new Float32Array(await (await fetch('/samples/3')).arrayBuffer());
      // The error of the position in ms, compared with the last samples that passed the tap, minus the delay of the output.
      globalThis.off = () => {
        const [left, right] = blocks.at(-1), place = want.findIndex((v, i) => i % 2 === 0 && v === left[0] && right.every((v, k) => v === want[i + 2 * k + 1])) / 2;
        const { context } = sotto.speaker, t = context.getOutputTimestamp?.(), age = t ? performance.now() - t.performanceTime : -1;
        const known = t?.contextTime > 0 && age > -50 && age < 1000, way = known ? (context.currentTime - t.contextTime) * 1000 - age : (context.outputLatency || context.baseLatency || 0) * 1000;
        return Math.round(sotto.position() - ((place + left.length) / 48 - way));
      };
    });
    await page.click('button');
    const r = await page.evaluate(async () => {
      const { ids } = await sotto.list(Kind.TRACK, { sort: Sort.NAME }), jumps = [];
      // The smallest of five, because the tap may report late but never early.
      const watch = async (seconds) => { const all = []; for (let i = 0; i < seconds * 25; i++) { await sleep(40); all.push(off()); } return all.map((v, i) => Math.min(...all.slice(i, i + 5))).filter((v, i) => i % 5 === 0); };
      await sotto.playTracks([ids[2]]);
      await until(() => sotto.output === 'running' && sotto.position() > 500);
      for (let i = 0; i < 8; i++) { const t = Date.now(); await sleep(500); if (Math.abs(Date.now() - t) > 60000) jumps.push(i); }
      const playing = await watch(5);
      await sotto.setPlaying(false);
      await until(() => sotto.speaker.context.state === 'suspended', 15000);
      await sleep(1000);
      const at = sotto.position();
      await sotto.setPlaying(true);
      await until(() => sotto.output === 'running' && sotto.position() > at + 300);
      return { jumps: jumps.length, playing, rested: await watch(5) };
    });
    unsteady = false;
    // The output of a busy computer stutters now and then, which is corrected a second later.
    const most = (all) => Math.max(...all.map(Math.abs)), half = (all) => all.map(Math.abs).sort((a, b) => a - b)[all.length >> 1];
    say(r.jumps > 0 && [r.playing, r.rested].every((all) => half(all) < 50 && most(all) < 200), `the time of day is set an hour ahead and back: the position is ${half(r.playing)} ms off, at most ${most(r.playing)}; after a rest ${half(r.rested)}, at most ${most(r.rested)}`);
  },

  async silent({ open }) { // a server that never answers must not block the Worker for ever
    const page = await open();
    const r = await page.evaluate(() => new Promise((done) => {
      const at = (path) => new URL(path, location.href).href, text = `import { Http } from '${at('../http.js')}'; const t = performance.now(), r = new Http().now('${at('/silent/')}', { Range: 'bytes=0-9' }); postMessage([r, performance.now() - t]);`;
      const worker = new Worker(URL.createObjectURL(new Blob([text], { type: 'text/javascript' })), { type: 'module' });
      worker.onmessage = ({ data }) => done(data);
      worker.onerror = (e) => done(['ERROR ' + e.message, 0]);
      setTimeout(done, 10000, ['NOTHING', 10000]);
    }));
    say(r[0] === -7 && r[1] < 2000, 'a request that everything waits for ends with', r[0], 'after', ms(r[1]));
  },

  async back({ open }) { // requests for covers are withdrawn
    const page = await open();
    await choose(page, exact);
    const r = await page.evaluate(async () => {
      await sotto.addFolder(chosen());
      await scanned();
      const { cover } = (await sotto.list(Kind.ALBUM)).row(0), how = (promise) => promise.then((p) => p?.width ?? 'none', (e) => e.name), stop = new AbortController(), { signal } = stop;
      const first = how(sotto.cover(cover, 71, { signal })), look = how(sotto.look(cover, true, { signal })), kept = how(sotto.cover(cover, 72)), there = await sotto.cover(cover, 73, { signal: new AbortController().signal });
      const second = how(sotto.cover(cover, 74, { signal }));
      stop.abort();
      return [await first, await look, await second, await how(sotto.cover(cover, 75, { signal })), await kept, there.width, await how(sotto.cover(cover, 74)), sotto.waiting.size];
    });
    // The first two may already have been ready when they were withdrawn.
    say([71, 'AbortError'].includes(r[0]) && r.slice(2).join() === 'AbortError,AbortError,72,73,74,0', 'covers that are taken back:', r.join());
  },

  async dumb({ open }) { // the browser has no output at first, and the onopen of the app throws: the music must play all the same
    const page = await open();
    await choose(page, exact);
    const r = await page.evaluate(async () => {
      await sotto.close();
      const Real = AudioContext;
      let refused = 0;
      globalThis.AudioContext = class extends Real { constructor(...a) { if (refused < 4) { refused++; throw new DOMException('on purpose', 'NotSupportedError'); } super(...a); } };
      addEventListener('error', (e) => e.preventDefault());
      await start({ sound: { onopen() { throw new Error('of the app'); } } });
      await sotto.addFolder(chosen());
      await scanned();
      await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 0, false);
      const heard = await until(() => sotto.position() > 500, 15000).then(() => true, () => false);
      return { refused, heard };
    });
    say(r.refused === 4 && r.heard, 'no AudioContext could be made twice, then there is music:', JSON.stringify(r));
  },

  async away({ open }) { // the network is down when the first music starts: it must play once the network is back
    const page = await open();
    await choose(page, exact);
    away = { name: '/web/worklet.js', times: 2 };
    const heard = await page.evaluate(async () => {
      await sotto.addFolder(chosen());
      await scanned();
      await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 0, false);
      return until(() => blocks.some((b) => b[0].some((v) => v)), 15000).then(() => true, () => false);
    });
    say(heard && away.times <= 0, 'worklet.js could not be loaded twice, then there is music:', heard);
    away = null;
  },

  async left({ name, url, env, profile }) { // goes to another page in the same tab, and back: the browser must not keep the first page with its files open
    if (name !== 'chromium') return console.log('  --   not tested: Playwright turns that off');
    keep = true; // the server must allow storing the page, or the browser does not keep it for the back button either
    const browser = await chromium(playwright.chromium.executablePath(), profile, env), wait = (ms) => new Promise((done) => setTimeout(done, ms));
    try {
      const page = await browser.tab(url), seen = [];
      await page.evaluate(async () => { globalThis.first = true; await own(); await sleep(500); });
      for (let i = 0; i < 20 && !seen.includes('the page has crashed'); i++) { // without closing the files first, this crashed about every fourth time
        const how = i % 2 ? 'history.back()' : "location.search = '?2'";
        await page.evaluate((how) => { setTimeout("sotto.newPlaylist('Just before'); " + how, 50); }, how);
        await wait(1500);
        seen.push(await Promise.race([page.evaluate(async () => [globalThis.first ?? 'new', await problemOf(own()), (await sotto.list(Kind.PLAYLIST)).count].join()), wait(10000).then(() => 'the page has crashed')]));
      }
      const wrong = seen.filter((s, i) => s !== `new,0,${i + 2}`); // the liked tracks, and one more playlist each time
      say(seen.length === 20 && !wrong.length, 'the next page and back, 10 times, with a new playlist just before:', wrong);
    } finally { keep = false; await browser.kill(); }
  },

  async rude({ open }) { // an app whose listener throws, and one that passes impossible numbers
    const page = await open();
    await choose(page, exact);
    const r = await page.evaluate(async () => {
      let folders = 0;
      sotto.on('folders', () => { throw new Error('of the app'); });
      sotto.on('folders', () => { folders++; });
      sotto.on('likes', () => { throw new Error('of the app'); });
      const added = await problemOf(sotto.addFolder(chosen()));
      await scanned();
      const { ids } = await sotto.list(Kind.TRACK, { sort: Sort.NAME });
      let playlists = 0;
      sotto.on('playlists', () => { playlists++; });
      await Promise.all([sotto.like(Kind.TRACK, ids[0], true), sotto.newPlaylist('after a throw')]);
      await sleep(300);
      await sotto.playTracks(ids, { start: 2 });
      await until(() => sotto.player.track === ids[2]);
      await sotto.setPlaying(false);
      await sotto.seek(-5).catch(() => {});
      await sleep(300);
      const first = [sotto.player.track === ids[2], sotto.position()];
      await sotto.seek(NaN).catch(() => {});
      await sotto.setVolume(NaN).catch(() => {});
      return { added, folders, playlists, first, volume: sotto.player.volume };
    });
    say(r.added === 0 && r.folders > 0 && r.playlists > 0, 'a listener that throws keeps nothing from the others:', JSON.stringify(r));
    say(r.first[0] && r.first[1] < 1000 && r.volume >= 0 && r.volume <= 1, 'seek to -5, a volume that is no number:', JSON.stringify(r));
  },

  async dsd({ open }) { // DSD files, converted to PCM: scan, play and seek
    const page = await open(), folder = path.join(work, 'dsd');
    if (!fs.existsSync(folder)) { fs.mkdirSync(folder); for (const end of ['dsf', 'dff']) execFileSync('python3', [path.join(project, 'tools/dsd.py'), path.join(folder, 'tone.' + end), '2822400', '2']); }
    await choose(page, folder);
    const r = await page.evaluate(async () => {
      await sotto.addFolder(chosen());
      await scanned();
      const list = await sotto.list(Kind.TRACK, { sort: Sort.NAME }), all = [];
      await sotto.setSound({ sameVolume: false });
      for (const row of list.rows) {
        blocks.length = 0;
        await sotto.playTracks([row.id]);
        await until(() => sotto.player.track === row.id && sotto.position() > 900, 20000);
        const path = await sotto.path();
        let most = 0, crossings = 0, n = 0, last = 0;
        for (const [left] of blocks) for (const v of left) { most = Math.max(most, Math.abs(v)); if (v) n++; if (last < 0 && v > 0) crossings++; if (v) last = v; }
        await sotto.seek(1500);
        await until(() => sotto.position() >= 1500);
        // Otherwise its end overlaps the start of the next for 8 ms, and both together are louder.
        await sotto.setPlaying(false);
        await new Promise((done) => setTimeout(done, 200));
        all.push({ codec: row.format.codec, rate: row.format.rate, length: row.length, most, hz: Math.round(crossings / n * 48000), steps: path.steps, exact: path.exact, unreadable: sotto.scanState.unreadable });
      }
      return all;
    });
    say(r.length === 2 && r.every((t) => t.codec === 6 && t.rate === 2822400 && Math.abs(t.length - 2000) < 20 && t.most > 0.15 && t.most < 0.5 && Math.abs(t.hz - 997) < 15 && t.steps & 8192 && !t.exact), 'DSD:', JSON.stringify(r));
  },

  async full({ open, tab }) { // the disk is full while the library changes: nothing is lost, and all is written once there is room
    for (const [name, times] of [['QuotaExceededError', 40], ['QuotaExceededError', 1e9], ['short', 3]]) {
      let page = await open();
      await page.evaluate(async () => { await files(); await sotto.setNote('before', 'yes'); await sotto.newPlaylist('Old'); await sotto.close(); });
      await page.close();
      fault = { where: 'write', name, skip: 6, times };
      page = await tab();
      const opened = await page.evaluate(() => problemOf(start()));
      fault = null;
      const r = opened ? { opened } : await page.evaluate(async () => {
        await files();
        for (let i = 0; i < 30 && !sotto.crash; i++) { await problemOf(sotto.newPlaylist('New ' + i)); await problemOf(sotto.setNote('n', String(i))); await sleep(20); }
        await sleep(3000);
        return { crash: sotto.crash?.split('\n')[0], here: sotto.crash ? 0 : (await sotto.list(Kind.PLAYLIST)).count, told: events.filter(([type]) => type === 'PROBLEM').map((e) => e[2]), closed: await Promise.race([problemOf(sotto.close()), sleep(4000).then(() => 'NOTHING')]) };
      });
      await page.close();
      page = await tab();
      const back = await page.evaluate(async () => { const problem = await problemOf(own()); if (problem) return { problem }; const r = { before: await sotto.note('before'), n: await sotto.note('n'), lists: (await sotto.list(Kind.PLAYLIST)).count }; for (const id of (await sotto.list(Kind.PLAYLIST)).ids) await sotto.deletePlaylist(id); await sotto.close(); return r; });
      await page.close();
      const kept = back.before === 'yes' && (times > 1e6 ? back.lists >= 1 : r.crash ? true : back.lists === r.here);
      say(kept && r.closed !== 'NOTHING', name, 'on', times, 'writes:', JSON.stringify(r), 'then', JSON.stringify(back));
    }
  },

  async covers({ open }) { // a cover gets another picture
    const page = await open(), copy = path.join(work, 'covers'), png = path.join(copy, 'Noise', 'cover.png');
    fs.cpSync(exact, copy, { recursive: true, preserveTimestamps: true });
    const look = async (after) => {
      await choose(page, copy);
      return page.evaluate(async (after) => {
        const told = () => events.filter(([type]) => type === 'COVERS').length, before = told();
        await sotto.addFolder(chosen());
        if (after) await until(() => told() > before); else await scanned();
        const { cover } = (await sotto.list(Kind.ALBUM)).row(0), canvas = new OffscreenCanvas(50, 50).getContext('2d');
        canvas.drawImage(await sotto.cover(cover, 50), 0, 0);
        return [cover, ...canvas.getImageData(25, 25, 1, 1).data];
      }, after);
    };
    const old = await look(false);
    ffmpeg('-f', 'lavfi', '-i', 'color=0xcc3333:s=301x301', '-frames:v', '1', png);
    const now = await look(true);
    fs.rmSync(copy, { recursive: true });
    say(old[0] === now[0] && old[1] < 80 && now[1] > 180, 'the event covers, then the new picture:', old, now);
  },

  async remembered({ open, tab }) { // a folder with a handle, as Chromium gives it. The test uses one from the private storage, which has the same functions
    let page = await open();
    const files = ['1', '2', '3'].map((n) => [n + '.flac', fs.readFileSync(path.join(exact, 'Noise', n + '.flac')).toString('base64')]);
    await page.evaluate(async (files) => {
      const top = await (await navigator.storage.getDirectory()).getDirectoryHandle('My music', { create: true }), album = await top.getDirectoryHandle('Noise', { create: true });
      for (const [name, text] of files) {
        const out = await (await album.getFileHandle(name, { create: true })).createWritable();
        await out.write(Uint8Array.from(atob(text), (c) => c.charCodeAt(0)));
        await out.close();
      }
      await sotto.addFolder({ name: top.name, handle: top });
      await scanned();
      await sotto.play(Kind.ALBUM, (await sotto.list(Kind.ALBUM)).ids[0], 1, false);
      await until(() => sotto.player.track);
      await sotto.close();
    }, files);
    await page.close();
    page = await tab();
    const r = await page.evaluate(async () => {
      if (!canRemember) return null;
      await start();
      const states = [], track = sotto.player.track;
      sotto.on('folders', (all) => states.push(all[0].state));
      await sotto.setPlaying(true); // at once, before the folder has been read
      await until(() => sotto.folders[0]?.state === 'ready');
      await sleep(1000);
      return { track, now: sotto.player.track, playing: sotto.player.playing, scan: sotto.scanState, problems: events.filter(([type]) => type === 'PROBLEM'), states };
    });
    if (!r) return say(true, 'this browser cannot remember folders');
    say(r.track && r.track === r.now && r.playing && !r.problems.length && !r.scan.added && !r.scan.removed, 'opened again, played at once:', JSON.stringify(r));
    await choose(page, exact); // the same folder, now without a handle: the old handle must be forgotten
    const forgot = await page.evaluate(async () => {
      const { handle } = sotto.folders[0], before = (await sotto.remembered.all()).length;
      await sotto.addFolder({ name: 'My music', files: chosen().files });
      const after = (await sotto.remembered.all()).length;
      await sotto.addFolder({ name: 'My music', handle });
      return [!!handle, before, after, (await sotto.remembered.all()).length].join();
    });
    say(forgot === 'true,1,0,1', 'a folder chosen again as single files is no longer remembered', forgot);
    await page.evaluate(async () => { await sotto.close(); await (await navigator.storage.getDirectory()).removeEntry('My music', { recursive: true }); });
    await page.close();
    page = await tab();
    const gone = await page.evaluate(async () => { // the folder is gone, like an unplugged USB stick: everything that waits for it must be told
      await start();
      await sotto.setPlaying(true);
      const told = await until(() => !sotto.player.waiting && events.some(([type]) => type === 'PROBLEM'), 10000).then(() => true, () => false);
      return { state: sotto.folders[0]?.state, told, tracks: (await sotto.list(Kind.TRACK)).count, problem: sotto.scanState.problem };
    });
    say(gone.state === 'missing' && gone.told && gone.tracks === 3, 'then without its folder:', JSON.stringify(gone));
  },
};

const servers = { true: await serve(true), false: await serve(false) };
for (const name of which) {
  // The tests must be silent: they get a sound server without a sound card, and no way to another one.
  const env = { ...process.env, PIPEWIRE_REMOTE: 'none', ALSA_CONFIG_PATH: '/dev/null', XDG_RUNTIME_DIR: work };
  for (const shared of [false, true]) for (const [title, test] of Object.entries(tests)) {
    if (!wants(title)) continue;
    const profile = path.join(work, `profile-${name}-${process.pid}`);
    fs.rmSync(profile, { recursive: true, force: true });
    const context = await playwright[name].launchPersistentContext(profile, { env, executablePath: name === 'webkit' ? process.env.WEBKIT : undefined, args: name === 'chromium' ? ['--autoplay-policy=document-user-activation-required'] : [] });
    console.log(`${name} ${context.browser()?.version() ?? ''}, ${shared ? 'isolated' : 'not isolated'}: ${title}`);
    const tab = async () => {
      const page = await context.newPage();
      page.on('console', (m) => { if (m.type() === 'error') console.log('      ', m.text().slice(0, 600)); });
      page.on('pageerror', (e) => console.log('      ', e.message.slice(0, 600)));
      page.on('crash', () => console.log('       the browser itself crashed'));
      await page.goto(`http://localhost:${servers[shared].address().port}/bindings/web/test/index.html`);
      await page.waitForFunction(() => globalThis.loaded);
      return page;
    };
    const open = async () => { const page = await tab(); await page.evaluate(() => start()); if (!shared !== !(await page.evaluate(() => sotto.isolated))) say(false, 'isolated?'); return page; };
    let timer;
    try { await Promise.race([test({ context, open, tab, shared, name, env, profile: profile + '-raw', url: `http://localhost:${servers[shared].address().port}/bindings/web/test/index.html` }), new Promise((_, no) => { timer = setTimeout(() => no(new Error('nothing happens')), 300000 + (process.env.HIDDEN || 0) * 1000 + (process.env.KILLS || 0) * 15000); })]); }
    catch (e) { say(false, e.message.split('\n').slice(0, 5).join(' | ')); }
    clearTimeout(timer);
    await context.close();
    for (const p of [profile, profile + '-raw']) fs.rmSync(p, { recursive: true, force: true });
  }
}
for (const s of Object.values(servers)) s.close();
console.log(bad ? `${bad} BAD` : 'all right');
process.exit(bad ? 1 : 0);
