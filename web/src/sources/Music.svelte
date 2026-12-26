<script lang="ts">
// Settings, Music: where it comes from, and what this browser does with it.
import { Source } from 'sotto';
import { install } from '$/app/install.svelte';
import { layout } from '$/app/layout.svelte';
import { sourceName } from '$/app/names';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Button from '$/ui/Button.svelte';
import Card from '$/ui/Card.svelte';
import { say } from '$/ui/overlay.svelte';
import Row from '$/ui/Row.svelte';
import { folders } from './folders.svelte';
import Folders from './Folders.svelte';
import { places, short, use } from './places';
import Server from './Server.svelte';
import type { SettingsData } from './settings';

let { data }: { data: SettingsData } = $props();
const type = $derived(library.source.type), local = $derived(type === Source.LOCAL);
const here = $derived(folders.shown.length ? text.sourceFolders(folders.shown.length) : layout.phone ? text.outputThisPhone : text.outputThisComputer);

async function keep() { if (!(await library.api.persist())) say(text.webKeepRefused); }
</script>

<div>
  <Card title={text.settingsYourMusic} choices>
    {#each places as place, i (place.type)}
      <Row
        icon={place.icon} title={sourceName(place.type)} detail={place.type === Source.LOCAL ? here : short(data.known[i]?.address ?? '') || text.sourceYourOwnServer}
        chosen={type === place.type} onclick={() => { if (type !== place.type) void use(place.type); }}
      />
    {/each}
  </Card>
</div>
<div>
  {#if local}<Folders tracks={data.tracks} />{:else}<Server tracks={data.tracks} downloads={data.downloads} />{/if}
  {#if !library.persisted || install.possible}
    <Card title={text.outputThisBrowser}>
      {#if !library.persisted}<Row title={text.webMayDelete} detail={text.webMayDeleteDetail}><Button look="small" onclick={keep}>{text.webKeep}</Button></Row>{/if}
      {#if install.possible}<Row title={text.webInstall} detail={text.webInstallDetail}><Button look="small" onclick={install.run}>{text.webInstallNow}</Button></Row>{/if}
    </Card>
  {/if}
</div>
