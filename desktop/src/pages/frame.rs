//! What all pages have in common: they scroll, and end above the player bar.
use crate::theme::{Theme, Typed};
use crate::ui::Scrollbar;
use gpui::{AnyElement, App, Div, Role, ScrollHandle, SharedString, div, prelude::*, px};

/// A page that scrolls.
pub fn frame(scroll: &ScrollHandle, parts: impl IntoIterator<Item = AnyElement>, cx: &App) -> Div {
    let sizes = Theme::get(cx).sizes;
    let page = div().id("page").role(Role::Main).size_full().overflow_y_scroll().track_scroll(scroll).pb(px(sizes.page_bottom)).children(parts);
    let bar = Scrollbar::new("page-scrollbar", scroll).inset(8., sizes.bar + sizes.bar_bottom + 12.);
    div().relative().size_full().child(page).child(bar)
}

/// The title of a page, for screen readers too.
pub fn title(text: impl Into<SharedString>, cx: &App) -> AnyElement {
    let text = text.into();
    let theme = Theme::get(cx);
    div()
        .id("title")
        .role(Role::Heading)
        .aria_level(1)
        .aria_label(text.clone())
        .px(px(theme.sizes.page_margin))
        .typed(theme.types.page_title)
        .child(text)
        .into_any_element()
}

/// One sentence in the middle of an otherwise empty page.
pub fn only(text: &'static str, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let text = div().typed(theme.types.body).text_color(theme.colours.text2).child(text);
    div().size_full().child(div().id("page").role(Role::Main).size_full().flex().items_center().justify_center().child(text))
}
