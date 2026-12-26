//! A cover: rounded, cut to a square, with a fine line around it.
use super::ShadowAround;
use crate::music::Music;
use crate::shared::{
    icons,
    tokens::{Shadow, effects},
};
use crate::theme::{Theme, shadows};
use crate::window_place;
use gpui::{
    App, BorderStyle, Bounds, Corners, IntoElement, Pixels, RenderImage, RenderOnce, Window, canvas, div, outline, point, prelude::*, px, size,
};
use sotto::CoverId;
use std::sync::Arc;

#[derive(IntoElement)]
pub struct Cover {
    cover: Option<CoverId>,
    size: Pixels,
    radii: Corners<Pixels>,
    line: bool,
    shadow: &'static [Shadow],
    /// How much of it the note takes that stands for a missing cover.
    note: f32,
}

/// A cover with sides of `size`.
pub fn cover(cover: Option<CoverId>, size: Pixels, radius: f32) -> Cover {
    Cover { cover, size, radii: Corners::all(px(radius)), line: true, shadow: &[], note: effects::NO_COVER_ICON_SHARE }
}

impl Cover {
    pub fn shadow(mut self, shadow: &'static [Shadow]) -> Self {
        self.shadow = shadow;
        self
    }
    /// For the one large cover of a page. When it is missing, the note in its place is smaller.
    pub fn large(mut self) -> Self {
        self.note = effects::NO_COVER_ICON_SHARE_LARGE;
        self
    }
    /// Rounds only one corner, for a cover that is a quarter of a picture. They are counted from the top left, row by row.
    pub fn corner(mut self, index: usize, radius: f32) -> Self {
        let round = |corner: usize| if corner == index { px(radius) } else { px(0.) };
        self.radii = Corners { top_left: round(0), top_right: round(1), bottom_left: round(2), bottom_right: round(3) };
        self
    }
    /// Without the line around it, for small covers.
    pub fn plain(mut self) -> Self {
        self.line = false;
        self
    }
}

impl RenderOnce for Cover {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let side = device_pixels(self.size, window);
        let image = self.cover.and_then(|cover| Music::covers(cx).get(cover, side, window));
        let edge = theme.colours.cover_edge;
        let (radii, line) = (self.radii, self.line);
        let frame = div().relative().flex_none().size(self.size);
        let frame = frame.rounded_tl(radii.top_left).rounded_tr(radii.top_right).rounded_bl(radii.bottom_left).rounded_br(radii.bottom_right);
        let Some(image) = image else {
            let empty = self.cover.is_none().then(|| super::icon(icons::MUSIC, self.size * self.note, theme.colours.text3));
            // The ground is translucent, and must not show the shadow behind it.
            let frame = if self.shadow.is_empty() { frame } else { frame.shadow_around(radii.top_left, self.shadow) };
            return frame.bg(theme.colours.fill).flex().items_center().justify_center().children(empty);
        };
        frame.shadow(shadows(self.shadow)).child(
            canvas(
                |_, _, _| {},
                move |bounds, (), window, _| {
                    paint(&image, bounds, radii, window);
                    if line {
                        window.paint_quad(outline(bounds, edge, BorderStyle::Solid).corner_radii(radii));
                    }
                },
            )
            .size_full(),
        )
    }
}

/// The side of a cover in pixels of the screen, which is the size to ask for.
pub fn device_pixels(size: Pixels, window: &Window) -> u32 {
    (f32::from(size) * window_place::scale(window)).ceil() as u32
}

/// Fills `bounds` with the picture. What does not fit is cut off on both sides.
pub fn paint(image: &Arc<RenderImage>, bounds: Bounds<Pixels>, radii: Corners<Pixels>, window: &mut Window) {
    let (width, height) = (image.size(0).width.0 as f32, image.size(0).height.0 as f32);
    let scale = (bounds.size.width / width).max(bounds.size.height / height);
    let whole = size(scale * width, scale * height);
    let origin = bounds.origin + point((bounds.size.width - whole.width) / 2., (bounds.size.height - whole.height) / 2.);
    // It fails only for a picture without pixels, which the library never sends.
    let _ = window.paint_image(bounds, Bounds::new(origin, whole), radii, image.clone(), 0, false);
}
