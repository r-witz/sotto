//! The two covers that look out behind the picture of a playlist.
use super::cover;
use crate::theme::Theme;
use gpui::{App, Div, div, prelude::*, px};
use sotto::CoverId;

/// They belong behind the picture, into the same box with sides of `side`. A playlist without covers has none.
pub fn stack(covers: &[CoverId], side: f32, large: bool, cx: &App) -> Vec<Div> {
    let Some(&first) = covers.first() else { return Vec::new() };
    let theme = Theme::get(cx);
    let (sizes, colours) = (theme.sizes, theme.colours);
    // The picture shows up to four covers. The next ones are behind it, or those of a picture with only one.
    let pick = |late: usize, early: usize| covers.get(late).or(covers.get(early)).copied().unwrap_or(first);
    let radius = if large { sizes.stack_radius_large } else { sizes.stack_radius };
    let (near, far) = if large { (sizes.stack_near_rise_large, sizes.stack_far_rise_large) } else { (sizes.stack_near_rise, sizes.stack_far_rise) };
    let plate = |picture: CoverId, inset: f32, rise: f32, shade| {
        let width = side * (1. - 2. * inset);
        div()
            .absolute()
            .left(px(side * inset))
            .top(px(-rise))
            .size(px(width))
            .rounded(px(radius))
            .shadow(crate::theme::shadows(colours.shadow_stack))
            .child(cover(Some(picture), px(width), radius).plain())
            .child(div().absolute().inset_0().rounded(px(radius)).bg(shade))
    };
    vec![plate(pick(5, 2), sizes.stack_far_inset, far, colours.stack_far), plate(pick(4, 1), sizes.stack_near_inset, near, colours.stack_near)]
}
