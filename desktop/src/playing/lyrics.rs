//! The lyrics of the track that plays. The line that is sung is bright and stays in view.
use super::{Place, Side, Stage};
use crate::music::Music;
use crate::shared::texts;
use crate::shared::tokens::{TypeStyle, durations};
use crate::theme::{Theme, Typed, mix};
use crate::ui::motion::{Glide, ease, settle};
use crate::ui::{LIST, Scrollbar, bars_of};
use gpui::{
    AccessibleAction, AnyElement, App, BorderStyle, Context, Div, FocusHandle, Font, FontWeight, KeyDownEvent, MouseButton, Pixels, Render, Role,
    ScrollHandle, SharedString, Size, Task, TextRun, Window, canvas, div, outline, point, prelude::*, px,
};
use sotto::{Event, TrackId};
use std::collections::HashMap;
use std::task::Poll;
use std::time::{Duration, Instant};

/// Where the line that is sung stands, as a part of the height.
const PLACE: f32 = 0.36;
/// The height of an empty line between two verses.
const GAP: f32 = 20.;
/// After the user moved the lyrics by hand, they stay where they are for this time.
const PEACE: Duration = Duration::from_secs(4);
/// Loading shows only after this time.
const PATIENCE: Duration = Duration::from_millis(400);

struct Line {
    text: SharedString,
    /// When it is sung, in ms.
    at: Option<u32>,
}

enum State {
    Loading,
    None,
    Lines(Vec<Line>),
}

pub struct Lyrics {
    place: Place,
    track: Option<TrackId>,
    state: State,
    asked: Instant,
    /// The upper edge and the height of every line, for this width.
    places: Vec<(f32, f32)>,
    /// The size of the box for which the places are right.
    fits: Size<Pixels>,
    current: Option<usize>,
    /// Lines that are changing their colour: 1 is bright.
    lit: HashMap<usize, Glide>,
    /// The line that the arrow keys chose.
    active: Option<usize>,
    focus: FocusHandle,
    scroll: ScrollHandle,
    moving: Glide,
    /// Where this view left the lyrics. They are somewhere else when the user moved them.
    left_at: f32,
    alone_until: Option<Instant>,
    visible: bool,
    _next: Task<()>,
}

