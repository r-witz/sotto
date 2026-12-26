//! All building blocks on one page, to look at them and to test them. Only `SOTTO_PAGE=blocks` leads here.
use super::frame::frame;
use crate::shared::{icons, texts};
use crate::theme::Theme;
use crate::ui::{Field, Ground, IconButton, MainButton, Overlays, Segments, Switch};
use gpui::{Context, Entity, IntoElement, Render, ScrollHandle, Window, div, prelude::*, px};

pub struct BlocksPage {
    scroll: ScrollHandle,
    chosen: usize,
    on: bool,
    field: Entity<Field>,
    secret: Entity<Field>,
}

impl BlocksPage {
    pub fn new(scroll: ScrollHandle, window: &mut Window, cx: &mut Context<Self>) -> Self {
        let field = cx.new(|cx| Field::new(texts::search_placeholder(), cx).icon(icons::SEARCH));
        let secret = cx.new(|cx| Field::new(texts::sign_in_password(), cx).secret());
        field.update(cx, |field, cx| field.set_text("Low Red Country", window, cx));
        Self { scroll, chosen: 0, on: true, field, secret }
    }
}

impl Render for BlocksPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let sizes = Theme::get(cx).sizes;
        let (this, turn) = (cx.entity(), cx.entity());
        let names = [texts::settings_theme_light(), texts::settings_theme_dark(), texts::settings_theme_system()];
        let segments = Segments::new("theme", texts::settings_theme(), names, self.chosen, move |index, _, cx| {
            this.update(cx, |page, cx| {
                page.chosen = index;
                cx.notify();
            })
        });
        let switch = Switch::new("switch", texts::settings_theme(), self.on, move |on, _, cx| {
            turn.update(cx, |page, cx| {
                page.on = on;
                cx.notify();
            })
        });
        let secret = self.secret.clone();
        let dialog = move |_, window: &mut Window, cx: &mut gpui::App| Overlays::show(texts::settings_title(), secret.clone().into(), window, cx);
        let buttons = div()
            .flex()
            .items_center()
            .gap(px(sizes.actions_gap))
            .child(MainButton::new("dialog", texts::settings_title()).icon(icons::SETTINGS).action(dialog))
            .child(IconButton::new("message", icons::CHECK, texts::message_undo()).size(sizes.round_button, 20.).ground(Ground::Frosted).action(
                |_, _, cx| {
                    Overlays::say(texts::message_added_to_queue("Low Red Country"), None, cx);
                },
            ))
            .child(IconButton::new("off", icons::NEXT, texts::player_next()).off(true));
        let parts = div()
            .p(px(sizes.page_margin))
            .flex()
            .flex_col()
            .items_start()
            .gap(px(24.))
            .child(buttons)
            .child(segments)
            .child(switch)
            .child(div().w(px(360.)).child(self.field.clone()))
            .child(div().w(px(360.)).child(self.secret.clone()));
        frame(&self.scroll, [parts.into_any_element()], cx)
    }
}
