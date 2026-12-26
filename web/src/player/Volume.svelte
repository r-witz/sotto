<script lang="ts">
// The volume: a slider over or below its button. It opens under the pointer, or with a tap; pressing the button turns the sound off and on.
import { player } from '$/backend/player.svelte';
import { formatPercent, playerMute, playerUnmute, playerVolume } from '$/shared/texts';
import IconButton from '$/ui/IconButton.svelte';
import Slider from '$/ui/Slider.svelte';

let { below }: { /** In the large player, where the button is at the top. */ below?: boolean } = $props();
const percent = (value: number) => Math.round(value * 100);
let open = $state.raw(false);
/** The kind of pointer of the last press. */
let touch = false;

function wheel(node: HTMLElement) {
  const turn = (event: WheelEvent) => { event.preventDefault(); player.setVolume(player.volume - Math.sign(event.deltaY) * 0.04); };
  const outside = (event: PointerEvent) => { if (!node.contains(event.target as Node)) open = false; };
  node.addEventListener('wheel', turn, { passive: false });
  document.addEventListener('pointerdown', outside);
  return () => { node.removeEventListener('wheel', turn); document.removeEventListener('pointerdown', outside); };
}
function press() { if (touch && !open) open = true; else player.toggleMuted(); }
</script>

<div class={['volume', { open, below }]} {@attach wheel} onpointerdown={(event) => { touch = event.pointerType === 'touch'; }} role="presentation">
  <IconButton
    look={below ? 'glass' : 'plain'} icon={!player.volume ? 'mute' : player.volume < 0.4 ? 'volume-low' : 'volume'} label={player.volume ? playerMute : playerUnmute}
    onclick={press}
  />
  <div class="popup">
    <span class="num" aria-hidden="true">{percent(player.volume)}</span>
    <Slider
      look="volume" upwards value={player.volume} label={playerVolume} say={(value) => formatPercent(percent(value))}
      onmove={(value) => player.setVolume(value)} onstep={(way) => player.setVolume(player.volume + way * 0.05)}
    />
  </div>
</div>

<style>
  .volume { position: relative; }
  .popup {
    position: absolute; z-index: 9; left: 50%; bottom: calc(100% + 8px); width: var(--volume-width); height: var(--volume-height); margin-left: calc(var(--volume-width) / -2);
    padding: 12px 0 18px; border-radius: var(--volume-radius); display: flex; flex-direction: column; align-items: center; gap: 12px; background: var(--sheet); box-shadow: var(--shadow-menu);
    visibility: hidden; opacity: 0; transform: translateY(6px);
    transition: opacity var(--time-volume-fade), transform var(--time-volume-move) var(--curve-standard), visibility 0s var(--time-volume-fade);
  }
  /* The way from the button to the slider belongs to it. */
  .popup::after { content: ""; position: absolute; left: 0; right: 0; top: 100%; height: 14px; }
  .below .popup { bottom: auto; top: calc(100% + 8px); transform: translateY(-6px); }
  .below .popup::after { top: auto; bottom: 100%; }
  .popup > .num { font: var(--type-volume-number); color: var(--text2); }
  .open .popup, .volume:has(:global(.dragged)) .popup, .volume:has(:focus-visible) .popup { visibility: visible; opacity: 1; transform: none; transition-delay: 0s; }
  @media (hover: hover) { .volume:hover .popup { visibility: visible; opacity: 1; transform: none; transition-delay: 0s; } }
</style>
