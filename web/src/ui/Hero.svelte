<script lang="ts">
// The top of the page of an album, an artist or a playlist: its cover, its name, and the buttons to play it.
import type { Snippet } from 'svelte';
import type { Id, Kind } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { player } from '$/backend/player.svelte';
import TopBar from '$/shell/TopBar.svelte';
import { albumMore, albumPlay, albumShuffle } from '$/shared/texts';
import Button from './Button.svelte';
import Done from './Done.svelte';
import IconButton from './IconButton.svelte';

interface Props {
  title: string;
  /** What the buttons play. */
  kind: Kind;
  id: Id;
  tracks: number;
  lines: string[];
  art: Snippet;
  /** Whose it is. */
  by?: Snippet;
  /** Artists are round. */
  round?: boolean;
  /** A field in the place of the name. */
  name?: Snippet;
  /** At the end of the buttons. */
  end?: Snippet;
  onmenu?(place: Element): void;
  /** It is being edited: the buttons are off, and there is one more, which ends it. */
  ondone?(): void;
}
let { title, kind, id, tracks, lines, art, by, round, name, end, onmenu, ondone }: Props = $props();
</script>

{#snippet more()}{#if onmenu}<IconButton icon="more" look="glass" label={albumMore} menu onclick={(event) => onmenu(event.currentTarget)} />{/if}{/snippet}

{#if layout.phone}<TopBar {title}>{#if ondone}<Done onclick={ondone} />{:else}{@render more()}{/if}</TopBar>
{:else if ondone}<div class="done"><Done onclick={ondone} /></div>{/if}
<header>
  <div class={['art', { round }]} data-hero>{@render art()}</div>
  <div class="words">
    <h1>{#if name}{@render name()}{:else}{title}{/if}</h1>
    {#if by}<p class="by">{@render by()}</p>{/if}
    {#each lines as line, i (i)}{#if line}<p class="line">{line}</p>{/if}{/each}
  </div>
</header>
<div class={['actions', { off: ondone }]} inert={ondone !== undefined}>
  <Button icon="play" disabled={!tracks} onclick={() => player.play(kind, id)}>{albumPlay}</Button>
  <IconButton icon="shuffle" look="glass" label={albumShuffle} disabled={!tracks} onclick={() => player.shuffle(kind, id)} />
  {#if !layout.phone}{@render more()}{/if}
  {@render end?.()}
</div>

<style>
  header { display: flex; align-items: center; gap: var(--hero-gap); padding: var(--hero-top) var(--page-margin) var(--hero-bottom); }
  .art { position: relative; isolation: isolate; width: var(--album-cover); height: var(--album-cover); border-radius: var(--album-cover-radius); box-shadow: var(--shadow-cover-album); flex: none; }
  .art::after { content: ""; position: absolute; inset: 0; border-radius: inherit; box-shadow: inset 0 0 0 1px var(--cover-edge); pointer-events: none; }
  .round { border-radius: 50%; }
  .words { flex: 1; min-width: 0; }
  h1 {
    font: var(--type-album-title); font-size: clamp(var(--album-title-least), calc(var(--album-title-share) * 100cqi), 60px); line-height: 1;
    letter-spacing: var(--tracking-album-title); word-spacing: var(--words-album-title); text-wrap: balance; overflow-wrap: anywhere; margin-bottom: 12px;
  }
  .by { font: var(--type-album-artist); }
  .line { color: var(--text2); margin-top: 5px; }
  .actions { display: flex; align-items: center; gap: var(--actions-gap); padding: 0 var(--page-margin) 20px; }
  .actions > :global(.main) { margin-right: 2px; }
  .actions > :global(.finder) { margin-left: auto; }
  .off > :global(*) { opacity: var(--off-opacity); }
  .done { position: sticky; z-index: 8; top: 0; }
  @media (hover: hover) { .by :global(a:hover) { text-decoration: underline; text-underline-offset: 3px; text-decoration-thickness: 1.5px; } }
  @media (max-width: 760px) {
    header { flex-direction: column; text-align: center; padding-top: calc(var(--top-bar) - 4px + var(--safe-top) + var(--hero-top)); }
    .art { width: min(60vw, var(--album-cover)); height: min(60vw, var(--album-cover)); }
    .words { width: 100%; }
    h1 { font: var(--type-album-title); margin-bottom: 6px; }
    .by { margin: -6px 0; }
    .by > :global(*) { display: inline-block; padding: 8px 12px; }
    .actions { justify-content: center; padding: 2px var(--page-margin) 14px; }
    .actions > :global(.main) { margin-right: 0; }
    /* The open field takes the place of the buttons. */
    .actions:has(> :global(.finder.open)) > :global(:not(.finder)) { display: none; }
    .actions > :global(.finder) { margin-left: 0; }
  }
</style>
