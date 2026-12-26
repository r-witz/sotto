//! The picture of a playlist: four covers, one cover, or a heart for the liked tracks.
use super::{cover, icon};
use crate::shared::icons;
use crate::theme::Theme;
use gpui::{App, Div, div, prelude::*, px};
use sotto::CoverId;

/// `covers` are those of the first tracks; `None` stands for the liked tracks.
pub fn mosaic(covers: Option<&[CoverId]>, side: f32, radius: f32, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let frame = div().relative().flex_none().size(px(side)).rounded(px(radius));
    let Some(covers) = covers else {
        let heart = icon(icons::HEART_FILL, px(side * 0.42), theme.accent.on_fill);
        return frame.bg(theme.accent.fill).flex().items_center().justify_center().child(heart);
    };
    match covers {
        [] => frame.bg(theme.colours.fill).flex().items_center().justify_center().child(icon(icons::MUSIC, px(side * 0.42), theme.colours.text3)),
        [one] | [one, _] | [one, _, _] => frame.child(cover(Some(*one), px(side), radius).plain()),
        four => {
            let half = px(side / 2.);
            let part = |index: usize| {
                let corner = div().absolute().left(half * (index % 2) as f32).top(half * (index / 2) as f32);
                corner.child(cover(Some(four[index]), half, 0.).plain().corner(index, radius))
            };
            frame.children((0..4).map(part))
        }
    }
}
