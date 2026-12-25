// An ae_player with an Output, for the module made from engine.c. Runs in the Worker. A program with a player of its own needs only output.js.
import { Output } from '../../output.js';
const START = 1, STOP = 2, FORMAT = 3; // the values of ae_card_need

export class Player {
  // With rate and channels 0, the output follows the format of each track.
  constructor(port, program, { rate = 0, channels = 0, buffer = 0, onstep = () => {} } = {}) {
    this.x = program.exports;
    this.numbers = new Float64Array(program.memory.buffer, this.x.numbers(), 16);
    this.p = this.x.player_new(rate, channels, buffer);
    this.output = new Output(port, program, 'player_render', this.p, () => this.step());
    this.onstep = onstep;
    this.running = false;
  }

  // Call this after every change, and whenever the output asks for it.
  step() {
    clearTimeout(this.timer);
    this.x.player_step(this.p, this.running);
    const [idle, need, rate, channels] = this.numbers;
    if (need === START) { this.running = true; this.output.start(); }
    if (need === STOP) { this.running = false; this.output.stop(); }
    if (need === FORMAT && !this.opening) this.follow(rate, channels);
    if (idle >= 0 && !this.opening) this.timer = setTimeout(() => this.step(), Math.max(idle * 1000, 5));
    this.output.wake(idle);
    this.onstep();
  }

  async follow(rate, channels) {
    this.opening = true;
    this.running = false;
    const got = await this.output.open(rate, channels);
    this.opening = false;
    this.x.player_accept(this.p, rate, channels, got.rate, got.channels);
    this.step();
  }

  state() {
    this.x.player_state(this.p);
    const [playing, ended, waiting, track, position, rate, underrun, latency] = this.numbers;
    return { playing: !!playing, ended: !!ended, waiting: !!waiting, track, position, rate, underrun, latency };
  }
}
