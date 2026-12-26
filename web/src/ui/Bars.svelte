<script lang="ts">
// Three bars that move while music plays: this is what you hear. Or, with `busy`, while something takes time.
import { player } from '$/backend/player.svelte';
let { busy }: { busy?: boolean } = $props();
</script>

<span class={['bars', { busy, moving: busy || player.playing }]} aria-hidden="true"><i></i><i></i><i></i></span>

<style>
  .bars { display: flex; align-items: flex-end; gap: 2px; width: 12px; height: 12px; color: var(--at); flex: none; }
  .busy { width: var(--bars, 14px); height: var(--bars, 14px); color: inherit; }
  i { flex: 1; height: 100%; background: currentColor; border-radius: 1px; transform-origin: 50% 100%; transform: scaleY(.35); }
  .moving i { animation: bar var(--time-bars-loop) var(--curve-bars) infinite; }
  .moving i:nth-child(2) { animation-delay: -.4s; }
  .moving i:nth-child(3) { animation-delay: -.7s; }
  @keyframes bar { 0%, 100% { transform: scaleY(.3); } 50% { transform: scaleY(1); } }
</style>
