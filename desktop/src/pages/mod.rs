//! The pages. Each has a file of its own, and [`open`] is the only place that knows them all.
mod album;
mod library;
mod playlist;
mod shelf;
mod title;
mod track_list;

use crate::menus;
use crate::music::Music;
use crate::router::{Route, Router};
use crate::shared::texts;
use crate::ui::Tile;
use gpui::{AnyElement, AnyView, App, AppContext, IntoElement, Pixels, ScrollHandle, Window};
use sotto::{AlbumId, Filter, Item, Sort};

/// Makes the view of a page. `scroll` holds the place where the user left it.
pub fn open(route: Route, scroll: ScrollHandle, window: &mut Window, cx: &mut App) -> AnyView {
    match route {
        Route::Home => cx.new(|_| title::TitlePage(texts::home_title())).into(),
        Route::Library => cx.new(|cx| library::LibraryPage::new(scroll, window, cx)).into(),
        Route::Album(album) => cx.new(|cx| album::AlbumPage::new(album, scroll, window, cx)).into(),
        Route::Playlist(playlist) => cx.new(|cx| playlist::PlaylistPage::new(playlist, scroll, window, cx)).into(),
        Route::Settings => cx.new(|_| title::TitlePage(texts::settings_title())).into(),
    }
}

/// The page that a test asks for: `library`, `settings`, or `album/` and the start of a title.
pub fn find(page: Option<&str>, cx: &App) -> Route {
    let page = page.unwrap_or("library");
    if let Some(title) = page.strip_prefix("album/") {
        let found = Music::library(cx).list(Item::Everything, Sort::NAME, Filter::NONE, title).first().copied();
        return found.map_or(Route::Library, Route::Album);
    }
    match page {
        "home" => Route::Home,
        "settings" => Route::Settings,
        "liked" => Route::Playlist(sotto::PlaylistId::LIKED),
        _ => Route::Library,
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
    Some(tile.playing(from_here.then_some(player.playing)).into_any_element())
}
