# Copies of other people's code

## gpui_platform_linux

The part of GPUI for Linux, from the revision that `Cargo.toml` names, with one commit from GPUI's main branch on top:
[#494, "Handle missing or unusable Wayland keymaps without panicking"](https://github.com/zed-industries/gpui/pull/494). Without it the app crashes at the start
when a keyboard reports its modifier keys before its layout, as the virtual keyboards of input methods can.

Only `src/linux/wayland/client.rs` and `Cargo.toml` differ from that revision. In `Cargo.toml` the values are written out that GPUI has in its workspace.

Delete this folder and the lines below `[patch]` in `Cargo.toml` as soon as the revision of GPUI that the app uses contains #494.

GPUI belongs to its authors and is under the Apache License 2.0, see `gpui_platform_linux/LICENSE-APACHE`.
