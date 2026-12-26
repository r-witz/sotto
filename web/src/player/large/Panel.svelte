<script lang="ts">
// The panel at the right of a wide window.
import { lasting } from '$/app/lasting.svelte';
import { playerClosePanel, playerLyrics, playerUpNext, playerUpNextAndLyrics } from '$/shared/texts';
import { panelTime } from '$/shared/tokens';
import IconButton from '$/ui/IconButton.svelte';
import Segmented from '$/ui/Segmented.svelte';
import { view, type Side as What } from '../view.svelte';
import Side from './Side.svelte';

const sides: { value: What; text: string }[] = [{ value: 'queue', text: playerUpNext }, { value: 'lyrics', text: playerLyrics }];
const shown = lasting(() => view.panel, panelTime);
</script>

<aside class={{ open: view.panel }} aria-label={playerUpNextAndLyrics} inert={!view.panel}>
  {#if shown()}
    <div class="inner">
      <header>
        <div class="choice"><Segmented label={playerUpNextAndLyrics} choices={sides} value={view.side} onchange={(side) => { view.side = side; }} /></div>
        <IconButton icon="close" label={playerClosePanel} onclick={() => view.togglePanel()} />
      </header>
      {#key view.side}<Side side={view.side} />{/key}
    </div>
  {/if}
</aside>

<style>
  aside { width: 0; overflow: hidden; transition: width var(--time-panel) var(--curve-standard); }
  .open { width: var(--panel-space); }
  .inner {
    width: var(--panel); height: calc(100% - 2 * var(--panel-margin)); margin: var(--panel-margin) var(--panel-margin-right) var(--panel-margin) 0; border-radius: var(--panel-radius); overflow: hidden;
    display: flex; flex-direction: column; background: var(--glass); box-shadow: var(--shadow-bar);
    -webkit-backdrop-filter: blur(var(--glass-blur)) saturate(var(--panel-saturation)); backdrop-filter: blur(var(--glass-blur)) saturate(var(--panel-saturation));
  }
  header { display: flex; align-items: center; gap: 8px; padding: 14px 10px 8px 14px; }
  .choice { flex: 1; }
</style>
