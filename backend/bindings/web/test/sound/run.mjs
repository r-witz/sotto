// Tests the sound of the web binding in real browsers, silently: decoding, playing, pausing and seeking. test.sh prepares everything and starts this.
//
// usage: node bindings/web/test/sound/run.mjs WORK_DIR [BROWSER...]
//   WORK_DIR       has ae.wasm, files/ (music to decode, and a.flac and b.flac to play) and native/NAME.f32
//
// environment:
//   PLAYWRIGHT     the folder of its package
//   PULSE_SERVER   a sound server without a sound card
//   ONLY           true: only with cross-origin isolation, false: only without
//   QUICK          skips the decoding
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { serve } from './serve.mjs';

const work = path.resolve(process.argv[2]);
const browsers = process.argv.length > 3 ? process.argv.slice(3) : ['chromium', 'firefox', 'webkit'];
const playwright = createRequire(path.join(process.env.PLAYWRIGHT || process.cwd(), 'x.js'))('playwright');
let bad = 0, timer;
const say = (ok, ...what) => { if (!ok) bad++; console.log(ok ? '  ok  ' : '  BAD ', ...what); };

// Compares every file with the samples of the native library. Lossless files must be equal. The tolerance of 1e-12 is far below the step of any format, and
// is needed only for the fades over damaged parts, which are calculated.
async function decoding(page) {
  let all = 0, near = 0, worst = 0, refused = 0;
  for (const name of fs.readdirSync(path.join(work, 'files')).sort()) {
    const wanted = fs.statSync(path.join(work, 'native', name + '.f32')).size;
    const r = await page.evaluate((n) => ask('decode', n), name).catch((e) => ({ error: e.message.split('\n')[0] }));
    if (r.error && !wanted) { refused++; continue; } // the native library refuses it too
    if (r.error || r.frames !== r.wanted || !(r.worst < (r.lossless ? 1e-12 : 1e-3))) say(false, name, r.error || `${r.frames} of ${r.wanted} frames, ${r.other} samples differ, by ${r.worst}; the last one: ${JSON.stringify(r.last)}`);
    all++;
    if (r.other) near++;
    worst = Math.max(worst, r.worst || 0);
  }
  say(all > 0, `${all} files decoded: ${all - near} with the samples of the native library, ${near} within ${worst.toExponential(1)}; ${refused} are refused by both`);
}

async function playing(page, shared, which) {
  const run = (f, ...a) => page.evaluate(f, a.length > 1 ? a : a[0]);
  const state = () => page.evaluate(() => ask('state'));
  // Blocked until a click
  await run(() => ask('current', 'a.flac', 1));
  await run(() => ask('next', 'b.flac', 2));
  await run(() => ask('play'));
  await run(() => until(() => states.length));
  const first = await run(() => states[0][0]);
  await page.waitForTimeout(400);
  const before = await state();
  await page.click('button');
  await run(() => until(() => states.at(-1)[0] === 'running'));
  say(first === 'running' || before.position === 0, 'before a click:', first + ', position', before.position);
  // Two tracks with different rates, while first the Worker and then the page is busy
  await page.waitForTimeout(500);
  const long = shared ? 1500 : 150;
  await run((ms) => ask('busy', ms), long);
  const other = shared || which !== 'webkit' ? 1500 : 150; // there, messages from the Worker to the audio thread pass through the page
  await page.waitForTimeout(500);
  await run((ms) => busy(ms), other);
  await run(() => until(async () => (await ask('state')).ended));
  const s = await state();
  await run(() => until(() => states.at(-1)[0] === 'stopped'));
  for (const [i, name] of ['a.flac', 'b.flac'].entries()) {
    const r = await run(async ([i, name]) => { const t = takes[i]; return t && { rate: t.rate, ...same(joined(t), await native(name), t.channels) }; }, i, name);
    say(r && r.frames === r.of && !r.worst && !r.after, `${name} at ${r?.rate} Hz: ${r?.frames} of ${r?.of} frames, largest difference ${r?.worst}, behind the end ${r?.after}`);
  }
  say(s.underrun === 0, `Worker busy for ${long} ms, page for ${other} ms: ${s.underrun} frames missing`);
  // Pause, position, seek, volume
  await run(() => { takes.length = 0; return ask('current', 'a.flac', 3); });
  await run(() => ask('play'));
  await run(() => until(async () => (await ask('state')).position > 44100));
  const at = await run(async () => { const a = await ask('state'); await sleep(1000); const b = await ask('state'); return [a, b]; });
  const moved = (at[1].position - at[0].position) / at[0].rate, passed = (at[1].now - at[0].now) / 1000;
  say(Math.abs(moved - passed) < 0.03, `position: ${moved.toFixed(3)} s in ${passed.toFixed(3)} s; latency ${at[1].latency.toFixed(3)} s`);
  const heard = await run(async () => {
    const t = performance.now(), take = takes.at(-1);
    await ask('pause');
    await until(() => states.at(-1)[0] === 'stopped');
    const loud = take.blocks.filter((b) => b.data[0].some((v) => v !== 0)).at(-1).at;
    return [loud - t, (await ask('state')).position];
  });
  say(heard[0] < (shared ? 150 : 600), `pause: the last sound is rendered ${heard[0].toFixed(0)} ms later`);
  const again = await run(async (from) => {
    const t = performance.now();
    await ask('play');
    await until(async () => (await ask('state')).position > from);
    return [performance.now() - t, (await ask('state')).position];
  }, heard[1]);
  say(again[0] < 1000 && again[1] < heard[1] + 44100, `goes on at ${heard[1]}, heard after ${again[0].toFixed(0)} ms`);
  await run(() => ask('seek', 100000));
  await page.waitForTimeout(shared ? 300 : 700);
  const sought = await state();
  say(sought.position >= 100000 && sought.position < 100000 + 44100, 'seek to 100000:', sought.position);
  await run(() => ask('pause'));
}

const servers = { true: await serve(work, true), false: await serve(work, false) };
for (const which of browsers) {
  // The tests must be silent: they get a sound server without a sound card, and no way to another one.
  const env = { ...process.env, PIPEWIRE_REMOTE: 'none', ALSA_CONFIG_PATH: '/dev/null', XDG_RUNTIME_DIR: path.join(work, 'run') };
  const browser = await playwright[which].launch({ env, executablePath: which === 'webkit' ? process.env.WEBKIT : undefined, args: which === 'chromium' ? ['--autoplay-policy=document-user-activation-required'] : [] });
  for (const shared of [true, false]) {
    if (process.env.ONLY && process.env.ONLY !== String(shared)) continue;
    console.log(`${which} ${browser.version()}, ${shared ? 'shared memory' : 'blocks'}`);
    const page = await browser.newPage();
    page.on('console', (m) => { if (m.type() === 'error') console.log('    ', m.text()); });
    page.on('pageerror', (e) => { console.log('    ', e.message); });
    await page.goto(`http://127.0.0.1:${servers[shared].address().port}/test/sound/index.html`);
    const work = async () => {
      say((await page.evaluate(() => ready)) === shared, 'starts');
      if (shared && !process.env.QUICK) await decoding(page);
      await playing(page, shared, which);
    };
    try { await Promise.race([work(), new Promise((_, no) => { timer = setTimeout(() => no(new Error('nothing happens')), 900000); })]); } catch (e) { say(false, e.message.split('\n').slice(0, 4).join(' | ')); }
    clearTimeout(timer);
    await page.close();
  }
  await browser.close();
}
for (const s of Object.values(servers)) s.close();
process.exit(bad ? 1 : 0);
