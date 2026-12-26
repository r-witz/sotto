# Sotto: design document

A calm music player for phone and desktop. It plays your own files, your own server, or one streaming service, at the best quality the source and the speakers allow.

This document explains the rules behind how Sotto looks and behaves, and gives the values to build from. They were measured from a drawn mockup, which is not in this repository because it shows album covers. [`shared/`](shared) has the same values as files that the three apps are built from, and [SCREENS.md](shared/SCREENS.md) describes the screens that the mockup did not show.

The apps play local files and your own server. What is said here about streaming services is for later: no app has it yet.

## 1. Principles

1. **The music brings the colour.** The interface is greyscale. Colour comes only from the cover.
2. **One cover at a time.** Two artwork colours never show at once.
3. **The layout stays put.** It takes on each album's mood, never a different shape.
4. **Nothing jumps.** Opening a control never pushes the content below it.
5. **One way to do each thing.** One layout, one menu, one volume control. No layout switches.
6. **It explains itself.** No help text. An icon where the icon is obvious, a word where it isn't.
7. **No setting without an effect.** If a setting does nothing for the current source, it isn't shown.
8. **Nothing to slide through.** No carousels. What you need is visible.

## 2. Where the music comes from

The app uses **one source at a time**, chosen in Settings → Music.

| | Your own music | Streaming |
|---|---|---|
| Sources | Local files, Plex, Navidrome, Jellyfin | Spotify, Apple Music, Qobuz, TIDAL, Deezer |
| Albums shows | Every album there | The albums you liked |
| Heart on an album | No, there is nothing to save | Yes, it adds the album to Albums |
| Heart on a track | Yes, it adds the track to Liked tracks | Same |
| Download | Servers only | Yes, except Spotify |
| Streaming quality setting | Servers only | Yes |
| Third section on Home | Not played yet | New to you |

There is no Tracks page. With streaming it would repeat Liked tracks; with local files it would be one very long list of what Albums already holds. Search finds any track.

## 3. Structure

**Desktop:** sidebar on the left (search, Home, Albums, Artists, playlists, Settings), page in the middle, floating player bar at the bottom. Up next and Lyrics open in a panel on the right.

**Phone:** three tabs (Home, Library, Search) with the mini player above them. Library holds Albums, Artists and Playlists. Settings opens from the icon on Home and in Library.

| Width | Layout |
|---|---|
| Up to 760 px | Phone |
| 761 to 1040 px | Desktop, sidebar reduced to 68 px of icons |
| From 1041 px | Desktop, 240 px sidebar |

Inside the page, columns follow the width of the page itself, not the window, because the right panel can be open. A Home section shows 7 covers from 1360 px, then 6, 5 (1080 px and below) and 4 (860 px and below). On phone it shows 4 covers in two columns.

## 4. Screens

### Home
- **Pinned**, on the left: up to nine albums, artists or playlists, three per row.
- **Recent**, on the right: what you played last, as tall as the pins. On phone it sits under the pins.
- **Sections** below: Recently added, Your playlists, Not played yet / New to you, Not played in a while. Your playlists starts switched off on desktop, because the sidebar already lists them.
- **Nothing pinned:** Recent takes the place of the pins as large tiles, with a tile to pin something.
- **First day:** a Shuffle all tile and albums from the library.

**Editing Home** (pencil) is the same page, and nothing moves when it opens:
- Each pin gets a cross. Drag to reorder. A plus opens the pin list.
- Each section gets a switch and a drag handle on the right. A section switched off fades but stays in place until you press Done.
- While you drag a section, all sections fold into thin strips so the whole order is visible.
- Done stays in the corner while you scroll.

### Albums, Artists, Playlists
A grid of covers. Tools sit at the far right: sort, filter, search. Page search is an icon on desktop and an open field on phone.

### Album and playlist
Large cover, title, details, then Play, Shuffle, heart (streaming albums only) and the three dots. Tracks follow. A playlist cover is a mosaic with two covers stacked behind it.

### Search
- **Empty:** recent searches, your genres, decades.
- **Results:** best match and tracks first, then albums, artists, playlists and lyrics.

### Player bar
Left: cover, title, artist, heart. Middle: time, shuffle, previous, play, next, repeat, time left. Right: speaker and quality, volume, Up next. Progress runs along the top edge of the bar.

- **Volume:** a vertical slider centred over its button, opened by hovering, or by a tap on touch. Clicking the icon mutes. Scrolling changes the level.
- **Speaker name:** opens what happens to the sound from file to speaker, and the list of speakers.

### Now playing
Large cover, title, progress, controls. Lyrics or Up next open beside the cover on desktop. On phone they take the cover's place. The current lyric line is bright; the others are dimmed.

### Settings
Three tabs. Every choice is on the page, with no menus.
- **Music:** the source.
- **Sound:** play on, streaming quality, equaliser (10 bands, kept per speaker), same volume for every track, crossfade.
- **Look:** light, dark, same as device.

The text under a speaker describes only that speaker. It never changes with other settings.

### First start
"Where is your music?", a list of sources, and Start listening.

## 5. Menus and messages

Albums, playlists and artists share one menu. A track adds where it comes from.

| | Large buttons | Rows |
|---|---|---|
| Album, playlist, artist | Pin, Playlist, Download* | Play next, Add to queue |
| Track | Like, Playlist, Download* | Play next, Add to queue, Go to album, Go to artist |

