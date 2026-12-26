//! A page of which only the title exists yet.
use crate::theme::{Theme, Typed};
use gpui::{Context, IntoElement, Render, Role, Window, div, prelude::*, px};

pub struct TitlePage(pub &'static str);

impl Render for TitlePage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        div().id("page").role(Role::Main).size_full().pt(px(58.)).px(px(theme.sizes.page_margin)).typed(theme.types.page_title).child(self.0)
    }
}
