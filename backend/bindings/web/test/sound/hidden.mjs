// Tests that the music goes on in a hidden tab of Chromium, with its normal throttling: the timers of a hidden page then run once a second.
//
// Not tested: the stronger throttling, once a minute after 5 minutes, which should spare pages that play music. This does not use Playwright, which tells
// every page that it is visible.
//
// usage: CHROMIUM=<program> node bindings/web/test/sound/hidden.mjs WORK_DIR
//
// test.sh makes the files and starts this: c.flac (44.1 kHz, with 20 s of silence) and d.flac (48 kHz). For the silent sound server, see run.mjs.
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { serve } from './serve.mjs';

const work = path.resolve(process.argv[2]), profile = fs.mkdtempSync(path.join(work, 'run', 'profile-'));
const env = { ...process.env, PIPEWIRE_REMOTE: 'none', ALSA_CONFIG_PATH: '/dev/null', XDG_RUNTIME_DIR: path.join(work, 'run') };
const browser = spawn(process.env.CHROMIUM, ['--headless=new', '--no-first-run', '--remote-debugging-port=0', '--user-data-dir=' + profile, '--disable-background-networking',
  '--autoplay-policy=document-user-activation-required', 'about:blank'], { env, stdio: ['ignore', 'ignore', 'pipe'] });
const address = await new Promise((done) => { let text = ''; browser.stderr.on('data', (d) => { const m = /ws:\S+/.exec((text += d)); if (m) done(m[0]); }); });
const socket = new WebSocket(address), waiting = new Map();
await new Promise((done) => { socket.onopen = done; });
let number = 0, bad = 0;
socket.onmessage = ({ data }) => { const m = JSON.parse(data), w = waiting.get(m.id); if (w) { waiting.delete(m.id); m.error ? w.no(new Error(m.error.message)) : w.yes(m.result); } };
const send = (method, params = {}, sessionId) => new Promise((yes, no) => { waiting.set(++number, { yes, no }); socket.send(JSON.stringify({ id: number, method, params, sessionId })); });
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));
const say = (ok, ...what) => { if (!ok) bad++; console.log(ok ? '  ok  ' : '  BAD ', ...what); };

class Tab {
  static async open(url) {
    const t = new Tab();
    t.id = (await send('Target.createTarget', { url })).targetId;
    t.session = (await send('Target.attachToTarget', { targetId: t.id, flatten: true })).sessionId;
    return t;
  }
  async run(code) { // evaluates an expression, which may contain await
    const r = await send('Runtime.evaluate', { expression: `(async () => (${code}))()`, awaitPromise: true, returnByValue: true }, this.session);
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description.split('\n')[0]);
    return r.result.value;
  }
  front() { return send('Target.activateTarget', { targetId: this.id }); }
  close() { return send('Target.closeTarget', { targetId: this.id }); }
  async click() { for (const type of ['mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x: 5, y: 5, button: 'left', clickCount: 1 }, this.session); }
  // Returns how many percent of the timers that a page sets every 100 ms really run. A Worker measures the time.
  timers(ms) {
    return this.run(`new Promise((done) => { let n = 0; const t = setInterval(() => n++, 100), w = new Worker(URL.createObjectURL(new Blob(['setTimeout(() => postMessage(0), ${ms})'])));
      w.onmessage = () => { clearInterval(t); w.terminate(); done(Math.round(n * 100 / (${ms} / 100))); }; })`);
  }
}

for (const shared of [true, false]) {
  console.log(`${(await send('Browser.getVersion')).product}, ${shared ? 'shared memory' : 'blocks'}, hidden tab`);
  const server = await serve(work, shared), url = `http://127.0.0.1:${server.address().port}/test/sound/index.html`;
  const quiet = await Tab.open(url), tab = await Tab.open(url); // quiet: a page without music, to see that throttling is on
  await tab.front();
  await sleep(1000);
  await tab.run('ready');
  await tab.click();
  await tab.run("[await ask('current', 'c.flac', 1), await ask('next', 'd.flac', 2), await ask('play'), await until(() => states.at(-1)?.[0] === 'running')]");
  const other = await Tab.open('about:blank');
  await other.front();
  await sleep(1000);
  say((await tab.run('document.visibilityState')) === 'hidden' && (await other.run('document.visibilityState')) === 'visible', 'another tab is in front, this one is hidden');
  await sleep(12000);
  const [music, silent] = [await tab.timers(4000), await quiet.timers(4000)];
  say(silent < 30, `throttling is on: ${silent} % of the timers of a silent hidden page come, ${music} % of those of the page with music`);
  const a = await tab.run("ask('state')");
  await sleep(5000);
  const b = await tab.run("ask('state')");
  const moved = (b.position - a.position) / a.rate, passed = (b.now - a.now) / 1000;
  say(Math.abs(moved - passed) < 0.05, `position: ${moved.toFixed(3)} s in ${passed.toFixed(3)} s`);
  await sleep(6000); // now the file is silent, and the browser may assume that nothing plays
  console.log(`       in 20 s of silence in the music: ${await tab.timers(4000)} % of its timers come`);
  let s;
  for (let i = 0; i < 90 && !(s = await tab.run("ask('state')")).ended; i++) await sleep(1000);
  say(s.ended && s.track === 2 && s.underrun === 0, `to the end of the second track, which has another rate: ended ${s.ended}, track ${s.track}, ${s.underrun} frames missing`);
  for (const [i, name] of ['c.flac', 'd.flac'].entries()) {
    const r = await tab.run(`takes[${i}] && { rate: takes[${i}].rate, ...same(joined(takes[${i}]), await native('${name}'), takes[${i}].channels) }`);
    say(r && r.frames === r.of && !r.worst && !r.after, `${name} at ${r?.rate} Hz: ${r?.frames} of ${r?.of} frames, largest difference ${r?.worst}`);
  }
  say((await tab.run('document.visibilityState')) === 'hidden', 'still hidden');
  for (const t of [tab, quiet, other]) await t.close();
  server.close();
}
await send('Browser.close').catch(() => {});
await sleep(500);
fs.rmSync(profile, { recursive: true, force: true });
process.exit(bad ? 1 : 0);
