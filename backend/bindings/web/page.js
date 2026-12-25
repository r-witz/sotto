// The page's side of the sound: the AudioContext, which only a page can create. The rest is in the Worker (output.js) and on the audio thread (worklet.js).
import { clock } from './clock.js';

const REST = 10000; // ms of silence before the context is suspended

export class SoundPage {
  // onstate(state): 'running', 'stopped', or 'blocked' when the browser wants a click or a key first. The next one then starts the sound by itself.
  // onopen(context, node): there is a new AudioContext, still silent. More nodes can be connected to node, for example an AnalyserNode.
  // onshift(): samples are heard earlier or later than was assumed, for example after a pause, or because the output runs a little faster or slower than
  //            the clock.
  constructor(worker, { worklet = new URL('./worklet.js', import.meta.url), onstate = () => {}, onopen = () => {}, onshift = () => {} } = {}) {
    const { port1, port2 } = new MessageChannel();
    worker.postMessage({ sound: port2 }, [port2]);
    port1.onmessage = ({ data }) => (data.open ? this.open(data) : this.run(data.run));
    Object.assign(this, { port: port1, worklet, onstate, onopen, onshift, now: clock(), shift: 0, wanted: false, state: 'stopped', gone: new AbortController() });
    for (const type of ['pointerdown', 'pointerup', 'keydown', 'touchend']) {
      addEventListener(type, () => this.run(this.wanted), { capture: true, passive: true, signal: this.gone.signal });
    }
    if (navigator.audioSession) navigator.audioSession.type = 'playback'; // iPhones then play even when the mute switch is on
  }

  async open({ open: id, rate, channels, options }) {
    this.id = id;
    const old = this.context, how = { latencyHint: 'playback', ...(this.sink && { sinkId: this.sink }) };
    let context;
    for (let wait = 1000; ; wait = Math.min(wait * 2, 30000)) {
      try {
        // The browser refused the rate, so the engine resamples.
        try { context = new AudioContext({ ...how, sampleRate: rate }); } catch { context = new AudioContext(how); }
        await context.audioWorklet.addModule(this.worklet);
        break;
      } catch { context?.close(); context = null; }
      // The browser has no output at the moment, or the network is down. A context never requests the same file twice, so try again with a new one.
      await new Promise((done) => setTimeout(done, wait));
      if (this.id !== id) return;
    }
    if (this.id !== id) return void context.close(); // another context was requested in the meantime
    channels = Math.min(channels, Math.max(2, context.destination.maxChannelCount));
    if (channels > 2) context.destination.channelCount = channels;
    const node = new AudioWorkletNode(context, 'ae-output', { numberOfInputs: 0, outputChannelCount: [channels], processorOptions: { ...options, id, channels, shift: this.now() / 1000 - context.currentTime } });
    node.onprocessorerror = (e) => console.error('sound', e.message);
    node.connect(context.destination);
    try { await this.onopen(context, node); } catch (e) { reportError(e); } // an error in the app's code must not stop the music
    if (this.id !== id) return void context.close();
    const { port1, port2 } = new MessageChannel();
    node.port.postMessage(port1, [port1]);
    context.onstatechange = () => this.tell();
    Object.assign(this, { context, node });
    old?.close();
    clearInterval(this.timer);
    this.timer = setInterval(() => this.clock(), 1000);
    this.port.postMessage({ opened: id, rate: context.sampleRate, channels, port: port2 }, [port2]);
    this.run(this.wanted);
  }

  // Ends the sound for good. No context remains, not even one that is still being opened, and no callback is called any more.
  close() {
    this.id = 0;
    this.port.close();
    this.gone.abort();
    for (const timer of [this.rest, this.soon, this.timer]) clearTimeout(timer); // this also clears the interval
    if (this.context) this.context.onstatechange = null;
    this.context?.close();
  }

  run(wanted) {
    this.wanted = wanted;
    const { context } = this;
    if (!context) return;
    clearTimeout(this.rest);
    if (wanted) context.resume().catch(() => {}); // even when it is running, because a suspend may be under way
    else this.rest = setTimeout(() => context.suspend(), REST); // this saves power, but some browsers take long to resume
    this.tell();
  }

  tell(late) {
    const state = !this.wanted ? 'stopped' : this.context.state === 'running' ? 'running' : 'blocked';
    if (state === 'blocked' && !late) { // it may only take a moment to start, so check again before telling the app
      clearTimeout(this.soon);
      this.soon = setTimeout(() => this.tell(true), 300);
      return;
    }
    const begins = state === 'running' && this.state !== state;
    if (state !== this.state) this.onstate((this.state = state));
    this.clock();
    if (begins) this.shift = 0; // the first measurement is unreliable, so the next one, a second later, reports a shift again
  }

  // Tells the worklet when a sample is heard on the clock of clock.js. The worklet itself knows only the time of its context.
  clock() {
    const { context, node } = this;
    if (context.state !== 'running') return;
    const now = this.now() / 1000, t = context.getOutputTimestamp?.(), age = t ? (performance.now() - t.performanceTime) / 1000 : -1;
    const known = t?.contextTime > 0 && age > -0.05 && age < 1; // not in WebKit, whose timestamp runs twice as fast
    const shift = known ? now - age - t.contextTime : now - context.currentTime + (context.outputLatency || context.baseLatency || 0);
    node.port.postMessage(shift);
    if (Math.abs(shift - this.shift) < 0.01) return;
    this.shift = shift;
    this.onshift();
  }

  // Switches to another output, by its id from navigator.mediaDevices.enumerateDevices. '' is the default output. Does nothing in browsers without setSinkId.
  async use(sink) {
    await this.context?.setSinkId?.(sink);
    this.sink = sink;
  }
}
