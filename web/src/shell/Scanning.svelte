<script lang="ts">
// Stands on a page while the first music is being read.
import { library } from '$/backend/library.svelte';
import { scanFound, scanRunning } from '$/shared/texts';
import Bars from '$/ui/Bars.svelte';
</script>

<div role="status"><Bars busy /><h2>{scanRunning}</h2><p class="num">{scanFound(library.scan.added)}</p></div>

<style>
  div { --bars: var(--empty-waves); padding: 60px var(--page-margin); }
  h2 { margin-top: 16px; font: var(--type-empty-title); }
  p { margin-top: 4px; color: var(--text2); }
</style>
