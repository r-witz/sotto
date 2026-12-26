//! The pages. Each has a file of its own, and [`open`] is the only place that knows them all.
mod album;
mod blocks;
mod dates;
mod frame;
mod grid;
mod home;
mod library;
mod playlist;
mod search;
mod shelf;
mod tiles;
mod title;
mod track_list;

use crate::music::Music;
use crate::router::{Place, Route};
use crate::shared::texts;
use gpui::{AnyView, App, AppContext, SharedString, Window};
use sotto::{AlbumId, ArtistId, CoverId, Filter, Item, PlaylistId, Sort};

/// Makes the view of a page. `place` is where the user left it.
pub fn open(route: Route, place: Place, window: &mut Window, cx: &mut App) -> AnyView {
    let scroll = place.scroll.clone();
    match route {
        Route::Home => cx.new(|cx| home::HomePage::new(scroll, window, cx)).into(),
        Route::Albums => cx.new(|cx| library::LibraryPage::<AlbumId>::new(place, window, cx)).into(),
        Route::Artists => cx.new(|cx| library::LibraryPage::<ArtistId>::new(place, window, cx)).into(),
        Route::Search => cx.new(|_| search::SearchPage).into(),
        Route::Album(album) => cx.new(|cx| album::AlbumPage::new(album, scroll, window, cx)).into(),
        Route::Artist(artist) => {
            let name = Music::library(cx).row(artist).map_or(texts::artist_gone().into(), |row| SharedString::from(row.name().to_owned()));
            cx.new(|_| title::TitlePage(name)).into()
        }
        Route::Playlists => cx.new(|cx| library::LibraryPage::<PlaylistId>::new(place, window, cx)).into(),
        Route::Playlist(playlist) => cx.new(|cx| playlist::PlaylistPage::new(playlist, scroll, window, cx)).into(),
        Route::Genre(_) | Route::Decade(_) => cx.new(|_| search::SearchPage).into(),
        Route::Blocks => cx.new(|cx| blocks::BlocksPage::new(scroll, window, cx)).into(),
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

/// The page that a test asks for: `home`, `albums`, `artists`, `search`, `liked`, `settings`, or `album/` and the start of a title.
pub fn find(page: Option<&str>, cx: &App) -> Route {
    let page = page.unwrap_or("albums");
    if let Some(title) = page.strip_prefix("album/") {
        let found = Music::library(cx).list(Item::Everything, Sort::NAME, Filter::NONE, title).first().copied();
        return found.map_or(Route::Albums, Route::Album);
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
