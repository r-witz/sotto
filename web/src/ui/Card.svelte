<script lang="ts">
// A heading, and below it a card with rows.
import type { Snippet } from 'svelte';
import { arrows } from './arrows';
let { title, choices, children }: { title: string; /** The rows are choices, of which one is chosen. */ choices?: boolean; children: Snippet } = $props();
</script>

<section>
  <h2>{title}</h2>
  <div class="card" role={choices ? 'radiogroup' : 'group'} tabindex="-1" aria-label={title} onkeydown={choices ? arrows : undefined}>{@render children()}</div>
</section>

<style>
  h2 { font: var(--type-setting-title); letter-spacing: var(--tracking-setting-title); margin-bottom: 12px; }
  .card { padding: var(--card-padding-y) var(--card-padding-x); border-radius: var(--card-radius); background: var(--card); box-shadow: var(--shadow-card); }
</style>
