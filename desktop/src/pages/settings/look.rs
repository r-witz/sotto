//! The theme: light, dark, or as the system has it.
use super::section;
use crate::music::Music;
use crate::shared::texts;
use crate::theme::{Choice, Theme, Typed, mix};
use crate::ui::{control, group};
use gpui::{
    AnyElement, App, Background, Bounds, IntoElement, PathBuilder, Pixels, Point, Rgba, Role, Window, canvas, div, fill, linear_color_stop,
    linear_gradient, point, prelude::*, px, rgb, size,
};
use std::f32::consts::FRAC_PI_2;
use std::rc::Rc;

const CHOICES: [Choice; 3] = [Choice::Light, Choice::Dark, Choice::System];

fn choose(index: usize, cx: &mut App) {
    let choice = CHOICES[index];
    Music::library(cx).set_note(Choice::NOTE, choice.word());
    Theme::choose(choice, cx);
}

pub fn draw(window: &mut Window, cx: &mut App) -> AnyElement {
    let theme = Theme::get(cx);
    let (sizes, colours, accent) = (theme.sizes, theme.colours, theme.accent.line);
    let now = Theme::choice(cx);
    let radius = sizes.theme_radius;
    let mut stops = Vec::new();
    let mut tiles = Vec::new();
    for (index, choice) in CHOICES.into_iter().enumerate() {
        let on = choice == now;
        let name = match choice {
            Choice::Light => texts::settings_theme_light(),
            Choice::Dark => texts::settings_theme_dark(),
            Choice::System => texts::settings_theme_system(),
        };
        let state = control(("theme", index), window, cx).stop(on);
        stops.push(state.focus.clone());
        let tile = div()
            .id(("theme", index))
            .role(Role::RadioButton)
            .aria_label(name)
            .aria_toggled(on.into())
            .aria_position_in_set(index + 1)
            .aria_size_of_set(CHOICES.len());
        let picture = canvas(
            |_, _, _| {},
            move |place, (), window, _| {
                let mut edge = |width: f32, colour: Rgba| window.paint_quad(fill(place.dilate(px(width)), colour).corner_radii(px(radius + width)));
                if on {
                    edge(6., accent);
                    edge(3., colours.page);
                } else {
                    edge(1., colours.line);
                }
                scene(choice != Choice::Dark, false, place, radius, accent, window);
                if choice == Choice::System {
                    scene(false, true, place, radius, accent, window);
                }
            },
        );
        let ring = state.ring(px(radius + if on { 6. } else { 0. }), cx);
        let picture = div().relative().w_full().aspect_ratio(sizes.theme_ratio).child(picture.absolute().size_full()).child(ring);
        let label = div()
            .mt(px(11.))
            .flex()
            .justify_center()
            .typed(theme.types.theme_name)
            .text_color(mix(colours.text2, colours.text, if on { 1. } else { state.hover }))
            .child(name);
        let tile = state.listen(tile, Some(Rc::new(move |_, _, cx| choose(index, cx))));
        tiles.push(tile.flex_1().min_w_0().child(picture).child(label));
    }
    let tiles = group(div().id("themes"), stops, |index, _, cx| choose(index, cx))
        .role(Role::RadioGroup)
        .aria_label(texts::settings_theme())
        .flex()
        .gap(px(16.))
        .children(tiles);
    section(texts::settings_theme(), tiles, &theme).max_w(px(760.)).into_any_element()
}

