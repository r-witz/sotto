//! What the user changed, so that it can be taken back.
use crate::music::Music;
use crate::shared::texts;
use crate::ui::{Overlays, Press};
use gpui::{App, SharedString, Window};
use sotto::{Change, PlaylistId};
use std::rc::Rc;

/// Remembers a change that needs no message, for Ctrl+Z.
pub fn keep(change: Option<Change>, cx: &mut App) {
    if let Some(change) = change {
        Overlays::can_undo(undo(change), cx);
    }
}

/// Says what happened, and lets the user take it back.
pub fn say(text: impl Into<SharedString>, change: Option<Change>, cx: &mut App) {
    Overlays::say(text, change.map(undo), cx);
}

/// Says something about a playlist that was just made. Taking it back deletes the playlist.
pub fn say_new(text: impl Into<SharedString>, playlist: PlaylistId, cx: &mut App) {
    let undo: Press = Rc::new(move |_: &mut Window, cx: &mut App| {
        let _ = Music::library(cx).delete_playlist(playlist);
    });
    Overlays::say(text, Some(undo), cx);
}

fn undo(change: Change) -> Press {
    Rc::new(move |_: &mut Window, cx: &mut App| {
        if Music::library(cx).undo(change).is_err() {
            Overlays::say(texts::message_cannot_undo(), None, cx);
        }
    })
}
