# Decisions

What was chosen for the desktop app, why, and what was measured. Checked on 26 December 2026.

## GPUI

**One pinned revision: `8e37b98b`, the head of pull request 999** of [zed-industries/gpui](https://github.com/zed-industries/gpui), based on its main branch
of the same week. The release on crates.io (0.3.0) has no blur behind elements, which the frosted player bar needs.

- Pull request 999 is a real Gaussian blur with the radius that CSS has, for Metal, Direct3D 11 and wgpu, with tests. Pull request 1020 also has
  saturation, but only approximates the blur. Both are open and nobody has reviewed them. The blur is used only through `backdrop_blur`, so
  another version can take over. When one of them is in a release, use that release.
- Changes to GPUI itself are in `vendor/`, one crate for each folder, see the README there. The first one: with a keyboard that has no layout,
  such as one that a program for emoji or passwords has left behind, 50 of 50 starts crashed, and with GPUI's own fix none of 50.
- The saturation of 1.5 of the design is missing. On the ground of the bar, which is nearly opaque, it is hard to see.

What GPUI cannot do, and what the app does instead:

| Missing | Instead |
|---|---|
| Letter spacing, axes of variable fonts | The shared design has a font for each type style with the spacing built in |
| Blending modes (the grain is `overlay`) | The grain is baked as black and white with opacity, see below |
| CSS transitions | `ui/motion.rs`: a value that glides to where it should be, with the curves of the design |
| Opacity of a group | Only whole layers fade, and nothing in them overlaps |
| Scaling elements, for a pressed button | Icons shrink, since pictures can be transformed. The ground keeps its size |
| Text fields | `ui/field.rs`, on the parts that GPUI has for input methods |
| A tab key that stays in a dialog | `Overlays::step` |
| Actions with a name for screen readers | A tile has two stops, the cover and its play button, where the design wants one |
| Sending a picture to the graphics card before it is visible | `Covers::send` draws it one pixel large behind the backdrop |

It does have: text features (digits of one width), several shadows also inside, rounded pictures, SVG icons in one colour, screen readers through
AccessKit, input methods, reduced motion, and transformations that the renderer animates by itself.

**gpui-kit 1.1** (formerly gpui-component) has fields, menus and lists, but wants GPUI from crates.io, brings a design of its own and
much that is not needed here. It is not used.

## Media keys

**Linux: mpris-server 0.11.** souvlaki 0.9.3 knows all three systems, but on Linux it wakes up a hundred times a second, stops the app with a panic when there is
no session bus, and always says that there is a next track.

**Windows and macOS: souvlaki 0.9.3** (`media_keys/services.rs`). It lacks two things there, which the app does itself: Windows shows the old cover when
the next track has none, and macOS is not told about shuffle. **Neither part has ever run.** They pass `cargo check` for `x86_64-pc-windows-msvc` and
`aarch64-apple-darwin`, no more. Try on both: keys, cover, position after seeking, and the first start without a track.

On Linux the metadata is sent at once and the cover follows when its file is written, a moment later. While music only plays, nothing is sent.

## Tokens of servers

They are in the keyring of the system (`secrets.rs`): **oo7** on Linux, which GPUI contains anyway, and **keyring 3.6** on Windows and macOS. GPUI has functions
for this too, but they answer on the main thread, and the library asks from its own thread while the main thread may be waiting for it.

- A Linux desktop without a keyring is common. Then the token goes into a file that only its owner can read, as the library does it by itself.
- A keyring that is locked asks the user for its password. After a minute without an answer the app goes on, and asks to sign in again.
- Tried on Linux with GNOME Keyring: signing in, starting again, signing out, and all of that without a keyring. **Never tried on Windows and macOS.** macOS will probably ask
  again after each new version as long as the app is not signed.

## One copy at a time

The library can be open only once. A second start asks the first over MPRIS to come to the front, and ends. When nobody answers within two seconds, and always on
Windows and macOS, a small window says that Sotto runs already.

## Messages

One at a time, for 2.2 seconds, for 5 when something went wrong or there is something to press, and for 10 while a screen reader is active. What can be undone happens on the screen at once, but the library hears of a removed folder
only when the message is gone: a folder that comes back would have to be read again. Closing the app also counts as gone.

## Less motion and more contrast

`system.rs` follows the settings of the system: on Linux through the settings portal, which also reports changes, and through the older settings of GNOME.
Windows and macOS are asked again whenever the window becomes active.

- **Less motion:** what moves is at its place at once, and what fades does so in at most 150 ms. `Glide` decides this by the curve, so no page has to think
  of it. The panel and Now playing slide, so they appear at once: GPUI cannot fade a part of the window as a whole.
- **More contrast:** `theme.rs` makes a second pair of themes from the first. Text 2 and 3 become text and text 2, glass becomes solid, and lines are stronger.

## The backdrop

The design blurs the cover, fades it out towards the bottom and lays grain over it. Doing that in every frame costs too much, so it is baked into two
pictures for each cover and theme:

- the light, 320 pixels wide. It is smooth, so nobody sees that it is stretched
- the grain, one tile wide and as high as the window, repeated sideways. It is as black or white as `overlay` would make the ground at that height

One picture for all would take 20 MB on a window of 1440 x 900 at 200%. These take 2 MB. A new cover fades in over 0.9 s.

## Pictures that are baked

GPUI cannot blur or fade a part of a picture. So `music/baked.rs` makes a picture of its own for the tiles that need it, off the main thread: the
blurred lower part of a pinned tile with its name, and the strips of a folded section that fade out. Slices of a cover drawn one above the other showed
bands. The pictures are kept and given back like covers.

## Drawing only what changes

- The library sends events, and only the views that show something of them are drawn again. There is no timer except the one for the position.
- While music plays, the line of the position moves at most four times a second. The times are drawn again when their text changes.
- The three moving bars are moved by the renderer, at 30 frames a second. That happens only while they are on screen.
- A window that nobody can see draws nothing.

## Widths

Above 1040 px the sidebar is wide. Below it shows only icons, and the player bar leaves out what
does not fit: `shell/bar_parts.rs` keeps 120 px for the title, and by the width of the bar there leave the name of the output, the times, shuffle and repeat, and
the output. Where less than 420 px would be left for the page, the panel lies over it. The smallest
window is 560 x 480. The layout for phones is not used on the desktop.

## Text is a little narrower than in the mockup

Chrome on Linux rounds the width of each letter to whole pixels, GPUI does not. "Low Red Country" in the player bar is 116 px wide instead of 119. That is
what the font says, so nothing was done about it.

## Shadows of translucent things

GPUI draws a shadow also behind its element, CSS cuts it out there. Behind the translucent player bar it made the light theme darker by nine steps.
`shadow_around` in `ui/shadow.rs` draws it only around the element: bar, panel, round buttons, the marked place in the sidebar.

## States that views share

A cached view is drawn again when it is notified itself, not when some other entity that it reads has changed. A block with a state of its own therefore
makes it with a function that also watches it for the view, like `SliderState::new`. Without that, the time over the position sometimes stood still.

## Keys

GPUI asks key bindings before the key handlers of an element. An open menu therefore has a key context of its own, which all bindings of the app leave
out. A test in `shell/mod.rs` guards it.

GPUI moves the focus with the Tab key, but does not scroll to it. `ui/follow.rs` does.

## The second graphics card sleeps

GPUI asks every graphics driver for its cards. On a laptop that wakes the NVIDIA card, although the other one draws the screen: the window came up to 850 ms
later, and the card took power. `graphics.rs` hides that driver while its card is asleep beside another one that is awake, and also when the card
is awake but no screen hangs on it. Loaded, the driver takes about 20 MB, and the card cannot sleep as long as the app runs.

## Measured

Release build, 10,000 albums with 100,000 tracks, 1440 x 900 at 200% and 120 Hz, on the Intel graphics of a laptop:

| | | |
|---|---|---|
| Start | first picture | 252 ms |
| | the page with all covers | 390 ms |
| Press to frame | median, worst | 3.1 ms, 9.7 ms |
| Scrolling 3,000 px/s | late frames | 0 of 1,257, also with an empty cache of covers (up to 3 in other runs) |
| | worst frame | 12 ms |
| Playing | processor, redraws | 0.7% of a core, 4 each second |
| Playing, hidden | processor, redraws | 0.2%, 0.2 each second |
| Paused, or paused and hidden | processor, redraws | 0%, at most 0.2 each second |
| Memory | of the program | 245 MB, with a small library 65 to 105 MB. After 160 changes of page 256 to 280 MB |
| | of the graphics | 321 MB |

What made the difference while scrolling:

- At most three new covers are taken in one frame. The rest follows in the next frames.
- Covers go to the graphics card before their row is visible, two in each frame.
- Small covers of the sidebar are asked for once. The library makes first what was asked for last, so asking again put them before the page.
- The memory of covers stays with the allocator (`save_memory` in `main.rs`).

Still open:

- Graphics memory is above the wish of about 100 MB for everything. At 2880 x 1800 a picture of the window has 21 MB, and GPUI keeps six of that size:
  four for the screen, one to blur from and one for the depth. Covers lie in pages of 1024 x 1024, of which four covers of 342 pixels fill less than
  half. Two small patches of GPUI would help, and neither is made: pages of 2048 x 2048 (25 covers instead of 16 in the same memory), and
  `desired_maximum_frame_latency` 1 instead of 2 in `wgpu_renderer.rs` (one or two pictures less, but a late frame is seen sooner).
- The library keeps only 8 MB of decoded covers since the app asks for that (`picture_memory`). In the only measurement since then, which another build
  disturbed, the program had 228 MB: the memory that is free now seems to stay with the allocator.
- The first picture and the full page are later than the 300 ms that the design wants for the page.

The frame of about 45 ms that every scroll measurement had was not a late one. It was the pause between the last frame of a hover and the first scroll
event, in which there was nothing to draw.
