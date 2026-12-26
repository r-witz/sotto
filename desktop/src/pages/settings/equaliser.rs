//! The equaliser of the output in use: presets, and a curve with a point for each band that can be dragged.
use super::{card, section_of};
use crate::music::{self, Music};
use crate::shared::{format, texts};
use crate::theme::{Theme, Typed, fade, shadows};
use crate::ui::{ARROWS, Segments, control};
use gpui::{
    AccessibleAction, AnyElement, BorderStyle, Bounds, Context, DispatchPhase, FocusHandle, IntoElement, KeyDownEvent, MouseButton, MouseDownEvent,
    MouseMoveEvent, MouseUpEvent, Orientation, PathBuilder, Pixels, Point, Render, Role, Window, canvas, div, fill, outline, point, prelude::*, px,
    relative, size,
};
use sotto::Event;
use std::cell::Cell;
use std::rc::Rc;

const BANDS: usize = 10;
type Levels = [f32; BANDS];

/// The middle of each band, as its label says it.
const LABELS: [&str; BANDS] = ["31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"];
/// The most that a band can be raised or lowered, in dB.
const MOST: f32 = 12.;
/// How far from the middle that is, as a part of the height.
const REACH: f32 = 0.42;

/// The name of a preset, and its levels.
type Preset = (fn() -> &'static str, Levels);
const PRESETS: [Preset; 5] = [
    (texts::equaliser_flat, [0.; BANDS]),
    (texts::equaliser_bass, [7., 6., 5., 3., 1., 0., 0., 0., 0., 0.]),
    (texts::equaliser_warm, [3., 4., 3., 2., 1., 0., -1., -2., -3., -3.]),
    (texts::equaliser_voice, [-5., -4., -2., 1., 3., 4., 4., 2., 0., -2.]),
    (texts::equaliser_bright, [-1., -1., 0., 0., 0., 1., 2., 4., 5., 6.]),
];

pub struct Equaliser {
    stops: [FocusHandle; BANDS],
    /// The band that the pointer holds.
    held: Option<usize>,
    bounds: Rc<Cell<Bounds<Pixels>>>,
}

impl Equaliser {
    pub fn new(cx: &mut Context<Self>) -> Self {
        // Each output has an equaliser of its own.
        cx.subscribe(&Music::entity(cx), |_, _, event, cx| {
            if *event == Event::Outputs {
                cx.notify();
            }
        })
        .detach();
        Self { stops: std::array::from_fn(|_| cx.focus_handle()), held: None, bounds: Rc::default() }
    }

    fn set(&mut self, band: usize, level: f32, cx: &mut Context<Self>) {
        let library = Music::library(cx);
        let mut levels = library.equaliser();
        let level = level.round().clamp(-MOST, MOST);
        if levels[band] != level {
            levels[band] = level;
            library.set_equaliser(levels);
            cx.notify();
        }
    }

    fn step(&mut self, band: usize, by: f32, cx: &mut Context<Self>) {
        self.set(band, Music::library(cx).equaliser()[band] + by, cx);
    }

    /// The point of one band, with its value above it while it is moved.
    fn band(&self, band: usize, level: f32, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let theme = Theme::get(cx);
        let state = control(("band", band), window, cx);
        let focus = self.stops[band].clone();
        let (held, focused) = (self.held == Some(band), focus.is_focused(window) && window.last_input_was_keyboard());
        let side = theme.sizes.equaliser_knob * (1. + 0.25 * if held { 1. } else { state.hover });
        let label = match LABELS[band].strip_suffix('k') {
            Some(thousand) => texts::equaliser_band_thousand(thousand.parse().unwrap_or_default()),
            None => texts::equaliser_band(LABELS[band]),
        };
        let value = format::decibels(level as i32);
        let pill = (held || focused).then(|| {
            let words = div().flex_none().px(px(7.)).py(px(2.)).rounded(px(8.)).bg(theme.colours.text).text_color(theme.colours.page);
            let words = words.typed(theme.types.equaliser_value).child(value.clone());
            div().absolute().bottom(px(13.)).w_0().flex().justify_center().child(words)
        });
        let accent = theme.accent.line;
        let (more, less) = (cx.entity(), cx.entity());
        let ring = canvas(
            |_, _, _| {},
            move |place, (), window, _| {
                if focused {
                    let ring = outline(place.dilate(px(5.)), accent, BorderStyle::Solid);
                    window.paint_quad(ring.border_widths(px(2.)).corner_radii(place.size.width));
                }
            },
        );
        let knob = state.hovers(div().id(("knob", band))).absolute().left(px(-side / 2.)).top(px(-side / 2.)).size(px(side)).rounded_full();
        let knob = knob.bg(theme.colours.knob).shadow(shadows(theme.colours.shadow_equaliser_knob)).child(ring.absolute().size_full());
        div()
            .id(("band", band))
            .absolute()
            .left(relative((band as f32 + 0.5) / BANDS as f32))
            .top(relative(height_of(level)))
            .size_0()
            .role(Role::Slider)
            .aria_label(label)
            .aria_value(value)
            .aria_numeric_value(level.into())
            .aria_min_numeric_value((-MOST).into())
            .aria_max_numeric_value(MOST.into())
            .aria_orientation(Orientation::Vertical)
            .on_a11y_action(AccessibleAction::Increment, move |_, _, cx| more.update(cx, |this, cx| this.step(band, 1., cx)))
            .on_a11y_action(AccessibleAction::Decrement, move |_, _, cx| less.update(cx, |this, cx| this.step(band, -1., cx)))
            .key_context(ARROWS)
            .track_focus(&focus.tab_index(0).tab_stop(true))
            .on_key_down(cx.listener(move |this, event: &KeyDownEvent, _, cx| {
                let by = match event.keystroke.key.as_str() {
                    _ if event.keystroke.modifiers.modified() => return,
                    "up" | "right" => 1.,
                    "down" | "left" => -1.,
                    _ => return,
                };
                cx.stop_propagation();
                this.step(band, by, cx);
            }))
            .child(knob)
            .children(pill)
            .into_any_element()
    }

    /// The lines behind the points. It also follows the pointer that holds one of them.
    fn curve(&self, levels: Levels, cx: &mut Context<Self>) -> impl IntoElement + use<> {
        let theme = Theme::get(cx);
        let on = levels != [0.; BANDS];
        let (line, track) = (theme.colours.line, theme.colours.track);
        let colour = if on { theme.accent.line } else { theme.colours.text3 };
        let (place, held, this) = (self.bounds.clone(), self.held, cx.entity());
        canvas(
            move |bounds, _, _| place.set(bounds),
            move |bounds, (), window, _| {
                for band in 0..BANDS {
                    let x = bounds.left() + bounds.size.width * ((band as f32 + 0.5) / BANDS as f32) - px(0.5);
                    window.paint_quad(fill(Bounds::new(point(x, bounds.top()), size(px(1.), bounds.size.height)), line));
                }
                let zero = bounds.top() + bounds.size.height / 2.;
                window.paint_quad(fill(Bounds::new(point(bounds.left(), zero - px(0.5)), size(bounds.size.width, px(1.))), track));
                if on {
                    let mut area = PathBuilder::fill();
                    draw(&mut area, &levels, bounds);
                    area.line_to(point(bounds.right(), zero));
                    area.line_to(point(bounds.left(), zero));
                    area.close();
                    if let Ok(area) = area.build() {
                        window.paint_path(area, fade(colour, 0.16));
                    }
                }
                let mut curve = PathBuilder::stroke(px(2.5));
                draw(&mut curve, &levels, bounds);
                if let Ok(curve) = curve.build() {
                    window.paint_path(curve, colour);
                }
                let Some(band) = held else { return };
                let moving = this.clone();
                window.on_mouse_event(move |event: &MouseMoveEvent, phase, _, cx| {
                    if phase == DispatchPhase::Capture {
                        moving.update(cx, |this, cx| this.set(band, level_at(event.position, bounds), cx));
                        cx.stop_propagation();
                    }
                });
                window.on_mouse_event(move |event: &MouseUpEvent, phase, _, cx| {
                    if phase == DispatchPhase::Capture && event.button == MouseButton::Left {
                        this.update(cx, |this, cx| {
                            this.held = None;
                            cx.notify();
                        });
                    }
                });
            },
        )
        .absolute()
        .size_full()
    }
}

impl Render for Equaliser {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let library = Music::library(cx);
        let (levels, output) = (library.equaliser(), music::output_name(library.output()));
        let preset = PRESETS.iter().position(|(_, preset)| *preset == levels);
        let names = PRESETS.iter().map(|(name, _)| name()).chain(preset.is_none().then(texts::equaliser_custom));
        let this = cx.entity();
        let presets = Segments::new("presets", texts::settings_equaliser_preset(), names, preset.unwrap_or(PRESETS.len()), move |index, _, cx| {
            if let Some((_, levels)) = PRESETS.get(index) {
                Music::library(cx).set_equaliser(*levels);
                this.update(cx, |_, cx| cx.notify());
            }
        });
        let take = |this: &mut Self, event: &MouseDownEvent, window: &mut Window, cx: &mut Context<Self>| {
            window.prevent_default();
            cx.stop_propagation();
            let bounds = this.bounds.get();
            let band = band_at(event.position, bounds);
            this.held = Some(band);
            this.set(band, level_at(event.position, bounds), cx);
            cx.notify();
        };
        let points: Vec<_> = levels.into_iter().enumerate().map(|(band, level)| self.band(band, level, window, cx)).collect();
        let graph = div()
            .id("curve")
            .relative()
            .h(px(theme.sizes.equaliser_height))
            .cursor_ns_resize()
            .on_mouse_down(MouseButton::Left, cx.listener(take))
            .child(self.curve(levels, cx))
            .children(points);
        let labels = LABELS.map(|label| div().flex_1().flex().justify_center().child(label));
        let labels = div().mt(px(9.)).flex().typed(theme.types.equaliser_label).text_color(theme.colours.text2).children(labels);
        let content = card(&theme).pt(px(16.)).pb(px(14.)).child(presets.compact()).child(div().mt(px(20.)).mx(px(-4.)).child(graph).child(labels));
        section_of(texts::settings_equaliser(), Some(output.into()), content, &theme)
    }
}

