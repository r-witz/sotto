//! Editing Home: what is held, and what moves meanwhile.
use super::layout::{HEAD, Layout, STRIP_GAP};
use crate::theme::Theme;
use crate::ui::{EdgeScroll, Places};
use gpui::{Pixels, Point, ScrollHandle, Window, point, px};
use sotto::{Item, Section};

/// A press becomes a move when the pointer went this far.
const FAR: f32 = 6.;

#[derive(Clone, Copy, PartialEq)]
pub enum What {
    Pin(Item),
    Section(Section),
}

pub struct Moving {
    pub what: What,
    from: Point<Pixels>,
    pub pointer: Point<Pixels>,
    /// From the corner of the thing to the pointer.
    pub hold: (f32, f32),
    /// Whether it moves already.
    pub lifted: bool,
    /// Room above and below the folded sections. It keeps the one that is held under the pointer, although the page is shorter now.
    pub above: f32,
    pub below: f32,
    pub edge: EdgeScroll,
}

/// Exists while Home is edited.
#[derive(Default)]
pub struct Editing {
    pub moving: Option<Moving>,
    pub pins: Places<Item>,
    pub sections: Places<Section>,
}

impl Editing {
    /// The thing that moves now, and is drawn under the pointer.
    pub fn lifted(&self) -> Option<&Moving> {
        self.moving.as_ref().filter(|moving| moving.lifted)
    }

    pub fn is_lifted(&self, what: What) -> bool {
        self.lifted().is_some_and(|moving| moving.what == what)
    }

    /// Whether the sections are folded to strips.
    pub fn sorting(&self) -> bool {
        self.lifted().is_some_and(|moving| matches!(moving.what, What::Section(_)))
    }
}

impl Moving {
    /// `corner` is the upper left corner of the thing in the window.
    pub fn new(what: What, pointer: Point<Pixels>, corner: Point<Pixels>) -> Self {
        let hold = (f32::from(pointer.x - corner.x), f32::from(pointer.y - corner.y));
        Self { what, from: pointer, pointer, hold, lifted: false, above: 0., below: 0., edge: EdgeScroll::default() }
    }

    /// Follows the pointer. True when this makes the thing leave its place.
    pub fn follow(&mut self, pointer: Point<Pixels>) -> bool {
        self.pointer = pointer;
        let way = pointer - self.from;
        let far = f32::from(way.x).hypot(f32::from(way.y)) >= FAR;
        let leaves = far && !self.lifted;
        self.lifted |= far;
        leaves
    }

    /// The upper left corner of the thing on the page.
    pub fn corner(&self, scroll: &ScrollHandle) -> (f32, f32) {
        let at = on_page(self.pointer, scroll);
        (at.0 - self.hold.0, at.1 - self.hold.1)
    }
}

/// A point of the window, from the top left corner of the page.
pub fn on_page(at: Point<Pixels>, scroll: &ScrollHandle) -> (f32, f32) {
    let at = at - scroll.bounds().origin - scroll.offset();
    (f32::from(at.x), f32::from(at.y))
}

/// Where the sections are while they are folded.
#[derive(Clone, Copy)]
pub struct Strips {
    /// The top of the first one.
    pub top: f32,
    pub height: f32,
    step: f32,
}

impl Strips {
    pub fn new(theme: &Theme, top_height: f32, above: f32) -> Self {
        let (height, gap) = (theme.sizes.section_strip, theme.sizes.section_strip_gap);
        Self { top: HEAD + top_height + above + gap, height, step: height + gap }
    }
    pub fn at(&self, index: usize) -> f32 {
        self.top + index as f32 * self.step
    }
    pub fn near(&self, y: f32, count: usize) -> usize {
        (((y - self.top) / self.step).round().max(0.) as usize).min(count.saturating_sub(1))
    }
    /// How much of the covers is seen.
    pub fn grid(&self, theme: &Theme) -> f32 {
        self.height - theme.sizes.section_header - STRIP_GAP
    }
}

/// Folds the sections. The one at `index` stays where it is in the window, and everything else comes to it.
pub fn fold(moving: &mut Moving, index: usize, count: usize, theme: &Theme, top_height: f32, scroll: &ScrollHandle) {
    let strips = Strips::new(theme, top_height, 0.);
    if moving.hold.1 > strips.height {
        moving.hold.1 = strips.height / 2.;
    }
    let page = scroll.bounds();
    let wanted = f32::from(moving.pointer.y - page.top()) - moving.hold.1;
    let offset = strips.at(index) - wanted;
    moving.above = (-offset).max(0.);
    let end = strips.at(count.saturating_sub(1)) + strips.height + moving.above + theme.sizes.page_bottom;
    let offset = offset.max(0.);
    moving.below = (offset + f32::from(page.size.height) - end).max(0.);
    scroll.set_offset(point(scroll.offset().x, px(-offset)));
}

/// Unfolds them again. `top` is where the section that was held is now.
pub fn unfold(moving: &Moving, top: f32, scroll: &ScrollHandle) {
    let wanted = f32::from(moving.pointer.y - scroll.bounds().top()) - moving.hold.1;
    scroll.set_offset(point(scroll.offset().x, px(-(top - wanted).max(0.))));
}

/// Scrolls so far that everything between `top` and `bottom` is seen.
pub fn reveal(top: f32, bottom: f32, layout: &Layout, theme: &Theme, scroll: &ScrollHandle, window: &Window) {
    let height = f32::from(window.viewport_size().height) - theme.sizes.page_bottom;
    let now = -f32::from(scroll.offset().y);
    let to = now.min(top - layout.section_gap).max(bottom - height).max(0.);
    scroll.set_offset(point(scroll.offset().x, px(-to)));
}
