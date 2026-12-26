<script lang="ts">
// The round button that plays and pauses. When a track has to wait for the network, the three bars take the place of its sign, and it still pauses.
import { player } from '$/backend/player.svelte';
import { playerPause, playerPlay } from '$/shared/texts';
import { nowPlayIcon } from '$/shared/tokens';
import Bars from '$/ui/Bars.svelte';
import Icon from '$/ui/Icon.svelte';

/** `large`: that of the large player. */
let { large, size = nowPlayIcon }: { large?: boolean; size?: number } = $props();
/** Shorter waits are not shown, in ms. */
const PATIENCE = 400;
let waits = $state.raw(false);
$effect(() => {
  if (!player.state.waiting) return;
  const timer = setTimeout(() => { waits = true; }, PATIENCE);
  return () => { clearTimeout(timer); waits = false; };
});
</script>

<button type="button" class={{ large }} aria-label={player.playing ? playerPause : playerPlay} disabled={!player.track} onclick={() => player.toggle()}>
  {#if waits && player.playing}<Bars />{:else}<Icon name={player.playing ? 'pause' : 'play'} {size} />{/if}
</button>

<style>
  button {
    width: var(--bar-play); height: var(--bar-play); border-radius: 50%; display: grid; place-items: center; flex: none; background: var(--play); color: var(--on-play);
    transition: transform var(--time-play-press) var(--curve-standard), background-color var(--time-accent), color var(--time-accent);
  }
  .large { width: var(--now-play); height: var(--now-play); background: var(--a); color: var(--ona); box-shadow: var(--shadow-play-now); }
  button :global(.bars) { color: inherit; }
  button:active { transform: scale(var(--play-press-scale)); }
  button:focus-visible { border-radius: 50%; }
  button:disabled { opacity: var(--off-opacity); pointer-events: none; }
  @media (hover: hover) {
    button:hover { background: var(--play-hover); transform: scale(var(--play-hover-scale)); }
    .large:hover { background: var(--a); }
    button:hover:active { transform: scale(var(--play-press-scale)); }
  }
</style>
