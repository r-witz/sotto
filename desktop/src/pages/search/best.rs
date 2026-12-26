//! The best match of a search: a large picture with its name and a button that plays it.
use crate::menus;
use crate::music::{Music, Thing};
use crate::pages::tiles;
use crate::router::{Route, Router};
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed, shadows};
use crate::ui::{Ground, IconButton, Picture, control, cover, mosaic};
use gpui::{AnyElement, App, Bounds, IntoElement, MouseButton, Pixels, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use sotto::Item;
use std::rc::Rc;

/// The height of the name with the button, and the gap above it.
const WORDS: f32 = 48.;
const GAP: f32 = 14.;

/// How high it is, without the title of the section.
pub fn height(theme: &Theme) -> f32 {
    theme.sizes.best_cover + GAP + WORDS
}

#[derive(IntoElement)]
pub struct Best {
    thing: Thing,
    /// What it is, in words.
    detail: String,
}

impl Best {
    /// `None` when it is gone from the library.
    pub fn new(item: Item, cx: &App) -> Option<Self> {
        let thing = Thing::read([item], cx).pop()?;
        let detail = match item {
            Item::Album(_) => texts::search_album_by(&thing.detail),
            Item::Track(_) => texts::search_track_by(&thing.detail),
            _ => thing.detail.to_string(),
        };
        Some(Self { thing, detail })
    }
}

/// Opens the page of something. A track leads to its album.
pub fn open(item: Item, window: &mut Window, cx: &mut App) {
    let route = match item {
        Item::Album(album) => Some(Route::Album(album)),
        Item::Artist(artist) => Some(Route::Artist(artist)),
        Item::Playlist(playlist) => Some(Route::Playlist(playlist)),
        Item::Track(track) => Music::library(cx).row(track).and_then(|row| row.album()).map(Route::Album),
        _ => None,
    };
    if let Some(route) = route {
        Router::go(route, window, cx);
    }
}

impl RenderOnce for Best {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (side, radius) = (theme.sizes.best_cover, theme.sizes.best_cover_radius);
        let Thing { item, picture, title, .. } = self.thing;
        let shadow = theme.colours.shadow_cover_best;
        let (picture, radius): (AnyElement, f32) = match picture {
            Picture::Cover(picture) => (cover(picture, px(side), radius).shadow(shadow).into_any_element(), radius),
            Picture::Artist(picture) => (cover(picture, px(side), side / 2.).shadow(shadow).into_any_element(), side / 2.),
            Picture::Playlist(covers) => (mosaic(covers.as_deref(), side, radius, cx).shadow(shadows(shadow)).into_any_element(), radius),
        };
        let state = control("best", window, cx);
        let label = SharedString::from(format!("{title}, {}", self.detail));
        let press = Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| open(item, window, cx));
        let card = state.listen(div().id("best").relative().size(px(side)).role(Role::Button).aria_label(label), Some(press));
        let playing = tiles::playing(item, cx) == Some(true);
        let (icon, spoken) = if playing { (icons::PAUSE, texts::player_pause().into()) } else { (icons::PLAY, texts::player_play_thing(&title)) };
        let play = IconButton::new("best-play", icon, spoken).size(theme.sizes.best_play, 24.).ground(Ground::Accent);
        let words = div()
            .id("best-words")
            .flex_1()
            .min_w_0()
            .cursor_pointer()
            .on_click(move |_, window, cx| open(item, window, cx))
            .child(div().truncate().typed(theme.types.best_title).child(title))
            .child(div().truncate().typed(theme.types.body).text_color(theme.colours.text2).child(self.detail));
        div()
            .w(px(side))
            .on_mouse_down(MouseButton::Right, move |event, window, cx| {
                window.prevent_default();
                menus::open_item(item, Bounds { origin: event.position, size: Default::default() }, window, cx);
            })
            .child(card.child(picture).child(state.ring(px(radius), cx)))
            .child(
                div()
                    .mt(px(GAP))
                    .h(px(WORDS))
                    .flex()
                    .items_center()
                    .gap(px(12.))
                    .child(words)
                    .child(play.action(move |_, _, cx| tiles::play(item, cx))),
            )
    }
}
