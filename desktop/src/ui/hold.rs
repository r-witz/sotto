//! Moving things with the pointer: what holds them, how the page scrolls meanwhile, and how the others make room.
use super::control::{Drawn, control};
use super::icon;
use super::motion::{Glide, reorder};
use crate::shared::{icons, tokens::durations};
use crate::theme::{Theme, mix};
use gpui::{
    App, CursorStyle, DispatchPhase, ElementId, IntoElement, KeyDownEvent, MouseButton, MouseMoveEvent, MouseUpEvent, Pixels, Point, RenderOnce,
    Role, ScrollHandle, SharedString, Stateful, Window, canvas, div, point, prelude::*, px,
};
use std::collections::HashMap;
use std::hash::Hash;
use std::rc::Rc;
use std::time::Instant;

/// The key context of controls that use the arrow keys. The bindings of the app must leave it out, as with an open menu.
pub const ARROWS: &str = "Arrows";

/// What happens to a thing that can be moved.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Hold {
    /// The pointer takes it at this place.
    Take(Point<Pixels>),
    /// The pointer is here now, still holding it.
    Move(Point<Pixels>),
    /// It is let go.
    Drop,
    /// An arrow key moves it by one place: to the right, and down.
    Step(isize, isize),
}

/// Gets what happens.
pub type Holds = Rc<dyn Fn(Hold, &mut Window, &mut App)>;

/// Lets the pointer and the arrow keys move `element`, which tells `Take` and `Step`. The view then draws [`held`] until it gets `Drop`,
/// which can come twice.
pub fn movable(element: Stateful<gpui::Div>, state: &Drawn, holds: impl Fn(Hold, &mut Window, &mut App) + 'static) -> Stateful<gpui::Div> {
    let holds: Holds = Rc::new(holds);
    let (keys, drops) = (holds.clone(), holds.clone());
    element
        .key_context(ARROWS)
        .track_focus(&state.focus.clone().tab_index(0).tab_stop(true))
        .cursor(CursorStyle::OpenHand)
        .on_mouse_down(MouseButton::Left, move |event, window, cx| {
            window.prevent_default();
            cx.stop_propagation();
            holds(Hold::Take(event.position), window, cx);
        })
        // A tap on a touchpad lets go before the next frame is drawn, and only then does `held` listen.
        .on_mouse_up(MouseButton::Left, move |_, window, cx| drops(Hold::Drop, window, cx))
        .on_key_down(move |event: &KeyDownEvent, window, cx| {
            let step = match event.keystroke.key.as_str() {
                _ if event.keystroke.modifiers.modified() => return,
                "left" => (-1, 0),
                "right" => (1, 0),
                "up" => (0, -1),
                "down" => (0, 1),
                _ => return,
            };
            cx.stop_propagation();
            keys(Hold::Step(step.0, step.1), window, cx);
        })
}

/// Follows the pointer in the whole window. It belongs into the view, not into the thing that moves, which may scroll out of the page.
pub fn held(holds: impl Fn(Hold, &mut Window, &mut App) + 'static) -> impl IntoElement {
    let holds: Holds = Rc::new(holds);
    canvas(
        |_, _, _| {},
        move |_, (), window, _| {
            let moved = holds.clone();
            window.on_mouse_event(move |event: &MouseMoveEvent, phase, window, cx| {
                if phase == DispatchPhase::Capture {
                    // Without the button, it was let go outside of the window.
                    moved(if event.pressed_button == Some(MouseButton::Left) { Hold::Move(event.position) } else { Hold::Drop }, window, cx);
                    cx.stop_propagation();
                }
            });
            let dropped = holds.clone();
            window.on_mouse_event(move |event: &MouseUpEvent, phase, window, cx| {
                if phase == DispatchPhase::Capture && event.button == MouseButton::Left {
                    dropped(Hold::Drop, window, cx);
                }
            });
        },
    )
    .absolute()
    .cursor(CursorStyle::ClosedHand)
}

/// The dots at the end of a row by which it is moved.
#[derive(IntoElement)]
pub struct Grip {
    id: ElementId,
    label: SharedString,
    holds: Holds,
}

