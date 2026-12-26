//! How much darker than in the mockup a pale cover has to be behind a name, so that white text can be read on it. The rule and the cases that
//! test it are the same in all apps: design/shared/README.md, "Names on covers".

/// The most luminance behind the name (white, 3.5 to 1) and behind the small line under it (white of 86 %, 4.5 to 1).
const ALLOWED: [f32; 2] = [0.25, 0.144];
/// More than this would make the lower edge darker than 80 %.
const MOST: f32 = 0.44;
/// The ground of a text is looked at in so many places.
const ACROSS: usize = 24;
const DOWN: usize = 12;
/// The additional shade begins so far above the name, as a share of the height.
const RISE: f32 = 0.2;

/// Where the texts of a tile stand, in pixels of the screen from its upper edge: the top of the first line and the bottom of the last one.
#[derive(Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord, Debug)]
pub struct Names {
    pub title: (u32, u32),
    pub detail: Option<(u32, u32)>,
}

/// The additional shade as a gradient, for the few covers that need it. `painted` gives the colour (red, green, blue) of the finished tile at a
/// place between 0 and 1.
pub fn more_shade(painted: impl Fn(f32, f32) -> [f32; 3], names: Names, height: usize) -> Option<[(f32, f32); 2]> {
    let share = |(top, bottom): (u32, u32)| (top as f32 / height as f32, bottom as f32 / height as f32);
    let title = share(names.title);
    let texts = [Some(title), names.detail.map(share)];
    let more =
        texts.into_iter().zip(ALLOWED).filter_map(|(text, allowed)| Some(1. - (allowed / brightest(&painted, text?)).sqrt())).fold(0., f32::max);
    (more > 0.).then(|| [((title.0 - RISE).max(0.), 0.), (title.0, more.min(MOST))])
}

/// The luminance behind a text that only a tenth of its ground goes beyond. The mean would miss a white patch behind one word.
fn brightest(painted: impl Fn(f32, f32) -> [f32; 3], (top, bottom): (f32, f32)) -> f32 {
    let middle = |at: usize, of: usize| (at as f32 + 0.5) / of as f32;
    let mut ground: Vec<f32> =
        (0..ACROSS * DOWN).map(|at| luminance(painted(middle(at % ACROSS, ACROSS), top + (bottom - top) * middle(at / ACROSS, DOWN)))).collect();
    ground.sort_unstable_by(f32::total_cmp);
    ground[ground.len() * 9 / 10]
}

/// As WCAG defines it.
fn luminance(colour: [f32; 3]) -> f32 {
    let [r, g, b] = colour.map(|part| {
        let part = part / 255.;
        if part <= 0.04045 { part / 12.92 } else { ((part + 0.055) / 1.055).powf(2.4) }
    });
    0.2126 * r + 0.7152 * g + 0.0722 * b
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::music::baked::{self, SHADE};

    #[test]
    fn names_on_covers_are_as_dark_as_in_the_other_apps() {
        let cases = include_str!("../shared/names-on-covers.json").lines().filter(|line| line.len() > 2);
        let mut count = 0;
        for case in cases {
            let parts: Vec<f32> = case.trim_matches(['[', ']', ',']).split(',').map(|part| part.parse().unwrap()).collect();
            let [width, height, top, bottom, small_top, small_bottom, grey, share, more] = parts[..] else { panic!("{case}") };
            // Tenths of pixels, because some of the cases stand between two.
            let tenths = |top: f32, bottom: f32| ((top * 10.) as u32, (bottom * 10.) as u32);
            let names = Names { title: tenths(top, bottom), detail: (small_bottom > 0.).then(|| tenths(small_top, small_bottom)) };
            let painted = |across: f32, down: f32| {
                let cover = if across < share { grey } else { 0. };
                let dark = baked::darkness(width > height, down);
                SHADE.map(|shade| cover * (1. - dark) + shade * dark)
            };
            let found = more_shade(painted, names, (height * 10.) as usize).map_or(0., |shade| shade[1].1);
            assert!((found - more).abs() < 0.005, "{case}: {found}");
            count += 1;
        }
        assert_eq!(count, 28);
    }
}
