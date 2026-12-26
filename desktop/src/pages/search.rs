//! The search page.
use super::frame::title;
use crate::search::Search;
use crate::shared::texts;
use crate::theme::{Layout, Theme};
use gpui::{Context, IntoElement, Render, Role, Window, div, prelude::*, px};

pub struct SearchPage;

impl Render for SearchPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        // The wide layout has the field in the sidebar.
        let field = (theme.layout == Layout::Narrow).then(|| div().mt(px(20.)).px(px(theme.sizes.page_margin)).child(Search::field(cx)));
        div().id("page").role(Role::Main).size_full().pt(px(58.)).child(title(texts::nav_search(), cx)).children(field)
    }
}
