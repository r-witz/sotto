//! Albums, artists and playlists as tiles, for grids and shelves.
use crate::menus;
use crate::music::Music;
use crate::playlists;
use crate::router::{Route, Router};
use crate::shared::texts;
use crate::ui::{Place, Tile};
use gpui::{AnyElement, App, IntoElement, Pixels, SharedString, Window};
use sotto::{AlbumId, ArtistId, Item, PlaylistId};

/// Plays something, or pauses and goes on when the music comes from there.
pub fn play(item: Item, cx: &mut App) {
    let player = Music::player(cx);
    if player.track.is_some() && player.from == Some(item) {
        Music::toggle(cx);
    } else {
        let _ = Music::library(cx).play(item, None, false);
    }
}

/// Whether the music comes from there, and whether it plays now.
pub fn playing(item: Item, cx: &App) -> Option<bool> {
    let player = Music::player(cx);
    (player.track.is_some() && player.from == Some(item)).then_some(player.playing)
}

/// The second line of an album.
#[derive(Clone, Copy, PartialEq)]
pub enum Second {
    Artist,
    /// In a list that is sorted by year.
    YearAndArtist,
    /// On the page of the artist.
    Year,
}

/// `None` when it is gone from the library.
pub fn album(album: AlbumId, side: Pixels, second: Second, place: Option<Place>, cx: &App) -> Option<AnyElement> {
    album_tile(album, side, second, cx).map(|tile| placed(tile, place))
}

/// An artist with the number of their albums.
pub fn artist(artist: ArtistId, side: Pixels, place: Option<Place>, cx: &App) -> Option<AnyElement> {
    artist_tile(artist, side, cx).map(|tile| placed(tile, place))
}

/// An artist with only the name.
pub fn artist_name(artist: ArtistId, side: Pixels, cx: &App) -> Option<AnyElement> {
    artist_tile(artist, side, cx).map(|tile| tile.only_name().into_any_element())
}

/// A playlist. `detail` is the number of its tracks, unless it says something else.
pub fn playlist(playlist: PlaylistId, side: Pixels, detail: Option<String>, place: Option<Place>, cx: &App) -> Option<AnyElement> {
    playlist_tile(playlist, side, detail, cx).map(|tile| placed(tile, place))
}

/// The same tiles, only to look at.
pub fn still(item: Item, side: Pixels, cx: &App) -> Option<AnyElement> {
    let tile = match item {
        Item::Album(album) => album_tile(album, side, Second::Artist, cx),
        Item::Artist(artist) => artist_tile(artist, side, cx),
        Item::Playlist(playlist) => playlist_tile(playlist, side, None, cx),
        _ => None,
    };
    tile.map(|tile| tile.still().into_any_element())
}

fn album_tile(album: AlbumId, side: Pixels, second: Second, cx: &App) -> Option<Tile> {
    let row = Music::library(cx).row(album)?;
    let artist = menus::artist_or_various(row.artist_name());
    let year = (row.year() > 0).then(|| row.year().to_string());
    let detail: SharedString = match (second, year) {
        (Second::Artist, _) | (Second::YearAndArtist, None) => artist,
        (Second::YearAndArtist, Some(year)) => format!("{year}, {artist}").into(),
        (Second::Year, year) => year.unwrap_or_default().into(),
    };
    let open = move |window: &mut Window, cx: &mut App| Router::go(Route::Album(album), window, cx);
    let play = move |_: &mut Window, cx: &mut App| play(album.into(), cx);
    let mut tile = Tile::new(format!("album-{}", album.get()), row.cover(), side, row.title().to_owned(), detail, open, play)
        .playing(playing(album.into(), cx))
        .menu(move |at, window, cx| menus::open_album(album, at, window, cx));
    if let Some(artist) = row.artist().filter(|_| second != Second::Year) {
        tile = tile.on_detail(move |window, cx| Router::go(Route::Artist(artist), window, cx));
    }
    Some(tile)
}

fn artist_tile(artist: ArtistId, side: Pixels, cx: &App) -> Option<Tile> {
    let row = Music::library(cx).row(artist)?;
    let track = Music::playing(cx).filter(|playing| playing.artist == Some(artist)).map(|_| Music::player(cx).playing);
    let open = move |window: &mut Window, cx: &mut App| Router::go(Route::Artist(artist), window, cx);
    let play = move |_: &mut Window, cx: &mut App| play(artist.into(), cx);
    let detail = music_of(row.albums(), row.tracks());
    let tile = Tile::new(format!("artist-{}", artist.get()), row.cover(), side, menus::artist_name(row.name()), detail, open, play)
        .artist()
        .playing(track)
        .menu(move |at, window, cx| menus::open_artist(artist, at, window, cx));
    Some(tile)
}

fn playlist_tile(playlist: PlaylistId, side: Pixels, detail: Option<String>, cx: &App) -> Option<Tile> {
    let row = Music::library(cx).row(playlist)?;
    let open = move |window: &mut Window, cx: &mut App| Router::go(Route::Playlist(playlist), window, cx);
    let play = move |_: &mut Window, cx: &mut App| play(playlist.into(), cx);
    let detail = detail.unwrap_or_else(|| texts::count_tracks(row.tracks().into()));
    let title = playlists::title(playlist, cx);
    let tile = Tile::new(format!("playlist-{}", playlist.get()), None, side, title, detail, open, play)
        .playlist(row.covers().collect(), playlist == PlaylistId::LIKED, cx)
        .playing(playing(playlist.into(), cx))
        .menu(move |at, window, cx| menus::open_playlist(playlist, at, window, cx));
    Some(tile)
}

fn placed(tile: Tile, place: Option<Place>) -> AnyElement {
    match place {
        Some(place) => tile.place(place).into_any_element(),
        None => tile.into_any_element(),
    }
}

/// How much music there is of an artist. Some have only tracks, on albums of others or on none.
pub fn music_of(albums: u32, tracks: u32) -> String {
    if albums > 0 { texts::count_albums(albums.into()) } else { texts::count_tracks(tracks.into()) }
}
