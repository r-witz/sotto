//! A row for an album, an artist or a playlist: picture, name, what it is, and something at the end.
use super::control::{Action, Press, control};
use super::{Picture, Place, icon, marked};
use crate::shared::icons;
use crate::theme::{Theme, Typed, fade};
use gpui::{
    AccessibleAction, AnyElement, App, Bounds, ElementId, IntoElement, MouseButton, Pixels, RenderOnce, Role, SharedString, Window, div, prelude::*,
    px,
};
use std::rc::Rc;

/// The padding at both ends. A list with these rows sits this much further out, so that the pictures line up with the page.
pub const ROW_INSET: f32 = 10.;

/// The same for what a search found.
pub const FOUND_INSET: f32 = 12.;
const ARTIST_RADIUS: f32 = 16.;

/// How a row looks.
#[derive(Clone, Copy, PartialEq)]
enum Look {
    Usual,
    /// An artist that a search found: a little larger.
    Artist,
    /// A line of a lyric that a search found: it is not a name, so it is not bold.
    Line,
}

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
    look: Look,
    find: SharedString,
    place: Option<Place>,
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
            look: Look::Usual,
            find: SharedString::default(),
            place: None,
        }
    }
    /// For an artist that a search found.
    pub fn artist(mut self) -> Self {
        self.look = Look::Artist;
        self
    }
    /// For a line of a lyric.
    pub fn line(mut self) -> Self {
        self.look = Look::Line;
        self
    }
    /// What the user looks for. It is bold.
    pub fn find(mut self, find: SharedString) -> Self {
        self.find = find;
        self
    }
    /// For a row in a grid that is one stop of the Tab key.
    pub fn place(mut self, place: Place) -> Self {
        self.place = Some(place);
        self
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
        let (stop, ring) = self.place.map_or((true, false), |place| (false, place.ring));
        let state = control(id.clone(), window, cx).stop(stop).marked(ring);
        let (height, cover, radius) = match self.look {
            Look::Artist => (sizes.row_artist, sizes.row_artist_cover, ARTIST_RADIUS),
            _ => (sizes.row_recent, sizes.row_recent_cover, sizes.row_recent_radius),
        };
        let title = match self.look {
            Look::Usual => theme.types.recent_title,
            Look::Artist => theme.types.source_row,
            Look::Line => theme.types.lyric_match,
        };
        let label = [&self.title, &self.detail, &self.note].into_iter().filter(|text| !text.is_empty()).map(|text| text.as_ref());
        let row = div().id(id).relative().w_full().h(px(height)).role(Role::Button).aria_label(label.collect::<Vec<_>>().join(", "));
        let row = match self.chosen {
            Some(chosen) => row.role(Role::CheckBox).aria_toggled(chosen.into()),
            None => row,
        };
        let row = match self.place {
            Some(place) => {
                let row = row.role(Role::ListItem).aria_position_in_set(place.index + 1).aria_size_of_set(place.count);
                if place.ring { row.aria_active_descendant() } else { row }
            }
            None => row,
        };
        let open = self.open;
        let row = state.listen(row, Some(Rc::new(move |_, window, cx| open(window, cx))));
        let row = match self.menu {
            Some(menu) => {
                let spoken = menu.clone();
                row.on_mouse_down(MouseButton::Right, move |event, window, cx| {
                    window.prevent_default();
                    menu(Bounds { origin: event.position, size: gpui::Size::default() }, window, cx);
                })
                .on_a11y_action(AccessibleAction::ShowContextMenu, move |_, window, cx| {
                    spoken(Bounds { origin: window.mouse_position(), size: gpui::Size::default() }, window, cx);
                })
            }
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
            .child(div().truncate().typed(title).child(marked(self.title, &self.find, title, colours.text)))
            .child(div().truncate().typed(theme.types.recent_detail).text_color(colours.text2).child(self.detail));
        row.flex()
            .items_center()
            .gap(px(14.))
            .px(px(if self.look == Look::Usual { ROW_INSET } else { FOUND_INSET }))
            .rounded(px(radius))
            .bg(fade(colours.fill, state.hover))
            .child(self.picture.draw(cover, sizes.row_recent_cover_radius, cx))
            .child(words)
            .children(note)
            .children(self.end)
            .children(mark)
            .child(state.ring(px(radius) - px(4.), cx))
    }
}
