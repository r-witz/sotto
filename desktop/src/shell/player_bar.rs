//! The player bar at the bottom: what plays, the buttons, the position, the output and the volume.
use super::volume::Volume;
use crate::menus;
use crate::music::{self, Music, Playing};
use crate::router::{Route, Router};
use crate::shared::tokens::effects;
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed, shadows};
use crate::ui::{Ground, IconButton, Slide, Slider, SliderState, control, cover, icon, shadow_around};
use gpui::{
    AnyElement, App, Bounds, Context, Entity, IntoElement, Pixels, Render, Role, SharedString, StyleRefinement, Task, Window, div, prelude::*, px,
};
use sotto::{Event, Repeat};
use std::rc::Rc;
use std::time::Duration;

pub struct PlayerBar {
    position: Entity<Position>,
    times: [Entity<Clock>; 2],
    volume: Entity<Volume>,
    /// The name of the output, and the format of what it plays.
    output: (SharedString, SharedString),
}

impl PlayerBar {
    pub fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        let position = cx.new(|cx| Position::new(window, cx));
        let times = [false, true].map(|left| cx.new(|cx| Clock::new(left, position.clone(), cx)));
        let volume = cx.new(Volume::new);
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Player | Event::Track(_) | Event::Likes(_) | Event::Outputs | Event::Queue | Event::Source | Event::Library => {
                this.output = output_words(cx);
                cx.notify();
            }
            _ => {}
        })
        .detach();
        Self { position, times, volume, output: output_words(cx) }
    }

    fn track(playing: &Playing, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let sizes = theme.sizes;
        let state = control("bar-cover", window, cx);
        let picture = div().id("bar-cover").relative().flex_none().size(px(sizes.bar_cover)).role(Role::Button).aria_label(playing.title.clone());
        let album = playing.album;
        let open: crate::ui::Action = Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| {
            if let Some(album) = album {
                Router::go(Route::Album(album), window, cx);
            }
        });
        let picture = state
            .listen(picture, album.map(|_| open))
            .child(cover(playing.cover, px(sizes.bar_cover), sizes.bar_cover_radius).plain())
            .child(state.ring(px(sizes.bar_cover_radius), cx));
        let artist = div().truncate().typed(theme.types.bar_detail).text_color(theme.colours.text2).child(playing.artist_name.clone());
        div()
            .flex_1()
            .w_0()
            .min_w_0()
            .flex()
            .items_center()
            .gap(px(12.))
            .child(picture)
            .child(
                div()
                    .min_w_0()
                    .child(div().truncate().typed(theme.types.bar_title).text_color(theme.colours.text).child(playing.title.clone()))
                    .child(artist),
            )
            .child(
                IconButton::new("bar-like", if playing.liked { icons::HEART_FILL } else { icons::HEART }, texts::player_like())
                    .on(playing.liked)
                    .action(|_, _, cx| Music::like_playing(cx)),
            )
            .into_any_element()
    }

    fn buttons(&self, page: f32, theme: &Theme, cx: &mut Context<Self>) -> AnyElement {
        let player = Music::player(cx);
        let nothing = player.track.is_none();
        let (repeat_icon, repeat_text) = match player.repeat {
            Repeat::ONE => (icons::REPEAT_ONE, texts::player_repeat_one()),
            Repeat::ALL => (icons::REPEAT, texts::player_repeat_all()),
            _ => (icons::REPEAT, texts::player_repeat_off()),
        };
        // A narrow page keeps only the buttons that everybody needs.
        let all = page > 640.;
        let time = |clock: &Entity<Clock>| {
            let size = StyleRefinement::default().w(px(40.)).h(px(theme.types.bar_time.line_height)).flex_none();
            clock.clone().cached(size)
        };
        let play = if player.playing { (icons::PAUSE, texts::player_pause()) } else { (icons::PLAY, texts::player_play()) };
        div()
            .flex_none()
            .flex()
            .items_center()
            .gap(px(14.))
            .when(all, |row| row.child(time(&self.times[0])))
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(6.))
                    .when(all, |row| {
                        row.child(IconButton::new("shuffle", icons::SHUFFLE, texts::player_shuffle()).on(player.shuffle).action(move |_, _, cx| {
                            Music::library(cx).set_shuffle(!player.shuffle);
                        }))
                    })
                    .child(
                        IconButton::new("previous", icons::PREVIOUS, texts::player_previous())
                            .off(!player.can_previous)
                            .action(|_, _, cx| Music::library(cx).previous()),
                    )
                    .child(
                        div().mx(px(6.)).child(
                            IconButton::new("play", play.0, play.1)
                                .size(theme.sizes.bar_play, 19.)
                                .ground(Ground::Play)
                                .off(nothing)
                                .action(|_, _, cx| Music::toggle(cx)),
                        ),
                    )
                    .child(
                        IconButton::new("next", icons::NEXT, texts::player_next()).off(!player.can_next).action(|_, _, cx| Music::library(cx).next()),
                    )
                    .when(all, |row| {
                        row.child(
                            IconButton::new("repeat", repeat_icon, repeat_text)
                                .on(player.repeat != Repeat::OFF)
                                .action(|_, _, cx| Music::turn_repeat(cx)),
                        )
                    }),
            )
            .when(all, |row| row.child(time(&self.times[1])))
            .into_any_element()
    }

    fn output(&self, page: f32, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let (name, quality) = self.output.clone();
        let state = control("output", window, cx);
        let fill = crate::theme::fade(theme.colours.fill, state.hover);
        let words = page > 820.;
        let button = div()
            .id("output")
            .relative()
            .h(px(theme.sizes.output_button))
            .flex()
            .items_center()
            .gap(px(10.))
            .px(px(10.))
            .rounded(px(theme.sizes.output_button_radius))
            .bg(fill)
            .role(Role::Button)
            .aria_label(SharedString::from(texts::player_output_now(&name, &quality)));
        state
            .listen(button, Some(Rc::new(menus::open_outputs)))
            .child(icon(menus::output_icon(&name), px(20.), theme.colours.text2))
            .when(words, |button| {
                button.pr(px(12.)).child(
                    div()
                        .max_w(px(112.))
                        .child(div().truncate().typed(theme.types.output_title).text_color(theme.colours.text).child(name))
                        .child(div().truncate().typed(theme.types.output_detail).text_color(theme.colours.text2).child(quality)),
                )
            })
            .child(state.ring(px(theme.sizes.output_button_radius) - px(4.), cx))
            .into_any_element()
    }
}

