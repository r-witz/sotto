//! A line that shows a value and lets the user drag it: the position in a track, the volume, the equaliser.
use super::ARROWS;
use super::motion::{Glide, settle};
use crate::shared::tokens::durations;
use crate::theme::{Theme, Typed, shadows};
use gpui::{
    AccessibleAction, App, Bounds, Context, DispatchPhase, ElementId, Entity, FocusHandle, IntoElement, KeyDownEvent, MouseButton, MouseMoveEvent,
    MouseUpEvent, Orientation, Pixels, Point, RenderOnce, Role, ScrollDelta, SharedString, Window, canvas, div, fill, prelude::*, px,
};
use std::cell::Cell;
use std::rc::Rc;

/// What the user does with a slider.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Slide {
    /// Still holding it.
    To(f32),
    /// Let go here.
    Set(f32),
    /// An arrow key or the wheel: up or down by this many steps.
    Step(f32),
}

type Change = Rc<dyn Fn(Slide, &mut Window, &mut App)>;
type Words = Rc<dyn Fn(f32) -> String>;

/// What a slider remembers between frames. The view that shows it owns it, because other parts show the value while it is dragged.
pub struct SliderState {
    pub focus: FocusHandle,
    /// The value under the pointer while it is held.
    pub held: Option<f32>,
    /// The value under the pointer.
    over: Option<f32>,
    grown: Glide,
    bounds: Rc<Cell<Bounds<Pixels>>>,
}

impl SliderState {
    /// The state for a slider in the view `V`, which is drawn again when the state changes. A cached view would not notice by itself.
    pub fn new<V: 'static>(cx: &mut Context<V>) -> Entity<Self> {
        let state = cx.new(|cx| Self { focus: cx.focus_handle(), held: None, over: None, grown: Glide::new(0.), bounds: Rc::default() });
        cx.observe(&state, |_, _, cx| cx.notify()).detach();
        state
    }

    /// How long the line was when it was drawn for the last time.
    pub fn length(&self) -> Pixels {
        let size = self.bounds.get().size;
        size.width.max(size.height)
    }
}

#[derive(IntoElement)]
pub struct Slider {
    id: ElementId,
    state: Entity<SliderState>,
    label: SharedString,
    /// Said by a screen reader.
    spoken: SharedString,
    value: f32,
    upright: bool,
    thick: f32,
    thick_held: f32,
    knob: f32,
    knob_always: bool,
    bubble: Option<Words>,
    change: Change,
}

impl Slider {
    /// `value` is between 0 and 1.
    pub fn new(
        id: impl Into<ElementId>,
        state: &Entity<SliderState>,
        label: impl Into<SharedString>,
        value: f32,
        change: impl Fn(Slide, &mut Window, &mut App) + 'static,
    ) -> Self {
        Self {
            id: id.into(),
            state: state.clone(),
            label: label.into(),
            spoken: format!("{}%", (value * 100.).round()).into(),
            value: value.clamp(0., 1.),
            upright: false,
            thick: 4.,
            thick_held: 4.,
            knob: 0.,
            knob_always: false,
            bubble: None,
            change: Rc::new(change),
        }
    }
    pub fn spoken(mut self, spoken: impl Into<SharedString>) -> Self {
        self.spoken = spoken.into();
        self
    }
    pub fn upright(mut self) -> Self {
        self.upright = true;
        self
    }
    /// The thickness of the line, and of the line while the pointer is on it.
    pub fn thick(mut self, thick: f32, held: f32) -> Self {
        (self.thick, self.thick_held) = (thick, held);
        self
    }
    /// The round end. Without `always` it shows only under the pointer.
    pub fn knob(mut self, size: f32, always: bool) -> Self {
        (self.knob, self.knob_always) = (size, always);
        self
    }
    /// Shows a value above the pointer.
    pub fn bubble(mut self, words: impl Fn(f32) -> String + 'static) -> Self {
        self.bubble = Some(Rc::new(words));
        self
    }
}

/// The steps of a wheel. A touchpad sends pixels, and moves through as many of them as a page would.
pub fn wheel_steps(delta: &ScrollDelta) -> f32 {
    match delta {
        ScrollDelta::Lines(lines) => lines.y,
        ScrollDelta::Pixels(pixels) => f32::from(pixels.y) / 40.,
        ScrollDelta::Pages(pages) => pages.y * 10.,
    }
}

/// The value at a point of the slider.
fn value_at(point: Point<Pixels>, bounds: Bounds<Pixels>, upright: bool) -> f32 {
    let value = if upright { (bounds.bottom() - point.y) / bounds.size.height } else { (point.x - bounds.left()) / bounds.size.width };
    value.clamp(0., 1.)
}

