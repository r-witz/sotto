//! The window opens as it was when the app was closed.
//!
//! On Wayland a window learns its size and scale only after its first frames. If it opened in another size, it would ask for every cover three times, and
//! only the last of them would be seen. With the size and the scale of the last time, the first ones are right.
use crate::music::Music;
use gpui::{App, Bounds, Pixels, Size, Window, WindowBounds, px, size};
use std::fmt::Write;
use std::sync::atomic::{AtomicU32, Ordering};

/// The note of the library that keeps it.
const NOTE: &str = "window";
/// What a new user gets, and the smallest that the app can be.
const FIRST: Size<Pixels> = size(px(1280.), px(820.));
pub const LEAST: Size<Pixels> = size(px(560.), px(480.));

/// The scale of the last time, as the bits of an `f32`, until the window has a scale of its own. 0 stands for none.
static EXPECTED: AtomicU32 = AtomicU32::new(0);

#[derive(Clone, Copy, PartialEq, Debug)]
struct Last {
    maximized: bool,
    /// When it is maximized, this is the size that it had before.
    size: Size<Pixels>,
    scale: f32,
}

impl Last {
    fn write(self) -> String {
        let mut text = String::from(if self.maximized { "maximized" } else { "window" });
        let _ = write!(text, " {} {} {}", f32::from(self.size.width), f32::from(self.size.height), self.scale);
        text
    }

    fn read(text: &str) -> Option<Self> {
        let mut words = text.split(' ');
        let maximized = match words.next()? {
            "maximized" => true,
            "window" => false,
            _ => return None,
        };
        let mut number = |least: f32, most: f32| words.next()?.parse::<f32>().ok().filter(|number| (least..=most).contains(number));
        let size = size(px(number(LEAST.width.into(), 16_384.)?), px(number(LEAST.height.into(), 16_384.)?));
        Some(Self { maximized, size, scale: number(0.5, 8.)? })
    }
}

/// Where a window opens that nobody has seen yet. A test can ask for a size.
pub fn first(asked: Option<Size<Pixels>>, cx: &App) -> WindowBounds {
    WindowBounds::Windowed(Bounds::centered(None, asked.unwrap_or(FIRST), cx))
}

/// Where the window was. The library has to be open.
pub fn last(asked: Option<Size<Pixels>>, cx: &App) -> WindowBounds {
    let last = Last::read(Music::library(cx).note(NOTE));
    EXPECTED.store(last.map_or(0, |last| last.scale.to_bits()), Ordering::Relaxed);
    let Some(known) = last else { return first(asked, cx) };
    let bounds = Bounds::centered(None, asked.unwrap_or(known.size), cx);
    match last {
        Some(Last { maximized: true, .. }) if asked.is_none() => WindowBounds::Maximized(bounds),
        _ => WindowBounds::Windowed(bounds),
    }
}

/// Remembers the window as it is now.
pub fn keep(window: &Window, cx: &App) {
    let (maximized, bounds) = match window.window_bounds() {
        WindowBounds::Windowed(bounds) => (false, bounds),
        WindowBounds::Maximized(bounds) => (true, bounds),
        // Nobody expects an app to begin like this.
        WindowBounds::Fullscreen(_) => return,
    };
    let (library, now) = (Music::library(cx), Last { maximized, size: bounds.size, scale: window.scale_factor() }.write());
    if library.note(NOTE) != now {
        library.set_note(NOTE, &now);
    }
}

/// The window has been open for a while, so its own scale is the right one.
pub fn settled() {
    EXPECTED.store(0, Ordering::Relaxed);
}

/// The scale in which pictures are needed: that of the window, or in its first moments the one that it had last time.
pub fn scale(window: &Window) -> f32 {
    match EXPECTED.load(Ordering::Relaxed) {
        0 => window.scale_factor(),
        bits => f32::from_bits(bits),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_what_it_writes() {
        for last in [Last { maximized: false, size: size(px(1440.), px(900.5)), scale: 1.25 }, Last { maximized: true, size: FIRST, scale: 2. }] {
            assert_eq!(Last::read(&last.write()), Some(last));
        }
    }

    #[test]
    fn a_damaged_note_opens_the_usual_window() {
        for text in ["", "window", "window 1440 900", "window 1 1 2", "window NaN 900 2", "window 1440 900 0", "panel 1440 900 2", "window 1e9 900 1"]
        {
            assert_eq!(Last::read(text), None, "{text}");
        }
    }
}
