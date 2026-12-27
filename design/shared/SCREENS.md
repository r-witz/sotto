# The screens the mockup does not show

This decides once for the three apps what the mockup left open. Everything here is made of pieces the
mockup already has: the dialog, the card with rows, the message, the notice of an empty page, the Done button. What is not
mentioned stays as in the mockup.

The pictures it names are not in this repository, because they show album covers. Sizes are in `tokens.json`, texts in `texts.json`; the names in brackets are their keys.

## 1. First start

Picture: `welcome`.

- Shown when `sotto_get_known` has no source and there is no folder. Nothing else is on the screen: no sidebar, no tabs, no player.
- Local files, Plex, Navidrome, Jellyfin, hifi-api, in that order. The first is chosen. The web has local files too: Chromium
  remembers a folder and may need a click to open it again, Firefox and Safari have to choose it again after a reload (the notice says so with one button).
- The button says what comes next: **Choose a folder** for local files, **Sign in** for a server. It opens the system's own folder
  picker, or the sign-in dialog over this page.
- After it, Home opens at once with the first scan (section 4). There is no tour.

## 2. Signing in

Pictures: `sign-in`, `sign-in-waiting`, `sign-in-wrong-password`, `sign-in-certificate`, `sign-in-plex`.

One dialog: 440 wide on a desktop, a sheet on a phone that moves up with the keyboard.

**Navidrome and Jellyfin**
- One card with three rows of 52: Address, Name, Password. The label is text 2, and text while its field has the focus. The card then
  has a line of 1.5 in text 3. The eye shows the password and becomes the crossed eye.
- Address: address keyboard, no capitals, no correction, no spell check. The engine completes `https://` and finds the port. Name and
  password carry the system's hints for password managers (web: `username`, `current-password`).
- Return goes to the next field, in the last one it signs in. Sign in is always enabled: with an empty address the focus goes there and
  the line below says **Enter the address of your server**.
- While it waits the button shows the three moving bars instead of its word and keeps its size. Fields stay readable and cannot be
  changed. Closing the dialog cancels (`sotto_cancel_sign_in`).
- What went wrong stands in the line between card and button, in `danger`. The line is always there, so nothing moves. It goes away with
  the next change in a field.

| Problem | Text | Focus goes to |
|---|---|---|
| `SOTTO_SIGN_IN` | Name or password isn’t right | Password, all selected |
| `SOTTO_NOT_FOUND`, `SOTTO_SERVER`, `SOTTO_BAD_ARGUMENT` | No server found at this address | Address |
| `SOTTO_NO_CONNECTION` | {server} can’t be reached | Address |
| `SOTTO_NOT_TRUSTED` | The certificate of this server isn’t trusted | Address |

- There is no way around an untrusted certificate, because the password would go to a stranger. The system decides which ones it trusts.
- **Jellyfin** has a second, plain button: **Sign in without a password**. It needs only the address and changes the dialog to a code
  like that of Plex, with **Enter it in Jellyfin, under Quick Connect**.

**hifi-api** has two rows, Address and **Key**. A wrong key says **The key isn’t right**. Signing out says that likes, playlists and downloads are only on this device.

**Plex** has no fields. The dialog shows the code in boxes of 56 x 64, **Enter it at plex.tv/link**, the button **Open Plex**, which opens the
link of the engine (it already contains the code) in the browser, and **Waiting for Plex**. A click on the code copies it. When
the code has expired, the engine reports `SOTTO_SIGN_IN` and the button becomes **Try again**.

On success the dialog closes and Home shows the library. No message says so.

**Signed out by the server** (password changed, token removed): the message **{server} asks you to sign in again** with the action
**Sign in**, once per start. The library and what is on the device stay usable. The dialog opens with address and name filled in.

## 3. Sources and folders in Settings

Pictures: `folders`, `server`, `sign-out`, `drop-folder`, `outputs`.

Settings, Music: the list of sources on the left (first on a phone), and what belongs to the chosen one on the right (below).
It replaces the pencil of the mockup.

