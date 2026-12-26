//! The pages. Each has a file of its own, and [`open`] is the only place that knows them all.
mod album;
mod albums;
mod blocks;
mod frame;
mod playlist;
mod search;
mod shelf;
mod title;
mod track_list;

use crate::menus;
use crate::music::Music;
use crate::router::{Route, Router};
use crate::shared::texts;
use crate::ui::Tile;
use gpui::{AnyElement, AnyView, App, AppContext, IntoElement, Pixels, ScrollHandle, SharedString, Window};
use sotto::{AlbumId, CoverId, Filter, Item, Sort};

/// Makes the view of a page. `scroll` holds the place where the user left it.
pub fn open(route: Route, scroll: ScrollHandle, window: &mut Window, cx: &mut App) -> AnyView {
    match route {
        Route::Home => cx.new(|_| title::TitlePage(texts::home_title().into())).into(),
        Route::Albums => cx.new(|cx| albums::AlbumsPage::new(scroll, window, cx)).into(),
        Route::Artists => cx.new(|_| title::TitlePage(texts::nav_artists().into())).into(),
        Route::Search => cx.new(|_| search::SearchPage).into(),
        Route::Album(album) => cx.new(|cx| album::AlbumPage::new(album, scroll, window, cx)).into(),
        Route::Artist(artist) => {
            let name = Music::library(cx).row(artist).map_or(texts::artist_gone().into(), |row| SharedString::from(row.name().to_owned()));
            cx.new(|_| title::TitlePage(name)).into()
        }
        Route::Playlists => cx.new(|_| title::TitlePage(texts::nav_playlists().into())).into(),
        Route::Playlist(playlist) => cx.new(|cx| playlist::PlaylistPage::new(playlist, scroll, window, cx)).into(),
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
        "search" => Route::Search,
        "settings" => Route::Settings,
        "liked" => Route::Playlist(sotto::PlaylistId::LIKED),
        _ => Route::Albums,
    }
}

/// An album in a grid or on a shelf. `None` when it is gone from the library.
fn album_tile(album: AlbumId, side: Pixels, _: &mut Window, cx: &mut App) -> Option<AnyElement> {
    let row = Music::library(cx).row(album)?;
    let player = Music::player(cx);
    let from_here = player.track.is_some() && player.from == Some(Item::Album(album));
    let play = move |_: &mut Window, cx: &mut App| {
        let player = Music::player(cx);
        if player.track.is_some() && player.from == Some(Item::Album(album)) {
            Music::toggle(cx);
        } else {
            let _ = Music::library(cx).play(album, None, false);
        }
    };
    let artist = menus::artist_or_various(row.artist_name());
    let open = move |window: &mut Window, cx: &mut App| Router::go(Route::Album(album), window, cx);
    let tile = Tile::new(format!("album-{}", album.get()), row.cover(), side, row.title().to_owned(), artist, open, play);
    let tile = tile.playing(from_here.then_some(player.playing));
    let tile = match row.artist() {
        Some(artist) => tile.on_detail(move |window, cx| Router::go(Route::Artist(artist), window, cx)),
        None => tile,
    };
    Some(tile.into_any_element())
}
