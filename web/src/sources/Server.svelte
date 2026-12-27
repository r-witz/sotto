<script lang="ts">
// The server that the music comes from: who is signed in, and what is being downloaded.
import { Problem, type DownloadState } from 'sotto';
import { sourceName } from '$/app/names';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Button from '$/ui/Button.svelte';
import Card from '$/ui/Card.svelte';
import { openDialog } from '$/ui/overlay.svelte';
import Row from '$/ui/Row.svelte';
import { openSignIn, short } from './places';
import Reading from './Reading.svelte';
import SignOut from './SignOut.svelte';

let { tracks, downloads }: { tracks: number; downloads: DownloadState } = $props();
const { source } = $derived(library), name = $derived(sourceName(source.type));
const signedOut = $derived(library.scan.problem === Problem.SIGN_IN);
</script>

<Card title={name}>
  <Reading {tracks} />
  <Row icon="artist" title={source.user || source.name} detail={signedOut ? text.problemSignInAgain(name) : library.offline ? text.problemNoConnection : short(source.address)} bad={signedOut || library.offline}>
    {#if signedOut}<Button text={text.signInSignIn} look="small" onclick={() => openSignIn(source.type)} />{/if}
    <Button text={text.signInSignOut} look="small" onclick={() => openDialog(SignOut, text.signInSignOutQuestion(name), { small: true, data: source.type })} />
  </Row>
  {#if downloads.running || downloads.problem}
    <Row
      icon="download" title={downloads.running ? text.downloadRunning : text.downloadFailed} bad={!downloads.running}
      detail={downloads.problem === Problem.NO_SPACE ? text.downloadNoSpace : text.downloadProgress(downloads.done, downloads.tracks)}
    />
  {/if}
  {#if library.scan.unreadable}<Row title={text.scanUnreadable(library.scan.unreadable)} />{/if}
</Card>
