//! A tile with a name on it: a pin, a genre, a decade.
use super::control::{Action, Drawn, Press, control};
use super::hold::Holds;
use super::{Hold, Picture, Place, device_pixels, icon, movable, paint};
use crate::music::{Bake, Music};
use crate::shared::icons;
use crate::shared::tokens::effects;
use crate::theme::{Theme, Typed, shadows};
use gpui::{
    AnyElement, App, BorderStyle, Bounds, Corners, ElementId, IntoElement, MouseButton, Pixels, RenderOnce, Role, SharedString, Window, canvas, div,
    outline, prelude::*, px,
};
use std::rc::Rc;

#[derive(IntoElement)]
pub struct VeiledTile {
    id: SharedString,
    picture: Picture,
    title: SharedString,
    detail: Option<SharedString>,
    width: f32,
    height: f32,
    wide: bool,
    open: Option<Press>,
    menu: Option<Action>,
    holds: Option<Holds>,
    spoken: Option<SharedString>,
    place: Option<Place>,
}

impl VeiledTile {
    /// A square tile.
    pub fn new(id: impl Into<SharedString>, picture: Picture, title: impl Into<SharedString>, side: f32) -> Self {
        Self {
            id: id.into(),
            picture,
            title: title.into(),
            detail: None,
            width: side,
            height: side,
            wide: false,
            open: None,
            menu: None,
            holds: None,
            spoken: None,
            place: None,
        }
    }
    /// The low tile of a genre, with a larger name.
    pub fn wide(mut self, cx: &App) -> Self {
        self.wide = true;
        self.height = (self.width / Theme::get(cx).sizes.wide_tile_ratio).round();
        self
    }
    /// A second line, for example how many albums there are.
    pub fn detail(mut self, detail: impl Into<SharedString>) -> Self {
        self.detail = Some(detail.into());
        self
    }
    pub fn open(mut self, open: impl Fn(&mut Window, &mut App) + 'static) -> Self {
        self.open = Some(Rc::new(open));
        self
    }
    /// What a right click opens.
    pub fn menu(mut self, menu: impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static) -> Self {
        self.menu = Some(Rc::new(menu));
        self
    }
    /// For a tile in a grid that is one stop of the Tab key.
    pub fn place(mut self, place: Place) -> Self {
        self.place = Some(place);
        self
    }
    /// What a screen reader says, when that is more than the text on it.
    pub fn spoken(mut self, spoken: impl Into<SharedString>) -> Self {
        self.spoken = Some(spoken.into());
        self
    }
    /// Makes it a thing that can be moved instead of opened. `spoken` tells a screen reader how.
    pub fn movable(mut self, spoken: impl Into<SharedString>, holds: impl Fn(Hold, &mut Window, &mut App) + 'static) -> Self {
        self.spoken = Some(spoken.into());
        self.holds = Some(Rc::new(holds));
        self
    }

    fn picture(&self, state: &Drawn, window: &mut Window, cx: &mut App) -> AnyElement {
        let theme = Theme::get(cx);
        let radius = px(theme.sizes.pin_radius);
        let edge = theme.colours.tile_edge;
        let (width, height) = (device_pixels(px(self.width), window), device_pixels(px(self.height), window));
        let parts = self.picture.parts();
        let image = Music::covers(cx).baked(Bake::Veil, parts, (width, height), window, cx);
        // Without a cover the same shade lies on a flat ground with an icon.
        let flat = parts[0].is_none().then(|| {
            let side = self.width.min(self.height) * effects::NO_COVER_ICON_SHARE;
            let (ground, sign, colour) = match self.picture {
                Picture::Playlist(None) => (Some(theme.accent.fill), icons::HEART_FILL, theme.accent.on_fill),
                Picture::Artist(_) => (None, icons::ARTIST, theme.colours.text3),
                _ => (None, icons::MUSIC, theme.colours.text3),
            };
            let flat = div().absolute().inset_0().rounded(radius).flex().items_center().justify_center().child(icon(sign, px(side), colour));
            if let Some(ground) = ground { flat.bg(ground) } else { flat }
        });
        let grown = 1. + (effects::TILE_HOVER_SCALE - 1.) * state.hover - (effects::TILE_HOVER_SCALE - effects::TILE_PRESS_SCALE) * state.press;
        let inset = |side: f32| px(side * (1. - grown) / 2.);
        let drawn = canvas(
            |_, _, _| {},
            move |bounds, (), window, _| {
                if let Some(image) = &image {
                    paint(image, bounds, Corners::all(radius), window);
                }
                window.paint_quad(outline(bounds, edge, BorderStyle::Solid).corner_radii(radius));
            },
        );
        div()
            .absolute()
            .top(inset(self.height))
            .bottom(inset(self.height))
            .left(inset(self.width))
            .right(inset(self.width))
            .rounded(radius)
            .bg(theme.colours.fill)
            .shadow(shadows(theme.colours.shadow_cover))
            .children(flat)
            .child(drawn.absolute().size_full())
            .into_any_element()
    }
}

impl RenderOnce for VeiledTile {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let id = ElementId::Name(self.id.clone());
        let (stop, ring) = self.place.map_or((true, false), |place| (false, place.ring));
        let state = control(id.clone(), window, cx).stop(stop).marked(ring);
        let picture = self.picture(&state, window, cx);
        let title = match (self.wide, &self.detail) {
            (true, _) => theme.types.wide_tile_title,
            (false, Some(_)) => theme.types.decade_title,
            (false, None) => theme.types.tile_title,
        };
        let spoken = self.spoken.unwrap_or_else(|| match &self.detail {
            Some(detail) => format!("{}, {detail}", self.title).into(),
            None => self.title.clone(),
        });
        let tile = div().id(id).relative().flex_none().w(px(self.width)).h(px(self.height)).role(Role::Button).aria_label(spoken);
        let tile = match self.place {
            Some(place) => {
                let tile = tile.role(Role::ListItem).aria_position_in_set(place.index + 1).aria_size_of_set(place.count);
                if place.ring { tile.aria_active_descendant() } else { tile }
            }
            None => tile,
        };
        let tile = match (self.holds, self.open) {
            (Some(holds), _) => movable(tile, &state, move |hold, window, cx| holds(hold, window, cx)),
            (None, open) => {
                state.listen(tile, open.map(|open| Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| open(window, cx)) as _))
            }
        };
        let tile = match self.menu {
            Some(menu) => state.menu(tile, menu.clone()).on_mouse_down(MouseButton::Right, move |event, window, cx| {
                window.prevent_default();
                menu(Bounds { origin: event.position, size: gpui::Size::default() }, window, cx);
            }),
            None => tile,
        };
        let detail = self.detail.map(|detail| div().truncate().typed(theme.types.tile_detail).text_color(theme.colours.tile_text2).child(detail));
        let label = div()
            .absolute()
            .left(px(14.))
            .right(px(14.))
            .bottom(px(12.))
            .text_color(theme.colours.tile_text)
            .child(div().typed(title).line_clamp(2).text_ellipsis().child(self.title))
            .children(detail);
        tile.child(picture).child(label).child(state.ring(px(theme.sizes.pin_radius) - px(2.), cx))
    }
}