**Local files: Folders**
- The head shows the number of tracks and the round arrow, **Look for changes**.
- One row per folder: its name, below it the path, cut in the middle; a cross removes it. A folder that is not there says **Not found** in
  `danger`, one without permission **No access**. Its tracks stay.
- Last row: **Add folder**, with the system's picker. On a desktop a folder can also be dropped anywhere on the window.
- Removing is done at once on the screen and shows **“Music” removed** with **Undo**. The app calls `sotto_remove_folder` only when the
  message has gone, or when the app is closed, so undo loses nothing and reads nothing again.
- Phones: Android shows the folders that were picked; if the app may read all music of the device there is one row, **All music on this
  device**. iOS has one row, the folder of Sotto in Files, without a cross.

**A server**
- The head is the same. One row with the name of the user and the address, and a small button **Sign out**.
- Signing out asks first, as it cannot be undone: downloads and unsent changes are deleted.
- Choosing another source switches at once if it is known, otherwise it opens its sign-in. The old source stays signed in.

**Play on** (Settings, Sound) lists only the outputs that the engine reports, under **On this computer** or **On this phone**. The group for the network
and its button Look again come with a version that has them. **Original quality** is shown when the output has `can_direct`: straight to the
output, and DSD unchanged.

## 4. Scanning and loading

Pictures: `first-scan`, `scanning`.

- **First scan:** Home shows the three moving bars, **Looking for music**, and the number of tracks found, updated at most four times a
  second. As soon as there are twelve albums the normal Home takes its place, and new albums join it at the next visit or when the scan
  ends, never under the finger.
- **Later scans** are silent. Only Settings shows them: the arrow turns, and the head says **Reading 1,284 of 8,412**.
- Files that could not be read: a row at the end of the card, **3 files couldn’t be read**. No message.
- Nothing found: **No music found**, with the button **Choose a folder**. A server without music: **Your library is empty**.
- **There are no spinners and no grey placeholders.** The library is in memory, so pages are complete in their first frame. Covers fade
  in within 200 ms on `fill`; one that is already in memory appears without a fade.
- Lyrics, and a track that waits for the network: the three bars, only after 400 ms. In the player they take the place of the play sign,
  and the button still pauses.

## 5. No connection

Pictures: `no-connection`, `server-gone`. Only for a server source.

- After five seconds without a connection the crossed cloud appears: on a desktop as a row **No connection** above Settings, on a phone as a round
  button in the header of Home and Library. It opens the section of the server in Settings. It goes away by itself.
- **Everything can still be browsed.** In lists of tracks, those that are not on this device have an opacity of 0.35. Covers stay as they are.
- Playing one of these shows **Navidrome can’t be reached** with **Try again**. Play on an album plays the tracks that are here.
- If the next track of the queue is not here, the queue goes on to the first that is. If there is none, playback pauses in place.
- Likes, playlists and plays go on as usual. The engine sends them later. Nothing says so.
- One message at most per loss of connection.

## 6. Other problems

Picture: `output-gone`. Problems use the message of the mockup, with one action, for 5 seconds. One at a time; the newest wins.

| What | Text | Action |
|---|---|---|
| Output unplugged | {output} isn’t available | Choose another: the menu of outputs |
| Another app holds it | Another app is using {output} | Try again |
| Disk full | The disk is full | none; again at the next change that fails |
| Damaged file | “{name}” is damaged or in an unknown format | none; goes on with the next track |
| File gone | “{name}” can’t be found | none; goes on with the next track |
| Not enough room for a download | Not enough room on this device | none |

- When an output goes, playback pauses at that moment, and never continues on another output by itself. The output button shows the name with
  **Not connected** in `danger`. When it is back, Play works again.
- After three tracks in a row that cannot be played, playback stops.
- A library that cannot be opened at the start, or a second copy of the app: the notice of an empty page in the middle of an otherwise empty
  window, with **Try again**.

## 7. Editing playlists

Pictures: `playlist-menu`, `playlist-edit`, `playlist-deleted`, `new-playlist`, `add-to-playlist`.

- **New:** the plus creates a playlist at once, named **New playlist** (then **New playlist 2**), and opens it in edit mode with the name selected. An
  empty one shows the note on `fill` as its cover, and Play is off.
