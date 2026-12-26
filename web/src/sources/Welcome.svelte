<script lang="ts">
// The first page, as long as there is no music.
import { Source } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { sourceName } from '$/app/names';
import * as text from '$/shared/texts';
import { arrows } from '$/ui/arrows';
import Button from '$/ui/Button.svelte';
import Row from '$/ui/Row.svelte';
import { choose } from './folders.svelte';
import { openSignIn, places } from './places';

let type = $state.raw<Source>(Source.LOCAL);
const local = $derived(type === Source.LOCAL);
function key(event: KeyboardEvent) {
  const next = arrows(event);
  if (next >= 0) type = places[next]!.type;
}
</script>

<main>
  <svg class="logo" role="img" aria-label={text.appName}><use href="#i-wordmark" /></svg>
  <h1>{text.welcomeTitle}</h1>
  <div class="places" role="radiogroup" tabindex="-1" aria-label={text.settingsYourMusic} onkeydown={key}>
    {#each places as place (place.type)}
      <Row
        icon={place.icon} title={sourceName(place.type)} detail={place.type !== Source.LOCAL ? text.sourceYourOwnServer : layout.phone ? text.outputThisPhone : text.outputThisComputer}
        chosen={type === place.type} onclick={() => { type = place.type; }}
      />
    {/each}
  </div>
  <Button look="wide" onclick={() => (local ? choose() : openSignIn(type))}>{local ? text.welcomeChooseFolder : text.welcomeSignIn}</Button>
</main>

<style>
  main { position: relative; height: 100%; max-width: var(--welcome-width); margin: 0 auto; padding: 9vh 24px 30px; display: flex; flex-direction: column; align-items: center; overflow: hidden auto; scrollbar-width: none; }
  .logo { width: 150px; height: 40px; }
  h1 { margin-top: 26px; font: var(--type-welcome-title); letter-spacing: var(--tracking-welcome-title); word-spacing: var(--words-welcome-title); text-align: center; white-space: pre-line; }
  .places {
    --row: 58px; --source-icon: var(--source-icon-small); --source-icon-radius: var(--source-icon-small-radius);
    width: 100%; margin: 26px 0 20px; padding: 6px; border-radius: var(--card-radius); background: var(--card); box-shadow: var(--shadow-card);
  }
  .places :global(.row) { padding: 7px 14px; border: 0; border-radius: 18px; }
  .places :global([aria-checked="true"]) { background: var(--fill); }
  .places :global(.title) { font: var(--type-source-row); }
  .places :global(.detail) { font: var(--type-source-detail); }
  @media (hover: hover) { .places :global(.row:hover) { background: var(--fill); } }
  @media (max-width: 760px) { main { padding-top: calc(66px + var(--safe-top)); } .logo { width: 128px; height: 34px; } h1 { margin-top: 20px; } }
</style>
