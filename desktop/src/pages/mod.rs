//! The pages. Each has a file of its own, and [`open`] is the only place that knows them all.
mod album;
mod artist;
mod blocks;
mod column;
mod dates;
mod frame;
mod grid;
mod hero;
mod home;
mod library;
mod playlist;
mod search;
mod tiles;
mod title;
mod track_list;

use crate::music::Music;
use crate::router::{Place, Route};
use crate::shared::texts;
use gpui::{AnyView, App, AppContext, Window};
use sotto::{AlbumId, ArtistId, CoverId, Filter, Id, Item, PlaylistId, Sort};

/// Makes the view of a page. `place` is where the user left it.
pub fn open(route: Route, place: Place, window: &mut Window, cx: &mut App) -> AnyView {
    match route {
        Route::Home => cx.new(|cx| home::HomePage::new(place.scroll, window, cx)).into(),
        Route::Albums => cx.new(|cx| library::LibraryPage::<AlbumId>::new(place, window, cx)).into(),
        Route::Artists => cx.new(|cx| library::LibraryPage::<ArtistId>::new(place, window, cx)).into(),
        Route::Search => cx.new(|cx| search::SearchPage::new(place, window, cx)).into(),
        Route::Album(album) => cx.new(|cx| album::AlbumPage::new(album, place, window, cx)).into(),
        Route::Artist(artist) => cx.new(|cx| artist::ArtistPage::new(artist, place, window, cx)).into(),
        Route::Playlists => cx.new(|cx| library::LibraryPage::<PlaylistId>::new(place, window, cx)).into(),
        Route::Playlist(playlist) => cx.new(|cx| playlist::PlaylistPage::new(playlist, place, window, cx)).into(),
        Route::Genre(genre) => cx.new(|cx| search::CategoryPage::new(genre.into(), place, window, cx)).into(),
        Route::Decade(decade) => cx.new(|cx| search::CategoryPage::new(decade.into(), place, window, cx)).into(),
        Route::Blocks => cx.new(|cx| blocks::BlocksPage::new(place.scroll, window, cx)).into(),
        Route::Settings => cx.new(|_| title::TitlePage(texts::settings_title().into())).into(),
    }
}

/// The cover of what a page is about. It gives the page its light and its accent colour.
pub fn cover_of(route: Route, cx: &App) -> Option<CoverId> {
    let library = Music::library(cx);
    match route {
        Route::Album(album) => library.row(album)?.cover(),
        Route::Artist(artist) => library.row(artist)?.cover(),
        _ => None,
    }
}

/// The page that a test asks for: `home`, `albums`, `artists`, `search`, `liked`, `settings`, or `album/`, `artist/`, `playlist/`, `genre/`, `decade/` and the start of a name.
pub fn find(page: Option<&str>, cx: &App) -> Route {
    let page = page.unwrap_or("albums");
    if let Some((kind, name)) = page.split_once('/') {
        let route = match kind {
            "album" => first(name, cx).map(Route::Album),
            "artist" => first(name, cx).map(Route::Artist),
            "playlist" => first(name, cx).map(Route::Playlist),
            "genre" => first(name, cx).map(Route::Genre),
            "decade" => first(name, cx).map(Route::Decade),
            _ => None,
        };
        return route.unwrap_or(Route::Albums);
    }
    match page {
        "home" => Route::Home,
        "blocks" => Route::Blocks,
        "artists" => Route::Artists,
        "playlists" => Route::Playlists,
        "search" => Route::Search,
        "settings" => Route::Settings,
        "liked" => Route::Playlist(sotto::PlaylistId::LIKED),
        _ => Route::Albums,
    }
}

/// The first thing of a kind with this name.
fn first<K: Id>(name: &str, cx: &App) -> Option<K> {
    Music::library(cx).list(Item::Everything, Sort::NAME, Filter::NONE, name).first().copied()
}
