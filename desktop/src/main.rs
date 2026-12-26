//! Sotto for the desktop.
mod app;
mod assets;
mod menus;
mod music;
mod options;
mod pages;
mod router;
mod search;
mod shared;
mod shell;
mod theme;
mod ui;

fn main() {
    app::run(options::Options::read());
}