\* Only when the source allows it (section 2). Go to album is hidden on the album page.

Menus open next to the button or pointer on desktop, and from the bottom on phone. Messages appear above the player for about 2 seconds, or 5 seconds when they offer Undo. Anything that removes something should offer Undo.

## 6. Visual language

### The cover behind the page
This is what makes Sotto recognisable.

1. Take a 96 px copy of the cover, blur it by 6 px and raise saturation to 1.5.
2. Draw it enlarged behind the page, fading out towards the bottom.
3. Lower its opacity until text stays readable. It starts at 0.72 in dark and 0.92 in light, and is adjusted for each cover.
4. In light mode, first turn its colours into clean pale tints and its greys into white, so dark covers don't look muddy.
5. Add the grain texture on top: 128 px tile, overlay blending, 13% opacity.

The cover used is the album or artist whose page is open, otherwise the track playing. It changes with a 0.9 s fade.

### Accent colour
Taken from the same cover. Shrink it to 48 × 48, ignore greys, group the rest by hue and keep the strongest hue. A cover with almost no colour gives a neutral accent: white in dark mode, near-black in light mode.

| Mode | Rule (OKLCH) | Text on it |
|---|---|---|
| Dark | Near the cover's own tone (below), chroma 0.095 to 0.24, lighter until contrast with `#0a0a0c` reaches 5, or 7 for small text | `#0a0a0c` |
| Light | Lightness 0.66 or darker, until contrast with white reaches 3.5 | White |
| Light, yellow hues (62° to 125°) | Lightness 0.80 for buttons, darker for thin lines | `#0a0a0c` |

**On dark,** every colour would read well at lightness 0.76, but there red turns pink. So a warm colour (red, orange, yellow) goes half of the way down to its own deeper tone, and a vivid colour the other half. A vivid red goes all the way; a dull blue stays light. When the cover's own tone is lighter, as for yellow, it is used as it is.

The app takes these colours, and the cover behind the page, from [the colour part of the backend](../backend/docs/colours.md), which holds the exact rule.

Examples from the mockup:

| Album | Dark | Light |
|---|---|---|
| Low Red Country | `#f56e45` | `#e35a2f` |
| Exuma Sound | `#00cec2` | `#01978e` |
| Blue Dune | `#90a0fd` | `#6f7cfa` |
| Untitled (White) | `#ffffff` | `#0a0a0c` |

The accent is used for the main Play button, progress, hearts, selected choices, the current page's icon and Liked tracks. Nowhere else.

### Base colours

| Role | Dark | Light |
|---|---|---|
| Page | `#0a0a0c` | `#fafafb` |
| Menus and dialogs | `#1a1a1e` | `#ffffff` |
| Text | `#ffffff` | `#0a0a0c` |
| Second text | white 68% | ink 66% |
| Third text | white 54% | ink 58% |
| Lines | white 8% | ink 9% |
| Cards and fields | white 7% | white 66%, soft shadow |
| Player bar | `rgb(30 30 35)` 72%, blurred | `rgb(252 252 253)` 78%, blurred |

Ink is `#0a0a0c`.

### Type
Inter, with fixed-width digits for times.

| Use | Desktop | Phone | Weight |
|---|---|---|---|
| Album or playlist title | 60/60 | 28/32 | 800 |
| Page title | 40/44 | 34/36 | 800 |
| Section title | 22/28 | 22/28 | 800 |
| Settings card title | 19/20 | 18/20 | 800 |
| Track title | 14.5/19 | 15.5/20 | 600 |
| Cover title | 14/19 | 14/19 | 600 |
| Text | 14/20 | 14/20 | 400 |
| Artist and details | 13/18 | 13/18 | 400 |

Sizes are font size/line height in px. Large titles are set tighter, by 3 to 4% of their size. A long album title may need a smaller size.

### Sizes

| Element | Desktop | Phone |
|---|---|---|
| Page side margin | 32 | 24 |
| Gap between covers | 22 | 15 |
| Cover corner radius | 20 | 20 |
| Pin corner radius | 20 | 18 |
| Album page cover | 252, radius 28 | 234, radius 28 |
| Now playing cover | up to 520, radius 32 | 322 on a 390 px screen, radius 30 |
| Player bar / mini player | 84 high, radius 26 | 66 high, radius 22 |
| Track row, album / playlist | 56 / 56 | 54 / 62 |
| Main Play button | 52 high | 54 high |
| Now playing play button | 72 | 72 |
| Tool button | 36 | 42 |
| Settings card radius | 24 | 24 |

Artists are always round. Albums and playlists are always rounded squares.

### Tiles with a name on them
Pins, genres and decades show the name on the cover's lower part, which is blurred (13 px) and darkened so the text stays readable on any cover.

### Motion
Short and quiet: 0.15 to 0.3 s for controls, 0.9 s for the background. Standard curve: `cubic-bezier(.22, .8, .26, 1)`. With reduced motion switched on in the system, animations are off.

## 7. Keyboard

| Key | Action |
|---|---|
| Space | Play or pause |
| N / P | Next / previous |
| ← / → | Back / forward 10 seconds |
| / or Ctrl K | Search |
| Q / L | Up next / lyrics |
| F | Now playing |
| Esc | Close |
| Arrows on a pin, handle or slider | Move or adjust it |

Every drag action also needs a keyboard way to do it.
