# Copies of other people's code

## gpui_platform_linux

The part of GPUI for Linux, from the revision that `Cargo.toml` names, with one commit from GPUI's main branch on top:
[#494, "Handle missing or unusable Wayland keymaps without panicking"](https://github.com/zed-industries/gpui/pull/494). Without it the app crashes at the start
when a keyboard reports its modifier keys before its layout, as the virtual keyboards of input methods can.

Only `src/linux/wayland/client.rs` and `Cargo.toml` differ from that revision. In `Cargo.toml` the values are written out that GPUI has in its workspace.

Delete this folder and the lines below `[patch]` in `Cargo.toml` as soon as the revision of GPUI that the app uses contains #494.

## gpui_renderer_d3d11 and gpui_platform_windows

The parts of GPUI for Windows, from the same revision. The first commit of each folder is GPUI's unchanged source, so `git log -p` on the folder shows exactly
what is ours. In `Cargo.toml` the values are written out that GPUI has in its workspace. None of the changes is in GPUI: its main branch was searched on
26 December 2026. `docs/windows.md` says how to build with them.

**Shaders are compiled when the app starts** (`gpui_renderer_d3d11`: `build.rs`, `src/directx_renderer.rs`). GPUI compiles them during the build with Microsoft's
`fxc.exe`, or takes ready-made ones, which do not exist for this revision. So a release could not be built on Linux. Can go when releases are built on Windows, or
when GPUI has ready-made shaders for the revision that the app uses.

**Windows are shown without DirectComposition where it cannot be set up** (`gpui_renderer_d3d11`: `src/gpui_renderer_d3d11.rs`, `src/directx_renderer.rs`). GPUI
tries it for the first window, and then the app has none. Now it is tried before, and the older way is used if that fails, as with
`GPUI_DISABLE_DIRECT_COMPOSITION=1`. Worth a pull request to GPUI. Can go when GPUI does the same.

**A window also opens without Direct Manipulation** (`gpui_platform_windows`: `src/window.rs`, `src/window/events.rs`), which only makes touchpads scroll smoothly.
Wine has none, so without this the app cannot be tried there. Can go when GPUI does the same.

**A font is also found by the name of its family** (`gpui_platform_windows`: `src/direct_write.rs`), when `GetMatchingFonts` does not find it. Wine does not have
that function, and without a font GPUI stops. Can go when Wine has it.

GPUI belongs to its authors and is under the Apache License 2.0, see `LICENSE-APACHE` in each folder.