/// Where a level is drawn, as a part of the height.
fn height_of(level: f32) -> f32 {
    0.5 - level / MOST * REACH
}

fn level_at(at: Point<Pixels>, bounds: Bounds<Pixels>) -> f32 {
    (0.5 - (at.y - bounds.top()) / bounds.size.height) / REACH * MOST
}

/// The band nearest to the pointer.
fn band_at(at: Point<Pixels>, bounds: Bounds<Pixels>) -> usize {
    let part = (at.x - bounds.left()) / bounds.size.width;
    ((part * BANDS as f32).max(0.) as usize).min(BANDS - 1)
}

/// A smooth line through the points of all bands, level at both ends.
fn draw(path: &mut PathBuilder, levels: &Levels, bounds: Bounds<Pixels>) {
    let at = |x: f32, level: f32| point(bounds.left() + bounds.size.width * x, bounds.top() + bounds.size.height * height_of(level));
    let mut points = vec![at(0., levels[0])];
    points.extend(levels.iter().enumerate().map(|(band, &level)| at((band as f32 + 0.5) / BANDS as f32, level)));
    points.push(at(1., levels[BANDS - 1]));
    path.move_to(points[0]);
    for index in 1..points.len() {
        let (from, to) = (points[index - 1], points[index]);
        let (before, after) = (points[index.saturating_sub(2)], points[(index + 1).min(points.len() - 1)]);
        path.cubic_bezier_to(to, from + (to - before) * (1. / 6.), to - (after - from) * (1. / 6.));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_pointer_finds_its_band_and_level() {
        let bounds = Bounds::new(point(px(100.), px(50.)), size(px(400.), px(200.)));
        assert_eq!(band_at(point(px(100.), px(0.)), bounds), 0);
        assert_eq!(band_at(point(px(0.), px(0.)), bounds), 0);
        assert_eq!(band_at(point(px(259.), px(0.)), bounds), 3);
        assert_eq!(band_at(point(px(900.), px(0.)), bounds), 9);
        for level in [-12., -3., 0., 7., 12.] {
            let y = bounds.top() + bounds.size.height * height_of(level);
            assert!((level_at(point(px(0.), y), bounds) - level).abs() < 0.01);
        }
    }
}
