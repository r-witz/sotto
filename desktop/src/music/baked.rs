//! Pictures that GPUI cannot draw from a cover, because it has no masks: a cover whose lower part is blurred and darkened, so that a name can be
//! read on it, and the upper part of a cover that fades out.
//!
//! Each is made once, on a thread of its own, at the size of the screen.
use super::covers::from_bgra;
use super::readable::{Names, more_shade};
use crate::shared::tokens::{effects, gradients};
use gpui::RenderImage;
use sotto::Picture;
use std::sync::Arc;

/// The blur is computed on a picture that is this much smaller. It is so soft that nobody sees the difference.
const SMALLER: usize = 4;

/// The colour that darkens the lower part, as red, green, blue.
pub const SHADE: [f32; 3] = [8., 8., 10.];

/// Where a folded section begins to fade, and where it is gone.
pub const FADE: &[(f32, f32)] = &[(0.3, 0.), (1., 1.)];

/// What is done to a cover.
#[derive(Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord, Debug)]
pub enum Bake {
    /// A tile with a name on it, and where the name stands.
    Veil(Names),
    /// The upper part of a square cover, fading out: a section of Home that is folded.
    Fade,
}

/// One cover, or the four of a playlist, with sides of `width` and `height`. `scale` is that of the screen.
pub fn bake(how: Bake, parts: &[Option<Picture>], width: usize, shown: usize, scale: f32) -> Option<Arc<RenderImage>> {
    if matches!(how, Bake::Veil(_)) && parts.iter().all(Option::is_none) {
        return from_bgra(width as u32, shown as u32, shade(width, shown).into_flattened());
    }
    let height = if how == Bake::Fade { width } else { shown };
    let mut pixels = vec![[0_u8, 0, 0, 255]; width * height];
    match parts {
        [one] => place(&mut pixels, width, (0, 0, width, height), one.as_ref()),
        parts => {
            let (left, top) = (width / 2, height / 2);
            let corners = [(0, 0, left, top), (left, 0, width - left, top), (0, top, left, height - top), (left, top, width - left, height - top)];
            for (corner, part) in corners.into_iter().zip(parts) {
                place(&mut pixels, width, corner, part.as_ref());
            }
        }
    }
    match how {
        Bake::Veil(names) => {
            veil(&mut pixels, width, mask(width, height), effects::TILE_BLUR * scale);
            darken(&mut pixels, width, names);
        }
        Bake::Fade => {
            pixels.truncate(width * shown);
            for (y, row) in pixels.chunks_exact_mut(width).enumerate() {
                let strength = 1. - gradient(FADE, (y as f32 + 0.5) / shown as f32);
                row.iter_mut().for_each(|pixel| pixel[3] = (strength * 255.).round() as u8);
            }
        }
    }
    from_bgra(width as u32, shown as u32, pixels.into_flattened())
}

/// How the lower part of a tile appears from top to bottom.
fn mask(width: usize, height: usize) -> &'static [(f32, f32)] {
    if width > height { gradients::WIDE_TILE_BLUR } else { gradients::TILE_BLUR }
}

/// How much of the shade there is at a height between 0 and 1.
pub fn darkness(wide: bool, down: f32) -> f32 {
    gradient(gradients::TILE_SHADE, down) * gradient(if wide { gradients::WIDE_TILE_BLUR } else { gradients::TILE_BLUR }, down)
}

/// Makes a finished tile darker behind its name, if the cover is so pale that the shade of the design is not enough.
fn darken(pixels: &mut [[u8; 4]], width: usize, names: Names) {
    let height = pixels.len() / width;
    let painted = |across: f32, down: f32| {
        let at = |place: f32, size: usize| ((place * size as f32) as usize).min(size - 1);
        let [b, g, r, _] = pixels[at(down, height) * width + at(across, width)].map(f32::from);
        [r, g, b]
    };
    let Some(more) = more_shade(painted, names, height) else { return };
    for (y, row) in pixels.chunks_exact_mut(width).enumerate() {
        let strength = gradient(&more, (y as f32 + 0.5) / height as f32);
        for pixel in row {
            for (part, dark) in pixel.iter_mut().zip([SHADE[2], SHADE[1], SHADE[0]]) {
                *part = (f32::from(*part) * (1. - strength) + dark * strength).round() as u8;
            }
        }
    }
}

