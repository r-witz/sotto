//! Long lists: only the rows near the window exist.
use gpui::{AnyElement, Div, Pixels, ScrollHandle, Window, div, prelude::*, px};
use std::ops::Range;

/// Rows of one height inside a page that scrolls as a whole, so that a page can have anything above and below them.
pub struct VirtualRows {
    pub count: usize,
    pub height: f32,
    /// Where the first row starts, from the top of the page.
    pub top: f32,
}

impl VirtualRows {
    /// The rows that are on screen, and `more` on both sides.
    pub fn range(&self, scroll: &ScrollHandle, window: &Window, more: usize) -> Range<usize> {
        let page = scroll.bounds().size.height;
        // The page does not know its height before its first frame.
        let page = if page > px(0.) { page } else { window.viewport_size().height };
        range(f32::from(-scroll.offset().y) - self.top, f32::from(page), self.height, self.count, more)
    }

    /// A box as high as all rows, with those of `range` in it.
    pub fn draw(&self, range: Range<usize>, mut row: impl FnMut(usize) -> AnyElement) -> Div {
        let place = |(index, row)| {
            let top: Pixels = px(index as f32 * self.height);
            div().absolute().left_0().right_0().top(top).h(px(self.height)).child(row)
        };
        div().relative().w_full().h(px(self.count as f32 * self.height)).children(range.map(|index| place((index, row(index)))))
    }
}

/// Scrolls a page so that the part from `top` to `bottom` is on screen, with room for what lies on the page at its edges.
pub fn reveal(scroll: &ScrollHandle, top: f32, bottom: f32, above: f32, below: f32) {
    let page = f32::from(scroll.bounds().size.height);
    let offset = scroll.offset();
    let now = f32::from(-offset.y);
    let to = shown(now, page, top - above, bottom + below).min(f32::from(scroll.max_offset().y)).max(0.);
    if to != now {
        scroll.set_offset(gpui::point(offset.x, px(-to)));
    }
}

/// The offset at which the part from `top` to `bottom` is visible, as near as possible to `now`.
fn shown(now: f32, page: f32, top: f32, bottom: f32) -> f32 {
    if top < now { top } else { now.max(bottom - page) }
}

fn range(above: f32, page: f32, height: f32, count: usize, more: usize) -> Range<usize> {
    let first = (above / height).floor().max(0.) as usize;
    let last = ((above + page) / height).ceil().max(0.) as usize;
    first.saturating_sub(more).min(count)..(last + more).min(count)
}

#[cfg(test)]
mod tests {
    use super::{range, shown};

    #[test]
    fn scrolls_only_as_far_as_needed() {
        assert_eq!(shown(100., 500., 200., 300.), 100., "it is visible already");
        assert_eq!(shown(100., 500., 50., 150.), 50.);
        assert_eq!(shown(100., 500., 700., 800.), 300.);
    }

    #[test]
    fn covers_the_page_and_nothing_outside_the_list() {
        assert_eq!(range(-390., 900., 56., 1000, 0), 0..10);
        assert_eq!(range(5600., 900., 56., 1000, 2), 98..119);
        assert_eq!(range(55_900., 900., 56., 1000, 2), 996..1000);
        assert_eq!(range(-5000., 900., 56., 1000, 2), 0..2);
        assert_eq!(range(0., 900., 56., 0, 2), 0..0);
    }
}
