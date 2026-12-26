//! A page of which only the title exists yet.
use super::frame::title;
use gpui::{Context, IntoElement, Render, Role, SharedString, Window, div, prelude::*, px};

pub struct TitlePage(pub SharedString);

impl Render for TitlePage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        div().id("page").role(Role::Main).size_full().pt(px(58.)).child(title(self.0.clone(), cx))
    }
}
