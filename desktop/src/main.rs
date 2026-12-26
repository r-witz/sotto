//! Sotto for the desktop.
mod app;
mod assets;
mod media_keys;
mod menus;
mod music;
mod options;
mod pages;
mod router;
mod search;
#[rustfmt::skip] // Written by design/shared/build.mjs.
mod shared;
mod shell;
mod theme;
mod ui;

fn main() {
    app::run(options::Options::read());
}
