//! A row of albums under a title.
use super::tiles::{self, Second};
use crate::shared::tokens::columns;
use crate::theme::{Theme, Typed};
use gpui::{App, IntoElement, Role, Window, div, prelude::*, px};
use sotto::AlbumId;

/// As many albums as fit into a page of this width.
pub fn shelf(title: &'static str, albums: &[AlbumId], page: f32, window: &mut Window, cx: &mut App) -> impl IntoElement + use<> {
    let theme = Theme::get(cx);
    let sizes = theme.sizes;
    let count = columns::home_section(page);
    let gap = sizes.grid_column_gap;
    let side = (page - 2. * sizes.page_margin - (count - 1) as f32 * gap) / count as f32;
    let tiles: Vec<_> = albums.iter().take(count).filter_map(|&album| tiles::album(album, px(side), Second::Artist, None, cx)).collect();
    div()
        .px(px(sizes.page_margin))
        .mt(px(sizes.section_gap))
        .child(
            div()
                .id("shelf-title")
                .role(Role::Heading)
                .aria_level(2)
                .aria_label(title)
                .h(px(sizes.section_header))
                .mb(px(sizes.section_header_gap))
                .flex()
                .items_center()
                .typed(theme.types.section_title)
                .child(title),
        )
        .child(div().flex().gap(px(gap)).children(tiles))
}
