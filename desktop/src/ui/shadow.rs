//! A shadow that is only around its element.
//!
//! GPUI draws a shadow also behind the element, CSS does not. That shows when the element is translucent, like the player bar.
use crate::shared::tokens::Shadow;
use crate::theme::shadows;
use gpui::{Bounds, BoxShadow, ContentMask, Corners, IntoElement, ParentElement, Pixels, Styled, Window, canvas, point, px};

/// The shadows of a translucent element.
pub trait ShadowAround: Styled + ParentElement + Sized {
    /// Comes before the other children. `radius` is that of the element's corners.
    fn shadow_around(self, radius: Pixels, list: &'static [Shadow]) -> Self {
        let (inside, outside): (Vec<_>, Vec<_>) = shadows(list).into_iter().partition(|shadow| shadow.inset);
        self.shadow(inside).child(outer(radius, outside))
    }
}
impl<E: Styled + ParentElement> ShadowAround for E {}

fn outer(radius: Pixels, list: Vec<BoxShadow>) -> impl IntoElement {
    canvas(
        |_, _, _| {},
        move |bounds, (), window, _| {
            for part in around(bounds, radius, reach(&list), px(1. / window.scale_factor())) {
                window.with_content_mask(Some(ContentMask { bounds: part }), |window: &mut Window| {
                    window.paint_drop_shadows(bounds, Corners::all(radius), &list);
                });
            }
        },
    )
    .absolute()
    .top_0()
    .left_0()
    .size_full()
}

/// How far the shadows reach at most.
fn reach(list: &[BoxShadow]) -> Pixels {
    let one = |shadow: &BoxShadow| shadow.blur_radius * 3. + shadow.spread_radius + shadow.offset.x.abs().max(shadow.offset.y.abs());
    list.iter().map(one).fold(px(0.), Pixels::max)
}

/// The ground around a rounded box, in parts that do not overlap. In the corners each part is one `line` high.
fn around(inner: Bounds<Pixels>, radius: Pixels, reach: Pixels, line: Pixels) -> Vec<Bounds<Pixels>> {
    let outer = inner.dilate(reach);
    let part = |left: Pixels, top: Pixels, right: Pixels, bottom: Pixels| Bounds::from_corners(point(left, top), point(right, bottom));
    let mut parts = vec![
        part(outer.left(), outer.top(), outer.right(), inner.top()),
        part(outer.left(), inner.bottom(), outer.right(), outer.bottom()),
        part(outer.left(), inner.top() + radius, inner.left(), inner.bottom() - radius),
        part(inner.right(), inner.top() + radius, outer.right(), inner.bottom() - radius),
    ];
    let lines = (radius / line).round() as usize;
    for at in 0..lines {
        let from = line * at as f32;
        let up = radius - from - line / 2.;
        // Where the circle of the corner is at the middle of this line.
        let gap = radius * (1. - (1. - (up / radius).powi(2)).sqrt());
        for (top, bottom) in [(inner.top() + from, inner.top() + from + line), (inner.bottom() - from - line, inner.bottom() - from)] {
            parts.push(part(outer.left(), top, inner.left() + gap, bottom));
            parts.push(part(inner.right() - gap, top, outer.right(), bottom));
        }
    }
    parts
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::size;

    #[test]
    fn the_parts_fill_the_ground_around_the_box_and_nothing_twice() {
        let inner = Bounds::new(point(px(100.), px(100.)), size(px(200.), px(80.)));
        let parts = around(inner, px(20.), px(30.), px(0.5));
        let hits = |x: f32, y: f32| parts.iter().filter(|part| part.contains(&point(px(x), px(y)))).count();
        assert_eq!(hits(200., 140.), 0, "the middle");
        assert_eq!(hits(100.3, 100.3), 1, "outside of the round corner");
        assert_eq!((hits(299.8, 179.8), hits(110., 110.)), (1, 0), "the opposite corner, and inside of a corner");
        for (x, y) in [(80., 90.), (200., 90.), (90., 140.), (320., 140.), (200., 200.)] {
            assert_eq!(hits(x, y), 1, "{x} {y}");
        }
    }
}
