//! The light of a cover behind the page: its blurred picture, fading out towards the bottom, with a little grain.
//!
//! In the mockup these are three layers: the picture, a mask and grain that is blended as "overlay". GPUI has neither masks
//! nor blending modes, so the app calculates two pictures once per cover, theme and window size:
//!
//! - the light, already faded into the colour of the page. It is smooth, so it is small and the graphics card scales it up.
//! - the grain in the pixels of the screen. It is one tile wide and as high as the window, because the strength of "overlay"
//!   depends on the brightness behind it, and that changes from top to bottom. It repeats from left to right.
//!
//! Together they take 2 MB for a window of 1440 x 900 at twice the size, instead of 20 MB for one picture of the window.
use crate::assets;
use crate::music::image;
use crate::shared::tokens::{durations, effects, gradients};
use crate::theme::Theme;
use crate::ui::motion::{Glide, ease};
use crate::ui::paint;
use gpui::{Bounds, Context, Corners, Div, Pixels, Render, RenderImage, Rgba, Size, Task, Window, canvas, div, point, prelude::*, px, size};
use sotto::Look;
use std::cell::Cell;
use std::rc::Rc;
use std::sync::{Arc, LazyLock};
use std::time::Duration;

/// The width of the picture of the light.
const LIGHT: usize = 320;
/// The sides of the picture that comes with a [`Look`].
const SOURCE: usize = 96;

/// How the light ends.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Fall {
    /// It fades out towards the bottom, behind a page.
    Down,
    /// It fills the window and gets a little darker around the middle, behind "Now playing".
    Around,
}

pub struct Backdrop {
    fall: Fall,
    /// What the picture shows, to make it again for another window size.
    look: Option<Rc<Source>>,
    size: Size<Pixels>,
    shown: Option<Baked>,
    /// The one before, while it fades out.
    before: Option<Baked>,
    fade: Glide,
    baking: Task<()>,
    /// Where it was drawn last.
    place: Rc<Cell<Bounds<Pixels>>>,
}

struct Source {
    pixels: Arc<[u8]>,
    opacity: f32,
    page: Rgba,
}

#[derive(Clone)]
struct Baked {
    light: Arc<RenderImage>,
    grain: Arc<RenderImage>,
}

impl Backdrop {
    pub fn new(fall: Fall, window: &Window) -> Self {
        Self {
            fall,
            place: Rc::default(),
            look: None,
            size: window.viewport_size(),
            shown: None,
            before: None,
            fade: Glide::new(1.),
            baking: Task::ready(()),
        }
    }

    /// Fades to the light of another cover.
    ///
    /// Without `gently` it is there as soon as it is ready, for a page that opens.
    pub fn show(&mut self, look: &Look, strength: f32, gently: bool, theme: &Theme, window: &Window, cx: &mut Context<Self>) {
        self.look = Some(Rc::new(Source { pixels: look.backdrop().into(), opacity: look.opacity() * strength, page: theme.colours.page }));
        self.bake(Duration::ZERO, gently, window, cx);
    }

    /// Fits the light to another size of the window. Until it is ready, the old picture is stretched.
    pub fn fit(&mut self, window: &Window, cx: &mut Context<Self>) {
        if self.size != window.viewport_size() {
            self.size = window.viewport_size();
            self.bake(Duration::from_millis(120), false, window, cx);
        }
    }

    fn bake(&mut self, wait: Duration, fade: bool, window: &Window, cx: &mut Context<Self>) {
        let Some(source) = self.look.clone() else { return };
        let (pixels, opacity, page) = (source.pixels.clone(), source.opacity, source.page);
        let (fall, size, scale) = (self.fall, self.size, window.scale_factor());
        self.baking = cx.spawn(async move |this, cx| {
            if !wait.is_zero() {
                cx.background_executor().timer(wait).await;
            }
            let baked = cx.background_spawn(async move { bake(&pixels, fall, opacity, page, size, scale) }).await;
            let _ = this.update(cx, |this, cx| {
                let Some(baked) = baked else { return };
                let old = this.shown.replace(baked);
                let gone = if fade && old.is_some() {
                    this.fade = Glide::new(0.);
                    this.fade.go(1., durations::BACKDROP, ease, cx);
                    std::mem::replace(&mut this.before, old)
                } else {
                    old
                };
                drop_pictures(gone, cx);
                cx.notify();
            });
        });
    }
}

