// An AudioWorklet that sends all samples passing through it to the page.
registerProcessor('tap', class extends AudioWorkletProcessor {
  process([input]) { if (input.length) this.port.postMessage([currentTime, ...input.map((c) => c.slice())]); return true; }
});
