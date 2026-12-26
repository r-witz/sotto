//! Media keys, headphone buttons, the lock screen and the music widget of the desktop.
//!
//! Linux has MPRIS for all of them. Windows and macOS have services of their own.
#[cfg(target_os = "linux")]
mod mpris;
#[cfg(not(target_os = "linux"))]
mod services;

#[cfg(target_os = "linux")]
pub use mpris::{connect, raise_other};
#[cfg(not(target_os = "linux"))]
pub use services::connect;
#[cfg(windows)]
pub use services::raise_other;

/// Asks a copy of the app that already runs to come to the front. macOS does that itself.
#[cfg(target_os = "macos")]
pub async fn raise_other() -> bool {
    false
}

use crate::music::Music;
use gpui::App;
use std::path::{Path, PathBuf};
use std::task::Poll;
use std::time::Instant;

/// The side of the picture for the lock screen, in pixels.
const COVER: u32 = 512;

/// The position that the desktop knows. It counts on by itself, so it only has to be told when the position jumps.
struct Count {
    playing: bool,
    /// In milliseconds.
    position: f64,
    at: Instant,
}

impl Count {
    fn now(cx: &App) -> Self {
        let player = Music::player(cx);
        Self { playing: player.playing, position: player.position_now(), at: Instant::now() }
    }

    /// Whether `self` is somewhere else than `before` has counted to.
    fn jumped(&self, before: &Count) -> bool {
        let passed = if before.playing { (self.at - before.at).as_secs_f64() * 1000. } else { 0. };
        (self.position - before.position - passed).abs() > 1000.
    }
}

/// The cover of the track that plays as a file, and whether it is still being made.
fn cover_file(cx: &App) -> (Option<PathBuf>, bool) {
    let cover = Music::playing(cx).and_then(|playing| playing.cover);
    match cover.map(|cover| Music::library(cx).cover_file(cover, COVER)) {
        Some(Poll::Ready(Ok(file))) => (Some(file.to_owned()), false),
        Some(Poll::Pending) => (None, true),
        _ => (None, false),
    }
}

/// The address of a file. Everything but letters, digits and a few signs is written as numbers.
#[cfg(not(windows))]
fn address(file: &Path) -> String {
    let mut address = String::from("file://");
    for &byte in file.as_os_str().as_encoded_bytes() {
        match byte {
            b'a'..=b'z' | b'A'..=b'Z' | b'0'..=b'9' | b'/' | b'-' | b'_' | b'.' | b'~' => address.push(byte.into()),
            _ => address.push_str(&format!("%{byte:02X}")),
        }
    }
    address
}
/// Windows gets the path itself, and only knows its own kind of slash.
#[cfg(windows)]
fn address(file: &Path) -> String {
    format!("file://{}", file.display().to_string().replace('/', "\\"))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::Duration;

    #[cfg(not(windows))]
    #[test]
    fn addresses_have_no_spaces_and_no_accents() {
        assert_eq!(address(Path::new("/home/a b/Léa#1.jpg")), "file:///home/a%20b/L%C3%A9a%231.jpg");
    }

    #[test]
    fn only_jumps_are_told() {
        let start = Instant::now();
        let count = |playing, position, after| Count { playing, position, at: start + Duration::from_secs(after) };
        assert!(!count(true, 70_000., 10).jumped(&count(true, 60_000., 0)), "it went on");
        assert!(count(true, 60_000., 10).jumped(&count(true, 60_000., 0)), "it stopped to load");
        assert!(!count(false, 60_000., 10).jumped(&count(false, 60_000., 0)), "it was paused");
        assert!(count(true, 90_000., 1).jumped(&count(true, 60_000., 0)), "somebody moved it");
    }
}