impl RenderOnce for Slider {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let state = self.state.read(cx);
        let value = state.held.unwrap_or(self.value);
        let grown = state.grown.draw(window);
        let over = state.held.or(state.over).filter(|_| state.grown.target() > 0.);
        let (focus, bounds) = (state.focus.clone(), state.bounds.clone());
        let thick = self.thick + (self.thick_held - self.thick) * grown;
        let knob = self.knob * if self.knob_always { 1. } else { grown };
        let (upright, change) = (self.upright, self.change);
        let (track, line, ring) = (theme.colours.track, theme.accent.line, theme.colours.text);
        let (ball, ball_shadow) = (theme.colours.knob, shadows(theme.colours.shadow_knob));

        let place = bounds.clone();
        let (drag, dragged, focus_ring) = (self.state.clone(), change.clone(), focus.clone());
        let lines = canvas(
            move |bounds, _, _| place.set(bounds),
            move |bounds, (), window, _| {
                let part = |from: f32, to: f32| {
                    let (width, height) = (bounds.size.width, bounds.size.height);
                    if upright {
                        let left = bounds.left() + (width - px(thick)) / 2.;
                        Bounds::from_corners(
                            gpui::point(left, bounds.bottom() - height * to),
                            gpui::point(left + px(thick), bounds.bottom() - height * from),
                        )
                    } else {
                        let top = bounds.top() + (height - px(thick)) / 2.;
                        Bounds::from_corners(gpui::point(bounds.left() + width * from, top), gpui::point(bounds.left() + width * to, top + px(thick)))
                    }
                };
                window.paint_quad(fill(part(0., 1.), track).corner_radii(px(thick / 2.)));
                if value > 0. {
                    window.paint_quad(fill(part(0., value), line).corner_radii(px(thick / 2.)));
                }
                if knob > 0. {
                    let end = part(value, value).center();
                    let ball_bounds = Bounds::centered_at(end, gpui::size(px(knob), px(knob)));
                    window.paint_drop_shadows(ball_bounds, px(knob / 2.).into(), &ball_shadow);
                    window.paint_quad(fill(ball_bounds, ball).corner_radii(px(knob / 2.)));
                }
                if focus_ring.is_focused(window) && window.last_input_was_keyboard() {
                    let around = part(0., 1.).dilate(px(6.));
                    window.paint_quad(gpui::outline(around, ring, gpui::BorderStyle::Solid).border_widths(px(2.)).corner_radii(px(8.)));
                }
                // The pointer may leave the slider while it holds it. This listens all the time, because a tap on a touchpad lets go before
                // the next frame is drawn.
                let (state, change) = (drag.clone(), dragged.clone());
                window.on_mouse_event(move |event: &MouseMoveEvent, phase, window, cx| {
                    if phase == DispatchPhase::Capture && state.read(cx).held.is_some() {
                        let value = value_at(event.position, bounds, upright);
                        state.update(cx, |state, cx| {
                            state.held = Some(value);
                            cx.notify();
                        });
                        change(Slide::To(value), window, cx);
                        cx.stop_propagation();
                    }
                });
                window.on_mouse_event(move |event: &MouseUpEvent, phase, window, cx| {
                    if phase == DispatchPhase::Capture && event.button == MouseButton::Left && drag.read(cx).held.is_some() {
                        let value = value_at(event.position, bounds, upright);
                        dragged(Slide::Set(value), window, cx);
                        drag.update(cx, |state, cx| {
                            state.held = None;
                            if state.over.is_none() {
                                state.grown.go(0., durations::PROGRESS_GROW, settle, cx);
                            }
                            cx.notify();
                        });
                    }
                });
            },
        )
        .size_full();

