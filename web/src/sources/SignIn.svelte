<script lang="ts">
// Signs in to a server: with an address, a name and a password, or with a code that the user enters elsewhere.
import { Problem, Source } from 'sotto';
import { onMount, tick } from 'svelte';
import { router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Bars from '$/ui/Bars.svelte';
import Button from '$/ui/Button.svelte';
import IconButton from '$/ui/IconButton.svelte';
import { closeOverlay, say } from '$/ui/overlay.svelte';
import { explain, type Field } from './explain';

let { data }: { data: { type: Source; address: string; user: string } } = $props();
const { api } = library;
// svelte-ignore state_referenced_locally (a dialog keeps its data)
const { type } = data, begin = data;
const plex = type === Source.PLEX;
/** hifi-api knows no names, only keys. */
const named = type !== Source.HIFI;

/** What the fields begin with, also when they come back after a code. */
let typed = $state.raw(begin);
let form = $state.raw<HTMLFormElement | null>(null);
/** With a code instead of a password. */
let coded = $state.raw(plex);
let busy = $state.raw(false);
let trouble = $state.raw('');
let shown = $state.raw(false);
let code = $state.raw('');
let copier = $state.raw<HTMLElement>();
let link = '';

const field = (name: Field) => form!.elements.namedItem(name) as HTMLInputElement;
async function wrong(says: string, name: Field) {
  trouble = says;
  if (plex) return;
  coded = false;
  await tick();
  field(name).focus();
  if (name === 'password') field(name).select();
}

async function signIn(withCode: boolean) {
  if (busy) return;
  if (form) typed = { type, address: field('address').value.trim(), user: named ? field('user').value.trim() : '' };
  if (!plex && !typed.address) return wrong(text.signInMissingAddress, 'address');
  if (!withCode && named && !typed.user) return wrong(text.signInMissingUser, 'user');
  trouble = code = '';
  busy = true;
  await api.signIn(type, typed.address, withCode ? '' : typed.user, withCode ? '' : field('password').value).catch(() => ended(Problem.BAD_ARGUMENT));
}

async function ended(problem: Problem) {
  if (problem === Problem.OK) {
    busy = false;
    closeOverlay();
    return router.go('/');
  }
  // A code that nobody entered in time is no mistake: there is a button to get a new one.
  const expired = code !== '' && problem === Problem.SIGN_IN, why = expired ? null : await explain(problem, type, typed.address);
  busy = false;
  code = '';
  if (why) await wrong(why.says, why.field);
}

onMount(() => {
  const stop = api.on('sign_in', () => {
    const state = api.signInState;
    if (!busy || state.type !== type) return;
    if (!state.running) return void ended(state.problem);
    ({ code, link } = state);
    if (code && !coded) { coded = true; void tick().then(() => copier!.focus()); }
  });
  if (plex) void signIn(true);
  return () => { stop(); if (busy) void api.cancelSignIn(); };
});

/** Return goes on to the next field, and signs in from the last one. */
function key(event: KeyboardEvent) {
  if (event.key !== 'Enter' || !(event.target instanceof HTMLInputElement)) return;
  event.preventDefault();
  const { name } = event.target;
  if (name === 'password') void signIn(false); else field(name === 'address' && named ? 'user' : 'password').focus();
}
async function copy() { await navigator.clipboard.writeText(code); say(text.signInCodeCopied); }
</script>

{#snippet input(name: Field, label: string, value: string, kind: string, complete: 'url' | 'username' | 'current-password')}
  <label><span>{label}</span><input
    {name} type={kind} {value} readonly={busy} autocomplete={complete as AutoFill} autocapitalize="off" autocorrect="off" spellcheck="false" inputmode={name === 'address' ? 'url' : undefined}
    placeholder={name === 'address' ? text.signInAddressExample : undefined} enterkeyhint={name === 'password' ? 'go' : 'next'}
  />{#if name === 'password'}<IconButton icon={shown ? 'eye-off' : 'eye'} label={shown ? text.signInHidePassword : text.signInShowPassword} onclick={() => { shown = !shown; }} />{/if}</label>
{/snippet}

{#if coded}
  <button type="button" class="code" bind:this={copier} title={text.signInCopyCode} aria-label="{text.signInCodeHeading}: {[...code].join(' ')}" disabled={!code} onclick={copy}>
    {#each code.padEnd(4) as letter}<span>{letter}</span>{/each}
  </button>
  <p class="how">{plex ? text.signInCodeDetail('plex.tv/link') : text.signInJellyfinCodeDetail}</p>
  {#if !busy}<Button text={text.signInTryAgain} look="wide" onclick={() => signIn(true)} />
  {:else if plex}<Button text={text.signInOpenPlex} look="wide" disabled={!code} onclick={() => open(link, '_blank', 'noopener')} />{/if}
  <p class="waits" role="alert">{#if busy}<Bars busy />{plex ? text.signInWaitingForPlex : text.signInWaitingForJellyfin}{:else}<span class="bad">{trouble}</span>{/if}</p>
{:else}
  <!-- svelte-ignore a11y_no_noninteractive_element_interactions (the keys are those of the fields inside) -->
  <form bind:this={form} onkeydown={key} oninput={() => { trouble = ''; }} onsubmit={(event) => event.preventDefault()}>
    {@render input('address', text.signInAddress, typed.address, 'url', 'url')}
    {#if named}{@render input('user', text.signInUser, typed.user, 'text', 'username')}{/if}
    {@render input('password', named ? text.signInPassword : text.signInKey, '', shown ? 'text' : 'password', 'current-password')}
  </form>
  <p class="says bad" role="alert">{trouble}</p>
  <Button text={busy ? text.signInSigningIn : text.signInSignIn} look="wide" {busy} onclick={() => signIn(false)} />
  {#if type === Source.JELLYFIN}<Button text={text.signInWithoutPassword} look="plain" disabled={busy} onclick={() => signIn(true)} />{/if}
{/if}

<style>
  form { padding: 2px 16px; border-radius: var(--card-radius); background: var(--card); box-shadow: var(--shadow-card); }
  form:focus-within { box-shadow: inset 0 0 0 1.5px var(--text3); }
  label { display: flex; align-items: center; gap: 12px; height: var(--field-row); }
  label:not(:last-child) { border-bottom: 1px solid var(--line); }
  label span { width: var(--field-row-label); flex: none; font: var(--type-field-row-label); color: var(--text2); }
  label:focus-within span { color: var(--text); }
  input { flex: 1; min-width: 0; height: 100%; padding: 0; border: 0; background: none; font: var(--type-field-row-text); user-select: text; -webkit-user-select: text; }
  input:focus-visible { outline: none; }
  input::placeholder { color: var(--text3); opacity: 1; }
  label :global(.icon-button) { margin-right: -10px; color: var(--text3); }
  .says { min-height: var(--dialog-message); padding: 10px 2px; font: var(--type-dialog-message); }
  .bad { color: var(--danger); }
  .code { display: flex; justify-content: center; gap: var(--code-gap); padding: 10px 0 4px; width: 100%; }
  .code span {
    flex: 0 1 var(--code-width); height: var(--code-height); border-radius: var(--code-radius); display: grid; place-items: center; font: var(--type-code); letter-spacing: var(--tracking-code);
    background: var(--card); box-shadow: var(--shadow-card);
  }
  .how { padding: 12px 0 18px; text-align: center; font: var(--type-dialog-message); color: var(--text2); }
  .waits { display: flex; align-items: center; justify-content: center; gap: 10px; min-height: 44px; font: var(--type-dialog-message); color: var(--text2); text-align: center; }
</style>
