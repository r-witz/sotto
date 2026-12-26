//! Moving the rows of a long list by hand: the row that is held follows the pointer, and the others make room.
use super::motion::{Glide, reorder};
use super::{EdgeScroll, Hold, VirtualRows, held};
use crate::shared::tokens::durations;
use gpui::{AnyElement, App, Context, Div, Entity, Pixels, Point, ScrollHandle, Subscription, Window, div, prelude::*, px};
use std::collections::HashMap;
use std::ops::Range;
use std::rc::Rc;

/// Rows above and below the window that are drawn too, so that fast scrolling shows no gap.
const MORE: usize = 3;

/// Gets the old and the new place of a row, when it is put down somewhere else.
pub type Moved = Rc<dyn Fn(usize, usize, &mut Window, &mut App)>;

/// What a list remembers about its moving rows. The view with the list owns it and watches it.
#[derive(Default)]
pub struct Reorder {
    held: Option<Held>,
    /// Rows that are not in their place now, by how far.
    away: HashMap<usize, Glide>,
    /// How much of the page the player bar covers from below.
    covered: f32,
}

struct Held {
    index: usize,
    /// Where the row goes when it is let go now.
    to: usize,
    /// How far below the upper edge of the row the pointer took it.
    grip: Pixels,
    pointer: Point<Pixels>,
    /// How far the row is from the place `to`.
    off: f32,
    /// How far the row is from its own place.
    from_home: f32,
    edge: EdgeScroll,
    /// Comes before the key bindings, because Escape would close what is around the list.
    _escape: Subscription,
}

impl Reorder {
    /// For a list on a page that goes on behind the player bar, which covers so much of it from below.
    pub fn behind_bar(covered: f32) -> Self {
        Self { covered, ..Self::default() }
    }

    pub fn held(&self) -> Option<usize> {
        self.held.as_ref().map(|held| held.index)
    }

    /// Takes a row. `top` is where its upper edge is in the window.
    pub fn hold(&mut self, index: usize, pointer: Point<Pixels>, top: Pixels, cx: &mut Context<Self>) {
        self.away.clear();
        let this = cx.weak_entity();
        let escape = cx.intercept_keystrokes(move |event, _, cx| {
            if event.keystroke.key == "escape" {
                cx.stop_propagation();
                let _ = this.update(cx, |state, cx| state.give_back(cx));
            }
        });
        let grip = pointer.y - top;
        self.held = Some(Held { index, to: index, grip, pointer, off: 0., from_home: 0., edge: EdgeScroll::default(), _escape: escape });
        cx.notify();
    }

    /// The row was only tapped: the pointer let it go before it was drawn.
    pub fn tapped(&mut self, cx: &mut Context<Self>) {
        if self.held.is_some() {
            self.cancel();
            cx.notify();
        }
    }

    /// The user does not want to move the row after all. It and the others glide back.
    fn give_back(&mut self, cx: &mut Context<Self>) {
        let Some(held) = self.held.take() else { return };
        for glide in self.away.values_mut() {
            glide.go(0., durations::REORDER, reorder, cx);
        }
        let mut glide = Glide::new(held.from_home);
        glide.go(0., durations::REORDER, reorder, cx);
        self.away.insert(held.index, glide);
        cx.notify();
    }

    /// Puts the row back, for example because the list is now a different one.
    pub fn cancel(&mut self) {
        self.held = None;
        self.away.clear();
    }

    /// Lets the rows glide that changed places without the pointer: the row of `from` is now at `to`.
    pub fn slide(&mut self, from: usize, to: usize, height: f32, cx: &App) {
        let mut from_away = |index: usize, rows: f32| {
            let mut glide = Glide::new(rows * height);
            glide.go(0., durations::REORDER, reorder, cx);
            self.away.insert(index, glide);
        };
        from_away(to, from as f32 - to as f32);
        let step = if from < to { 1. } else { -1. };
        for index in between(from, to).take(100) {
            from_away(index, step);
        }
    }

    /// Lets the rows from `index` on close the gap that a removed one left.
    pub fn close(&mut self, index: usize, height: f32, cx: &App) {
        self.away.clear();
        for index in index..index + 100 {
            let mut glide = Glide::new(height);
            glide.go(0., durations::REORDER, reorder, cx);
            self.away.insert(index, glide);
        }
    }

