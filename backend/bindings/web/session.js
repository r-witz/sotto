// What the browser and the system show about the music, and the media keys (Media Session).
//
// Browsers offer this only to a page with an <audio> or <video> element that plays, not to an AudioContext. So an element plays ten seconds of silence again
// and again while there is music. The samples of the music do not pass through it.
import { Kind } from './names.js';

const RATE = 8000, SECONDS = 10; // Chromium ignores sounds of 5 seconds or less
function silence() {
  const bytes = new Uint8Array(44 + RATE * SECONDS).fill(128), head = new DataView(bytes.buffer); // 8 bits, for which 128 is silence
  const text = (at, s) => { for (let i = 0; i < s.length; i++) bytes[at + i] = s.charCodeAt(i); };
  text(0, 'RIFF'); head.setUint32(4, bytes.length - 8, true); text(8, 'WAVEfmt '); head.setUint32(16, 16, true); head.setUint16(20, 1, true); head.setUint16(22, 1, true);
  head.setUint32(24, RATE, true); head.setUint32(28, RATE, true); head.setUint16(32, 1, true); head.setUint16(34, 8, true); text(36, 'data'); head.setUint32(40, RATE * SECONDS, true);
  return URL.createObjectURL(new Blob([bytes], { type: 'audio/wav' }));
}

// Returns a function that ends it.
export function showPlaying(sotto, { side = 512 } = {}) {
  const { mediaSession } = navigator;
  if (!mediaSession) return () => {};
  const element = Object.assign(new Audio(silence()), { loop: true }), gone = new AbortController();
  let wanted = false, shown = 0, cover = 0, picture = '', drawing;
  const play = () => { if (wanted && element.paused) element.play().catch(() => {}); }; // refused until there is a click or a key: see below
  const drop = () => { if (picture) URL.revokeObjectURL(picture); picture = ''; };

  function state() {
    const { track, playing, length } = sotto.player;
    wanted = playing && track !== 0;
    if (wanted) play(); else element.pause();
    mediaSession.playbackState = !track ? 'none' : playing ? 'playing' : 'paused';
    if (track && length) mediaSession.setPositionState({ duration: length / 1000, position: sotto.position() / 1000, playbackRate: 1 });
    else mediaSession.setPositionState();
    if (track !== shown) names(track).catch(() => {});
  }
  async function names(track) {
    shown = track;
    drawing?.abort();
    const { signal } = (drawing = new AbortController());
    const [row] = track ? await sotto.rows(Kind.TRACK, Uint32Array.of(track)) : [];
    if (signal.aborted) return;
    cover = row?.cover ?? 0;
    const about = row && { title: row.title, artist: row.artistName, album: row.albumTitle };
    mediaSession.metadata = row ? new MediaMetadata(about) : null; // at once, because the cover can take a while with a server
    drop();
    const bitmap = cover ? await sotto.cover(cover, side, { signal }).catch(() => null) : null;
    if (!bitmap) return;
    const canvas = Object.assign(document.createElement('canvas'), { width: bitmap.width, height: bitmap.height });
    canvas.getContext('2d').drawImage(bitmap, 0, 0);
    bitmap.close();
    const file = await new Promise((done) => canvas.toBlob(done, 'image/jpeg', 0.9));
    if (signal.aborted || !file) return;
    picture = URL.createObjectURL(file);
    mediaSession.metadata = new MediaMetadata({ ...about, artwork: [{ src: picture, sizes: `${canvas.width}x${canvas.height}`, type: file.type }] });
  }

  const actions = { play: () => sotto.setPlaying(true), pause: () => sotto.setPlaying(false), stop: () => sotto.setPlaying(false), nexttrack: () => sotto.next(), previoustrack: () => sotto.previous(),
    seekto: ({ seekTime }) => sotto.seek(Math.round(seekTime * 1000)) };
  const handle = (name, f) => { try { mediaSession.setActionHandler(name, f); } catch { /* this browser does not know the action */ } };
  for (const [name, f] of Object.entries(actions)) handle(name, (details) => { f(details).catch(() => {}); });
  // The browser paused the element itself: a call came, or the headphones were unplugged.
  element.addEventListener('pause', () => { if (wanted && element.paused) sotto.setPlaying(false).catch(() => {}); }, { signal: gone.signal });
  for (const type of ['pointerup', 'keydown', 'touchend']) addEventListener(type, play, { capture: true, passive: true, signal: gone.signal });
  const ends = [sotto.on('player', state), sotto.on('track', state), sotto.on('output', state), sotto.on('covers', ({ id }) => { if (!id || id === cover) { shown = 0; state(); } })];
  state();
  return () => {
    wanted = false;
    gone.abort();
    drawing?.abort();
    for (const end of ends) end();
    for (const name of Object.keys(actions)) handle(name, null);
    element.pause();
    URL.revokeObjectURL(element.src);
    element.removeAttribute('src');
    drop();
    mediaSession.metadata = null;
    mediaSession.playbackState = 'none';
  };
}
