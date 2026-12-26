//! Media keys, headphone buttons, the lock screen and the music widget of the desktop.
//!
//! Linux has MPRIS for all of them. Windows and macOS have services of their own, which are not connected yet.
#[cfg(target_os = "linux")]
mod mpris;

#[cfg(target_os = "linux")]
pub use mpris::connect;

#[cfg(not(target_os = "linux"))]
pub fn connect(_: gpui::AnyWindowHandle, _: &mut gpui::App) {}
