//! The player bar at the bottom: what plays, the buttons, the position, the output and the volume.
use super::bar_parts::Parts;
use crate::music::{self, Music, Playing};
use crate::playing::{Clock, Place, Position, Stage, Volume, buttons, open_outputs, output_icon};
use crate::router::{Route, Router};
use crate::shared::tokens::effects;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Action, IconButton, Link, ShadowAround, control, cover, icon};
use gpui::{AnyElement, App, Context, Entity, IntoElement, Render, Role, SharedString, StyleRefinement, Window, div, prelude::*, px};
use sotto::{Event, OutputKind};
use std::rc::Rc;

pub struct PlayerBar {
    position: Entity<Position>,
    times: [Entity<Clock>; 2],
    volume: Entity<Volume>,
    output: Output,
}

/// What the button of the output shows.
struct Output {
    kind: OutputKind,
    name: SharedString,
    /// The format of what it plays.
    quality: SharedString,
    /// It was unplugged.
    gone: bool,
}

impl PlayerBar {
    pub fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        let position = cx.new(|cx| Position::new(Place::Frame, window, cx));
        let times = [false, true].map(|left| cx.new(|cx| Clock::new(Place::Frame, left, position.clone(), cx)));
        let volume = cx.new(|cx| Volume::new(Place::Frame, cx));
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Player | Event::Track(_) | Event::Likes(_) | Event::Outputs | Event::Queue | Event::Source | Event::Library => {
                this.output = output(cx);
                cx.notify();
            }
            _ => {}
        })
        .detach();
        cx.observe(&Stage::entity(cx), |_, _, cx| cx.notify()).detach();
        Self { position, times, volume, output: output(cx) }
    }

    fn track(playing: &Playing, least: f32, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let sizes = theme.sizes;
        let state = control("bar-cover", window, cx);
        let picture = div().id("bar-cover").relative().flex_none().size(px(sizes.bar_cover)).role(Role::Button).aria_label(texts::player_open());
        let open: Action = Rc::new(|_, _, cx| Stage::open_page(cx));
        let picture = state
            .listen(picture, Some(open))
            .child(cover(playing.cover, px(sizes.bar_cover), sizes.bar_cover_radius).plain())
            .child(state.ring(px(sizes.bar_cover_radius), cx));
        let open_artist = playing.artist.map(|artist| move |window: &mut Window, cx: &mut App| Router::go(Route::Artist(artist), window, cx));
        let artist = div().flex().typed(theme.types.bar_detail).text_color(theme.colours.text2).child(Link::new(
            "bar-artist",
            playing.artist_name.clone(),
            open_artist,
        ));
        let title = div().id("bar-title").role(Role::Label).aria_value(playing.title.clone()).child(playing.title.clone());
        div()
            .flex_1()
            .w_0()
            .min_w(px(least))
            .flex()
            .items_center()
            .gap(px(12.))
            .child(picture)
            .child(div().min_w_0().child(title.truncate().typed(theme.types.bar_title).text_color(theme.colours.text)).child(artist))
            .child(buttons::like(playing, Place::Frame, cx))
            .into_any_element()
    }

    fn buttons(&self, parts: Parts, theme: &Theme, cx: &App) -> AnyElement {
        let time = |clock: &Entity<Clock>| {
            let size = StyleRefinement::default().w(px(40.)).h(px(theme.types.bar_time.line_height)).flex_none();
            clock.clone().cached(size)
        };
        let place = Place::Frame;
        div()
            .flex_none()
            .flex()
            .items_center()
            .gap(px(14.))
            .when(parts.times, |row| row.child(time(&self.times[0])))
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(6.))
                    .when(parts.modes, |row| row.child(buttons::shuffle(place, cx)))
                    .child(buttons::previous(place, cx))
                    .child(div().mx(px(6.)).child(buttons::play(place, cx)))
                    .child(buttons::next(place, cx))
                    .when(parts.modes, |row| row.child(buttons::repeat(place, cx))),
            )
            .when(parts.times, |row| row.child(time(&self.times[1])))
            .into_any_element()
    }

    fn output(&self, words: bool, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let Output { kind, ref name, ref quality, gone } = self.output;
        let (detail, colour) = if gone { (texts::output_missing().into(), theme.colours.danger) } else { (quality.clone(), theme.colours.text2) };
        let state = control("output", window, cx);
        let fill = crate::theme::fade(theme.colours.fill, state.hover);
        let button = div()
            .id("output")
            .relative()
            .min_w_0()
            .h(px(theme.sizes.output_button))
            .flex()
            .items_center()
            .gap(px(10.))
            .px(px(10.))
            .rounded(px(theme.sizes.output_button_radius))
            .bg(fill)
            .role(Role::Button)
            .aria_label(SharedString::from(texts::player_output_now(name, &detail)));
        state
            .listen(button, Some(Rc::new(open_outputs)))
            .child(icon(output_icon(kind, name), px(20.), theme.colours.text2))
            .when(words, |button| {
                button.pr(px(12.)).child(
                    div()
                        .flex_grow(1.)
                        .min_w_0()
                        .max_w(px(112.))
                        .child(div().truncate().typed(theme.types.output_title).text_color(theme.colours.text).child(name.clone()))
                        .when(!detail.is_empty(), |words| {
                            words.child(div().whitespace_nowrap().typed(theme.types.output_detail).text_color(colour).child(detail))
                        }),
                )
            })
            .child(state.ring(px(theme.sizes.output_button_radius) - px(4.), cx))
            .into_any_element()
    }
}

