//! What all pages have in common: they scroll, and end above the player bar.
use crate::router::Router;
use crate::theme::{Theme, Typed};
use crate::ui::follow::follow;
use crate::ui::{Name, Scrollbar};
use gpui::{AnyElement, App, Div, Role, ScrollHandle, SharedString, div, prelude::*, px};

/// How much of a page lies behind the player bar.
pub fn covered(theme: &Theme) -> f32 {
    theme.sizes.bar + theme.sizes.bar_bottom + 12.
}

/// A page that scrolls.
pub fn frame(scroll: &ScrollHandle, parts: impl IntoIterator<Item = AnyElement>, cx: &App) -> Div {
    named(scroll, parts, None, cx)
}

/// A page that scrolls, with a bubble next to the scroll bar that names the place while the bar is dragged.
pub fn named(scroll: &ScrollHandle, parts: impl IntoIterator<Item = AnyElement>, name: Option<Name>, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let bottom = px(theme.sizes.page_bottom);
    // The Tab key comes to the tools at the head before the content, although they are drawn on top.
    let page = div()
        .id("page")
        .tab_group()
        .tab_index(1)
        .role(Role::Main)
        .aria_label(super::name_of(Router::route(cx), cx))
        .size_full()
        .overflow_y_scroll()
        .track_scroll(scroll)
        .pb(bottom)
        .children(parts)
        .child(follow(scroll, covered(&theme)));
    let bar = Scrollbar::new("page-scrollbar", scroll).inset(8., covered(&theme)).name(name);
    div().tab_group().relative().size_full().child(page).child(bar)
}

/// Buttons at the right that belong `top` pixels below the beginning of the page. When that has gone, they float at the top of the window.
/// It goes on top of the page, not into it. The second value says whether they float.
pub fn tools(scroll: &ScrollHandle, top: f32, theme: &Theme) -> (Div, bool) {
    let (place, floating) = tools_top(f32::from(-scroll.offset().y), top, theme.sizes.floating_tools_top);
    let tools = div()
        .tab_group()
        .tab_index(0)
        .absolute()
        .right(px(theme.sizes.page_margin))
        .top(px(place))
        .flex()
        .items_center()
        .gap(px(theme.sizes.tool_gap));
    (tools, floating)
}

fn tools_top(scrolled: f32, top: f32, least: f32) -> (f32, bool) {
    let place = top - scrolled;
    if place < least { (least, true) } else { (place, false) }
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

/// The title of a part of a page. What belongs at the right end goes into it as a child.
pub fn section(text: impl Into<SharedString>, cx: &App) -> Div {
    let text = text.into();
    let theme = Theme::get(cx);
    let sizes = theme.sizes;
    let heading = div().id(text.clone()).role(Role::Heading).aria_level(2).aria_label(text.clone()).typed(theme.types.section_title).child(text);
    div().h(px(sizes.section_header)).mb(px(sizes.section_header_gap)).flex().items_center().justify_between().child(heading)
}

/// What stands where a list has nothing to show.
pub fn empty(title: impl Into<SharedString>, detail: impl Into<SharedString>, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let title = title.into();
    let heading = div().id("empty").role(Role::Status).aria_label(title.clone()).typed(theme.types.empty_title).child(title);
    let detail = div().mt(px(4.)).typed(theme.types.body).text_color(theme.colours.text2).child(detail.into());
    div().py(px(60.)).px(px(theme.sizes.page_margin)).max_w(px(420.)).child(heading).child(detail)
}

/// One sentence in the middle of an otherwise empty page.
pub fn only(text: &'static str, cx: &App) -> Div {
    let theme = Theme::get(cx);
    let text = div().typed(theme.types.body).text_color(theme.colours.text2).child(text);
    div().size_full().child(div().id("page").role(Role::Main).size_full().flex().items_center().justify_center().child(text))
}

#[cfg(test)]
mod tests {
    use super::tools_top;

    #[test]
    fn the_tools_stop_at_the_top_of_the_window() {
        assert_eq!(tools_top(0., 62., 18.), (62., false));
        assert_eq!(tools_top(44., 62., 18.), (18., false));
        assert_eq!(tools_top(5000., 62., 18.), (18., true));
    }
}
