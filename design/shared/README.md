# Shared design

One source for the colours, sizes, type, motion, icons, texts and fonts of the three apps. Nothing here is written by hand
in an app: change it here and run

```sh
node design/shared/build.mjs           # writes the files of all apps
node design/shared/build.mjs --check   # fails if an app is out of date
node design/shared/test.mjs            # compiles the generated code and checks how times and formats are written
```

It needs Node 24 or newer and no packages. The apps commit the generated files, so they build without this folder.

| Source | What it is |
|---|---|
| `tokens.json` | colours, shadows, sizes, columns, type styles, durations and curves, measured from the drawn mockup |
| `texts.json` | every English text, with `{placeholders}` and plurals (`one`, `other`) |
| `icons/` | one SVG per icon, 24 x 24. `icons/later/` holds the marks of services that come after version 1 |
| `app-icon/` | the icon of the app, for every system |
| `fonts/` | Inter, its licence, and the cuts for the desktop app |
| `formats/` | how times, lengths and sound formats are written, in three languages, with one list of cases for all |
| `grain.png` | the grain over the cover behind the page |
| `names-on-covers.json` | cases for the rule below, to be tested by each app |
| `SCREENS.md` | the design of what the mockup does not show |

| App | Generated code | Assets |
|---|---|---|
| Desktop | `desktop/src/shared/` | `desktop/assets/shared/` |
| Web | `web/src/shared/` | `web/src/shared/fonts/`, `web/public/` |
| Mobile | `mobile/lib/shared/` | `mobile/assets/shared/`, the icons in `mobile/android` and `mobile/ios` |

## Tokens

- **A colour or shadow** has a value for dark and one for light. **A size or type style** is one value, or differs between
  phone (up to 760 px), narrow (up to 1040 px) and wide. `desktop` stands for narrow and wide.
- **The accent** is not here: it comes from `sotto_get_look`. `neutralFill` and `neutralOnFill` are used until there is a
  cover. In CSS the accent is `--a` (fill), `--ona` (on_fill), `--at` (line) and `--tt` (text).
- **Blur** is written as in CSS, where the standard deviation of a shadow is half of its blur, and that of a filter is the
  value itself. Flutter's `BoxShadow` has another rule, so draw shadows there with a sigma of blur / 2.
- **Columns** follow the width of the page, not of the window, because the right panel can be open.
- **The album title** on a desktop is 5.6% of the page's width, at least 38 and at most 60 px.
- **Letter spacing** (`tracking`) and word spacing are parts of the font size. GPUI has neither, so `fonts/cuts.json` lists a cut
  of Inter for each style that contains them, together with the optical size that browsers choose. A new style without a
  fitting cut stops the build. See `fonts/build-fonts.py`.

## Names on covers

Pins, genres and decades have their name on the blurred and shaded lower part of a cover. The shade of the mockup (`gradients.tileShade`) is enough for most covers. Behind some, such as a
white one, it is not, and only these get more:

1. Look at the finished tile behind each text, the name and the small line under it: over the whole width, from the top of its first line to the bottom of its last, at 24 x 12 places (the
   middles of as many equal fields). Sort their luminance (WCAG) and take the one at 90% (number 259 of 0 to 287), so that a white patch behind one word counts.
2. Behind the name it may be 0.25, which is 3.5 to 1 with white, behind the small line 0.144, which is 4.5 to 1 with white of 86%.
3. `more = 1 - sqrt(allowed / found)`, the larger one of both texts, at least 0 and at most 0.44. With 0.44 the lower edge is 80% dark.
4. If it is not 0, lay the colour of the shade (8, 8, 10) over the finished tile: opacity 0 at 20% of the height above the name, `more` at the top of the name, and the same from there to the
   lower edge. It is a layer of its own, because the shade of the mockup begins at 40% of the height, and a name with two lines on a wide tile begins there too: no factor makes nothing darker.

`names-on-covers.json` has the cases: width and height of the tile, top and bottom of the name, top and bottom of the small line (0 and 0: none), all in pixels, then a cover that is grey of
the given value from the left up to the given share of the width and black in the rest, not blurred, and at the end `more`. Allow a difference of 0.005.

## Texts

Short, calm, and in sentence case. No help texts, a full stop only after a whole sentence, curly quotes around names.
A key such as `home.recentlyAdded` becomes `home_recently_added()` in Rust, `homeRecentlyAdded` in TypeScript and
`Texts.homeRecentlyAdded` in Dart. Texts with a placeholder are functions there: `countTracks(8)`.
Another language is another file like `texts.json` with the same keys.
