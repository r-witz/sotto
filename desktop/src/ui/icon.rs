//! Icons, drawn in one colour.
use gpui::{Pixels, Rgba, Styled, Svg, svg};

/// An icon of `shared::icons`.
pub type Icon = &'static str;

pub fn icon(icon: Icon, size: Pixels, colour: Rgba) -> Svg {
    svg().path(icon).size(size).flex_none().text_color(colour)
}
