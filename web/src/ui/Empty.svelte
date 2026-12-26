<script lang="ts">
// What stands where a list would be.
let { title, detail }: { title: string; detail?: string } = $props();
</script>

<div class="empty"><h2>{title}</h2>{#if detail}<p>{detail}</p>{/if}</div>

<style>
  .empty { max-width: 484px; padding: 60px var(--page-margin); }
  h2 { font: var(--type-empty-title); }
  p { color: var(--text2); margin-top: 4px; }
</style>
