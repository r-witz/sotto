//! The position in the track: a line that can be dragged, and the two times.
use super::{Place, Stage};
use crate::music::Music;
use crate::shared::{format, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Slide, Slider, SliderState};
use gpui::{App, Context, Entity, EventEmitter, IntoElement, Render, Task, Window, div, prelude::*};
use sotto::Event;
use std::time::Duration;

/// How far an arrow key moves within a track, in seconds.
pub const SKIP: f64 = 10.;

/// The line does not grow more often than this, in ms.
const STEP: f64 = 250.;

/// The line that shows and changes the position in the track.
///
/// It wakes up only when the line has grown by a pixel of the screen or a second has passed, and not at all while nothing
/// plays or nobody can see the window.
pub struct Position {
    place: Place,
    slider: Entity<SliderState>,
    /// Pixels of the screen for each pixel of the design.
    scale: f32,
    visible: bool,
    _tick: Task<()>,
}

/// Another second has begun, or the user holds the line somewhere else.
pub struct Second;
impl EventEmitter<Second> for Position {}

impl Position {
    pub fn new(place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| {
            if matches!(event, Event::Player | Event::Track(_) | Event::Source) {
                this.tick(cx);
            }
        })
        .detach();
        // Only one of the two lines is on screen.
        cx.observe(&Stage::entity(cx), |this, _, cx| this.tick(cx)).detach();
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
        let mut position = Self { place, slider, scale: window.scale_factor(), visible: true, _tick: Task::ready(()) };
        position.tick(cx);
        position
    }

    /// Draws the line and the times, and plans when they change again.
    fn tick(&mut self, cx: &mut Context<Self>) {
        let shown = Stage::page(cx) == (self.place == Place::Page);
        if shown {
            cx.notify();
            cx.emit(Second);
        }
        let player = Music::player(cx);
        if !player.playing || player.waiting || !self.visible || !shown {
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
        let width = f64::from(f32::from(self.slider.read(cx).length()) * self.scale);
        let pixel = if width > 0. && player.length > 0 { f64::from(player.length) / width } else { 1000. };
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
        self.scale = window.scale_factor();
        let theme = Theme::get(cx);
        let player = Music::player(cx);
        if player.track.is_none() || player.length == 0 {
            return div().into_any_element();
        }
        let sizes = theme.sizes;
        let (now, length) = self.now(cx);
        let this = cx.entity();
        let slider = Slider::new("position", &self.slider, texts::player_position(), (now / f64::from(length)) as f32, move |slide, _, cx| {
            match slide {
                Slide::To(_) => {}
                Slide::Set(value) => Music::library(cx).seek((f64::from(value) * f64::from(length)) as u32),
                Slide::Step(step) => Music::skip(f64::from(step) * SKIP, cx),
            }
            this.update(cx, |_, cx| cx.emit(Second));
        })
        .spoken(texts::player_position_value(&format::time(now as u64), &format::time(length.into())))
        .bubble(move |value| format::time((f64::from(value) * f64::from(length)) as u64));
        match self.place {
            Place::Frame => slider.thick(sizes.bar_progress, sizes.bar_progress_hover).knob(sizes.bar_progress_knob, false),
            Place::Page => slider.thick(sizes.now_progress, sizes.now_progress).knob(sizes.now_knob, true),
        }
        .into_any_element()
    }
}

/// The time since the beginning of the track, or the time that is left.
pub struct Clock {
    place: Place,
    left: bool,
    position: Entity<Position>,
    shown: String,
}

impl Clock {
    pub fn new(place: Place, left: bool, position: Entity<Position>, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&position, |this, _, _: &Second, cx| {
            // Most of the time the text is still the same, and nothing has to be drawn.
            let text = this.text(cx);
            if text != this.shown {
                this.shown = text;
                cx.notify();
            }
        })
        .detach();
        let mut clock = Self { place, left, position, shown: String::new() };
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
        let style = if self.place == Place::Page { theme.types.now_time } else { theme.types.bar_time };
        let line = div().w_full().typed(style).text_color(theme.colours.text2).whitespace_nowrap().child(self.shown.clone());
        // In the bar both times lean towards the buttons, on the page towards the edges of the line.
        if self.left == (self.place == Place::Page) { line.text_right() } else { line }
    }
}
