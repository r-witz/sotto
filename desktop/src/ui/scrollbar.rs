//! A thin bar at the right edge that shows where a long page is. It can be dragged, and then a bubble next to it names the place.
use super::motion::{Glide, ease};
use crate::music::Music;
use crate::shared::tokens::{Sizes, durations, effects};
use crate::theme::{Theme, Typed, fade, shadows};
use gpui::{
    App, Bounds, Context, ElementId, EntityId, IntoElement, MouseButton, MouseMoveEvent, MouseUpEvent, Pixels, RenderOnce, ScrollHandle,
    SharedString, Task, Window, canvas, div, fill, point, prelude::*, px, size,
};
use std::rc::Rc;
use std::time::Duration;

/// The pointer shows the bar this close to the edge.
const WIDTH: Pixels = px(16.);
/// The bar fades when nothing has moved for this long.
const STAYS: Duration = Duration::from_millis(900);
/// While the bar is dragged, covers are only asked for when the hand rests for this long.
const RESTS: Duration = Duration::from_millis(80);

/// Names what is at a height of the page, in pixels from its top.
pub type Name = Rc<dyn Fn(f32, &App) -> Option<SharedString>>;

/// Goes on top of the scrolled element, not into it.
#[derive(IntoElement)]
pub struct Scrollbar {
    id: ElementId,
    scroll: ScrollHandle,
    top: Pixels,
    bottom: Pixels,
    name: Option<Name>,
    quiet: bool,
}

struct State {
    seen: Pixels,
    shown: Glide,
    over: bool,
    /// Where on the thumb the user holds it.
    held: Option<Pixels>,
    _fade: Task<()>,
    _rest: Task<()>,
}

impl State {
    /// Shows the bar, and lets it fade when nothing happens for a while.
    fn show(&mut self, cx: &mut Context<Self>) {
        self.shown.go(1., durations::QUICK, ease, cx);
        self._fade = cx.spawn(async move |state, cx| {
            cx.background_executor().timer(STAYS).await;
            let _ = state.update(cx, |state, cx| {
                if state.held.is_none() && !state.over {
                    state.shown.go(0., durations::TOAST_FADE, ease, cx);
                    cx.notify();
                }
            });
        });
        cx.notify();
    }

    /// The page flies past: covers wait until it rests.
    fn fly(&mut self, page: EntityId, cx: &mut Context<Self>) {
        Music::covers(cx).rest(RESTS);
        self._rest = cx.spawn(async move |_, cx| {
            cx.background_executor().timer(RESTS).await;
            cx.update(|cx| cx.notify(page));
        });
    }
}

impl Scrollbar {
    pub fn new(id: impl Into<ElementId>, scroll: &ScrollHandle) -> Self {
        Self { id: id.into(), scroll: scroll.clone(), top: px(8.), bottom: px(8.), name: None, quiet: false }
    }
    /// While the page moves by itself, the bar does not show it.
    pub fn quiet(mut self, quiet: bool) -> Self {
        self.quiet = quiet;
        self
    }
    /// Space above and below, for example for the player bar.
    pub fn inset(mut self, top: f32, bottom: f32) -> Self {
        (self.top, self.bottom) = (px(top), px(bottom));
        self
    }
    /// What the bubble says while the bar is dragged.
    pub fn name(mut self, name: Option<Name>) -> Self {
        self.name = name;
        self
    }
}

/// The thumb in a track, for a page that is moved by `offset` of at most `most`.
fn thumb(track: Bounds<Pixels>, width: Pixels, offset: Pixels, most: Pixels, sizes: &Sizes) -> Bounds<Pixels> {
    // The same for every page: the bar tells the place, not the length.
    let height = px(sizes.thumb_height).min(track.size.height);
    let top = track.top() + (track.size.height - height) * (offset / most).clamp(0., 1.);
    Bounds::new(point(track.right() - width - px(sizes.thumb_margin), top), size(width, height))
}

impl RenderOnce for Scrollbar {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let scroll = self.scroll;
        let now = -scroll.offset().y;
        let state = window.use_keyed_state(self.id, cx, |_, _| State {
            seen: now,
            shown: Glide::new(0.),
            over: false,
            held: None,
            _fade: Task::ready(()),
            _rest: Task::ready(()),
        });
        if state.read(cx).seen != now {
            state.update(cx, |state, cx| {
                state.seen = now;
                if !self.quiet {
                    state.show(cx);
                }
            });
        }
        let shown = state.read(cx).shown.draw(window);
        let theme = Theme::get(cx);
        let (colours, sizes) = (theme.colours, theme.sizes);
        let held = state.read(cx).held.is_some();
        let (colour, width) = if held { (colours.text, px(sizes.thumb_width_held)) } else { (colours.text3, px(sizes.thumb_width)) };
        let most = scroll.max_offset().y;
        let page = scroll.bounds().size.height;
        let bubble = self.name.filter(|_| held && most > px(1.)).and_then(|name| {
            // The bubble names what is next to the bar. So it reaches the first and the last thing of a page.
            let track = Bounds::new(point(px(0.), self.top), size(WIDTH, page - self.top - self.bottom));
            let middle = thumb(track, width, now, most, sizes).center().y;
            let part = ((middle - self.top) / track.size.height).clamp(0., 1.);
            let text = name(f32::from(now + page * part), cx)?;
            let bubble = div()
                .absolute()
                .right(px(sizes.bubble_margin))
                .top(middle - self.top - px(sizes.bubble_height / 2.))
                .h(px(sizes.bubble_height))
                .min_w(px(sizes.bubble_height))
                .px(px(sizes.bubble_padding))
                .flex()
                .items_center()
                .justify_center()
                .whitespace_nowrap()
                .rounded(px(sizes.bubble_height / 2.))
                .backdrop_blur(px(effects::GLASS_BLUR))
                .bg(colours.glass)
                .shadow(shadows(colours.shadow_badge))
                .typed(theme.types.section_title)
                .text_color(colours.text);
            Some(bubble.child(text))
        });
        let hover = state.clone();
        let bar = canvas(
            |_, _, _| {},
            move |track, (), window, _| {
                if most <= px(1.) || shown == 0. {
                    return;
                }
                let place = thumb(track, width, -scroll.offset().y, most, sizes);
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
                    hold.update(cx, |state, cx| state.fly(view_id, cx));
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
            .children(bubble)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::shared::tokens;

    #[test]
    fn the_thumb_reaches_both_ends_and_never_leaves_the_track() {
        let track = Bounds::new(point(px(100.), px(8.)), size(WIDTH, px(700.)));
        let at = |offset: f32| thumb(track, px(6.), px(offset), px(10_000.), &tokens::WIDE_SIZES);
        assert_eq!((at(0.).top(), at(-50.).top()), (track.top(), track.top()));
        assert_eq!((at(10_000.).bottom(), at(20_000.).bottom()), (track.bottom(), track.bottom()));
    }
}
