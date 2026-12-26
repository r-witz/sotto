<script lang="ts">
// The line that shows how far the track has come. Drag it, or press the arrow keys.
import { player } from '$/backend/player.svelte';
import { time } from '$/shared/format';
import { playerPosition, playerPositionValue } from '$/shared/texts';
import Slider from '$/ui/Slider.svelte';

let { look, onmove }: { look: 'edge' | 'large'; /** While it is dragged: where to, in ms, and null at the end. */ onmove?(position: number | null): void } = $props();
const length = $derived(player.state.length);
</script>

<Slider
  {look} value={length ? player.position / length : 0} label={playerPosition}
  say={(value) => playerPositionValue(time(value * length), time(length))}
  hint={(value) => time(value * length)}
  onmove={(value) => onmove?.(value * length)}
  onset={(value) => { player.seek(value * length); onmove?.(null); }}
  onstep={(way) => player.skip(way * 10000)}
/>