impl Backdrop {
    /// The light once more over the edge of something that scrolls, stronger towards the edge, so that the content fades out there.
    pub fn veil(&self, height: f32, at_top: bool, window: &Window) -> Div {
        let steps = (height / 2.) as usize;
        let now = if self.before.is_some() { self.fade.draw(window) } else { 1. };
        let strip = |step: usize| {
            let far = (step as f32 + 0.5) / steps as f32;
            let layers = [&self.before, &self.shown].into_iter().zip(veiling(if at_top { 1. - far } else { far }, now));
            let layers = layers.filter(|(_, opacity)| *opacity > 0.).filter_map(|(baked, opacity)| {
                let (baked, place) = (baked.clone()?, self.place.clone());
                let draw = canvas(|_, _, _| {}, move |_, (), window, _| baked.paint(place.get(), window));
                Some(div().absolute().top_0().left_0().size_full().opacity(opacity).child(draw.size_full()))
            });
            div().relative().h(px(height / steps as f32)).w_full().overflow_hidden().children(layers)
        };
        div().absolute().left_0().right_0().h(px(height)).children((0..steps).map(strip))
    }
}

/// How strong the light before and the new one lie over each other in a veil of this strength, when `now` of the new one is there.
///
/// The veil has to look like the ground at its place, and nothing in GPUI makes two layers translucent as one.
fn veiling(strength: f32, now: f32) -> [f32; 2] {
    let new = strength * now;
    [if now < 1. { strength * (1. - now) / (1. - new) } else { 0. }, new]
}

fn drop_pictures(baked: Option<Baked>, cx: &mut Context<Backdrop>) {
    if let Some(baked) = baked {
        cx.defer(move |cx| {
            cx.drop_image(baked.light, None);
            cx.drop_image(baked.grain, None);
        });
    }
}

impl Render for Backdrop {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let now = self.fade.draw(window);
        if self.fade.resting() {
            drop_pictures(self.before.take(), cx);
        }
        let place = self.place.clone();
        let layer = |baked: &Baked, opacity: f32| {
            let baked = baked.clone();
            let draw = canvas(|_, _, _| {}, move |bounds, (), window, _| baked.paint(bounds, window));
            div().absolute().size_full().top_0().left_0().opacity(opacity).child(draw.size_full())
        };
        div()
            .size_full()
            .bg(Theme::get(cx).colours.page)
            .child(canvas(move |bounds, _, _| place.set(bounds), |_, (), _, _| {}).absolute().size_full())
            .children(self.before.as_ref().map(|baked| layer(baked, 1.)))
            .children(self.shown.as_ref().map(|baked| layer(baked, now)))
    }
}

impl Baked {
    fn paint(&self, bounds: Bounds<Pixels>, window: &mut Window) {
        paint(&self.light, bounds, Corners::default(), window);
        let tile = px(effects::GRAIN_SIZE);
        let mut left = bounds.left();
        while left < bounds.right() {
            let place = Bounds::new(point(left, bounds.top()), size(tile, bounds.size.height));
            let _ = window.paint_image(place, place, Corners::default(), self.grain.clone(), 0, false);
            left += tile;
        }
    }
}

/// How much of the light is left at a height from 0 to 1.
fn fading(at: f32) -> f32 {
    let stops = gradients::BACKDROP_DESKTOP;
    let Some(after) = stops.iter().position(|stop| stop.0 >= at) else { return stops.last().map_or(0., |stop| stop.1) };
    if after == 0 {
        return stops[0].1;
    }
    let ((from, a), (to, b)) = (stops[after - 1], stops[after]);
    a + (b - a) * (at - from) / (to - from)
}

/// How much of the page's colour lies over the light, at a place from 0 to 1 in both directions: an ellipse of 120 % x 78 % that is clear
/// up to 38 % of its radius and full at 130 %.
fn vignette(x: f32, y: f32) -> f32 {
    let far = ((x - 0.5) / 1.2).hypot((y - 0.4) / 0.78);
    ((far - 0.38) / (1.3 - 0.38)).clamp(0., 1.) * effects::NOW_VIGNETTE_OPACITY
}

fn bake(source: &[u8], fall: Fall, opacity: f32, page: Rgba, view: Size<Pixels>, scale: f32) -> Option<Baked> {
    let (width, height) = (f32::from(view.width), f32::from(view.height));
    if width < 1. || height < 1. || source.len() < SOURCE * SOURCE * 4 {
        return None;
    }
    // The picture covers the window like a CSS background with "cover", and is larger than it by BACKDROP_SCALE.
    let large = effects::BACKDROP_SCALE;
    let side = (width * large).max(height * large);
    let left = -(large - 1.) / 2. * width + (width * large - side) * 0.5;
    let top = -(large - 1.) / 2. * height + (height * large - side) * effects::BACKDROP_POSITION_Y;

    let rows = (LIGHT as f32 * height / width).ceil().max(2.) as usize;
    let mut light = vec![255; LIGHT * rows * 4];
    // The mean brightness of every row, for the grain.
    let mut brightness = vec![0.; rows];
    for (y, brightness) in brightness.iter_mut().enumerate() {
        let at = (y as f32 + 0.5) / rows as f32;
        let strength = if fall == Fall::Down { opacity * fading(at) } else { opacity };
        let source_y = (at * height - top) / side * SOURCE as f32 - 0.5;
        for x in 0..LIGHT {
            let source_x = ((x as f32 + 0.5) / LIGHT as f32 * width - left) / side * SOURCE as f32 - 0.5;
            let colour = sample(source, source_x, source_y);
            let ground = [page.r, page.g, page.b];
            let across = (x as f32 + 0.5) / LIGHT as f32;
            let strength = if fall == Fall::Around { strength * (1. - vignette(across, at)) } else { strength };
            let pixel = (y * LIGHT + x) * 4;
            for channel in 0..3 {
                let value = ground[channel] + (colour[channel] - ground[channel]) * strength;
                light[pixel + channel] = (value * 255. + 0.5) as u8;
                *brightness += value / (3 * LIGHT) as f32;
            }
        }
    }
    let grain = bake_grain(&brightness, (effects::GRAIN_SIZE * scale) as usize, (height * scale).ceil() as usize)?;
    Some(Baked { light: image(LIGHT as u32, rows as u32, &light)?, grain })
}

