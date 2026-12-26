//! A thin bar at the right edge that shows where a long page is. It can be dragged.
use super::motion::{Glide, ease};
use crate::shared::tokens::durations;
use crate::theme::{Theme, fade};
use gpui::{
    App, Bounds, Context, ElementId, IntoElement, MouseButton, MouseMoveEvent, MouseUpEvent, Pixels, RenderOnce, ScrollHandle, Task, Window, canvas,
    div, fill, point, prelude::*, px, size,
};
use std::time::Duration;

/// The pointer shows the bar this close to the edge.
const WIDTH: Pixels = px(16.);
const THUMB: Pixels = px(6.);
const HELD: Pixels = px(8.);
/// The same for every page: the bar tells the place, not the length.
const HEIGHT: Pixels = px(64.);

/// Goes on top of the scrolled element, not into it.
#[derive(IntoElement)]
pub struct Scrollbar {
    id: ElementId,
    scroll: ScrollHandle,
    top: Pixels,
    bottom: Pixels,
}

struct State {
    seen: Pixels,
    shown: Glide,
    over: bool,
    /// Where on the thumb the user holds it.
    held: Option<Pixels>,
    _fade: Task<()>,
}

impl State {
    /// Shows the bar, and lets it fade when nothing happens for a while.
    fn show(&mut self, cx: &mut Context<Self>) {
        self.shown.go(1., durations::QUICK, ease, cx);
        self._fade = cx.spawn(async move |state, cx| {
            cx.background_executor().timer(Duration::from_millis(900)).await;
            let _ = state.update(cx, |state, cx| {
                if state.held.is_none() && !state.over {
                    state.shown.go(0., durations::TOAST_FADE, ease, cx);
                    cx.notify();
                }
            });
        });
        cx.notify();
    }
}

impl Scrollbar {
    pub fn new(id: impl Into<ElementId>, scroll: &ScrollHandle) -> Self {
        Self { id: id.into(), scroll: scroll.clone(), top: px(8.), bottom: px(8.) }
    }
    /// Space above and below, for example for the player bar.
    pub fn inset(mut self, top: f32, bottom: f32) -> Self {
        (self.top, self.bottom) = (px(top), px(bottom));
        self
    }
}

/// The thumb in a track, for a page that is moved by `offset` of at most `most`.
fn thumb(track: Bounds<Pixels>, width: Pixels, offset: Pixels, most: Pixels) -> Bounds<Pixels> {
    let height = HEIGHT.min(track.size.height);
    let top = track.top() + (track.size.height - height) * (offset / most).clamp(0., 1.);
    Bounds::new(point(track.right() - width - px(4.), top), size(width, height))
}

impl RenderOnce for Scrollbar {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let scroll = self.scroll;
        let now = -scroll.offset().y;
        let state =
            window.use_keyed_state(self.id, cx, |_, _| State { seen: now, shown: Glide::new(0.), over: false, held: None, _fade: Task::ready(()) });
        if state.read(cx).seen != now {
            state.update(cx, |state, cx| {
                state.seen = now;
                state.show(cx);
            });
        }
        let shown = state.read(cx).shown.draw(window);
        let colours = Theme::get(cx).colours;
        let held = state.read(cx).held.is_some();
        let (colour, width) = if held { (colours.text, HELD) } else { (colours.text3, THUMB) };
        let hover = state.clone();
        let bar = canvas(
            |_, _, _| {},
            move |track, (), window, _| {
                let most = scroll.max_offset().y;
                if most <= px(1.) || shown == 0. {
                    return;
                }
                let place = thumb(track, width, -scroll.offset().y, most);
                window.paint_quad(fill(place, fade(colour, shown)).corner_radii(width / 2.));
                let (hold, moved) = (state.clone(), scroll.clone());
                window.on_mouse_event(move |event: &gpui::MouseDownEvent, phase, window, cx| {
                    let near = Bounds::from_corners(point(track.left(), place.top()), place.bottom_right() + point(px(3.), px(0.)));
                    if phase.capture() && event.button == MouseButton::Left && near.contains(&event.position) {
                        hold.update(cx, |state, cx| {
                            state.held = Some(event.position.y - place.top());
                            cx.notify();
                        });
                        window.prevent_default();
                        cx.stop_propagation();
                    }
                });
                let (hold, view_id) = (state.clone(), window.current_view());
                window.on_mouse_event(move |event: &MouseMoveEvent, phase, _, cx| {
                    let Some(held) = hold.read(cx).held.filter(|_| phase.capture()) else { return };
                    let way = (track.size.height - place.size.height).max(px(1.));
                    let to = ((event.position.y - held - track.top()) / way).clamp(0., 1.);
                    moved.set_offset(point(moved.offset().x, -most * to));
                    cx.notify(view_id);
                    cx.stop_propagation();
                });
                let hold = state;
                window.on_mouse_event(move |_: &MouseUpEvent, phase, _, cx| {
                    if phase.capture() && hold.read(cx).held.is_some() {
                        hold.update(cx, |state, cx| {
                            state.held = None;
                            state.show(cx);
                        });
                        cx.stop_propagation();
                    }
                });
            },
        );
        div()
            .id("scrollbar")
            .on_hover(move |&over, _, cx| {
                hover.update(cx, |state, cx| {
                    state.over = over;
                    state.show(cx);
                })
            })
            .absolute()
            .right_0()
            .top(self.top)
            .bottom(self.bottom)
            .w(WIDTH)
            .child(bar.size_full())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_thumb_reaches_both_ends_and_never_leaves_the_track() {
        let track = Bounds::new(point(px(100.), px(8.)), size(WIDTH, px(700.)));
        let at = |offset: f32| thumb(track, THUMB, px(offset), px(10_000.));
        assert_eq!((at(0.).top(), at(-50.).top()), (track.top(), track.top()));
        assert_eq!((at(10_000.).bottom(), at(20_000.).bottom()), (track.bottom(), track.bottom()));
    }
}
