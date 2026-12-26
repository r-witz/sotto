<script lang="ts">
// Asks before signing out, because that deletes downloads and cannot be undone.
import type { Source } from 'sotto';
import { library } from '$/backend/library.svelte';
import { dialogCancel, signInSignOut, signInSignOutDetail } from '$/shared/texts';
import Button from '$/ui/Button.svelte';
import { closeOverlay } from '$/ui/overlay.svelte';
let { data }: { data: Source } = $props();

async function signOut() {
  const from = data; // gone when the dialog is
  closeOverlay();
  await library.api.signOut(from);
  if (library.folders.length) await library.api.useFiles();
}
</script>

<p>{signInSignOutDetail}</p>
<div><Button look="quiet" onclick={closeOverlay}>{dialogCancel}</Button><Button look="wide" onclick={signOut}>{signInSignOut}</Button></div>

<style>
  p { margin: -4px 0 20px; color: var(--text2); }
  div { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; }
</style>
