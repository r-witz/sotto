//! What lists of mixed things show: albums, artists and playlists next to each other.
use super::Music;
use crate::menus::artist_or_various;
use crate::router::Route;
use crate::shared::texts;
use crate::ui::Picture;
use gpui::{App, SharedString};
use sotto::{Item, PlaylistId};

#[derive(Clone)]
pub struct Thing {
    pub item: Item,
    pub picture: Picture,
    pub title: SharedString,
    /// The artist of an album, otherwise what it is.
    pub detail: SharedString,
    /// When music was last played from it, in seconds since 1970. 0 when that is not known.
    pub played: i64,
}

impl Thing {
    /// Reads them all at once. What is gone from the library is left out.
    pub fn read(items: impl IntoIterator<Item = Item>, cx: &App) -> Vec<Thing> {
        let items: Vec<Item> = items.into_iter().collect();
        let library = Music::library(cx);
        let thing = |(item, row): (Item, Option<sotto::Row>)| {
            let row = row?;
            let (title, name) = (SharedString::from(row.title().to_owned()), SharedString::from);
            let (picture, title, detail) = match item {
                Item::Artist(_) => (Picture::Artist(row.cover()), title, name(texts::kind_artist())),
                Item::Playlist(PlaylistId::LIKED) => (Picture::Playlist(None), name(texts::playlist_liked()), name(texts::kind_playlist())),
                Item::Playlist(id) => {
                    let covers = library.row(id).map(|row| row.covers().collect()).unwrap_or_default();
                    (Picture::Playlist(Some(covers)), title, name(texts::kind_playlist()))
                }
                _ => (Picture::Cover(row.cover()), title, artist_or_various(row.subtitle())),
            };
            Some(Thing { item, picture, title, detail, played: row.played() })
        };
        items.iter().copied().zip(library.mixed(&items)).filter_map(thing).collect()
    }

    /// The page about it.
    pub fn route(&self) -> Option<Route> {
        match self.item {
            Item::Album(album) => Some(Route::Album(album)),
            Item::Artist(artist) => Some(Route::Artist(artist)),
            Item::Playlist(playlist) => Some(Route::Playlist(playlist)),
            _ => None,
        }
    }
}