/// Only what darkens a tile, for one without a cover. What is behind it stays visible.
fn shade(width: usize, height: usize) -> Vec<[u8; 4]> {
    let [r, g, b] = SHADE.map(|part| part as u8);
    let row = |y: usize| {
        let down = (y as f32 + 0.5) / height as f32;
        let strength = darkness(width > height, down);
        std::iter::repeat_n([b, g, r, (strength * 255.).round() as u8], width)
    };
    (0..height).flat_map(row).collect()
}

/// Fills a part of the tile, given as left, top, width and height, with a picture. What does not fit is cut off on both sides.
fn place(pixels: &mut [[u8; 4]], stride: usize, (left, top, width, height): (usize, usize, usize, usize), picture: Option<&Picture>) {
    let Some(picture) = picture.filter(|picture| picture.width() > 0 && picture.height() > 0) else { return };
    let (from_width, from_height, from) = (picture.width() as usize, picture.height() as usize, picture.rgba().as_chunks::<4>().0);
    let scale = (from_width as f32 / width as f32).min(from_height as f32 / height as f32);
    let at = |place: usize, size: usize, from: usize| {
        let middle = (place as f32 + 0.5 - size as f32 / 2.) * scale + from as f32 / 2.;
        (middle as usize).min(from - 1)
    };
    for y in 0..height {
        let row = at(y, height, from_height) * from_width;
        for x in 0..width {
            let [r, g, b, _] = from[row + at(x, width, from_width)];
            pixels[(top + y) * stride + left + x] = [b, g, r, 255];
        }
    }
}

/// Blurs and darkens the lower part. The steps are those of the design: the blurred picture is a little larger than the tile, gets stronger
/// colours, and `mask` lets it appear from top to bottom.
fn veil(pixels: &mut [[u8; 4]], width: usize, mask: &[(f32, f32)], blur: f32) {
    let height = pixels.len() / width;
    let larger = 1. + 2. * effects::TILE_BLUR_OVERHANG;
    let soft = Soft::new(pixels, width, height, blur / larger / SMALLER as f32);
    let first = (mask[0].0 * height as f32) as usize;
    for y in first..height {
        let down = (y as f32 + 0.5) / height as f32;
        let shown = gradient(mask, down);
        let shade = gradient(gradients::TILE_SHADE, down);
        for x in 0..width {
            let across = (x as f32 + 0.5) / width as f32;
            let inside = |at: f32| (at + effects::TILE_BLUR_OVERHANG) / larger;
            let [b, g, r, a] = soft.at(inside(across), inside(down));
            let cover = (a + shade - a * shade) * shown;
            let pixel = &mut pixels[y * width + x];
            for (part, (soft, dark)) in pixel.iter_mut().zip([(b, SHADE[2]), (g, SHADE[1]), (r, SHADE[0])]) {
                let above = soft * (1. - shade) + dark * shade;
                *part = (above * shown + f32::from(*part) * (1. - cover)).round().clamp(0., 255.) as u8;
            }
        }
    }
}

/// The opacity of a gradient at a place between 0 and 1.
fn gradient(stops: &[(f32, f32)], at: f32) -> f32 {
    let after = stops.iter().position(|stop| stop.0 > at);
    match after {
        Some(0) => stops[0].1,
        Some(next) => {
            let ((from, a), (to, b)) = (stops[next - 1], stops[next]);
            a + (b - a) * (at - from) / (to - from)
        }
        None => stops.last().map_or(0., |stop| stop.1),
    }
}

/// A small blurred picture: blue, green, red and opacity, already multiplied by the opacity. It fades out at its edges, as in a browser.
struct Soft {
    pixels: Vec<[f32; 4]>,
    width: usize,
    height: usize,
}

