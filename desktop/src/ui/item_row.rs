//! A row for an album, an artist or a playlist: picture, name, what it is, and something at the end.
use super::control::{Action, Press, control};
use super::{Picture, icon};
use crate::shared::icons;
use crate::theme::{Theme, Typed, fade};
use gpui::{AnyElement, App, Bounds, ElementId, IntoElement, MouseButton, Pixels, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

/// The padding at both ends. A list with these rows sits this much further out, so that the pictures line up with the page.
pub const ROW_INSET: f32 = 10.;

#[derive(IntoElement)]
pub struct ItemRow {
    id: SharedString,
    picture: Picture,
    title: SharedString,
    detail: SharedString,
    note: SharedString,
    end: Option<AnyElement>,
    chosen: Option<bool>,
    open: Press,
    menu: Option<Action>,
}

impl ItemRow {
    pub fn new(
        id: impl Into<SharedString>,
        picture: Picture,
        title: impl Into<SharedString>,
        detail: impl Into<SharedString>,
        open: impl Fn(&mut Window, &mut App) + 'static,
    ) -> Self {
        Self {
            id: id.into(),
            picture,
            title: title.into(),
            detail: detail.into(),
            note: SharedString::default(),
            end: None,
            chosen: None,
            open: Rc::new(open),
            menu: None,
        }
    }
    /// Quiet words at the end, for example when it was played.
    pub fn note(mut self, note: impl Into<SharedString>) -> Self {
        self.note = note.into();
        self
    }
    /// Something else at the end, such as a button.
    pub fn end(mut self, end: impl IntoElement) -> Self {
        self.end = Some(end.into_any_element());
        self
    }
    /// Makes it a check box, with a round mark at the end.
    pub fn chosen(mut self, chosen: bool) -> Self {
        self.chosen = Some(chosen);
        self
    }
    /// What a right click opens.
    pub fn menu(mut self, menu: impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static) -> Self {
        self.menu = Some(Rc::new(menu));
        self
    }
}

impl RenderOnce for ItemRow {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let id = ElementId::Name(self.id);
        let state = control(id.clone(), window, cx);
        let label = [&self.title, &self.detail, &self.note].into_iter().filter(|text| !text.is_empty()).map(|text| text.as_ref());
        let row = div().id(id).relative().w_full().h(px(sizes.row_recent)).role(Role::Button).aria_label(label.collect::<Vec<_>>().join(", "));
        let row = match self.chosen {
            Some(chosen) => row.role(Role::CheckBox).aria_toggled(chosen.into()),
            None => row,
        };
        let open = self.open;
        let row = state.listen(row, Some(Rc::new(move |_, window, cx| open(window, cx))));
        let row = match self.menu {
            Some(menu) => row.on_mouse_down(MouseButton::Right, move |event, window, cx| {
                window.prevent_default();
                menu(Bounds { origin: event.position, size: gpui::Size::default() }, window, cx);
            }),
            None => row,
        };
        let mark = self.chosen.map(|chosen| {
            let mark = div().flex_none().size(px(sizes.tick)).rounded_full().flex().items_center().justify_center();
            if chosen {
                mark.bg(theme.accent.fill).child(icon(icons::CHECK, px(16.), theme.accent.on_fill))
            } else {
                mark.border_2().border_color(colours.track)
            }
        });
        let note = (!self.note.is_empty()).then(|| div().flex_none().typed(theme.types.recent_when).text_color(colours.text3).child(self.note));
        let words = div()
            .flex_1()
            .min_w_0()
            .child(div().truncate().typed(theme.types.recent_title).child(self.title))
            .child(div().truncate().typed(theme.types.recent_detail).text_color(colours.text2).child(self.detail));
        row.flex()
            .items_center()
            .gap(px(14.))
            .px(px(ROW_INSET))
            .rounded(px(sizes.row_recent_radius))
            .bg(fade(colours.fill, state.hover))
            .child(self.picture.draw(sizes.row_recent_cover, sizes.row_recent_cover_radius, cx))
            .child(words)
            .children(note)
            .children(self.end)
            .children(mark)
            .child(state.ring(px(sizes.row_recent_radius) - px(4.), cx))
    }
}
