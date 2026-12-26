//! Sotto for the desktop.
// Without this, Windows opens a console window next to the app. Development builds keep it, for messages.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]
mod app;
mod assets;
mod changes;
#[cfg(target_os = "linux")]
mod graphics;
mod media_keys;
mod menus;
mod music;
mod notice;
mod options;
mod pages;
mod playing;
mod playlists;
mod report;
mod router;
mod search;
mod secrets;
#[rustfmt::skip] // Written by design/shared/build.mjs.
#[allow(clippy::manual_is_multiple_of)]
mod shared;
mod shell;
mod sign_in;
mod sources;
mod system;
#[cfg(test)]
mod testing;
mod theme;
mod trouble;
mod ui;
mod window_place;

fn main() {
    #[cfg(target_os = "linux")]
    {
        graphics::let_second_card_sleep();
        save_memory();
    }
    let options = options::Options::read();
    report::start(&options.data);
    app::run(options);
}

/// glibc keeps freed memory for each thread and gives little of it back. The covers go through many threads, so the app would grow by a third.
#[cfg(target_os = "linux")]
fn save_memory() {
    // SAFETY: these calls only set numbers of the allocator, and no other thread runs yet.
    unsafe {
        libc::mallopt(libc::M_ARENA_MAX, 2);
        libc::mallopt(libc::M_TRIM_THRESHOLD, 128 * 1024);
        // Covers stay below it: memory that is used again needs no new pages, which takes longer than copying the picture.
        libc::mallopt(libc::M_MMAP_THRESHOLD, 1024 * 1024);
    }
}
