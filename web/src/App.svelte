<script lang="ts">
import { Source } from 'sotto';
import '$/app/install.svelte';
import { keepApp } from '$/app/offline';
import { watchProblems } from '$/app/problems';
import { fetchParts } from '$/app/part.svelte';
import { shortcuts } from '$/app/shortcuts';
import { router } from '$/app/router.svelte';
import { theme } from '$/app/theme.svelte';
import { library } from '$/backend/library.svelte';
import { looks } from '$/backend/looks.svelte';
import { player } from '$/backend/player.svelte';
import * as text from '$/shared/texts';
import Backdrop from '$/shell/Backdrop.svelte';
import Notice from '$/shell/Notice.svelte';
import Shell from '$/shell/Shell.svelte';
import { sources } from '$/sources/part';
import Overlays from '$/ui/Overlays.svelte';

void library.open();
library.onOpen(() => {
  router.start();
  fetchParts();
  watchProblems();
  void keepApp();
});

const ready = $derived(library.status === 'ready');
const chosen = $derived(ready && (library.source.type !== Source.NONE || library.folders.length > 0));
/** The page is lit by its own cover, or else by that of the track playing. */
const cover = $derived(ready ? router.cover || (player.track?.cover ?? 0) : 0);

$effect(() => { if (ready && !chosen) void sources.load(); });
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
$effect(() => {
  const { light } = theme, id = cover;
  void looks.version;
  if (!id) return;
  let gone = false;
  void looks.load(id, light).then((look) => {
    if (gone || !look) return;
    const { style } = document.documentElement, set = (name: string, colour: number) => style.setProperty(name, '#' + colour.toString(16).padStart(6, '0'));
    set('--a', look.fill); set('--at', look.line); set('--tt', look.text); set('--ona', look.onFill);
  });
  return () => { gone = true; };
});
</script>

<svelte:window onkeydown={shortcuts} />

<Backdrop {cover} strong={ready && router.cover !== 0} />
{#if ready && router.shown && chosen}<Shell />
{:else if ready && !chosen}{#if sources.now}<sources.now.Welcome />{/if}
{:else if library.status === 'in-use'}<Notice title={text.webOpenElsewhere} action={text.webUseHere} onaction={() => library.takeOver()} />
{:else if library.status === 'no-storage'}<Notice title={text.webNoStorage} detail={text.webNoStorageDetail} />
{:else if library.status === 'broken'}<Notice title={text.webStopped} detail={text.webStoppedDetail} action={text.webStartAgain} onaction={() => location.reload()} />{/if}
{#if sources.now}<sources.now.Drop />{/if}
<Overlays />
