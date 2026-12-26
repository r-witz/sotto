<script lang="ts">
import { Problem, Source } from 'sotto';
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
import { say } from '$/ui/overlay.svelte';
import Overlays from '$/ui/Overlays.svelte';

void library.open();
library.onOpen(() => {
  router.start();
  fetchParts();
  library.api.on('problem', ({ problem }) => { if (problem === Problem.NO_SPACE) say(text.problemDiskFull); });
});

const ready = $derived(library.status === 'ready');
const chosen = $derived(ready && (library.source.type !== Source.NONE || library.folders.length > 0));
/** The page is lit by its own cover, or else by that of the track playing. */
const cover = $derived(ready ? router.cover || (player.track?.cover ?? 0) : 0);

$effect(() => { if (ready && !chosen) void sources.load(); });
$effect(() => { document.documentElement.dataset.theme = theme.light ? 'light' : 'dark'; });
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
<Overlays />
