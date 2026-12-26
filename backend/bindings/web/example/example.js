// The example page: a list with search, a player, folders and servers, in plain JavaScript. index.html says how to run it.
import { Kind, Problem, Sort, Sotto, SottoError, dropped, pick, showPlaying } from '../sotto.js';

const $ = (id) => document.getElementById(id), HEIGHT = 40, say = (text) => { $('state').textContent = text; };
const name = Object.fromEntries(Object.entries(Problem).map(([k, v]) => [v, k]));
addEventListener('unhandledrejection', (e) => say(e.reason instanceof SottoError ? name[e.reason.problem] : String(e.reason)));

const sotto = await Sotto.open().catch((e) => { say(e.problem === Problem.IN_USE ? 'It is open in another tab.' : String(e)); throw e; });
globalThis.sotto = sotto;
showPlaying(sotto);

// ---- The list: only the visible rows exist as elements ----
let list, asked = 0;
const rows = new Map(); // index -> element
async function show() {
  const what = Number($('what').value), find = $('find').value.trim(), mine = ++asked;
  const now = find ? (await sotto.search(find, 500))[{ 1: 'tracks', 2: 'albums', 3: 'artists' }[what]] : await sotto.list(what, { sort: what === Kind.TRACK ? Sort.ARTIST : Sort.NAME });
  if (mine !== asked) return; // a newer request has replaced this one
  list = now;
  list.onrows = draw;
  $('all').style.height = list.count * HEIGHT + 'px';
  $('all').replaceChildren();
  rows.clear();
  draw();
}
function draw() {
  const top = Math.floor($('list').scrollTop / HEIGHT), end = Math.min(list.count, top + Math.ceil($('list').clientHeight / HEIGHT) + 1);
  for (const [i, e] of rows) if (i < top || i >= end) { e.remove(); rows.delete(i); }
  for (let i = top; i < end; i++) {
    const row = list.row(i);
    if (rows.has(i) || !row) continue;
    const e = Object.assign(document.createElement('div'), { className: 'row', onclick: () => play(i) }), canvas = Object.assign(document.createElement('canvas'), { width: 64, height: 64 });
    e.style.top = i * HEIGHT + 'px';
    e.append(canvas, Object.assign(document.createElement('span'), { textContent: row.title ?? row.name }), Object.assign(document.createElement('span'), { textContent: row.artistName ?? row.genres }));
    if (row.cover) paint(canvas, row.cover);
    rows.set(i, e);
    $('all').append(e);
  }
}
async function paint(canvas, cover) {
  const picture = await sotto.cover(cover, 64);
  if (!picture) return;
  canvas.getContext('2d').drawImage(picture, 0, 0);
  picture.close();
}
const play = (i) => (list.kind === Kind.TRACK ? sotto.playTracks(list.ids, { start: i }) : sotto.play(list.kind, list.ids[i], 0, false));

// ---- The player ----
let dragged = false;
async function player() {
  const { playing, track, length, volume } = sotto.player;
  $('play').textContent = playing ? 'Pause' : 'Play';
  $('at').max = length;
  $('volume').value = volume;
  const [row] = track ? await sotto.rows(Kind.TRACK, Uint32Array.of(track)) : [];
  $('title').textContent = row ? `${row.title} – ${row.artistName}` : '';
  if (row?.cover) paint($('cover'), row.cover); else $('cover').getContext('2d').clearRect(0, 0, 64, 64);
}
const time = (ms) => `${Math.floor(ms / 60000)}:${String(Math.floor(ms / 1000) % 60).padStart(2, '0')}`;
(function clock() {
  if (!dragged) $('at').value = sotto.position();
  $('time').textContent = `${time(Number($('at').value))} / ${time(sotto.player.length)}`;
  requestAnimationFrame(clock);
})();
$('at').oninput = () => { dragged = true; };
$('at').onchange = async () => { await sotto.seek(Number($('at').value)); dragged = false; };
$('volume').oninput = () => sotto.setVolume(Number($('volume').value));
$('play').onclick = () => sotto.setPlaying(!sotto.player.playing);
$('next').onclick = () => sotto.next();
$('previous').onclick = () => sotto.previous();

// ---- Folders and servers ----
const add = async () => { const folder = await pick(); if (folder) await sotto.addFolder(folder); };
$('add').onclick = add;
addEventListener('dragover', (e) => e.preventDefault());
addEventListener('drop', async (e) => { e.preventDefault(); for (const folder of await dropped(e)) await sotto.addFolder(folder); });
$('server').onsubmit = (e) => { e.preventDefault(); const f = new FormData(e.target); sotto.signIn(Number(f.get('type')), f.get('address'), f.get('user'), f.get('password')); };
function folders() {
  const words = { waits: 'allow', choose: 'choose it again', reads: 'reading', ready: 'remove', missing: 'missing' };
  $('folders').replaceChildren(...sotto.folders.map(({ name, state }) => Object.assign(document.createElement('button'), {
    textContent: `${name}: ${words[state]}`, onclick: () => (state === 'waits' ? sotto.allowFolder(name) : state === 'choose' ? add() : sotto.removeFolder(name)) })));
}

$('what').onchange = $('find').oninput = show;
$('list').onscroll = draw;
sotto.on('library', show);
sotto.on('source', show);
sotto.on('player', player);
sotto.on('track', player);
sotto.on('covers', () => { show(); player(); });
sotto.on('folders', folders);
sotto.on('scan', () => { const s = sotto.scanState; say(s.running ? `${s.done} of ${s.total}` : `${s.added} new`); });
sotto.on('sign_in', () => { const s = sotto.signInState; say(s.running ? 'signing in' : name[s.problem]); });
sotto.on('output', (state) => { if (state === 'blocked') say('Click anywhere for the sound.'); });
sotto.on('crash', (why) => say('It has stopped: ' + why));
folders();
player();
show();
