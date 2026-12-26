//! A track in a list: number, title, heart, menu and length.
use super::control::Action;
use super::{IconButton, bars, icon};
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed};
use gpui::{App, Bounds, ElementId, IntoElement, MouseButton, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

type Press = Rc<dyn Fn(&mut Window, &mut App)>;

/// What a row can do.
#[derive(Clone)]
pub struct RowActions {
    /// Plays from here, or pauses and goes on when it is the one that plays.
    pub play: Press,
    pub select: Press,
    pub like: Press,
    /// Gets the place of the button, or of the pointer after a right click.
    pub menu: Action,
}

#[derive(IntoElement)]
pub struct TrackRow {
    id: SharedString,
    number: SharedString,
    title: SharedString,
    /// The artist, when it is not the one of the whole album.
    detail: Option<SharedString>,
    length: u32,
    liked: bool,
    selected: bool,
    /// Whether it is the track of the player, and whether that plays now.
    playing: Option<bool>,
    actions: RowActions,
}

impl TrackRow {
    pub fn new(
        id: impl Into<SharedString>,
        number: impl Into<SharedString>,
        title: impl Into<SharedString>,
        length: u32,
        actions: RowActions,
    ) -> Self {
        Self {
            id: id.into(),
            number: number.into(),
            title: title.into(),
            detail: None,
            length,
            liked: false,
            selected: false,
            playing: None,
            actions,
        }
    }
    pub fn detail(mut self, detail: Option<SharedString>) -> Self {
        self.detail = detail;
        self
    }
    pub fn liked(mut self, liked: bool) -> Self {
        self.liked = liked;
        self
    }
    pub fn selected(mut self, selected: bool) -> Self {
        self.selected = selected;
        self
    }
    pub fn playing(mut self, playing: Option<bool>) -> Self {
        self.playing = playing;
        self
    }
}

impl RenderOnce for TrackRow {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let id = |part: &'static str| ElementId::Name(format!("{}-{part}", self.id).into());
        let state = super::control(id("row"), window, cx);
        let ground = theme.colours.row_on;
        let RowActions { play, select, like, menu } = self.actions;
        let current = self.playing.is_some();
        let playing = self.playing == Some(true);
        let group = self.id.clone();

        // The number becomes a button under the pointer.
        let number: gpui::AnyElement = if current { bars(playing, theme.accent.line, cx).into_any_element() } else { self.number.into_any_element() };
        let play_click = play.clone();
        let number = div()
            .id(id("number"))
            .relative()
            .flex_none()
            .w(px(theme.sizes.row_number))
            .h(px(36.))
            .flex()
            .items_center()
            .justify_center()
            .typed(theme.types.track_time)
            .text_color(theme.colours.text3)
            .cursor_pointer()
            .on_click(move |_, window, cx| {
                cx.stop_propagation();
                play_click(window, cx);
            })
            .child(div().group_hover(group.clone(), |style| style.opacity(0.)).child(number))
            .child(
                div()
                    .absolute()
                    .size_full()
                    .flex()
                    .items_center()
                    .justify_center()
                    .opacity(0.)
                    .group_hover(group.clone(), |style| style.opacity(1.))
                    .child(icon(if playing { icons::PAUSE } else { icons::PLAY }, px(18.), theme.colours.text)),
            );
        let title =
            div()
                .flex_1()
                .min_w_0()
                .child(
                    div()
                        .truncate()
                        .typed(theme.types.track_title)
                        .text_color(if current { theme.accent.text } else { theme.colours.text })
                        .child(self.title.clone()),
                )
                .children(self.detail.map(|detail| {
                    div().truncate().typed(theme.types.cover_detail).line_height(px(17.)).text_color(theme.colours.text2).child(detail)
                }));

        let (size, glyph) = (theme.sizes.row_button, theme.sizes.row_button_icon);
        let heart = IconButton::new(id("like"), if self.liked { icons::HEART_FILL } else { icons::HEART }, texts::player_like())
            .size(size, glyph)
            .on(self.liked)
            .action(move |_, window, cx| like(window, cx));
        let menu_click = menu.clone();
        let more = IconButton::new(id("more"), icons::MORE, texts::player_more_for(&self.title))
            .size(size, glyph)
            .action(move |bounds, window, cx| menu(bounds, window, cx));
        // Both appear with the pointer or the keyboard. A liked track always shows its heart, and then also the menu.
        let visible = self.liked || state.focus.contains_focused(window, cx);
        let buttons = div()
            .flex_none()
            .flex()
            .w(px(size * 2.))
            .when(!visible, |buttons| buttons.opacity(0.).group_hover(group.clone(), |style| style.opacity(1.)))
            .child(heart)
            .child(more);

        let (double, enter) = (play.clone(), play);
        div()
            .id(id("row"))
            .group(group)
            .relative()
            .size_full()
            .flex()
            .items_center()
            .gap(px(14.))
            .px(px(12.))
            .rounded(px(theme.sizes.row_radius))
            .when(self.selected, |row| row.bg(ground))
            .hover(move |style| style.bg(ground))
            .role(Role::ListItem)
            .aria_label(self.title)
            .aria_selected(self.selected)
            .track_focus(&state.focus.clone().tab_index(0).tab_stop(true))
            .on_mouse_down(MouseButton::Left, |_, window, _| window.prevent_default())
            .on_mouse_down(MouseButton::Right, move |event, window, cx| {
                window.prevent_default();
                menu_click(Bounds::new(event.position, gpui::size(px(0.), px(0.))), window, cx);
            })
            .on_click(move |event, window, cx| {
                // Enter on the row plays it; one click selects it, two play it.
                if event.is_keyboard() || event.click_count() > 1 { double(window, cx) } else { select(window, cx) }
            })
            .on_a11y_action(gpui::AccessibleAction::Click, move |_, window, cx| enter(window, cx))
            .child(number)
            .child(title)
            .child(buttons)
            .child(
                div()
                    .flex_none()
                    .w(px(48.))
                    .text_right()
                    .typed(theme.types.track_time)
                    .text_color(theme.colours.text2)
                    .child(format::time(self.length.into())),
            )
            .child(state.ring(px(theme.sizes.row_radius) - px(4.), cx))
    }
}
