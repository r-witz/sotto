<script lang="ts">
// The title, and under it the field where the sidebar has no room for one.
import { layout } from '$/app/layout.svelte';
import { search } from '$/app/search.svelte';
import { searchPlaceholder, searchTitle } from '$/shared/texts';
import Field from '$/ui/Field.svelte';
</script>

<header>
  <h1>{searchTitle}</h1>
  {#if layout.narrow}<div class="find"><Field label={searchPlaceholder} value={search.value} oninput={search.type} attach={search.attach} /></div>{/if}
</header>

<style>
  header { padding: var(--page-top) var(--page-margin) 20px; }
  h1 { font: var(--type-page-title); letter-spacing: var(--tracking-page-title); word-spacing: var(--words-page-title); }
  .find { height: var(--field); margin-top: 16px; border-radius: var(--field-radius); }
  @media (max-width: 760px) { header { padding-top: calc(var(--page-top) + 2px + var(--safe-top)); padding-bottom: 0; } .find :global(.field) { gap: 12px; padding-left: 14px; } }
</style>
