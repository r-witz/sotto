//! Text in which the parts that a search found are bold.
use crate::shared::tokens::TypeStyle;
use gpui::{IntoElement, Rgba, SharedString, StyledText, TextRun, font};
use std::ops::Range;

/// One line of `text` in the style and colour of its surroundings, with bold letters where it matches `find`.
pub fn marked(text: impl Into<SharedString>, find: &str, style: TypeStyle, colour: Rgba) -> gpui::AnyElement {
    let text = text.into();
    let found = if find.is_empty() { Vec::new() } else { sotto::highlight(&text, find) };
    if found.is_empty() {
        return text.into_any_element();
    }
    // Each weight of the font is a family of its own, see assets.rs.
    let bold = if style.family == "Sotto Track" { "Sotto Track Match" } else { "Sotto Text 700" };
    let runs = parts(text.len(), &found).into_iter().map(|(len, found)| TextRun {
        len,
        font: gpui::Font { weight: gpui::FontWeight(style.weight), ..font(if found { bold } else { style.family }) },
        color: colour.into(),
        background_color: None,
        underline: None,
        strikethrough: None,
    });
    let runs = runs.collect();
    StyledText::new(text).with_runs(runs).into_any_element()
}

/// The lengths of the parts of a text, and whether each was found.
fn parts(len: usize, found: &[Range<usize>]) -> Vec<(usize, bool)> {
    let mut parts = Vec::with_capacity(found.len() * 2 + 1);
    let mut at = 0;
    for range in found {
        parts.push((range.start - at, false));
        parts.push((range.len(), true));
        at = range.end;
    }
    parts.push((len - at, false));
    parts.retain(|(len, _)| *len > 0);
    parts
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_parts_cover_the_whole_text() {
        assert_eq!(parts(14, std::slice::from_ref(&(8..10))), [(8, false), (2, true), (4, false)]);
        assert_eq!(parts(4, &[0..2, 2..4]), [(2, true), (2, true)]);
    }
}