        let (hover, over_state, down) = (self.state.clone(), self.state.clone(), self.state.clone());
        let (moved, pressed) = (bounds.clone(), bounds.clone());
        let (key, wheel, more, less, first) = (change.clone(), change.clone(), change.clone(), change.clone(), change);
        let bubble = self.bubble.zip(over).map(|(words, at)| {
            // The box around the text has no width of its own, so the text is centred on the pointer.
            div().absolute().left(gpui::relative(at)).bottom(gpui::relative(0.5)).mb(px(13.)).w_0().flex().justify_center().opacity(grown).child(
                div()
                    .flex_none()
                    .px(px(8.))
                    .py(px(3.))
                    .rounded(px(9.))
                    .bg(theme.colours.text)
                    .text_color(theme.colours.page)
                    .typed(theme.types.hover_time)
                    .child(words(at)),
            )
        });
        div()
            .id(self.id)
            .relative()
            .size_full()
            .role(Role::Slider)
            .aria_label(self.label)
            .aria_value(self.spoken)
            .aria_numeric_value(f64::from(value * 100.))
            .aria_min_numeric_value(0.)
            .aria_max_numeric_value(100.)
            .aria_orientation(if upright { Orientation::Vertical } else { Orientation::Horizontal })
            .on_a11y_action(AccessibleAction::Increment, move |_, window, cx| more(Slide::Step(1.), window, cx))
            .on_a11y_action(AccessibleAction::Decrement, move |_, window, cx| less(Slide::Step(-1.), window, cx))
            .key_context(ARROWS)
            .track_focus(&focus.tab_index(0).tab_stop(true))
            .cursor_pointer()
            .on_hover(move |&over, _, cx| {
                hover.update(cx, |state, cx| {
                    if !over {
                        state.over = None;
                    }
                    if state.held.is_none() {
                        state.grown.go(if over { 1. } else { 0. }, durations::PROGRESS_GROW, settle, cx);
                    }
                    cx.notify();
                })
            })
            .on_mouse_move(move |event, _, cx| {
                let value = value_at(event.position, moved.get(), upright);
                over_state.update(cx, |state, cx| {
                    state.over = Some(value);
                    cx.notify();
                })
            })
            .on_mouse_down(MouseButton::Left, move |event, window, cx| {
                window.prevent_default();
                cx.stop_propagation();
                let value = value_at(event.position, pressed.get(), upright);
                down.update(cx, |state, cx| {
                    state.held = Some(value);
                    cx.notify();
                });
                first(Slide::To(value), window, cx);
            })
            .on_key_down(move |event: &KeyDownEvent, window, cx| {
                let step = match event.keystroke.key.as_str() {
                    _ if event.keystroke.modifiers.modified() => return,
                    "right" | "up" => 1.,
                    "left" | "down" => -1.,
                    _ => return,
                };
                cx.stop_propagation();
                key(Slide::Step(step), window, cx);
            })
            .on_scroll(move |event, window, cx| {
                cx.stop_propagation();
                wheel(Slide::Step(wheel_steps(&event.delta)), window, cx);
            })
            .child(lines)
            .children(bubble)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::theme::Choice;
    use gpui::{MouseDownEvent, PlatformInput, Render, StyleRefinement, TestAppContext, VisualTestContext, point};

    struct Page {
        state: Entity<SliderState>,
        value: f32,
        drawn: usize,
    }
    impl Render for Page {
        fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
            self.drawn += 1;
            let this = cx.entity();
            Slider::new("slider", &self.state, "Volume", self.value, move |slide, _, cx| {
                this.update(cx, |page, _| {
                    if let Slide::To(value) | Slide::Set(value) = slide {
                        page.value = value
                    }
                })
            })
        }
    }

    /// Keeps the page from being drawn again with everything else, as the frame of the app does.
    struct Frame(Entity<Page>);
    impl Render for Frame {
        fn render(&mut self, _: &mut Window, _: &mut Context<Self>) -> impl IntoElement {
            self.0.clone().cached(StyleRefinement::default().w(px(200.)).h(px(20.)))
        }
    }

    fn page(cx: &mut TestAppContext) -> (Entity<Page>, VisualTestContext) {
        cx.update(|cx| Theme::init(Choice::Dark, cx));
        let (frame, mut cx) = cx.add_window_view(|_, cx| Frame(cx.new(|cx| Page { state: SliderState::new(cx), value: 0., drawn: 0 })));
        cx.run_until_parked();
        (frame.read_with(&mut cx, |frame, _| frame.0.clone()), cx)
    }

    #[gpui::test]
    fn a_tap_between_two_frames_does_not_hold_it(cx: &mut TestAppContext) {
        let (page, cx) = &mut page(cx);
        let (position, button) = (point(px(50.), px(10.)), MouseButton::Left);
        cx.update(|window, cx| {
            let down = MouseDownEvent { position, button, click_count: 1, ..Default::default() };
            window.dispatch_event(PlatformInput::MouseDown(down), cx);
            window.dispatch_event(PlatformInput::MouseUp(MouseUpEvent { position, button, click_count: 1, ..Default::default() }), cx);
        });
        cx.simulate_mouse_move(point(px(150.), px(10.)), None, Default::default());
        page.read_with(cx, |page, cx| assert_eq!((page.value, page.state.read(cx).held), (0.25, None)));
    }

    #[gpui::test]
    fn a_cached_view_follows_the_pointer(cx: &mut TestAppContext) {
        let (page, cx) = &mut page(cx);
        cx.simulate_mouse_move(point(px(50.), px(10.)), None, Default::default());
        let before = page.read_with(cx, |page, _| page.drawn);
        cx.simulate_mouse_move(point(px(100.), px(10.)), None, Default::default());
        page.read_with(cx, |page, cx| {
            assert_eq!(page.state.read(cx).over, Some(0.5));
            assert!(page.drawn > before, "drawn again");
        });
    }
}