/// A small picture of the app. `half` leaves out what lies left of the diagonal.
fn scene(light: bool, half: bool, place: Bounds<Pixels>, radius: f32, accent: Rgba, window: &mut Window) {
    let (width, height) = (f32::from(place.size.width), f32::from(place.size.height));
    let mut paint = |x: f32, y: f32, w: f32, h: f32, radius: f32, colour: Background| {
        let part = Bounds::new(place.origin + point(px(x), px(y)), size(px(w), px(h)));
        if !half {
            window.paint_quad(fill(part, colour).corner_radii(px(radius)));
            return;
        }
        let corners = right_of_diagonal(&rounded(part, radius), place);
        if corners.len() > 2 {
            let mut path = PathBuilder::fill();
            path.add_polygon(&corners, true);
            if let Ok(path) = path.build() {
                window.paint_path(path, colour);
            }
        }
    };
    let (ground, end, tint) = if light { (rgb(0xffffff), rgb(0xfbfbfc), 0.26) } else { (rgb(0x0b0b0d), rgb(0x0b0b0d), 0.34) };
    let shape: Background = if light { Rgba { a: 0.13, ..rgb(0x0c0c0e) } } else { Rgba { a: 0.17, ..rgb(0xffffff) } }.into();
    let sky = linear_gradient(160., linear_color_stop(mix(ground, accent, tint), 0.), linear_color_stop(end, 0.7));
    paint(0., 0., width, height, radius, sky);
    let (top, line) = (width * 0.1034, height * 0.34);
    for (part, long) in [(0., 1.), (0.42, 0.8), (0.84, 0.9)] {
        paint(width * 0.08, height * 0.15 + line * part, width * 0.15 * long, line * 0.16, 0., shape);
    }
    // Three covers, and the player below them.
    let cover = width * 0.172;
    for index in 0..3 {
        paint(width * (0.32 + 0.214 * index as f32), height * 0.05 + top, cover, cover, cover * 0.24, shape);
    }
    let bar = if light { rgb(0xffffff) } else { rgb(0x29292e) };
    paint(width * 0.32, height * 0.7, width * 0.6, height * 0.19, 9., bar.into());
    paint(width * 0.356, height * 0.694, width * 0.252, 3., 1.5, accent.into());
}

/// The outline of a box with round corners.
fn rounded(place: Bounds<Pixels>, radius: f32) -> Vec<Point<Pixels>> {
    const STEPS: usize = 12;
    let radius = px(radius);
    let inner = place.dilate(-radius);
    let corners = [(inner.right(), inner.top()), (inner.right(), inner.bottom()), (inner.left(), inner.bottom()), (inner.left(), inner.top())];
    let arc = |(quarter, (x, y)): (usize, (Pixels, Pixels))| {
        (0..=STEPS).map(move |step| {
            let (sin, cos) = (FRAC_PI_2 * (quarter as f32 - 1. + step as f32 / STEPS as f32)).sin_cos();
            point(x + radius * cos, y + radius * sin)
        })
    };
    corners.into_iter().enumerate().flat_map(arc).collect()
}

/// The part of a shape that is right of the line from the lower left to the upper right corner of `place`.
fn right_of_diagonal(shape: &[Point<Pixels>], place: Bounds<Pixels>) -> Vec<Point<Pixels>> {
    let side = |at: Point<Pixels>| (at.x - place.left()) / place.size.width + (at.y - place.top()) / place.size.height - 1.;
    let mut cut = Vec::with_capacity(shape.len() + 2);
    for (index, &to) in shape.iter().enumerate() {
        let from = shape[(index + shape.len() - 1) % shape.len()];
        let (a, b) = (side(from), side(to));
        if (a < 0.) != (b < 0.) {
            cut.push(from + (to - from) * (a / (a - b)));
        }
        if b >= 0. {
            cut.push(to);
        }
    }
    cut
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_diagonal_leaves_one_half() {
        let place = Bounds::new(point(px(10.), px(20.)), size(px(200.), px(100.)));
        let half = right_of_diagonal(&rounded(place, 0.), place);
        assert!(half.iter().all(|at| (at.x - px(10.)) / px(200.) + (at.y - px(20.)) / px(100.) > 0.999));
        let left = Bounds::new(place.origin, size(px(20.), px(20.)));
        assert!(right_of_diagonal(&rounded(left, 4.), place).is_empty());
    }
}