impl Lyrics {
    pub fn new(place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Track(_) | Event::Source => this.load(cx),
            Event::Lyrics(track) if track.is_none() || *track == this.track => this.load(cx),
            Event::Player => this.follow(cx),
            _ => {}
        })
        .detach();
        cx.observe(&Stage::entity(cx), |this, _, cx| {
            if this.shown(cx) {
                this.load(cx);
            }
        })
        .detach();
        let this = cx.weak_entity();
        window
            .observe_window_visibility(move |_, window, cx| {
                let visible = window.is_visible();
                let _ = this.update(cx, |this, cx| {
                    this.visible = visible;
                    this.follow(cx);
                });
            })
            .detach();
        let mut lyrics = Self {
            place,
            track: None,
            state: State::None,
            asked: Instant::now(),
            places: Vec::new(),
            fits: Size::default(),
            current: None,
            lit: HashMap::new(),
            active: None,
            focus: cx.focus_handle(),
            scroll: ScrollHandle::new(),
            moving: Glide::new(0.),
            left_at: 0.,
            alone_until: None,
            visible: true,
            _next: Task::ready(()),
        };
        lyrics.load(cx);
        lyrics
    }

    pub fn focus(&self) -> &FocusHandle {
        &self.focus
    }

    /// Whether anybody can see them.
    fn shown(&self, cx: &App) -> bool {
        match self.place {
            Place::Frame => !Stage::page(cx) && Stage::panel(cx) == Some(Side::Lyrics),
            Place::Page => Stage::page(cx) && Stage::beside(cx) == Some(Side::Lyrics),
        }
    }

    /// Asks for the lyrics of the track that plays, as soon as somebody wants to read them.
    fn load(&mut self, cx: &mut Context<Self>) {
        if !self.shown(cx) {
            self._next = Task::ready(());
            return;
        }
        let track = Music::player(cx).track;
        let another = track != self.track;
        if another {
            self.track = track;
            self.asked = Instant::now();
            self.state = State::Loading;
        }
        if matches!(self.state, State::Loading) {
            self.state = match track.map(|track| Music::library(cx).lyrics(track)) {
                Some(Poll::Pending) => State::Loading,
                Some(Poll::Ready(Ok(found))) => {
                    let times = found.times();
                    let line = |(index, text): (usize, &str)| Line {
                        text: text.trim().to_owned().into(),
                        at: times.and_then(|times| times.get(index).copied()),
                    };
                    State::Lines(found.lines().enumerate().map(line).collect())
                }
                _ => State::None,
            };
            self.places.clear();
            self.lit.clear();
            (self.current, self.active, self.alone_until) = (None, None, None);
        }
        self.follow(cx);
        cx.notify();
    }

    fn lines(&self) -> &[Line] {
        if let State::Lines(lines) = &self.state { lines } else { &[] }
    }

    /// Lights the line that is sung now, and wakes up at the next one.
    fn follow(&mut self, cx: &mut Context<Self>) {
        self._next = Task::ready(());
        if !self.shown(cx) {
            return;
        }
        let player = Music::player(cx);
        let now = player.position_now();
        let (current, next) = sung(self.lines().iter().map(|line| line.at.filter(|_| !line.text.is_empty())), now);
        if current != self.current {
            for (line, to) in [(self.current, 0.), (current, 1.)] {
                if let Some(line) = line {
                    self.lit.entry(line).or_insert_with(|| Glide::new(1. - to)).go(to, durations::LYRIC, ease, cx);
                }
            }
            self.current = current;
            if self.alone_until.is_none_or(|until| until < Instant::now()) {
                self.alone_until = None;
                self.bring(true, cx);
            }
            cx.notify();
        }
        let Some(next) = next.filter(|_| player.playing && !player.waiting && self.visible) else { return };
        let wait = Duration::from_secs_f64((f64::from(next) - now).max(0.) / 1000. + 0.002);
        self._next = cx.spawn(async move |this, cx| {
            cx.background_executor().timer(wait).await;
            let _ = this.update(cx, |this, cx| this.follow(cx));
        });
    }

    /// Brings the line that is sung to its place.
    fn bring(&mut self, gently: bool, cx: &App) {
        let page = f32::from(self.scroll.bounds().size.height);
        let Some(&(top, _)) = self.current.and_then(|line| self.places.get(line)) else { return };
        let to = (top - page * PLACE).clamp(0., self.most(page, cx));
        if gently && page > 0. {
            self.moving = Glide::new(f32::from(-self.scroll.offset().y));
            self.moving.go(to, durations::COVER_MOVE, settle, cx);
        } else {
            self.moving = Glide::new(to);
            self.set(to);
        }
    }

    fn set(&mut self, to: f32) {
        self.left_at = to;
        self.scroll.set_offset(point(px(0.), px(-to)));
    }

    /// How far the lyrics can be moved in a page of this height.
    fn most(&self, page: f32, cx: &App) -> f32 {
        let end = self.places.last().map_or(0., |(top, height)| top + height);
        (end + self.space(page, cx).1 - page).max(0.)
    }

    /// The space above and below the lines.
    fn space(&self, page: f32, cx: &App) -> (f32, f32) {
        match self.place {
            Place::Frame => (12., 60.),
            // The first and the last line can stand in the same place as all others.
            Place::Page if self.lines().iter().any(|line| line.at.is_some()) => (page * PLACE, page * (1. - PLACE)),
            Place::Page => (Theme::get(cx).sizes.panel_margin + 26., 60.),
        }
    }

    fn style(&self, theme: &Theme) -> (TypeStyle, f32, f32) {
        match self.place {
            Place::Frame => (theme.types.lyric, 6., 20.),
            Place::Page => (theme.types.lyric_large, 7., 0.),
        }
    }

    /// Finds out how many rows every line takes in this width.
    fn arrange(&mut self, width: Pixels, page: f32, window: &Window, cx: &App) {
        let (style, around, _) = self.style(&Theme::get(cx));
        let font = Font { family: style.family.into(), weight: FontWeight(style.weight), ..window.text_style().font() };
        let rows = |text: &SharedString| {
            let run =
                TextRun { len: text.len(), font: font.clone(), color: gpui::black(), background_color: None, underline: None, strikethrough: None };
            let shaped = window.text_system().shape_text(text.clone(), px(style.size), &[run], Some(width), None);
            shaped.map_or(1, |lines| lines.iter().map(|line| line.wrap_boundaries().len() + 1).sum::<usize>())
        };
        let mut top = self.space(page, cx).0;
        let places = self.lines().iter().map(|line| {
            let height = if line.text.is_empty() { GAP } else { rows(&line.text) as f32 * style.line_height + 2. * around };
            let place = (top, height);
            top += height;
            place
        });
        self.places = places.collect();
    }

    /// Goes to the time of a line.
    fn go(&mut self, line: usize, cx: &mut Context<Self>) {
        if let Some(at) = self.lines().get(line).and_then(|line| line.at) {
            self.alone_until = None;
            let library = Music::library(cx);
            library.seek(at);
            library.set_playing(true);
        }
    }

    fn key(&mut self, event: &KeyDownEvent, _: &mut Window, cx: &mut Context<Self>) {
        if event.keystroke.modifiers.modified() {
            return;
        }
        let page = f32::from(self.scroll.bounds().size.height);
        let step = match event.keystroke.key.as_str() {
            "up" => -1,
            "down" => 1,
            "pageup" | "pagedown" | "home" | "end" => {
                let now = f32::from(-self.scroll.offset().y);
                let to = match event.keystroke.key.as_str() {
                    "home" => 0.,
                    "end" => f32::MAX,
                    "pageup" => now - page * 0.85,
                    _ => now + page * 0.85,
                };
                self.scroll.set_offset(point(px(0.), px(-to.clamp(0., self.most(page, cx)))));
                cx.notify();
                return cx.stop_propagation();
            }
            "enter" => {
                if let Some(line) = self.active {
                    self.go(line, cx);
                    cx.stop_propagation();
                }
                return;
            }
            _ => return,
        };
        cx.stop_propagation();
        let lines = self.lines();
        let mut line = self.active.or(self.current).map_or(if step > 0 { 0 } else { lines.len() as isize - 1 }, |line| line as isize + step);
        while lines.get(line as usize).is_some_and(|line| line.text.is_empty()) {
            line += step;
        }
        let Some(&(top, height)) = usize::try_from(line).ok().and_then(|line| self.places.get(line)) else { return };
        self.active = Some(line as usize);
        let now = f32::from(-self.scroll.offset().y);
        let to = now.clamp((top + height + 60. - page).max(0.), (top - 60.).max(0.).max(top + height + 60. - page));
        let to = to.min(self.most(page, cx));
        self.moving = Glide::new(to);
        self.set(to);
        self.alone_until = Some(Instant::now() + PEACE);
        cx.notify();
    }

    fn line(&self, index: usize, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let line = &self.lines()[index];
        let (style, around, side) = self.style(theme);
        let (top, height) = self.places[index];
        let colours = theme.colours;
        let light = self.lit.get(&index).map_or(0., |glide| glide.draw(window));
        // Without times no line is brighter than the others, and all of them are there to be read.
        let still = if self.current.is_none() && line.at.is_none() { colours.text2 } else { colours.text3 };
        let marked = self.active == Some(index) && self.focus.is_focused(window) && window.last_input_was_keyboard();
        let (hover, ring) = (colours.text2, colours.text);
        let row = div()
            .id(("line", index))
            .absolute()
            .top(px(top))
            .left(px(side))
            .right(px(side))
            .h(px(height))
            .py(px(around))
            .typed(style)
            .text_color(mix(still, colours.text, light))
            .role(Role::ListItem)
            .aria_label(line.text.clone())
            .aria_selected(self.current == Some(index))
            .when(marked, |row| {
                row.aria_active_descendant().child(
                    canvas(
                        |_, _, _| {},
                        move |bounds, (), window, _| {
                            let ring = outline(bounds.dilate(px(4.)), ring, BorderStyle::Solid);
                            window.paint_quad(ring.border_widths(px(2.)).corner_radii(px(10.)));
                        },
                    )
                    .absolute()
                    .top_0()
                    .left_0()
                    .size_full(),
                )
            })
            .child(line.text.clone());
        if line.at.is_none() {
            return row.into_any_element();
        }
        row.cursor_pointer()
            .when(light == 0., |row| row.hover(move |style| style.text_color(hover)))
            .on_mouse_down(MouseButton::Left, |_, window, _| window.prevent_default())
            .on_click(cx.listener(move |lyrics, _, _, cx| lyrics.go(index, cx)))
            .on_a11y_action(AccessibleAction::Click, {
                let this = cx.entity();
                move |_, _, cx| this.update(cx, |lyrics, cx| lyrics.go(index, cx))
            })
            .into_any_element()
    }
}

