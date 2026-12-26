//! Folders from a file manager can be dropped anywhere on the window.
use crate::shared::{icons, texts};
use crate::sources;
use crate::theme::{Theme, Typed};
use crate::ui::{Overlays, icon};
use gpui::{App, ExternalPaths, IntoElement, Window, black, div, prelude::*, px, white};

/// The name by which the veil knows that something is held over the window.
pub const WINDOW: &str = "window";

pub fn add(paths: &ExternalPaths, _: &mut Window, cx: &mut App) {
    let folders: Vec<_> = paths.paths().iter().filter(|path| path.is_dir()).cloned().collect();
    if folders.is_empty() {
        Overlays::say(texts::problem_not_supported(), None, cx);
    } else {
        sources::add_folders(&folders, cx);
    }
}

/// Covers the window while folders are held over it.
pub fn veil(theme: &Theme) -> impl IntoElement {
    let white = white();
    let words = div()
        .size_full()
        .rounded(px(20.))
        .border_2()
        .border_color(white.opacity(0.5))
        .flex()
        .flex_col()
        .items_center()
        .justify_center()
        .gap(px(14.))
        .child(icon(icons::FOLDER, px(40.), white.into()))
        .child(div().typed(theme.types.section_title).text_color(white).child(texts::folder_drop_here()));
    let veil = div().absolute().top_0().left_0().size_full().p(px(10.)).bg(black().opacity(0.72)).child(words);
    veil.invisible().group_drag_over::<ExternalPaths>(WINDOW, |over| over.visible())
}