fn output(cx: &App) -> Output {
    let library = Music::library(cx);
    let quality = if library.player().track.is_some() { music::quality(&library.path().file) } else { String::new() };
    let output = library.output();
    Output {
        kind: output.as_ref().map_or(OutputKind::OTHER, |output| output.kind()),
        gone: output.as_ref().is_some_and(|output| !output.present()),
        name: music::output_name(output).into(),
        quality: quality.into(),
    }
}

impl Render for PlayerBar {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let parts = Parts::fitting(theme.page - 2. * sizes.bar_margin);
        let (between_groups, between_buttons) = parts.gaps(theme.page);
        let left = match Music::playing(cx).cloned() {
            Some(playing) => Self::track(&playing, parts.left, &theme, window, cx),
            None => {
                div().flex_1().typed(theme.types.bar_title).text_color(theme.colours.text3).child(texts::player_nothing_playing()).into_any_element()
            }
        };
        let inset = px(sizes.bar_progress_inset);
        let line = StyleRefinement::default().absolute().left(inset).right(inset).top(px(-12.)).h(px(24.));
        div()
            .id("player-bar")
            .role(Role::Region)
            .aria_label(texts::player_region())
            .relative()
            .size_full()
            .rounded(px(sizes.bar_radius))
            .backdrop_blur(px(effects::GLASS_BLUR))
            .bg(theme.colours.glass)
            .shadow_around(px(sizes.bar_radius), theme.colours.shadow_bar)
            .occlude()
            .pl(px(13.))
            .pr(px(18.))
            .flex()
            .items_center()
            .gap(px(between_groups))
            // First, so that the open volume lies over it.
            .child(self.position.clone().cached(line))
            .child(left)
            .child(self.buttons(parts, &theme, cx))
            .child(
                div()
                    .min_w_0()
                    .flex()
                    .items_center()
                    .justify_end()
                    .gap(px(between_buttons))
                    .when(parts.output, |right| right.flex_1().w_0().child(self.output(parts.output_name, &theme, window, cx)))
                    .child(self.volume.clone())
                    .child(
                        IconButton::new("panel", icons::QUEUE, texts::player_up_next_and_lyrics())
                            .on(Stage::panel(cx).is_some())
                            .action(|_, _, cx| Stage::turn_panel(cx)),
                    ),
            )
    }
}
