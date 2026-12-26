# Building for Windows on Linux

Checked on 26 December 2026 with Rust 1.100.1, zig 0.17.1, LLVM 23.1.5 and Wine 11.23. The app has never run on a real Windows yet.

```sh
tools/windows/cargo build        # target/x86_64-pc-windows-gnu/debug/sotto.exe, with aeffmpeg.dll next to it
tools/package.sh windows         # the same for a release: out/sotto-VERSION-windows-x86_64
```

## What it needs

- Rust's standard library for `x86_64-pc-windows-gnu`: `rustup target add x86_64-pc-windows-gnu`. The Rust of a Linux distribution often has none. Then unpack the
  official Rust of the same version into a folder, and name its compiler with `RUSTC`.
- zig, for its C compiler, linker and Windows headers. So neither Microsoft's SDK, with its licence, nor mingw is needed.
- `llvm-dlltool`, `llvm-windres`, `llvm-ar`, and Python for the linker script.
- FFmpeg for Windows: `../backend/tools/ffmpeg.sh`, in `../backend/vendor/ffmpeg/out/windows-x86_64`.

`tools/windows` holds the four programs that stand between cargo and zig. Each says what it changes and why.

## Shaders

GPUI compiles its shaders for Direct3D 11 with `fxc.exe` during a build, which only comes with Microsoft's SDK. There are ready-made ones for releases of GPUI,
but not for the revision that this app uses. So our copy of the renderer compiles them when the app starts, with the `d3dcompiler_47.dll` that belongs to Windows
10 and 11 (see `vendor/README.md`). In Wine, the first frame is there after about 0.4 s with that, without a graphics card.

If that file is missing, the app uses the shaders from the build. A build on Linux only has some when `GPUI_SHADERS_DIR` names a folder with them.

## Trying it in Wine

Use a prefix of its own (`WINEPREFIX`), and a version from 11.23 on: the shader compiler of Wine 10 does not know `StructuredBuffer`.

Wine shows: the start, the folder picker, dropping a folder, scanning, playing, search, themes, a scale of 150 %, closing and starting again.

Only a real Windows shows: graphics drivers, DirectComposition (how the window normally gets onto the screen), Microsoft's text rendering, media keys
and the media panel, sound devices, touchpads, and what SmartScreen says about a program without a signature.

`taskkill` without `/f` makes the app hang, in Wine at least: it also closes the hidden windows of GPUI. The X of the window, Alt+F4 and Ctrl+Q close it properly.
