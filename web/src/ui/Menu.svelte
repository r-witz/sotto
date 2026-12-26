<script lang="ts">
// A menu: next to what opened it on a wide window, from the bottom edge on a phone.
import { layout } from '$/app/layout.svelte';
import { navPlaylistCover } from '$/shared/tokens';
import Icon from './Icon.svelte';
import MenuHead from './MenuHead.svelte';
import PlaylistCover from './PlaylistCover.svelte';
import { closeOverlay, type MenuContent, type MenuItem, type Place } from './overlay.svelte';

let { place, content }: { place: Place; content: MenuContent } = $props();

/** The distance to the edges of the window. */
const EDGE = 12;
const isItem = (entry: MenuContent['items'][number]): entry is MenuItem => 'run' in entry;
const covers = $derived(layout.phone ? 36 : navPlaylistCover);
const large = $derived(content.items.filter(isItem).filter((item) => item.large));
const rest = $derived(content.items.filter((entry) => !isItem(entry) || !entry.large));

function open(menu: HTMLElement) {
  const put = () => {
    if (layout.phone) return;
    const at = place instanceof Element ? place.getBoundingClientRect() : new DOMRect(place.x, place.y), gap = place instanceof Element ? 6 : 0;
    const { offsetWidth: width, offsetHeight: height } = menu;
    const leftwards = at.left + width > innerWidth - EDGE, upwards = at.bottom + gap + height > innerHeight - EDGE;
    menu.style.left = Math.max(EDGE, Math.min(innerWidth - width - EDGE, leftwards ? at.right - width : at.left)) + 'px';
    menu.style.top = (upwards ? Math.max(EDGE, at.top - height - 6) : at.bottom + gap) + 'px';
    menu.style.transformOrigin = `${leftwards ? '100%' : '0'} ${upwards ? '100%' : '0'}`;
  };
  put();
  const sizes = new ResizeObserver(put); // what it shows may change
  sizes.observe(menu);
  menu.focus({ preventScroll: true });
  return () => sizes.disconnect();
}

function choose(item: MenuItem) { closeOverlay(); item.run(); }

function key(event: KeyboardEvent) {
  const buttons = [...(event.currentTarget as Element).querySelectorAll('button')], at = buttons.indexOf(document.activeElement as HTMLButtonElement);
  const to = { ArrowDown: at + 1, ArrowRight: at + 1, ArrowUp: at < 0 ? -1 : at - 1, ArrowLeft: at < 0 ? -1 : at - 1, Home: 0, End: -1 }[event.key];
  event.stopPropagation();
  if (event.key === 'Escape' || event.key === 'Tab') { event.preventDefault(); closeOverlay(); }
  if (to === undefined) return;
  event.preventDefault();
  buttons.at(to % buttons.length)?.focus();
}
</script>

<div class="menu" role="menu" tabindex="-1" aria-label={content.label} {@attach open} onkeydown={key}>
  {#if content.head}<MenuHead head={content.head} />{/if}
  <content.intro />
  {#if large.length}
    <div class="large">
      {#each large as item (item.text)}
        <button type="button" role="menuitem" class={{ on: item.on }} onclick={() => choose(item)}>{#if item.icon}<Icon name={item.icon} />{/if}<span>{item.text}</span></button>
      {/each}
    </div>
  {/if}
  {#each rest as entry, i (i)}
    {#if isItem(entry)}
      <button type="button" class={['item', { danger: entry.danger }]} role={entry.on === undefined ? 'menuitem' : 'menuitemradio'} aria-checked={entry.on} onclick={() => choose(entry)}>
        {#if entry.playlist}<span class="cover" style:width="{covers}px" style:height="{covers}px"><PlaylistCover playlist={entry.playlist} size={covers} /></span>
        {:else if entry.icon}<Icon name={entry.icon} />{/if}
        <span class="words">{entry.text}{#if entry.detail}<small class="cut">{entry.detail}</small>{/if}</span>
        {#if entry.key}<kbd>{entry.key}</kbd>{/if}
        {#if entry.on}<span class="tick"><Icon name="check" /></span>{/if}
      </button>
    {:else if 'line' in entry}<hr>
    {:else}
      <h4 class={{ title: entry.title }}>{entry.heading}</h4>
    {/if}
  {/each}
</div>

<style>
  .menu {
    position: absolute; min-width: var(--menu-width-least); max-width: var(--menu-width-most); max-height: calc(100dvh - 24px); padding: var(--menu-padding); border-radius: var(--menu-radius);
    overflow: hidden auto; scrollbar-width: none; background: var(--sheet); box-shadow: var(--shadow-menu); animation: pop var(--time-menu) var(--curve-standard);
  }
  .menu:focus-visible { outline: none; border-radius: var(--menu-radius); }
  @keyframes pop { from { opacity: 0; transform: scale(.96); } }
  .large { display: grid; grid-auto-flow: column; grid-auto-columns: 1fr; gap: 6px; padding: 2px 2px 8px; }
  .large button {
    height: var(--menu-big); border-radius: var(--menu-big-radius); background: var(--fill); font: var(--type-menu-big);
    display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 4px;
  }
  .large :global(svg) { width: var(--menu-big-icon); height: var(--menu-big-icon); }
  .large button:focus-visible { background: var(--fill2); outline: 0; }
  .large .on :global(svg) { color: var(--at); }
  .item { display: flex; align-items: center; gap: 12px; width: 100%; min-height: var(--menu-item); padding: 6px 10px; border-radius: var(--menu-item-radius); font: var(--type-menu-item); }
  .item:focus-visible { background: var(--fill); outline: 0; border-radius: var(--menu-item-radius); }
  .item :global(svg) { width: var(--menu-item-icon); height: var(--menu-item-icon); color: var(--text2); }
  .item .cover :global(svg) { width: 46%; height: 46%; color: var(--text3); }
  .item .tick :global(svg) { color: var(--text); }
  .danger, .danger :global(svg) { color: var(--danger); }
  .words { flex: 1; min-width: 0; }
  small { display: block; font: var(--type-menu-item-detail); color: var(--text2); }
  kbd { font: var(--type-menu-item-detail); color: var(--text3); }
  .cover { flex: none; border-radius: var(--nav-playlist-cover-radius); overflow: hidden; }
  hr { border: 0; border-top: 1px solid var(--line); margin: 6px 10px; }
  h4 { font: var(--type-menu-heading); color: var(--text2); padding: 8px 10px 4px; }
  .title { font: var(--type-menu-title); color: var(--text); padding: 8px 10px; }
  @media (hover: hover) { .large button:hover { background: var(--fill2); } .item:hover { background: var(--fill); } }
  @media (max-width: 760px) {
    .menu {
      left: 0; right: 0; bottom: 0; max-width: none; max-height: 82dvh; border-radius: var(--menu-radius) var(--menu-radius) 0 0; padding-bottom: calc(var(--menu-padding) + var(--safe-bottom));
      animation: up var(--time-sheet) var(--curve-standard);
    }
    .menu::before { content: ""; display: block; width: var(--menu-grabber-width); height: var(--menu-grabber-height); border-radius: 2px; background: var(--fill2); margin: 0 auto 10px; }
    @keyframes up { from { transform: translateY(100%); } }
    .large { padding: 2px 4px 10px; gap: 8px; }
    .item { padding: 8px 12px; gap: 16px; }
    kbd { display: none; }
  }
</style>