- **Add to playlist** begins with **New playlist**, then the playlists, the last changed first, each with its small cover. The new one is not opened;
  the message **Added to New playlist** has **Undo**.
- **Edit** and **Delete** are the last entries of the menu, after a line. They are missing when `can_edit` is 0. Liked tracks have only Edit, without
  the name and the handles.
- **Edit mode** works like editing Home, with the same Done button in the same place. On a phone it takes the place of the menu button.
  - The name becomes a field in its own place and size, on `card`. Return, or leaving the field, saves it. An empty name keeps the old one.
  - Each row shows a cross and the handle in the place of heart, menu and length. Play and the round buttons are off. Rows do not play.
  - Dragging starts at the handle at once, or with the mouse anywhere on the row after 6 px. The row lies on `raise` with the menu shadow and radius
    14; the others move aside in 180 ms. Near the edges the list scrolls.
  - The cross removes at once: **“{name}” removed from the playlist**, **Undo**. Rows close the gap in 180 ms.
  - There is no Cancel, since every step can be undone. Done, Back and Escape all end it.
- Outside edit mode, the menu of a track has **Remove from playlist**. With the keyboard Delete does it.
- **Delete** does not ask. It goes back to the playlists and says **“{name}” deleted**, **Undo**.
- **Undo** uses the number that the engine returned. Ctrl+Z (Cmd+Z) undoes the last change even after the message has gone. If the engine says it is
  too late: **This can’t be undone any more**.
- When a search is open in the playlist, edit mode closes it.

## 8. Discs, and tracks without an album

Pictures: `discs`, `tracks-without-album`.

- An album with more than one disc has a heading before each: **Disc 1**, in the style of a menu heading, 46 high with the text at the bottom (30 for the first). Numbers
  start again. The line of details says **2 discs**. With one disc there is no heading, whatever the tags say.
- A track without a number has an empty column, not a 0. Play and shuffle always mean the whole album.
- **Tracks without an album** are a section on the page of their artist, after Albums, as a full list without the entry in the album column. They are also in search and in
  playlists, never in the grid of albums.
- No cover: the note in text 3 on `fill`, 46% of the size in rows and tiles, 34% on a page. Draw it in one colour and give the whole icon the opacity, since its strokes
  overlap.
- No artist: **Unknown artist**, which is not a link. Several album artists: **Various artists**, not a link either. No year or no genre: the detail is left out, with its comma.
- A track that is gone but still in a playlist: opacity 0.35. Playing it says **“{name}” can’t be found**.

## 9. Very large libraries

Pictures: `fast-scroll-letter`, `fast-scroll-month`.

- **Only what is visible is built**, with one screen before and after. The height of the whole list is known from the number of rows, so the scroll bar never jumps.
- **Scroll bar:** `text3`, 6 wide and 64 high on a desktop, 4 and 52 on a phone. It appears while scrolling and fades 900 ms after. On a desktop it is also there while the pointer is within 16 px of the
  edge. In a list of less than three screens the system's behaviour stays.
- **Held,** it becomes 8 (6) wide in `text`. On a phone the area to take it is 28 wide and it needs no long press. A bubble beside it names the place:

| Order | Bubble |
|---|---|
| Title, artist, name | the first letter without accents and without the article, as the engine sorts: # for digits and signs |
| Year | the year |
| Recently added | the month, March 2025 |
| Most albums | the number, 12 albums |

- The bubble is glass, 52 high, in the style of a section title. It changes without an animation. A phone gives a light tap at each new letter, at most 20 a second.
- While dragging fast, covers that are not in memory stay `fill`, and loading starts when the hand is still for 80 ms.
- **The tools stay in reach.** On a phone the row with search, sort and filter sticks to the top, on glass, below the clock. On a desktop the round tools float
  at the top right on glass as soon as the page's head has gone, and give way to the open search field.
- Changing the order or the filter goes to the top. Coming back to a page restores its place exactly.
- Typing a letter in a list that has the focus jumps to it. Page Up, Page Down, Home and End work.

