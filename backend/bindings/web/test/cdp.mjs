// Controls Chromium without Playwright, through the DevTools protocol. Playwright keeps every tab "visible" and its timers running. Here a tab in the
// background is really hidden, as for a user.
import { spawn } from 'node:child_process';

export async function chromium(program, profile, env) {
  const child = spawn(program, ['--headless=new', '--remote-debugging-port=0', '--user-data-dir=' + profile, '--no-first-run', '--no-default-browser-check', '--disable-background-networking', '--disable-component-update', 'about:blank'],
    { env, stdio: ['ignore', 'ignore', 'pipe'], detached: true }); // a process group of its own, so that all its processes can be killed at once
  const last = () => process.kill(-child.pid, 'SIGKILL'); // a process that is left over would keep writing to the same profile
  process.on('exit', last);
  child.on('exit', () => process.off('exit', last));
  const address = await new Promise((done, failed) => {
    let text = '';
    child.stderr.on('data', (d) => { text += d; const m = /DevTools listening on (\S+)/.exec(text); if (m) done(m[1]); });
    child.on('exit', () => failed(new Error('Chromium ended: ' + text.slice(-500))));
  });
  const socket = new WebSocket(address), waiting = new Map();
  let asked = 0;
  await new Promise((done, failed) => { socket.onopen = done; socket.onerror = failed; });
  socket.onmessage = ({ data }) => {
    const { id, result, error } = JSON.parse(data);
    if (!id) return;
    const { done, failed } = waiting.get(id);
    waiting.delete(id);
    if (error) failed(new Error(error.message)); else done(result);
  };
  const send = (method, params = {}, sessionId) => new Promise((done, failed) => { waiting.set(++asked, { done, failed }); socket.send(JSON.stringify({ id: asked, method, params, sessionId })); });
  return {
    async tab(url) {
      const { targetId } = await send('Target.createTarget', { url }), { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true });
      const ask = (method, params) => send(method, params, sessionId);
      const evaluate = async (f, ...args) => { // counts as a click, so the page may play sound
        const { result, exceptionDetails } = await ask('Runtime.evaluate', { expression: `(${f})(...${JSON.stringify(args)})`, awaitPromise: true, returnByValue: true, userGesture: true });
        if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
        return result.value;
      };
      while (!(await evaluate((blank) => blank || !!globalThis.loaded, url === 'about:blank').catch(() => false))) await new Promise((done) => setTimeout(done, 20));
      return {
        evaluate, front: () => send('Target.activateTarget', { targetId }),
        async setInputFiles(selector, folder) {
          const { root } = await ask('DOM.getDocument'), { nodeId } = await ask('DOM.querySelector', { nodeId: root.nodeId, selector });
          await ask('DOM.setFileInputFiles', { nodeId, files: [folder] });
          // The browser lists the files first.
          while (!(await evaluate((selector) => document.querySelector(selector).files.length, selector))) await new Promise((done) => setTimeout(done, 20));
        },
      };
    },
    kill: () => child.exitCode === null && child.signalCode === null && new Promise((done) => { child.on('exit', done); process.kill(-child.pid, 'SIGKILL'); }),
  };
}
