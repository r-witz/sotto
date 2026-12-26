//! What the search page shows besides albums and playlists: rows of recent things, artists and lyrics, and tiles of genres and decades.
use crate::menus;
use crate::music::{Music, Thing};
use crate::pages::grid::{Kind, Shape};
use crate::pages::tiles::Second;
use crate::router::{Route, Router};
use crate::shared::tokens::{Sizes, columns};
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{FOUND_INSET, IconButton, ItemRow, Picture, Place, ROW_INSET, VeiledTile};
use gpui::{AnyElement, App, Bounds, IntoElement, Pixels, SharedString, Window, div, prelude::*, px};
use sotto::{ArtistId, CoverId, DecadeId, GenreId, Item, TrackId};

/// Something that was opened from the results of a search before.
#[derive(Clone, PartialEq)]
pub struct Recent(pub Item);

/// The gaps between the columns and between the rows.
const RECENT_GAPS: (f32, f32) = (16., 4.);
const CROSS: f32 = 36.;

impl Kind for Recent {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        Shape::flat(page, columns::recent_searches(page), RECENT_GAPS, |_| sizes.row_recent, ROW_INSET, sizes)
    }
    fn tile(self, _: Pixels, _: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        let thing = Thing::read([self.0], cx).pop()?;
        let (item, id) = (self.0, format!("recent-{}", place.index));
        // The cross lies on the row, so that the row is as wide as its ground.
        let cross = IconButton::new(gpui::ElementId::Name(format!("{id}-remove").into()), icons::CLOSE, texts::search_remove_recent(&thing.title));
        let cross = cross.size(CROSS, 20.).stop(place.at).action(move |_, _, cx| {
            cx.stop_propagation();
            Recent(item).remove(cx);
        });
        let row = ItemRow::new(id, thing.picture, thing.title, thing.detail, move |window, cx| Recent(item).open(window, cx));
        let row = row.menu(move |at, window, cx| Recent(item).menu(at, window, cx)).place(place).end(div().mr(px(-4.)).child(cross));
        Some(div().flex_1().min_w_0().child(row).into_any_element())
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        if let Some(route) = Thing::read([self.0], cx).first().and_then(Thing::route) {
            Router::go(route, window, cx);
        }
    }
    fn menu(self, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        menus::open_item(self.0, at, window, cx);
    }
    fn remove(self, cx: &mut App) -> bool {
        let change = Music::library(cx).forget_search(Some(self.0));
        menus::keep(change, cx);
        true
    }
}

/// An artist that a search found.
#[derive(Clone, PartialEq)]
pub struct FoundArtist {
    pub artist: ArtistId,
    pub find: SharedString,
}

impl Kind for FoundArtist {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        Shape::flat(page, columns::artist_rows(page), (4., 0.), |_| sizes.row_artist, FOUND_INSET, sizes)
    }
    fn tile(self, _: Pixels, _: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        let artist = self.artist;
        let row = Music::library(cx).row(artist)?;
        let detail = if row.albums() > 0 { texts::count_albums(row.albums().into()) } else { texts::count_tracks(row.tracks().into()) };
        let id = format!("found-artist-{}", artist.get());
        let open = move |window: &mut Window, cx: &mut App| Router::go(Route::Artist(artist), window, cx);
        let row = ItemRow::new(id, Picture::Artist(row.cover()), menus::artist_name(row.name()), detail, open).artist().find(self.find);
        let row = row.menu(move |at, window, cx| menus::open_artist(artist, at, window, cx)).place(place);
        Some(div().flex_1().min_w_0().child(row).into_any_element())
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        Router::go(Route::Artist(self.artist), window, cx);
    }
    fn menu(self, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        menus::open_artist(self.artist, at, window, cx);
    }
}

/// A line of a lyric that a search found.
#[derive(Clone, PartialEq)]
pub struct FoundLine {
    pub track: TrackId,
    pub line: SharedString,
    /// When it is sung, in milliseconds.
    pub start: Option<u32>,
    pub find: SharedString,
}

impl Kind for FoundLine {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        Shape::flat(page, 1, (0., 0.), |_| sizes.row_recent, FOUND_INSET, sizes)
    }
    fn tile(self, _: Pixels, _: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        let theme = Theme::get(cx);
        let track = self.track;
        let row = Music::library(cx).row(track)?;
        let detail = texts::player_title_and_artist(row.title(), &menus::artist_name(row.artist_name()));
        let time = self.start.map(|start| {
            let time = format::time(start.into());
            div().flex_none().typed(theme.types.track_time).text_color(theme.colours.text2).child(time)
        });
        let id = format!("line-{}", track.get());
        let this = self.clone();
        let row = ItemRow::new(id, Picture::Cover(row.cover()), self.line, detail, move |window, cx| this.clone().open(window, cx));
        let row = row.line().find(self.find).menu(move |at, window, cx| menus::open_track(track, false, at, window, cx)).place(place);
        let row = match time {
            Some(time) => row.end(time),
            None => row,
        };
        Some(div().flex_1().min_w_0().child(row).into_any_element())
    }
    /// Plays the track from this line on.
    fn open(self, _: &mut Window, cx: &mut App) {
        let library = Music::library(cx);
        if library.play_tracks(&[self.track], Some(0), false, None).is_ok()
            && let Some(start) = self.start
        {
            library.seek(start);
        }
    }
    fn menu(self, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        menus::open_track(self.track, false, at, window, cx);
    }
}

impl Kind for GenreId {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        let gap = sizes.tile_wide_gap;
        Shape::flat(page, columns::genres(page), (gap, gap), |side| (side / sizes.wide_tile_ratio).round(), 0., sizes)
    }
    fn tile(self, side: Pixels, _: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        let row = Music::library(cx).row(self)?;
        let tile = tile(format!("genre-{}", self.get()), row.cover(), genre_name(&row), row.albums(), side, place);
        Some(tile.wide(cx).open(move |window, cx| self.open(window, cx)).into_any_element())
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        Router::go(Route::Genre(self), window, cx);
    }
}

impl Kind for DecadeId {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        let gap = sizes.decade_gap;
        Shape::flat(page, columns::decades(page), (gap, gap), |side| side, 0., sizes)
    }
    fn tile(self, side: Pixels, _: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        let row = Music::library(cx).row(self)?;
        let tile = tile(format!("decade-{}", self.get()), row.cover(), decade_name(&row), row.albums(), side, place);
        Some(tile.open(move |window, cx| self.open(window, cx)).into_any_element())
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        Router::go(Route::Decade(self), window, cx);
    }
}

fn tile(id: String, cover: Option<CoverId>, name: SharedString, albums: u32, side: Pixels, place: Place) -> VeiledTile {
    VeiledTile::new(id, Picture::Cover(cover), name, f32::from(side)).detail(texts::count_albums(albums.into())).place(place)
}

pub fn genre_name(row: &sotto::Tile) -> SharedString {
    row.name().to_owned().into()
}

/// The oldest music has no decade of its own.
pub fn decade_name(row: &sotto::Tile) -> SharedString {
    if row.name().is_empty() { texts::search_before_nineteen_seventy().into() } else { row.name().to_owned().into() }
}