## 10. Lock screen, media keys, notifications

The system draws them, so there is no picture.

- Title, artist, album, the largest cover (at least 512 px), length, position, and whether it plays. Without a cover: the app icon.
- Actions: previous, play or pause, next, and moving the position. Android adds like, iOS its like command. No others.
- Previous starts the track again after 3 seconds, as in the app.
- Headphones: one press plays or pauses, two go on, three go back. When they are unplugged playback pauses, and does not start again by itself.
- A phone call or another app pauses. It continues only if the system says that the interruption is over and the user has not paused meanwhile.
- Android: one silent channel for playback, one for downloads, which exists only while something is downloading. The notification can be swiped away when paused. A tap opens Now playing.
- Linux: MPRIS, with a new cover file for each track. Windows: the system's media controls. macOS: Now Playing and the remote commands. Web: Media Session.
- Desktop apps show no notification when the track changes.

## 11. Screen readers

- **Order on a desktop:** sidebar (search, places, playlists, settings), page, player, then the panel when it is open. **On a phone:** page, mini player, tabs. Landmarks or groups are
  named Main, Player and so on, from `nav.main`, `player.region`.
- A page starts with its title, a heading of level 1. Sections are level 2, discs level 3. Opening a page puts the reader's focus on the title.
- **A cover is one stop:** “Ribbon, Ultra Vesper, album”. The round play button on it is an action of that stop, not a second one.
- **A track row is one stop:** title, artist, length, and “liked” or “not on this device” where it applies. Its actions: play, like, more, and in edit mode remove, **Move up**, **Move down**.
- Icons alone have the names in `texts.json`. A button that switches says its state by role, not in its name. Repeat is the exception and has three names.
- The position is a slider: “2:57 of 7:41”. It is read when the user moves it, not every second.
- Messages are announced politely and stay 10 seconds while a reader is on. Their action is also reachable with Ctrl+Z. Problems in a dialog are announced at once.
- Decoration is hidden: backdrop, bars, the plates behind playlists, separators.
- A dialog keeps the focus inside and gives it back to the button that opened it. If that is gone, to the title.
- Text sizes of the system: rows grow with the text up to 200%, nothing is cut that was not cut before. With less motion everything only fades, in at most 150 ms, and the
  three bars stand still. With more contrast, text 2 and 3 become text and text 2, and glass becomes `sheet`.

## 12. Keyboard

Picture: `keyboard-focus`.

- **The ring** is that of the mockup: a line in `text` just outside the element, following its radius. It shows only after a key, never after a click or a tap.
- Tab goes through groups in the order of section 11. **A grid, a list, the tabs and a segment are one stop**, and arrows move inside. Tab reaches the buttons of the current row.

| Key | Does |
|---|---|
| Space | play or pause, except while typing |
| Enter | open, or play the row |
| Left, Right | 10 seconds back or on, when the focus is not in a grid, a segment or a slider |
| N, P | next, previous |
| Q, L | up next, lyrics |
| F | open or close Now playing |
| /, Ctrl+K | search |
| Menu key, Shift+F10 | the menu of what has the focus |
| Delete | remove the row from a playlist or the queue |
| Alt+Up, Alt+Down | move the row in edit mode and in the queue |
| Ctrl+Z | undo |
| Escape | close the topmost: menu, dialog, search, edit mode, Now playing |
| Alt+Left, or Back | back |

- On a Mac, Cmd takes the place of Ctrl. Arrows on a handle move its row, as in the mockup.
- There is no page that lists the keys. The menu shows the key next to an entry where one exists, on desktops only.

## 13. The narrow layout (761 to 1040 px)

The mockup hides two things here that nobody could then reach.

- **Search:** the button at the top of the bar of icons opens the Search page, which has the field of the phone layout under its title, already
  focused. '/' and Ctrl+K do the same. A second press on the button puts the focus back in the field.
- **Playlists:** one more icon after Artists (`list`) opens the Playlists page. It exists in the narrow layout only. Its label for screen readers and its
  tooltip is "Playlists". It is the current place on the Playlists page and on every playlist.
