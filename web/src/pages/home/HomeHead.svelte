<script lang="ts">
// The top of Home. A phone has the search here, because its Library holds everything else.
import { layout } from '$/app/layout.svelte';
import { href, router } from '$/app/router.svelte';
import * as text from '$/shared/texts';
import CloudButton from '$/shell/CloudButton.svelte';
import Icon from '$/ui/Icon.svelte';
import IconButton from '$/ui/IconButton.svelte';
let { onedit, editing }: { onedit?(): void; /** Leaves the place at the right to the button that ends it. */ editing?: boolean } = $props();
</script>

{#snippet pencil()}{#if onedit}<IconButton icon="pencil" look="tool" label={text.homeEdit} onclick={onedit} />{/if}{/snippet}

<header>
  {#if layout.phone}
    <h1 class="logo" aria-label={text.homeTitle}><svg aria-hidden="true"><use href="#i-wordmark" /></svg></h1>
    {#if !editing}<CloudButton />{@render pencil()}<IconButton icon="settings" look="tool" label={text.navSettings} onclick={() => router.go('/settings')} />{/if}
  {:else}
    <h1>{text.homeTitle}</h1>
    {@render pencil()}
  {/if}
</header>
{#if layout.phone}<a class="find" href={href('/search')}><Icon name="search" size={19} />{text.navSearch}</a>{/if}

<style>
  header { display: flex; align-items: flex-end; gap: var(--tool-gap); padding: var(--page-top) var(--page-margin) 20px; }
  h1 { flex: 1; font: var(--type-page-title); letter-spacing: var(--tracking-page-title); word-spacing: var(--words-page-title); }
  @media (max-width: 760px) {
    header > :global(.icon-button) { --side: var(--header-icon); color: var(--text2); }
    header { align-items: center; height: calc(56px + var(--safe-top)); padding: calc(14px + var(--safe-top)) 16px 0 var(--page-margin); }
    .logo svg { width: 78px; height: 21px; }
    .find {
      display: flex; align-items: center; gap: 10px; height: var(--home-field); margin: 16px var(--page-margin) 18px; padding: 0 14px; border-radius: var(--home-field-radius);
      font: var(--type-home-field); color: var(--text3); background: var(--card); box-shadow: var(--shadow-field);
    }
  }
</style>
