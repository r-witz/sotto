//! The first start: where is the music? Nothing else is on the screen.
use crate::shared::{icons, texts};
use crate::sign_in::SignInDialog;
use crate::sources;
use crate::theme::{Theme, Typed, shadows};
use crate::ui::{ChoiceRow, Look, TextButton, group, icon};
use gpui::{Context, IntoElement, Render, Role, Window, div, prelude::*, px, relative};
use sotto::Source;
use std::rc::Rc;

#[derive(Default)]
pub struct Welcome {
    chosen: usize,
}

impl Render for Welcome {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let this = cx.entity();
        let choose = move |index: usize, cx: &mut gpui::App| {
            this.update(cx, |page, cx| {
                page.chosen = index;
                cx.notify();
            })
        };
        let mut stops = Vec::new();
        let mut rows = Vec::new();
        for (index, source) in sources::ALL.into_iter().enumerate() {
            let row = ChoiceRow {
                id: ("source", index).into(),
                picture: sources::picture(source),
                name: sources::name(source).into(),
                detail: sources::detail(source, cx),
                on: index == self.chosen,
                bad: false,
                place: (index, sources::ALL.len()),
                first_start: true,
            };
            let choose = choose.clone();
            let (row, stop) = row.draw(Rc::new(move |_, _, cx| choose(index, cx)), window, cx);
            rows.push(row);
            stops.push(stop);
        }
        let list = group(div().id("sources"), stops, move |index, _, cx| choose(index, cx))
            .role(Role::RadioGroup)
            .aria_label(texts::settings_your_music())
            .mt(px(26.))
            .p(px(6.))
            .rounded(px(sizes.card_radius))
            .bg(colours.card)
            .shadow(shadows(colours.shadow_card))
            .children(rows);
        let source = sources::ALL[self.chosen];
        let word = if source == Source::LOCAL { texts::welcome_choose_folder() } else { texts::welcome_sign_in() };
        let go = TextButton::new("go", word, Look::Solid).action(move |_, window, cx| match source {
            Source::LOCAL => sources::pick_folders(cx),
            server => SignInDialog::open(server, window, cx),
        });
        let title = div()
            .id("title")
            .role(Role::Heading)
            .aria_level(1)
            .aria_label(texts::welcome_title().replace('\n', " "))
            .mt(px(26.))
            .typed(theme.types.welcome_title)
            .children(texts::welcome_title().lines().map(|line| div().flex().justify_center().child(line)));
        let column = div()
            .w(px(sizes.welcome_width))
            .max_w_full()
            .px(px(24.))
            .pb(px(30.))
            .child(div().flex().justify_center().child(icon(icons::WORDMARK, px(150.), colours.text).h(px(40.))))
            .child(title)
            .child(list)
            .child(div().mt(px(20.)).child(go));
        div()
            .id("welcome")
            .role(Role::Main)
            .size_full()
            .overflow_y_scroll()
            .flex()
            .flex_col()
            .items_center()
            .child(div().flex_none().h(relative(0.09)))
            .child(column)
    }
}
