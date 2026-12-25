// An AudioWorklet that sends all samples passing through it to the page.
registerProcessor('tap', class extends AudioWorkletProcessor {
  process([input]) { if (input.length) this.port.postMessage([input[0].slice(), (input[1] ?? input[0]).slice()]); return true; }
});
