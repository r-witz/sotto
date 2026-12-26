//! What the player bar shows at which width. The title is the most important thing in it, so everything else leaves before the title gets too short.

/// The least room for the title and the artist.
const TITLE: f32 = 120.;
/// The cover, the heart, and the gaps between them and the title.
const AROUND_TITLE: f32 = 54. + 12. + 12. + 36.;
/// The empty ends of the bar, and the least gaps between its three groups.
const ENDS: f32 = 13. + 18. + 2. * 12.;
/// Previous, play and next.
const KEYS: f32 = 36. + 6. + 52. + 6. + 36.;
/// Shuffle and repeat.
const MODES: f32 = 2. * (36. + 6.);
/// The time that has passed and the time that is left, and wider gaps between the groups.
const TIMES: f32 = 2. * (40. + 14. + 4.);
/// The volume and the button of the queue.
const VOLUME_AND_QUEUE: f32 = 36. + GAP + 36.;
/// The output without its name.
const OUTPUT: f32 = 40. + GAP;
/// The least room for the name of the output and the format, and wider gaps between the buttons.
const OUTPUT_NAME: f32 = 10. + 72. + 2. + 2. * 4.;
/// The least gap between the buttons at the end.
const GAP: f32 = 6.;

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Parts {
    pub output_name: bool,
    pub times: bool,
    pub modes: bool,
    pub output: bool,
    /// The least width of the cover, the title and the heart together.
    pub left: f32,
}

impl Parts {
    /// The gap between the three groups, and the one between the buttons at the end.
    pub fn gaps(&self, page: f32) -> (f32, f32) {
        let groups = match self.times {
            false => 12.,
            true if page <= 1010. => 16.,
            true => 20.,
        };
        (groups, if self.output_name { 10. } else { GAP })
    }

    /// For a bar of this width. The parts leave in the order in which they are listed.
    pub fn fitting(bar: f32) -> Self {
        let least = AROUND_TITLE + TITLE;
        let mut room = bar - ENDS - least - KEYS - VOLUME_AND_QUEUE;
        let mut takes = |width: f32| {
            let fits = room >= width;
            room = if fits { room - width } else { f32::MIN };
            fits
        };
        let (output, modes, times, output_name) = (takes(OUTPUT), takes(MODES), takes(TIMES), takes(OUTPUT_NAME));
        let left = if output { least } else { least.min(bar - ENDS - KEYS - VOLUME_AND_QUEUE) };
        Self { output_name, times, modes, output, left }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::playing::floats;
    use crate::shared::tokens::{NARROW_SIZES, WIDE_SIZES};
    use gpui::px;

    /// The bar in a window of this width.
    fn bar(window: f32, panel: bool) -> f32 {
        let sizes = if window > 1040. { &WIDE_SIZES } else { &NARROW_SIZES };
        let panel = if panel && !floats(px(window), sizes) { sizes.panel_space } else { 0. };
        window - sizes.sidebar - panel - 2. * sizes.bar_margin
    }

    /// The parts, as letters: name of the output, times, shuffle and repeat, output.
    fn shown(window: f32, panel: bool) -> String {
        let parts = Parts::fitting(bar(window, panel));
        assert_eq!(parts.left, AROUND_TITLE + TITLE, "the title has its room at {window}");
        let all = [(parts.output_name, 'n'), (parts.times, 't'), (parts.modes, 'm'), (parts.output, 'o')];
        all.iter().filter(|(on, _)| *on).map(|(_, letter)| letter).collect()
    }

    #[test]
    fn the_title_keeps_its_room_and_the_rest_leaves_one_by_one() {
        let windows = [1040., 1180., 1280., 1440.];
        assert_eq!(windows.map(|window| shown(window, false)), ["ntmo", "ntmo", "ntmo", "ntmo"]);
        assert_eq!(windows.map(|window| shown(window, true)), ["o", "o", "mo", "tmo"]);
        // The smallest window has the same least things, and what is left for the title.
        let smallest = Parts::fitting(bar(560., false));
        assert!(!smallest.output && smallest.left > AROUND_TITLE + 40., "{smallest:?}");
    }
}