/// The output, and what it gets.
fn output_words(cx: &App) -> (SharedString, SharedString) {
    let library = Music::library(cx);
    let quality = if library.player().track.is_some() { music::quality(&library.path().file) } else { String::new() };
    (music::output_name(library.output()).into(), quality.into())
}

impl Render for PlayerBar {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let page = f32::from(window.viewport_size().width) - sizes.sidebar;
        let left = match Music::playing(cx).cloned() {
            Some(playing) => Self::track(&playing, &theme, window, cx),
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
            .shadow(shadows(theme.colours.shadow_bar).into_iter().filter(|shadow| shadow.inset).collect())
            .occlude()
            .pl(px(13.))
            .pr(px(18.))
            .flex()
            .items_center()
            .gap(px(if page <= 1010. { 16. } else { 20. }))
            .child(shadow_around(px(sizes.bar_radius), theme.colours.shadow_bar))
            .child(left)
            .child(self.buttons(page, &theme, cx))
            .child(
                div()
                    .flex_1()
                    .w_0()
                    .min_w_0()
                    .flex()
                    .items_center()
                    .justify_end()
                    .gap(px(10.))
                    .child(self.output(page, &theme, window, cx))
                    .child(self.volume.clone()),
            )
            .child(self.position.clone().cached(line))
    }
}

/// The line does not grow more often than this, in ms.
const STEP: f64 = 250.;

/// The line on the upper edge that shows and changes the position in the track.
///
/// It wakes up only when the line has grown by a pixel of the screen or a second has passed, and not at all while nothing
/// plays or nobody can see the window.
pub struct Position {
    slider: Entity<SliderState>,
    width: f32,
    visible: bool,
    _tick: Task<()>,
}

/// Another second has begun, or the user holds the line somewhere else.
struct Second;
impl gpui::EventEmitter<Second> for Position {}

