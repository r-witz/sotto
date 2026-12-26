<script lang="ts">
import { Source } from 'sotto';
import '$/app/install.svelte';
import { lasting } from '$/app/lasting.svelte';
import { keepApp } from '$/app/offline';
import { more } from '$/app/more.svelte';
import { shortcuts } from '$/app/shortcuts';
import { router } from '$/app/router.svelte';
import { theme } from '$/app/theme.svelte';
import { library } from '$/backend/library.svelte';
import { looks } from '$/backend/looks.svelte';
import { player } from '$/backend/player.svelte';
import { view } from '$/player/view.svelte';
import * as text from '$/shared/texts';
import { nowPlayingTime } from '$/shared/tokens';
import Backdrop from '$/shell/Backdrop.svelte';
import Notice from '$/shell/Notice.svelte';
import { paint } from '$/shell/paint';
import Shell from '$/shell/Shell.svelte';
import Overlays from '$/ui/Overlays.svelte';

void library.open();
library.onOpen(() => {
  router.start();
  more.fetch();
  void keepApp();
  library.api.on('problem', async (problem) => (await more.load()).tell(problem));
});

const ready = $derived(library.status === 'ready');
const chosen = $derived(ready && (library.source.type !== Source.NONE || library.folders.length > 0));
/** The page is lit by its own cover, or else by that of the track playing. */
const cover = $derived(ready ? router.cover || (player.track?.cover ?? 0) : 0);

$effect(() => { if (ready && !chosen) void more.load(); });
$effect(() => {
  const root = document.documentElement;
  root.dataset.theme = theme.light ? 'light' : 'dark';
  // The bar around an installed app, or that of a phone's browser.
  document.querySelector<HTMLMetaElement>('[name="theme-color"]')!.content = getComputedStyle(root).getPropertyValue('--page');
});
$effect(() => {
  const track = ready && player.playing ? player.track : null;
  document.title = track ? text.windowTitle(track.title, track.artistName) : router.title;
});
$effect(() => paint(document.documentElement, cover));
/** The colours of the large player are ready before it opens. */
$effect(() => { if (player.track) void looks.load(player.track.cover, theme.light); });
/** Nothing of this has to be said in the first second. */
$effect(() => { if (ready) more.now?.watch(); });
$effect(() => { if (view.large || view.panel) void more.load(); });
const showsLarge = lasting(() => view.large, nowPlayingTime);
</script>

<svelte:window onkeydown={shortcuts} />

<Backdrop {cover} place={ready && router.cover ? 'page' : 'library'} />
{#if ready && router.shown && chosen}
  <Shell />
  {#if more.now && showsLarge()}<more.now.LargePlayer />{/if}
{:else if ready && !chosen}{#if more.now}<more.now.Welcome />{/if}
{:else if library.status === 'in-use'}<Notice title={text.webOpenElsewhere} action={text.webUseHere} onaction={() => library.takeOver()} />
{:else if library.status === 'no-storage'}<Notice title={text.webNoStorage} detail={text.webNoStorageDetail} />
{:else if library.status === 'broken'}<Notice title={text.webStopped} detail={text.webStoppedDetail} action={text.webStartAgain} onaction={() => location.reload()} />{/if}
{#if more.now}<more.now.Drop />{/if}
<Overlays />
