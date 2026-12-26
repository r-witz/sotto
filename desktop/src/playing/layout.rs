//! Where the parts of "Now playing" are, for every size of the window.
use super::Side;
use gpui::{Bounds, Pixels, Size, point, px, size};

/// The height of everything under the cover: title, line, buttons.
pub const CONTROLS: f32 = 263.;
/// The space between the cover and that.
const UNDER: f32 = 26.;
/// The buttons at the top.
const TOP: f32 = 74.;
const EDGE: f32 = 24.;
/// The most that a list beside the cover takes.
const LIST: f32 = 480.;
/// A smaller cover than this does not stand above the controls, but beside them.
const LEAST: f32 = 200.;
/// Beside the cover there is room for a list only in a window that is wider than this.
const NARROW: f32 = 760.;

#[derive(PartialEq, Debug)]
pub struct Layout {
    pub cover: Option<Bounds<Pixels>>,
    pub controls: Bounds<Pixels>,
    pub list: Option<Bounds<Pixels>>,
}

impl Layout {
    /// `most` is the largest cover of the design.
    pub fn new(window: Size<Pixels>, beside: Option<Side>, most: f32) -> Layout {
        let (width, height) = (f32::from(window.width), f32::from(window.height));
        let place = |x: f32, y: f32, w: f32, h: f32| Bounds::new(point(px(x), px(y)), size(px(w), px(h)));
        let wide = width > NARROW;
        let side = if beside.is_some() && wide { (0.36 * width).min(height - 440.) } else { (0.42 * width).max(280.).min(height - 420.) };
        let side = side.min(most).floor();
        if side < LEAST {
            // A low window: the cover, or the list in its place, at the left, and the controls at the right.
            let controls = (width * 0.42).clamp(260., 340.);
            let gap = (width * 0.05).min(48.);
            let room = width - 2. * EDGE - gap - controls;
            let area = height - TOP - EDGE;
            let square = room.min(area).min(most);
            let left = if beside.is_some() { room.min(LIST) } else { square };
            let x = (width - left - gap - controls) / 2.;
            let controls = place(x + left + gap, TOP + (area - CONTROLS).max(0.) / 2., controls, CONTROLS);
            return match beside {
                Some(_) => Layout { cover: None, controls, list: Some(place(x, TOP, left, area)) },
                None => Layout { cover: Some(place(x, TOP + (area - square) / 2., square, square)), controls, list: None },
            };
        }
        match beside {
            None => {
                let x = (width - side) / 2.;
                let y = TOP + (height - EDGE - TOP - side - UNDER - CONTROLS) / 2.;
                Layout { cover: Some(place(x, y, side, side)), controls: place(x, y + side + UNDER, side, CONTROLS), list: None }
            }
            Some(_) if wide => {
                let gap = (0.07 * width).min(110.);
                let list = LIST.min(width - side - gap - 2. * EDGE);
                let x = (width - side - gap - list) / 2.;
                let y = TOP + UNDER;
                Layout {
                    cover: Some(place(x, y, side, side)),
                    controls: place(x, y + side + UNDER, side, CONTROLS),
                    list: Some(place(x + side + gap, y, list, height - 150.)),
                }
            }
            Some(_) => {
                let list = LIST.min(width - 2. * EDGE);
                let x = (width - list) / 2.;
                let controls = height - EDGE - CONTROLS;
                Layout { cover: None, controls: place(x, controls, list, CONTROLS), list: Some(place(x, TOP, list, controls - UNDER / 2. - TOP)) }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn at(width: f32, height: f32, beside: Option<Side>) -> Layout {
        Layout::new(size(px(width), px(height)), beside, 520.)
    }

    fn is(bounds: Bounds<Pixels>, x: f32, y: f32, w: f32, h: f32) {
        let numbers = [bounds.left(), bounds.top(), bounds.size.width, bounds.size.height].map(f32::from);
        assert!(numbers.iter().zip([x, y, w, h]).all(|(a, b)| (a - b).abs() < 1.), "{numbers:?} is not {:?}", [x, y, w, h]);
    }

    #[test]
    fn is_where_the_mockup_has_it() {
        let alone = at(1440., 900., None);
        is(alone.cover.unwrap(), 480., 90.5, 480., 480.);
        is(alone.controls, 480., 596.5, 480., 263.);
        is(at(1024., 768., None).cover.unwrap(), 338., 90.5, 348., 348.);
        is(at(1920., 1080., None).cover.unwrap(), 700., 160.5, 520., 520.);
        for (width, height, x, side, list) in [(1440., 900., 199.6, 460., 760.4), (1024., 768., 72.2, 328., 471.8), (1920., 1080., 405., 520., 1035.)]
        {
            let beside = at(width, height, Some(Side::Queue));
            is(beside.cover.unwrap(), x, 100., side, side);
            is(beside.controls, x, 126. + side, side, 263.);
            is(beside.list.unwrap(), list, 100., 480., height - 150.);
        }
    }

    #[test]
    fn nothing_overlaps_or_leaves_the_window() {
        for width in (560..3900).step_by(20) {
            for height in (480..2200).step_by(20) {
                for beside in [None, Some(Side::Lyrics)] {
                    let window = Bounds::new(point(px(0.), px(0.)), size(px(width as f32), px(height as f32)));
                    let found = at(width as f32, height as f32, beside);
                    let parts: Vec<_> = [found.cover, Some(found.controls), found.list].into_iter().flatten().collect();
                    assert_eq!(beside.is_some(), found.list.is_some());
                    for (index, part) in parts.iter().enumerate() {
                        assert!(part.top() >= px(TOP) && part.is_contained_within(&window), "{width} x {height} {beside:?}: {part:?}");
                        assert!(part.size.width >= px(195.) && part.size.height >= px(110.), "{width} x {height} {beside:?}: {part:?}");
                        assert!(parts[index + 1..].iter().all(|other| !other.intersects(part)), "{width} x {height} {beside:?}");
                    }
                }
            }
        }
    }
}