impl Position {
    fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| {
            if matches!(event, Event::Player | Event::Track(_) | Event::Source) {
                this.tick(cx);
            }
        })
        .detach();
        let this = cx.weak_entity();
        window
            .observe_window_visibility(move |_, window, cx| {
                let visible = window.is_visible();
                let _ = this.update(cx, |this, cx| {
                    this.visible = visible;
                    this.tick(cx);
                });
            })
            .detach();
        let slider = cx.new(SliderState::new);
        let mut position = Self { slider, width: 0., visible: true, _tick: Task::ready(()) };
        position.tick(cx);
        position
    }

    /// Draws the line and the times, and plans when they change again.
    fn tick(&mut self, cx: &mut Context<Self>) {
        cx.notify();
        cx.emit(Second);
        let player = Music::player(cx);
        if !player.playing || player.waiting || !self.visible {
            self._tick = Task::ready(());
            return;
        }
        self._tick = cx.spawn(async move |this, cx| {
            loop {
                let Ok(wait) = this.read_with(cx, |this, cx| this.next_change(cx)) else { return };
                cx.background_executor().timer(wait).await;
                let changed = this.update(cx, |_, cx| {
                    cx.notify();
                    cx.emit(Second);
                });
                if changed.is_err() {
                    return;
                }
            }
        });
    }

    /// How long until the line is a pixel longer or the next second begins.
    fn next_change(&self, cx: &App) -> Duration {
        let player = Music::player(cx);
        let now = player.position_now();
        let second = 1000. - now % 1000.;
        let pixel = if self.width > 0. && player.length > 0 { f64::from(player.length) / f64::from(self.width) } else { 1000. };
        let pixel = pixel - now % pixel;
        // The line grows by a pixel or two at a time: smaller steps cost battery, and nobody sees them. A little later than the exact time,
        // so that the new second is certain to be there.
        Duration::from_secs_f64((second.min(pixel.max(STEP)) + 1.) / 1000.)
    }

    /// The position in ms, or where the user holds the line.
    fn now(&self, cx: &App) -> (f64, u32) {
        let player = Music::player(cx);
        let held = self.slider.read(cx).held.map(|held| f64::from(held) * f64::from(player.length));
        (held.unwrap_or_else(|| player.position_now()), player.length)
    }
}

impl Render for Position {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let player = Music::player(cx);
        if player.track.is_none() || player.length == 0 {
            return div().into_any_element();
        }
        let sizes = theme.sizes;
        let bar = f32::from(window.viewport_size().width) - sizes.sidebar - 2. * (sizes.bar_margin + sizes.bar_progress_inset);
        self.width = bar * window.scale_factor();
        let (now, length) = self.now(cx);
        let this = cx.entity();
        Slider::new("position", &self.slider, texts::player_position(), (now / f64::from(length)) as f32, move |slide, _, cx| {
            match slide {
                Slide::To(_) => {}
                Slide::Set(value) => Music::library(cx).seek((f64::from(value) * f64::from(length)) as u32),
                Slide::Step(step) => Music::skip(f64::from(step) * super::SKIP, cx),
            }
            this.update(cx, |_, cx| cx.emit(Second));
        })
        .spoken(texts::player_position_value(&format::time(now as u64), &format::time(length.into())))
        .thick(sizes.bar_progress, sizes.bar_progress_hover)
        .knob(sizes.bar_progress_knob, false)
        .bubble(move |value| format::time((f64::from(value) * f64::from(length)) as u64))
        .into_any_element()
    }
}

/// The time since the beginning of the track, or the time that is left.
struct Clock {
    left: bool,
    position: Entity<Position>,
    shown: String,
}

impl Clock {
    fn new(left: bool, position: Entity<Position>, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&position, |this, _, _: &Second, cx| {
            // Most of the time the text is still the same, and nothing has to be drawn.
            let text = this.text(cx);
            if text != this.shown {
                this.shown = text;
                cx.notify();
            }
        })
        .detach();
        let mut clock = Self { left, position, shown: String::new() };
        clock.shown = clock.text(cx);
        clock
    }

    fn text(&self, cx: &App) -> String {
        let (now, length) = self.position.read(cx).now(cx);
        if length == 0 {
            return String::new();
        }
        // Whole seconds of both sides add up to the length of the track.
        let seconds = now as u64 / 1000 * 1000;
        if self.left { format::time_left(u64::from(length).saturating_sub(seconds)) } else { format::time(seconds) }
    }
}

impl Render for Clock {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let line = div().w_full().typed(theme.types.bar_time).text_color(theme.colours.text2).whitespace_nowrap();
        if self.left { line.child(self.shown.clone()) } else { line.text_right().child(self.shown.clone()) }
    }
}
