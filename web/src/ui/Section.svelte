<script lang="ts">
// A part of a page with a heading, and a link to more of it.
import type { Snippet } from 'svelte';
import { homeShowAll } from '$/shared/texts';
let { title, all, children }: { title: string; /** Where "Show all" leads. */ all?: string; children: Snippet } = $props();
</script>

<section>
  <header><h2>{title}</h2>{#if all}<a href={all}>{homeShowAll}</a>{/if}</header>
  {@render children()}
</section>

<style>
  section { padding: 0 var(--page-margin); margin-top: var(--section-gap); }
  header { display: flex; align-items: center; justify-content: space-between; height: var(--section-header); margin-bottom: var(--section-header-gap); }
  h2 { font: var(--type-section-title); letter-spacing: var(--tracking-section-title); }
  a { font: var(--type-text-button); color: var(--text2); padding: 8px 0; }
  @media (hover: hover) { a:hover { color: var(--text); } }
</style>