/// Reads a colour between the pixels of the source.
fn sample(source: &[u8], x: f32, y: f32) -> [f32; 3] {
    let most = (SOURCE - 1) as f32;
    let (x, y) = (x.clamp(0., most), y.clamp(0., most));
    let (left, top) = (x as usize, y as usize);
    let (right, bottom) = ((left + 1).min(SOURCE - 1), (top + 1).min(SOURCE - 1));
    let (fx, fy) = (x.fract(), y.fract());
    std::array::from_fn(|channel| {
        let at = |x: usize, y: usize| f32::from(source[(y * SOURCE + x) * 4 + channel]) / 255.;
        let row = |y| at(left, y) * (1. - fx) + at(right, y) * fx;
        row(top) * (1. - fy) + row(bottom) * fy
    })
}

/// The grain as black and white with opacity, which has the same effect as "overlay" on a ground of the given brightness.
fn bake_grain(brightness: &[f32], width: usize, height: usize) -> Option<Arc<RenderImage>> {
    let tile = grain_tile(width);
    let mut pixels = vec![0; width * height * 4];
    for y in 0..height {
        let ground = brightness[y * brightness.len() / height].clamp(0.01, 0.99);
        for x in 0..width {
            let grain = tile[(y % width) * width + x];
            let overlaid = if ground < 0.5 { 2. * ground * grain } else { 1. - 2. * (1. - ground) * (1. - grain) };
            let change = (overlaid - ground) * effects::GRAIN_OPACITY;
            let (white, opacity) = if change > 0. { (255, change / (1. - ground)) } else { (0, -change / ground) };
            let pixel = (y * width + x) * 4;
            pixels[pixel..pixel + 3].fill(white);
            pixels[pixel + 3] = (opacity * 255. + 0.5) as u8;
        }
    }
    image(width as u32, height as u32, &pixels)
}

/// The grain with sides of `side` pixels, from 0 to 1.
fn grain_tile(side: usize) -> Vec<f32> {
    static GRAIN: LazyLock<image::GrayImage> = LazyLock::new(|| {
        image::load_from_memory_with_format(assets::find("shared/grain.png"), image::ImageFormat::Png)
            .map(|image| image.to_luma8())
            .unwrap_or_default()
    });
    let sized = image::imageops::resize(&*GRAIN, side as u32, side as u32, image::imageops::FilterType::Triangle);
    sized.iter().map(|&value| f32::from(value) / 255.).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fades_like_the_mask_of_the_design() {
        assert_eq!(fading(0.), 1.);
        assert!((fading(0.34) - 0.72).abs() < 1e-3);
        assert!((fading(0.6) - 0.36).abs() < 1e-3);
        assert_eq!(fading(0.9), 0.);
    }

    #[test]
    fn a_veil_looks_like_the_ground_while_the_light_changes() {
        let mix = |under: f32, over: f32, opacity: f32| under + (over - under) * opacity;
        for (strength, now) in [(0.2, 0.), (0.5, 0.4), (0.9, 0.7), (0.99, 1.), (0.6, 1.)] {
            let (before, new, content) = (0.1, 0.8, 0.45);
            let [old, fresh] = veiling(strength, now);
            let drawn = mix(mix(content, before, old), new, fresh);
            assert!((drawn - mix(content, mix(before, new, now), strength)).abs() < 1e-5, "{strength} {now}");
        }
    }

    #[test]
    fn the_vignette_leaves_the_middle_clear() {
        assert_eq!(vignette(0.5, 0.4), 0.);
        assert!(vignette(0.5, 1.) > 0.3 && vignette(0.5, 1.) < vignette(0., 1.));
    }

    #[test]
    fn grain_changes_a_dark_ground_only_a_little() {
        let image = bake_grain(&[0.04], 256, 256).unwrap();
        let strongest = image.as_bytes(0).unwrap().as_chunks::<4>().0.iter().filter(|pixel| pixel[0] == 255).map(|pixel| pixel[3]).max();
        assert!(strongest.unwrap_or(0) <= 2, "white grain on a dark page would show: {strongest:?}");
    }
}