    /// The rows near the window, each in its place now. The held one is always there, so that it stays under the pointer while the list scrolls.
    pub fn draw(
        this: &Entity<Self>,
        rows: &VirtualRows,
        scroll: &ScrollHandle,
        moved: Moved,
        window: &mut Window,
        cx: &mut App,
        mut row: impl FnMut(usize, bool, &mut Window, &mut App) -> AnyElement,
    ) -> Div {
        // While the list scrolls by itself, the offset changes here and the rows with it.
        this.update(cx, |state, cx| state.make_room(rows, scroll, window, cx));
        let range = rows.range(scroll, window, MORE);
        let now = this.read(cx).held.as_ref().map(|held| {
            let view = scroll.bounds().top() + scroll.offset().y + px(rows.top);
            (held.index, f32::from(held.pointer.y - held.grip - view))
        });
        let mut list = div().relative().w_full().h(px(rows.count as f32 * rows.height));
        let place = |top: f32, row: AnyElement| div().absolute().left_0().right_0().top(px(top)).h(px(rows.height)).child(row);
        for index in range {
            if now.is_none_or(|(held, _)| held != index) {
                let away = this.read(cx).away.get(&index).map_or(0., |glide| glide.draw(window));
                list = list.child(place(index as f32 * rows.height + away, row(index, false, window, cx)));
            }
        }
        let Some((index, top)) = now else { return list };
        let state = this.clone();
        let follow = move |hold: Hold, window: &mut Window, cx: &mut App| Self::follows(&state, hold, &moved, window, cx);
        let most = (rows.count as f32 - 0.5) * rows.height;
        list.child(place(top.clamp(-rows.height / 2., most), row(index, true, window, cx))).child(held(follow))
    }

    /// Finds the place under the held row, and scrolls near the edges.
    fn make_room(&mut self, rows: &VirtualRows, scroll: &ScrollHandle, window: &Window, cx: &App) {
        let range = rows.range(scroll, window, MORE);
        self.away.retain(|index, glide| range.contains(index) && (!glide.resting() || glide.target() != 0.));
        let Some(held) = &mut self.held else { return };
        if held.index >= rows.count {
            return self.cancel();
        }
        let bounds = scroll.bounds();
        held.edge.draw(held.pointer, scroll, self.covered, window);
        let top = f32::from(held.pointer.y - held.grip - bounds.top() - scroll.offset().y) - rows.top;
        let before = held.to;
        held.to = ((top / rows.height).round().max(0.) as usize).min(rows.count - 1);
        let top = top.clamp(-rows.height / 2., rows.count as f32 * rows.height);
        held.off = top - held.to as f32 * rows.height;
        held.from_home = top - held.index as f32 * rows.height;
        let (from, to) = (held.index, held.to);
        // The rows between the old and the new place make room for it.
        let step = if from < to { -rows.height } else { rows.height };
        let (inside, fresh) = (between(from, to), between(before, to));
        for index in range.clone().filter(|index| inside.contains(index)) {
            // Rows that only now scroll into view have made room long ago.
            self.away.entry(index).or_insert_with(|| Glide::new(if fresh.contains(&index) { 0. } else { step }));
        }
        for (index, glide) in &mut self.away {
            glide.go(if inside.contains(index) { step } else { 0. }, durations::REORDER, reorder, cx);
        }
    }

    /// The pointer moves the held row, or lets it go.
    fn follows(this: &Entity<Self>, hold: Hold, moved: &Moved, window: &mut Window, cx: &mut App) {
        if let Hold::Move(pointer) = hold {
            return this.update(cx, |state, cx| {
                if let Some(held) = &mut state.held {
                    held.pointer = pointer;
                    cx.notify();
                }
            });
        }
        let Some(held) = this.update(cx, |state, _| state.held.take()) else { return };
        if held.index != held.to {
            moved(held.index, held.to, window, cx);
        }
        this.update(cx, |state, cx| {
            state.away.clear();
            let mut glide = Glide::new(held.off);
            glide.go(0., durations::REORDER, reorder, cx);
            state.away.insert(held.to, glide);
            cx.notify();
        });
    }
}

/// The rows that a row passes on its way.
fn between(from: usize, to: usize) -> Range<usize> {
    if from < to { from + 1..to + 1 } else { to..from }
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::{TestAppContext, point};

    #[gpui::test]
    fn a_tapped_row_and_one_that_is_given_back_are_not_held(cx: &mut TestAppContext) {
        let list = cx.new(|_| Reorder::default());
        let hold = |state: &mut Reorder, cx: &mut Context<Reorder>| state.hold(3, point(px(5.), px(180.)), px(174.), cx);
        list.update(cx, |state, cx| {
            hold(state, cx);
            state.tapped(cx);
            assert!(state.held().is_none() && state.away.is_empty());
            hold(state, cx);
            state.give_back(cx);
            assert!(state.held().is_none() && state.away[&3].target() == 0.);
        });
    }

    #[test]
    fn rows_make_room_on_the_way() {
        assert_eq!(between(2, 5), 3..6);
        assert_eq!(between(5, 2), 2..5);
        assert!(between(3, 3).is_empty());
    }
}
