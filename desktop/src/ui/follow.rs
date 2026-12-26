//! Pages scroll to what the Tab key goes to.
//!
//! The key says that it went on, the control with the focus says where it is when it is drawn, and the part of the window that scrolls, which
//! is drawn around it, moves.
use gpui::{Bounds, IntoElement, Pixels, ScrollHandle, Styled, Window, canvas, point, px};
use std::cell::Cell;

/// The room left between the control and the edge.
const ROOM: Pixels = px(12.);

#[derive(Clone, Copy)]
enum Step {
    None,
    /// The focus has moved, and nothing has been drawn since.
    Gone,
    /// The place of the control, and the part of the window in which it can be seen.
    At(Bounds<Pixels>, Bounds<Pixels>),
}

thread_local! {
    // Everything here happens on the thread that draws.
    static STEP: Cell<Step> = const { Cell::new(Step::None) };
}

/// The focus goes to another control.
pub fn gone() {
    STEP.set(Step::Gone);
}

/// The control that has the focus is drawn here.
pub fn at(place: Bounds<Pixels>, window: &mut Window) {
    if let Step::Gone = STEP.get() {
        STEP.set(Step::At(place, window.content_mask().bounds));
        // What scrolls around it is drawn in the same frame. If nothing does, the step is over.
        window.on_next_frame(|_, _| STEP.set(Step::None));
    }
}

/// The last child of an element that scrolls with `scroll`, of which the lowest `covered` pixels lie behind something else.
pub fn follow(scroll: &ScrollHandle, covered: f32) -> impl IntoElement + use<> {
    let scroll = scroll.clone();
    canvas(
        |_, _, _| {},
        move |_, (), window, _| {
            let Step::At(place, seen) = STEP.get() else { return };
            let view = scroll.bounds();
            // Controls of the player bar and of other parts are not inside of this one.
            if seen.intersect(&view) != seen {
                return;
            }
            STEP.set(Step::None);
            let by = missing(place, view, px(covered));
            let offset = scroll.offset();
            let to = (offset.y + by).clamp(-scroll.max_offset().y, px(0.));
            if to != offset.y {
                scroll.set_offset(point(offset.x, to));
                window.on_next_frame(|window, _| window.refresh());
            }
        },
    )
    .absolute()
    .size_0()
}

/// How far the content has to move down so that `place` is seen.
fn missing(place: Bounds<Pixels>, view: Bounds<Pixels>, covered: Pixels) -> Pixels {
    let (top, bottom) = (view.top() + ROOM, view.bottom() - covered - ROOM);
    if place.top() < top { top - place.top() } else { (bottom - place.bottom()).max(top - place.top()).min(px(0.)) }
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::size;

    #[test]
    fn only_what_is_outside_of_the_view_moves_it() {
        let view = Bounds::new(point(px(0.), px(100.)), size(px(500.), px(400.)));
        let moved = |top: f32, height: f32| f32::from(missing(Bounds::new(point(px(0.), px(top)), size(px(50.), px(height))), view, px(50.)));
        assert_eq!(moved(200., 40.), 0.);
        assert_eq!(moved(40., 40.), 72., "above");
        assert_eq!(moved(480., 40.), -82., "behind the player bar");
        assert_eq!(moved(300., 900.), -188., "taller than the view: its beginning");
    }
}