/// The last line that has begun, and when the next one begins. Lines without a time do not count.
fn sung(times: impl Iterator<Item = Option<u32>>, now: f64) -> (Option<usize>, Option<u32>) {
    let mut current = None;
    for (index, at) in times.enumerate() {
        match at {
            Some(at) if f64::from(at) <= now => current = Some(index),
            Some(at) => return (current, Some(at)),
            None => {}
        }
    }
    (current, None)
}

impl Render for Lyrics {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        // The box has the focus also without lines, for the lyrics of the next track.
        let around = div().size_full().track_focus(&self.focus);
        let nothing = Music::playing(cx).is_none();
        let none = |around: Div| {
            let around = if self.place == Place::Frame { around.px(px(20.)).pt(px(32.)) } else { around.flex().items_center() };
            around
                .typed(theme.types.body)
                .text_color(theme.colours.text2)
                .child(if nothing { texts::player_nothing_playing() } else { texts::player_no_lyrics() })
                .into_any_element()
        };
        match &self.state {
            State::None => return none(around),
            State::Lines(lines) if lines.is_empty() => return none(around),
            State::Loading => {
                let left = PATIENCE.saturating_sub(self.asked.elapsed());
                if left.is_zero() {
                    return around.p(px(24.)).child(bars_of(20., true, theme.colours.text2, cx)).into_any_element();
                }
                self._next = cx.spawn(async move |this, cx| {
                    cx.background_executor().timer(left).await;
                    let _ = this.update(cx, |_, cx| cx.notify());
                });
                return around.into_any_element();
            }
            State::Lines(_) => {}
        }
        let view = self.scroll.bounds().size;
        let page = f32::from(view.height);
        let side = self.style(&theme).2;
        let width = view.width - px(2. * side);
        if width > px(0.) && (view != self.fits || self.places.len() != self.lines().len()) {
            self.fits = view;
            self.arrange(width, page, window, cx);
            self.bring(false, cx);
        }
        let now = f32::from(-self.scroll.offset().y);
        if (now - self.left_at).abs() > 0.5 {
            // The wheel or the bar at the side.
            self.left_at = now;
            self.moving = Glide::new(now);
            self.alone_until = Some(Instant::now() + PEACE);
        } else if !self.moving.resting() {
            let to = self.moving.draw(window);
            self.set(to);
        } else if self.moving.target() != self.left_at {
            self.set(self.moving.target());
        }
        self.lit.retain(|_, glide| !glide.resting() || glide.target() > 0.);
        let above = f32::from(-self.scroll.offset().y);
        let first = self.places.partition_point(|(top, height)| top + height < above - 80.);
        let last = self.places.partition_point(|(top, _)| *top < above + page + 80.);
        let lines: Vec<_> =
            (first..last).filter(|&index| !self.lines()[index].text.is_empty()).map(|index| self.line(index, &theme, window, cx)).collect();
        let end = self.places.last().map_or(0., |(top, height)| top + height) + self.space(page, cx).1;
        if width <= px(0.) {
            // The size of the box is known after its first frame.
            window.request_animation_frame();
        }
        div()
            .size_full()
            .relative()
            .child(
                div()
                    .id("lyrics")
                    .role(Role::List)
                    .key_context(LIST)
                    .aria_label(texts::player_lyrics())
                    .track_focus(&self.focus.clone().tab_index(0).tab_stop(true))
                    .on_key_down(cx.listener(Self::key))
                    .size_full()
                    .overflow_y_scroll()
                    .track_scroll(&self.scroll)
                    .child(div().relative().w_full().h(px(end)).children(lines)),
            )
            .child(Scrollbar::new("lyrics-bar", &self.scroll).inset(8., 20.).quiet(self.alone_until.is_none()))
            .into_any_element()
    }
}

#[cfg(test)]
mod tests {
    use super::sung;

    #[test]
    fn finds_the_line_that_is_sung() {
        let times = [Some(1000), None, Some(4000), Some(4000), Some(9000)];
        let at = |now: f64| sung(times.into_iter(), now);
        assert_eq!(at(0.), (None, Some(1000)));
        assert_eq!(at(1000.), (Some(0), Some(4000)));
        assert_eq!(at(3999.), (Some(0), Some(4000)));
        assert_eq!(at(4000.), (Some(3), Some(9000)), "two lines at the same time: the last one");
        assert_eq!(at(60_000.), (Some(4), None));
        assert_eq!(sung([None, None].into_iter(), 5.), (None, None), "lyrics without times");
    }
}
