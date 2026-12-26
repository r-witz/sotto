//! A cover with its name: an album in a grid or on a shelf.
use super::control::control;
use super::{bars, cover, icon};
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed, shadows};
use gpui::{App, Bounds, ElementId, IntoElement, Pixels, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use sotto::CoverId;
use std::rc::Rc;

type Action = Rc<dyn Fn(&mut Window, &mut App)>;

/// The height of the text under a cover, with the gap above it.
pub const TILE_TEXT: f32 = 48.;

#[derive(IntoElement)]
pub struct Tile {
    id: SharedString,
    cover: Option<CoverId>,
    size: Pixels,
    title: SharedString,
    detail: SharedString,
    /// Whether it is where the music comes from, and whether it plays now.
    playing: Option<bool>,
    open: Action,
    play: Action,
    detail_action: Option<Action>,
}

impl Tile {
    pub fn new(
        id: impl Into<SharedString>,
        cover: Option<CoverId>,
        size: Pixels,
        title: impl Into<SharedString>,
        detail: impl Into<SharedString>,
        open: impl Fn(&mut Window, &mut App) + 'static,
        play: impl Fn(&mut Window, &mut App) + 'static,
    ) -> Self {
        let (open, play): (Action, Action) = (Rc::new(open), Rc::new(play));
        Self { id: id.into(), cover, size, title: title.into(), detail: detail.into(), playing: None, open, play, detail_action: None }
    }
    /// Marks it as the one that the music comes from.
    pub fn playing(mut self, playing: Option<bool>) -> Self {
        self.playing = playing;
        self
    }
    /// What a click on the second line does, for example go to the artist.
    pub fn on_detail(mut self, action: impl Fn(&mut Window, &mut App) + 'static) -> Self {
        self.detail_action = Some(Rc::new(action));
        self
    }
}

impl RenderOnce for Tile {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let id = |part: &'static str| ElementId::Name(format!("{}-{part}", self.id).into());
        let state = control(id("cover"), window, cx);
        let play_state = control(id("play"), window, cx);
        let radius = theme.sizes.cover_radius;
        let (group, open, play) = (self.id.clone(), self.open.clone(), self.play);
        let button = theme.sizes.cover_play_size;
        let playing = self.playing == Some(true);
        let focused = play_state.focus.is_focused(window);

        let play_button = play_state
            .listen(
                div().id(id("play")).absolute().right(px(10.)).bottom(px(10.)).size(px(button)).role(Role::Button).aria_label(if playing {
                    SharedString::from(texts::player_pause())
                } else {
                    texts::player_play_thing(&self.title).into()
                }),
                Some(Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| play(window, cx))),
            )
            .rounded_full()
            .bg(theme.colours.cover_play)
            .shadow(shadows(theme.colours.shadow_cover_play))
            .flex()
            .items_center()
            .justify_center()
            .opacity(if focused { 1. } else { 0. })
            .group_hover(group.clone(), |style| style.opacity(1.))
            .child(icon(if playing { icons::PAUSE } else { icons::PLAY }, px(20.), theme.colours.cover_play_icon))
            .child(play_state.ring(px(button / 2.), cx));
        let badge = self.playing.map(|playing| {
            div()
                .absolute()
                .left(px(10.))
                .bottom(px(10.))
                .h(px(theme.sizes.badge_height))
                .px(px(11.))
                .flex()
                .items_center()
                .rounded(px(theme.sizes.badge_radius))
                .bg(theme.colours.badge)
                .shadow(shadows(theme.colours.shadow_badge))
                .child(bars(playing, theme.accent.line, cx))
        });
        let picture = div()
            .id(id("cover"))
            .size(self.size)
            .role(Role::Button)
            .aria_label(SharedString::from(texts::player_title_and_artist(&self.title, &self.detail)));
        let picture = state
            .listen(picture, Some(Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| open(window, cx))))
            .child(cover(self.cover, self.size, radius).shadow(theme.colours.shadow_cover))
            .child(state.ring(px(radius), cx));
        let detail =
            div().id(id("detail")).max_w_full().truncate().typed(theme.types.cover_detail).text_color(theme.colours.text2).child(self.detail);
        let detail = match self.detail_action {
            Some(action) => {
                let hover = theme.colours.text;
                detail.cursor_pointer().hover(move |style| style.text_color(hover)).on_click(move |_, window, cx| action(window, cx))
            }
            None => detail,
        };
        let title_open = self.open;
        div()
            .group(group)
            .w(self.size)
            .flex()
            .flex_col()
            .items_start()
            .child(div().relative().size(self.size).child(picture).children(badge).child(play_button))
            .child(
                div()
                    .id(id("title"))
                    .mt(px(theme.sizes.tile_title_gap))
                    .max_w_full()
                    .truncate()
                    .typed(theme.types.cover_title)
                    .text_color(theme.colours.text)
                    .cursor_pointer()
                    .on_click(move |_, window, cx| title_open(window, cx))
                    .child(self.title),
            )
            .child(detail)
    }
}