impl Grip {
    /// `label` is what a screen reader says.
    pub fn new(id: impl Into<ElementId>, label: impl Into<SharedString>, holds: impl Fn(Hold, &mut Window, &mut App) + 'static) -> Self {
        Self { id: id.into(), label: label.into(), holds: Rc::new(holds) }
    }
}

impl RenderOnce for Grip {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let colours = Theme::get(cx).colours;
        let state = control(self.id.clone(), window, cx);
        let grip = div().id(self.id).relative().flex_none().w(px(40.)).h(px(36.)).role(Role::Button).aria_label(self.label);
        let holds = self.holds;
        movable(state.hovers(grip), &state, move |hold, window, cx| holds(hold, window, cx))
            .flex()
            .items_center()
            .justify_center()
            .child(icon(icons::GRIP, px(20.), mix(colours.text3, colours.text, state.hover)))
            .child(state.ring(px(6.), cx))
    }
}

/// Scrolls a page while the pointer holds something near its upper or lower edge.
#[derive(Default)]
pub struct EdgeScroll {
    last: Option<Instant>,
}

/// How near, and how fast right at the edge, in px per second.
const NEAR: f32 = 90.;
const FAST: f32 = 1100.;

impl EdgeScroll {
    /// For a view that is being drawn while something is held. Draws it again as long as the page moves. The player bar covers the page
    /// from below by `covered`: what can be seen ends there.
    pub fn draw(&mut self, pointer: Point<Pixels>, scroll: &ScrollHandle, covered: f32, window: &Window) {
        let (page, offset) = (scroll.bounds(), scroll.offset());
        let (above, below) = (f32::from(pointer.y - page.top()), f32::from(page.bottom() - pointer.y) - covered);
        let speed = edge_speed(above, below);
        let to = (offset.y - px(speed * self.last.map_or(0., |last| last.elapsed().as_secs_f32().min(0.05)))).clamp(-scroll.max_offset().y, px(0.));
        let more = if speed > 0. { offset.y > -scroll.max_offset().y } else { offset.y < px(0.) };
        if speed == 0. || !more {
            self.last = None;
            return;
        }
        self.last = Some(Instant::now());
        scroll.set_offset(point(offset.x, to));
        window.request_animation_frame();
    }
}

/// Positive scrolls down. `above` and `below` are the distances to the edges.
fn edge_speed(above: f32, below: f32) -> f32 {
    let part = |distance: f32| (1. - distance / NEAR).clamp(0., 1.).powi(2) * FAST;
    part(below) - part(above)
}

/// Where the things of a list are. When their order changes, they glide to their new places.
pub struct Places<K> {
    of: HashMap<K, (Glide, Glide)>,
}

impl<K> Default for Places<K> {
    fn default() -> Self {
        Self { of: HashMap::new() }
    }
}

impl<K: Hash + Eq> Places<K> {
    /// The place of a thing now, when it belongs at `to`. A new thing is there at once.
    pub fn draw(&mut self, key: K, to: (f32, f32), window: &Window, cx: &App) -> (f32, f32) {
        let (x, y) = self.of.entry(key).or_insert_with(|| (Glide::new(to.0), Glide::new(to.1)));
        x.go(to.0, durations::REORDER, reorder, cx);
        y.go(to.1, durations::REORDER, reorder, cx);
        (x.draw(window), y.draw(window))
    }

    /// Puts a thing somewhere at once, for example under the pointer. From there it glides to the place of the next [`draw`](Self::draw).
    pub fn put(&mut self, key: K, at: (f32, f32)) -> (f32, f32) {
        self.of.insert(key, (Glide::new(at.0), Glide::new(at.1)));
        at
    }

    /// Forgets all places, for example after the window got another size.
    pub fn clear(&mut self) {
        self.of.clear();
    }
}

#[cfg(test)]
mod tests {
    use super::edge_speed;

    #[test]
    fn a_page_scrolls_only_near_its_edges() {
        assert_eq!(edge_speed(400., 400.), 0.);
        assert!(edge_speed(10., 800.) < 0. && edge_speed(800., 10.) > 0.);
        assert!(edge_speed(800., 5.) > edge_speed(800., 50.), "faster near the edge");
        assert_eq!(edge_speed(800., -40.), edge_speed(800., 0.), "and not faster outside");
    }
}
