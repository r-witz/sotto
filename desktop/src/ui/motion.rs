//! Small movements: a value that glides from where it is to where it should be.
use crate::shared::tokens::curves;
use gpui::{App, Window};
use std::time::{Duration, Instant};

/// The curve of everything that moves: starts fast, comes to rest slowly.
pub fn settle(t: f32) -> f32 {
    bezier(curves::STANDARD, t)
}

/// The curve of things that make room for another one.
pub fn reorder(t: f32) -> f32 {
    bezier(curves::REORDER, t)
}

/// The curve of colours and opacity.
pub fn ease(t: f32) -> f32 {
    bezier(curves::FADE, t)
}

/// The height of a cubic Bézier curve from (0, 0) to (1, 1) at `x`.
fn bezier([x1, y1, x2, y2]: [f32; 4], x: f32) -> f32 {
    if x <= 0. || x >= 1. {
        return x.clamp(0., 1.);
    }
    let at = |a: f32, b: f32, t: f32| {
        let u = 1. - t;
        3. * u * u * t * a + 3. * u * t * t * b + t * t * t
    };
    // x grows with t, so halving the range finds t. 14 steps are finer than a pixel.
    let (mut low, mut high) = (0., 1.);
    for _ in 0..14 {
        let middle = (low + high) / 2.;
        if at(x1, x2, middle) < x { low = middle } else { high = middle }
    }
    at(y1, y2, (low + high) / 2.)
}

/// The longest fade with less motion, in milliseconds.
const SHORT_FADE: u64 = 150;

/// A value on its way to another one.
#[derive(Clone, Copy, Debug)]
pub struct Glide {
    from: f32,
    to: f32,
    start: Instant,
    time: Duration,
    curve: fn(f32) -> f32,
}

impl Glide {
    /// A value at rest.
    pub fn new(value: f32) -> Self {
        Self { from: value, to: value, start: Instant::now(), time: Duration::ZERO, curve: ease }
    }

    /// Moves to `to`, from wherever the value is now. When the system asks for less motion, only fades are left, and they are short.
    pub fn go(&mut self, to: f32, milliseconds: u64, curve: fn(f32) -> f32, cx: &App) {
        if to == self.to {
            return;
        }
        self.from = self.now();
        self.to = to;
        self.start = Instant::now();
        let most = match (cx.reduce_motion(), curve(0.5) == ease(0.5)) {
            (false, _) => u64::MAX,
            (true, true) => SHORT_FADE,
            (true, false) => 0,
        };
        self.time = Duration::from_millis(milliseconds.min(most));
        self.curve = curve;
    }

    /// The value now.
    pub fn now(&self) -> f32 {
        if self.resting() {
            return self.to;
        }
        let t = self.start.elapsed().as_secs_f32() / self.time.as_secs_f32();
        self.from + (self.to - self.from) * (self.curve)(t)
    }

    /// Where it is going.
    pub fn target(&self) -> f32 {
        self.to
    }

    pub fn resting(&self) -> bool {
        self.start.elapsed() >= self.time
    }

    /// The value now, for a view that is being drawn. Draws the view again until the value rests.
    pub fn draw(&self, window: &Window) -> f32 {
        if !self.resting() {
            window.request_animation_frame();
        }
        self.now()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn curves_start_and_end_where_they_should_and_never_go_back() {
        for curve in [settle, ease] {
            assert_eq!((curve(0.), curve(1.)), (0., 1.));
            let points: Vec<f32> = (0..=100).map(|i| curve(i as f32 / 100.)).collect();
            assert!(points.windows(2).all(|pair| pair[0] <= pair[1] + 1e-3), "{points:?}");
        }
        assert_ne!(settle(0.5), ease(0.5), "less motion tells movements from fades by this");
        // Values of Chromium for the same curves.
        assert!((ease(0.5) - 0.8024).abs() < 0.002);
    }
}
