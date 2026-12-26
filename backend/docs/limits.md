# Known limits

What does not work, or not as you might expect. Limits of the sound are in [Sound](audio.md), those of music servers in
[Servers](servers.md), and what was never tested in [Testing](testing.md#what-was-run-where).

## Not there yet

- Servers are not told what is playing right now, only what was played. This should become a setting, because a server
  may show it to its other users.
- Folders are not watched. Call `sotto_scan(s, 0)` when your window comes to the front: if nothing changed, it only
  compares sizes and dates.
- Not read: `.cue` sheets, playlist files (`.m3u`), pictures of artists, and covers in AVIF, HEIC, JPEG XL, TIFF or
  animated WebP.
- No crossfade between tracks with a different sample rate or number of channels.

## For app developers

- **`sotto_close` while music plays takes about 0.15 s**, and up to 0.8 s after `sotto_rest`, because the sound fades
  out first. Hide your window before you call it. A very large lossless WebP that is being decoded can add up to a second.
- **When the sound server hangs**, `sotto_close` gives up after 0.5 to 1.5 s and leaves a thread behind. That thread
  touches nothing of your app and ends when the system's own timeout does. The library stays loaded until then.
- **Right after a start**, a search can be incomplete, and a playlist made before the first `SOTTO_EVENT_SOURCE` is
  refused.
- **Cancelling a sign-in** that was nearly done can come too late: the source then changes anyway. Whatever you call after
  `sotto_cancel_sign_in` wins.
- **When memory runs out during a change**, the library takes no more changes, tells you with an event, and opens itself
  again within a minute. The music plays on.
- **Changing the volume while the output is being changed** takes effect after 0.2 to 0.8 s. The old output only fades out
  meanwhile and never gets louder.

## Library

- **A full disk stops nothing.** Changes stay in memory, `SOTTO_NO_SPACE` is reported for each, and they are written
  when there is room again.
- **Damage together with a crash** can cost up to 3 minutes of likes and plays.
- **After a library file that could not be read**, two things can go wrong if music was moved or retagged since. A pin, a
  recent album or a past search can show another album or none. And a like or a play count can stay on an entry without
  a file.
- **Two albums with the same title** by different artists can swap places in a pin or in the list of recent albums, when a
  scan changes which one has more tracks.
- **Moved files** keep their likes and plays. A file that was moved and retagged at the same time does too, if title, artist
  and length still match and only one missing track fits. Files without tags that have the same size and length cannot be
  told apart, and lose their likes when their folder is renamed.
- **A disk that is mounted inside a music folder** may be away: its tracks stay. This does not work if it was already away
  at the first scan.
- **"Added" dates** of music that arrived while the computer's clock was more than a day ahead become the day of the next
  scan with the right time.
- **After an update that reads tags better**, the first scan reads every file again and counts them all as changed.
- **A cover replaced by another file of the same size and date** is not noticed, not even by a thorough scan.
- **Unusual libraries**: with 8,000 artists who each have an album of the same title, a scan can block the library for up to
  40 ms at a time.

## Sound

- The equaliser can push loud music up to 2.7 dB over full scale, and then it distorts.
- When the default output of the system changes, only Linux applies the volume you kept for the new output at once.
  Elsewhere it follows a moment later.

## Servers

- Downloads whose files were deleted by something else are only noticed at the next start.
- When the computer changes networks, requests that were under way are given up after 5 to 12 s and sent again.
- If the server refuses the next track while playback is paused, Sotto keeps asking, about 4 times in 18 s.

## Phones and browsers

- On Android the first scan through a folder chosen by the user is slow: 559 s for 20,000 tracks in the emulator.
- On Android the processor wakes about 33 times a second while music plays, also with the screen off. A larger buffer would
  halve that, but make every press react about 0.14 s later. This should be decided with a real phone.
- On Linux, Chromium leaves out files of a folder that it can remember when a name contains `: ? " * < > | \`, begins with a
  space or `~`, or is `AUX`, `CON` and the like; also folders that end with a dot, a space, `.lnk` or `.url`. It reports
  nothing. In our test library 7,581 of 110,000 files were missing, mostly classical titles ("Op. 108: I. Largo"). To see it,
  drop a folder with a file `a:b.flac` on the example page. `<input type="file" webkitdirectory>` gives all files.
- In a browser, the library came back empty once during testing. The cause was never found, and it did not happen again.