impl Soft {
    fn new(pixels: &[[u8; 4]], width: usize, height: usize, blur: f32) -> Self {
        let (small_width, small_height) = (width.div_ceil(SMALLER), height.div_ceil(SMALLER));
        let mut small = vec![[0_f32; 4]; small_width * small_height];
        for (y, row) in pixels.chunks_exact(width).enumerate() {
            for (x, pixel) in row.iter().enumerate() {
                let sum = &mut small[y / SMALLER * small_width + x / SMALLER];
                for part in 0..3 {
                    sum[part] += f32::from(pixel[part]);
                }
                sum[3] += 1.;
            }
        }
        for sum in &mut small {
            let count = sum[3];
            *sum = sum.map(|part| part / count);
        }
        let reach = (blur * 3.).ceil() as usize;
        let mut weights: Vec<f32> = (0..=2 * reach).map(|at| (-(at as f32 - reach as f32).powi(2) / (2. * blur * blur)).exp()).collect();
        let all: f32 = weights.iter().sum();
        weights.iter_mut().for_each(|weight| *weight /= all);
        // Once along the rows, once along the columns. Each pass turns the picture, so both read along rows.
        let across = blurred(&small, small_width, &weights);
        let mut soft = blurred(&across, small_height, &weights);
        soft.iter_mut().for_each(|pixel| *pixel = saturated(*pixel));
        Self { pixels: soft, width: small_width, height: small_height }
    }

    /// The colour at a place between 0 and 1, mixed from the four pixels around it.
    fn at(&self, x: f32, y: f32) -> [f32; 4] {
        let (x, y) = ((x * self.width as f32 - 0.5).max(0.), (y * self.height as f32 - 0.5).max(0.));
        let (left, top) = ((x as usize).min(self.width - 1), (y as usize).min(self.height - 1));
        let (right, bottom) = ((left + 1).min(self.width - 1), (top + 1).min(self.height - 1));
        let (across, down) = (x - left as f32, y - top as f32);
        let pixel = |x: usize, y: usize| self.pixels[y * self.width + x];
        let (a, b, c, d) = (pixel(left, top), pixel(right, top), pixel(left, bottom), pixel(right, bottom));
        std::array::from_fn(|part| (a[part] * (1. - across) + b[part] * across) * (1. - down) + (c[part] * (1. - across) + d[part] * across) * down)
    }
}

/// Blurs along the rows and turns rows into columns. Outside of the picture there is nothing.
fn blurred(pixels: &[[f32; 4]], width: usize, weights: &[f32]) -> Vec<[f32; 4]> {
    let (height, reach) = (pixels.len() / width, weights.len() / 2);
    let mut turned = vec![[0_f32; 4]; pixels.len()];
    for (y, row) in pixels.chunks_exact(width).enumerate() {
        for x in 0..width {
            let from = x.saturating_sub(reach);
            let mut sum = [0_f32; 4];
            for (pixel, weight) in row[from..(x + reach + 1).min(width)].iter().zip(&weights[from + reach - x..]) {
                for part in 0..4 {
                    sum[part] += pixel[part] * weight;
                }
            }
            turned[x * height + y] = sum;
        }
    }
    turned
}

/// `saturate()` of CSS.
fn saturated([b, g, r, a]: [f32; 4]) -> [f32; 4] {
    let grey = 0.213 * r + 0.715 * g + 0.072 * b;
    let strong = |part: f32| (grey + (part - grey) * effects::TILE_SATURATION).clamp(0., 255. * a);
    [strong(b), strong(g), strong(r), a]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_grey_tile_stays_as_it_is_above_and_gets_darker_below() {
        let mut pixels = vec![[128, 128, 128, 255]; 200 * 200];
        veil(&mut pixels, 200, gradients::TILE_BLUR, 26.);
        let middle = |y: usize| pixels[y * 200 + 100][0];
        assert_eq!((middle(0), middle(70)), (128, 128));
        // At the lower edge the shade covers 64 %: 128 * 0.36 + 10 * 0.64.
        assert!((50..=55).contains(&middle(199)), "{}", middle(199));
        assert!((80..200).all(|y| middle(y) <= middle(y - 1)), "it only gets darker");
        assert!(pixels.iter().all(|pixel| pixel[3] == 255));
    }

    #[test]
    fn without_a_cover_the_ground_stays_visible_above() {
        let pixels = shade(100, 100);
        assert_eq!(pixels.len(), 100 * 100);
        assert_eq!((pixels[0][3], pixels[35 * 100][3]), (0, 0));
        assert!((150..=175).contains(&pixels[99 * 100][3]), "64 % at the lower edge: {}", pixels[99 * 100][3]);
    }

    #[test]
    fn a_gradient_is_flat_outside_of_its_stops() {
        let stops = [(0.2, 0.), (0.6, 1.)];
        assert_eq!([0., 0.2, 0.4, 0.6, 1.].map(|at| (gradient(&stops, at) * 100.).round()), [0., 0., 50., 100., 100.]);
    }
}
