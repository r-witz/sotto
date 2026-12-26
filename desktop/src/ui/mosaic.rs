//! The picture of a playlist: four covers, one cover, or a heart for the liked tracks.
use super::{cover, icon};
use crate::shared::icons;
use crate::shared::tokens::effects;
use crate::theme::Theme;
use gpui::{App, Div, div, prelude::*, px};
use sotto::CoverId;

/// How much of its box the heart takes.
const HEART: f32 = 0.42;

/// `covers` are those of the first tracks; `None` stands for the liked tracks.
pub fn mosaic(covers: Option<&[CoverId]>, side: f32, radius: f32, cx: &App) -> Div {
    draw(covers, side, radius, effects::NO_COVER_ICON_SHARE, cx)
}

/// The same for the head of a page.
pub fn large_mosaic(covers: Option<&[CoverId]>, side: f32, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let picture = draw(covers, side, theme.sizes.album_cover_radius, effects::NO_COVER_ICON_SHARE_LARGE, cx);
    picture.shadow(crate::theme::shadows(theme.colours.shadow_cover_album))
}

fn draw(covers: Option<&[CoverId]>, side: f32, radius: f32, note: f32, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let frame = div().relative().flex_none().size(px(side)).rounded(px(radius));
    let sign = |frame: Div, name, share: f32, colour| frame.flex().items_center().justify_center().child(icon(name, px(side * share), colour));
    let Some(covers) = covers else {
        return sign(frame.bg(theme.accent.fill), icons::HEART_FILL, HEART, theme.accent.on_fill);
    };
    match covers {
        [] => sign(frame.bg(theme.colours.fill), icons::MUSIC, note, theme.colours.text3),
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
