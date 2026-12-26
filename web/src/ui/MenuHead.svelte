<script lang="ts">
// The top of a menu: what it is about.
import { menuCover } from '$/shared/tokens';
import Cover from './Cover.svelte';
import PlaylistCover from './PlaylistCover.svelte';
import type { MenuContent } from './overlay.svelte';
let { head }: { head: NonNullable<MenuContent['head']> } = $props();
</script>

<div class="head">
  <span class={['art', { round: head.round }]}>{#if head.playlist}<PlaylistCover playlist={head.playlist} size={menuCover} />{:else}<Cover cover={head.cover} size={menuCover} round={head.round} />{/if}</span>
  <span class="words"><b class="cut">{head.title}</b><small class="cut">{head.detail}</small></span>
</div>

<style>
  .head { display: flex; gap: 12px; align-items: center; padding: 6px 10px 10px; }
  .art { width: var(--menu-cover); height: var(--menu-cover); border-radius: 12px; overflow: hidden; flex: none; }
  .round { border-radius: 50%; }
  .words { min-width: 0; }
  b { display: block; font: var(--type-label); }
  small { display: block; font: var(--type-menu-item-detail); line-height: 20px; color: var(--text2); }
  @media (max-width: 760px) { .head { padding: 4px 12px 14px; border-bottom: 1px solid var(--line); margin-bottom: 6px; } }
</style>
