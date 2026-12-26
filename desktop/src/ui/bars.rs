//! The three bars that move while a track plays.
use crate::shared::tokens::durations;
use gpui::{App, Easing, IntoElement, Rgba, Styled, TimedTransformation, Transformation, div, point, prelude::*, px, size, svg};
use std::time::Duration;

const SIDE: f32 = 12.;
const GAP: f32 = 2.;
const LOW: f32 = 0.3;

/// The renderer moves the bars by itself, so that no view is drawn again while music plays.
pub fn bars(moving: bool, colour: Rgba, cx: &App) -> impl IntoElement {
    let width = (SIDE - 2. * GAP) / 3.;
    // One bar shrinks and grows around its middle, so it also has to move down to keep its foot in place.
    let pose = |height: f32| Transformation::scale(size(1., height)).with_translation(point(px(0.), px(SIDE * (1. - height) / 2.)));
    // All timed transformations share one clock. Slightly different periods keep the bars apart.
    let bar = move |(period, still, moving)| {
        let bar = svg().path("bar.svg").w(px(width)).h(px(SIDE)).flex_none().text_color(colour);
        if moving {
            let period = Duration::from_millis(durations::BARS_LOOP * period / 100);
            bar.with_timed_transformation(
                TimedTransformation::new(period).from(pose(LOW)).to(pose(1.)).alternate().with_easing(Easing::EaseInOut).with_max_fps(30.),
            )
        } else {
            bar.with_transformation(pose(still))
        }
    };
    let moving = moving && !cx.reduce_motion();
    div().flex_none().size(px(SIDE)).flex().gap(px(GAP)).children([(100, 0.35, moving), (84, 0.8, moving), (117, 0.55, moving)].map(bar))
}
