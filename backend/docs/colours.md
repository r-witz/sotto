# Colours

`src/color.c` takes an album cover and returns the look of its page:

- the **accent**, for buttons, thin lines and small text, readable on a dark or a light theme;
- the **backdrop**, the blurred picture behind the page, and the opacity at which text on it stays readable.

Apps get both from `sotto_get_look`. Inside the library it is one function that allocates nothing and keeps no state:

```c
color_engine_look look;
color_engine_look_of(rgba, width, height, light, &look); // the cover as it is, up to 8192 pixels a side
draw_button(look.fill, look.on_fill);
```

## How it works

1. **Read.** 124 × 124 points of the cover, whatever its size, are averaged into 48 × 48 cells for the accent and 62 × 62
   for the backdrop.
2. **Choose.** The hue that fills most of the cover wins. Vivid cells count more, greys not at all. When less than 7 % of
   the cover has a colour, the accent is white, or nearly black on a light theme.
3. **Make it readable.** The tone stays as close to the cover's own as these contrasts allow:

   | At least | On dark | On light |
   |---|--:|--:|
   | Text on buttons | 5 : 1 | 3.5 : 1 |
   | Lines | 5 : 1 | 3.1 : 1 |
   | Small text | 7 : 1 | 4.8 : 1 |

4. **Backdrop.** The picture is blurred and made more vivid; on a light theme it becomes pale tints. Then its opacity is
   lowered until text can be read on it.

## What to rely on

**The same on every platform.** The same pixels gave the same colours on x86-64, arm64, 32-bit ARM and WebAssembly, with
clang, gcc, Zig and the Android NDK. For that, the code uses only `+ - * /` and square roots, and is compiled with
`-ffp-contract=off`. Keep it so when you change it.

**Nearly the same for every size of a cover.** All limits in step 2 are gradual, so a small and a large file of one cover
usually get the same accent. Of 670 real pairs, one did not. It cannot be guaranteed: a cover can have two colours that
are truly even.

**Fast.** 0.08 ms for a 320 × 320 cover on a dark theme and 0.10 ms on a light one (Core i9-13900H, one thread). The time
hardly depends on the size of the cover, because only some of its pixels are read.

`tests/test_color.c` and `fuzz/run.sh color` check the contrasts with covers of all colours, noise, bars and gradients.
