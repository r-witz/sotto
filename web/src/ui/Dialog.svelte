<script lang="ts">
// A dialog over the page. Its content is a component; the title and the cross are here.
import { layout } from '$/app/layout.svelte';
import { dialogClose } from '$/shared/texts';
import IconButton from './IconButton.svelte';
import { closeOverlay, type overlay } from './overlay.svelte';

let { dialog }: { dialog: NonNullable<typeof overlay.dialog> } = $props();
const { component: Content, label, small, data } = $derived(dialog);

let element: HTMLElement;
function open(dialog: HTMLElement) {
  element = dialog;
  // The first field that is still empty. On a phone the keyboard would hide the rest.
  const first = layout.phone ? null : [...element.querySelectorAll('input')].find(({ value }) => !value);
  (first ?? element).focus({ preventScroll: true });
}
function key(event: KeyboardEvent) {
  if (event.key === 'Escape') { event.preventDefault(); return closeOverlay(); }
  if (event.key !== 'Tab') return;
  // The focus stays inside.
  const all = [...element.querySelectorAll<HTMLElement>('button:not(:disabled), input, a[href], [tabindex="0"]')];
  const at = all.indexOf(document.activeElement as HTMLElement);
  if (event.shiftKey ? at <= 0 : at < 0 || at === all.length - 1) { event.preventDefault(); all.at(event.shiftKey ? -1 : 0)?.focus(); }
}
</script>

<!-- On the window, because what had the focus may be gone. -->
<svelte:window onkeydown={key} />
<div class={['dialog', { small }]} role="dialog" aria-modal="true" aria-label={label} tabindex="-1" {@attach open}>
  <header><h2>{label}</h2><IconButton icon="close" label={dialogClose} onclick={closeOverlay} /></header>
  <Content {data} />
</div>

<style>
  .dialog {
    width: min(var(--dialog-width), calc(100vw - 48px)); max-height: min(var(--dialog-height-most), calc(100dvh - 80px)); display: flex; flex-direction: column;
    overflow: hidden auto; scrollbar-width: none; padding: var(--dialog-padding); border-radius: var(--dialog-radius); background: var(--sheet); box-shadow: var(--shadow-menu);
    animation: pop var(--time-dialog) var(--curve-standard);
  }
  .small { --dialog-width: var(--dialog-width-small); }
  .dialog:focus-visible { outline: none; border-radius: var(--dialog-radius); }
  @keyframes pop { from { opacity: 0; transform: scale(.96); } }
  header { display: flex; align-items: center; justify-content: space-between; margin: -4px -6px 14px 0; }
  h2 { font: var(--type-dialog-title); letter-spacing: var(--tracking-dialog-title); }
  @media (max-width: 760px) {
    .dialog {
      width: 100%; max-height: 86dvh; border-radius: var(--dialog-radius) var(--dialog-radius) 0 0; padding-bottom: calc(16px + var(--safe-bottom));
      animation: up var(--time-sheet) var(--curve-standard);
    }
    @keyframes up { from { transform: translateY(100%); } }
  }
</style>
