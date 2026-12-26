<script lang="ts">
// The app around the page: the sidebar and the player bar on a wide window, the small player and the tabs on a phone.
import { layout } from '$/app/layout.svelte';
import { router } from '$/app/router.svelte';
import { scroller } from '$/app/scroller.svelte';
import PlayerBar from '$/player/PlayerBar.svelte';
import FolderNotice from './FolderNotice.svelte';
import ScrollBar from './ScrollBar.svelte';
import Sidebar from './Sidebar.svelte';
import Tabs from './Tabs.svelte';

const shown = $derived(router.shown!);
const Page = $derived(shown.page.component);
/** From three screens on, the page has a scroll bar of its own. */
const long = $derived(scroller.content > 3 * scroller.height);
</script>

<div class="shell">
  {#if !layout.phone}<Sidebar />{/if}
  <main>
    <div class={['scroll', { long }]} tabindex="-1" {@attach scroller.attach}>
      <div class="page" {@attach scroller.attachContent}>{#key shown.key}<Page data={shown.data} />{/key}</div>
    </div>
    {#if long}<ScrollBar />{/if}
    <FolderNotice />
    {#if !layout.phone}<PlayerBar />{/if}
  </main>
  {#if layout.phone}<Tabs />{/if}
</div>

<style>
  .shell { position: relative; height: 100%; display: grid; grid-template-columns: var(--sidebar) minmax(0, 1fr); }
  main { position: relative; min-width: 0; container: main / inline-size; }
  .scroll { position: absolute; inset: 0; overflow: hidden auto; overscroll-behavior: contain; padding-bottom: calc(var(--page-bottom) + var(--safe-bottom)); scrollbar-width: thin; scrollbar-color: var(--fill2) transparent; }
  .scroll:focus-visible { outline: none; }
  /* That of the browser still takes its room, so that nothing moves. */
  .long { scrollbar-color: transparent transparent; }
  @media (max-width: 760px) { .shell { grid-template-columns: minmax(0, 1fr); } .scroll { scrollbar-width: none; } }
</style>
