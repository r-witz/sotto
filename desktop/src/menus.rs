//! The menus of the things in the library.
use crate::changes;
pub use crate::changes::{keep, say};
use crate::music::Music;
use crate::playlists;
use crate::router::{Route, Router};
use crate::shared::{icons, texts};
use crate::ui::menu::{Entry, Menu, Part};
use crate::ui::{Overlays, Picture};
use gpui::{App, Bounds, Pixels, SharedString, Window};
use sotto::{AlbumId, ArtistId, Item, PlaylistId, TrackId};

pub fn open_album(album: AlbumId, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let Some(row) = Music::library(cx).row(album) else { return };
    let title = SharedString::from(row.title().to_owned());
    let (picture, detail) = (Picture::Cover(row.cover()), artist_or_various(row.artist_name()));
    let menu = thing(album.into(), picture, title, detail, at, cx);
    Overlays::open(menu, at, window, cx);
}

pub fn open_artist(artist: ArtistId, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let Some(row) = Music::library(cx).row(artist) else { return };
    let menu = thing(artist.into(), Picture::Artist(row.cover()), artist_name(row.name()), texts::kind_artist().into(), at, cx);
    Overlays::open(menu, at, window, cx);
}

pub fn open_playlist(playlist: PlaylistId, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let Some(row) = Music::library(cx).row(playlist) else { return };
    let liked = playlist == PlaylistId::LIKED;
    let picture = Picture::Playlist((!liked).then(|| row.covers().collect()));
    let can_edit = row.can_edit();
    let mut menu = thing(playlist.into(), picture, playlists::title(playlist, cx), texts::kind_playlist().into(), at, cx);
    if can_edit || liked {
        menu = menu.part(Part::Line).entry(Entry::new(icons::PENCIL, texts::menu_edit(), move |window, cx| playlists::edit(playlist, window, cx)));
    }
    if can_edit && !liked {
        menu = menu.entry(Entry::new(icons::TRASH, texts::menu_delete(), move |window, cx| playlists::delete(playlist, window, cx)));
    }
    Overlays::open(menu, at, window, cx);
}

/// The menu of a thing of any kind. Genres and decades have none.
pub fn open_item(item: Item, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    match item {
        Item::Album(album) => open_album(album, at, window, cx),
        Item::Artist(artist) => open_artist(artist, at, window, cx),
        Item::Playlist(playlist) => open_playlist(playlist, at, window, cx),
        Item::Track(track) => open_track(track, false, at, window, cx),
        _ => {}
    }
}

/// The page or list that shows a track. Its menu does not lead to where the user is already.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Shown {
    Album,
    Artist,
    /// A playlist, and the place of the track in it when it may be removed.
    Playlist(PlaylistId, Option<u32>),
    Elsewhere,
}

pub fn open_track(track: TrackId, on_album: bool, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    open_track_on(track, if on_album { Shown::Album } else { Shown::Elsewhere }, at, window, cx);
}

pub fn open_track_on(track: TrackId, shown: Shown, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    if let Some(menu) = track_menu(track, shown, at, cx) {
        Overlays::open(menu, at, window, cx);
    }
}

/// The menu of a track, for places that add entries of their own.
pub fn track_menu(track: TrackId, shown: Shown, at: Bounds<Pixels>, cx: &App) -> Option<Menu> {
    let row = Music::library(cx).row(track)?;
    let title = SharedString::from(row.title().to_owned());
    let (liked, album, artist) = (row.liked(), row.album(), row.artist());
    let head = Part::Head { picture: Picture::Cover(row.cover()), title: title.clone(), detail: artist_name(row.artist_name()) };
    let like = Entry::new(
        if liked { icons::HEART_FILL } else { icons::HEART },
        if liked { texts::menu_liked() } else { texts::menu_like() },
        move |_, cx| like(track, !liked, cx),
    );
    let mut big = vec![like.on(liked), playlists::add_entry(track.into(), at)];
    big.extend(download(track.into(), title.clone(), cx));
    let menu = Menu::new(texts::player_more_for(&title)).part(head).part(Part::Big(big));
    let mut menu = queue_entries(menu, track.into(), title.clone());
    if let Some(album) = album.filter(|_| shown != Shown::Album) {
        menu = menu.entry(Entry::new(icons::ALBUM, texts::menu_go_to_album(), move |window, cx| Router::go(Route::Album(album), window, cx)));
    }
    if let Some(artist) = artist.filter(|_| shown != Shown::Artist) {
        menu = menu.entry(Entry::new(icons::ARTIST, texts::menu_go_to_artist(), move |window, cx| Router::go(Route::Artist(artist), window, cx)));
    }
    if let Shown::Playlist(playlist, Some(index)) = shown {
        let entry = Entry::new(icons::CLOSE, texts::menu_remove_from_playlist(), move |_, cx| {
            remove_from_playlist(playlist, index, &title, cx);
        });
        menu = menu.part(Part::Line).entry(entry);
    }
    Some(menu)
}

pub fn like(track: TrackId, liked: bool, cx: &mut App) {
    let change = Music::library(cx).like(track, liked);
    changes::keep(change, cx);
}

/// False when the service did not allow it.
pub fn remove_from_playlist(playlist: PlaylistId, index: u32, title: &str, cx: &mut App) -> bool {
    let change = Music::library(cx).playlist_remove(playlist, index..index + 1);
    let removed = change.is_some();
    if removed {
        say(texts::message_removed_from_playlist(title), change, cx);
    }
    removed
}

/// The artist of an album as it is written under the title.
pub fn artist_or_various(name: &str) -> SharedString {
    if name.is_empty() { texts::unknown_various_artists().into() } else { name.to_owned().into() }
}

/// An artist, or the words for a missing one.
pub fn artist_name(name: &str) -> SharedString {
    if name.is_empty() { texts::unknown_artist().into() } else { name.to_owned().into() }
}

/// What the menus of albums, artists and playlists have in common.
fn thing(item: Item, picture: Picture, title: SharedString, detail: SharedString, at: Bounds<Pixels>, cx: &App) -> Menu {
    let pinned = Music::library(cx).pins().iter().any(|pin| pin == item);
    // There is nothing in it to play or to add.
    let empty = matches!(item, Item::Playlist(playlist) if Music::library(cx).row(playlist).is_none_or(|row| row.tracks() == 0));
    let mut big = vec![pin(item, title.clone(), pinned)];
    if !empty {
        big.push(playlists::add_entry(item, at));
        big.extend(download(item, title.clone(), cx));
    }
    let menu = Menu::new(texts::player_more_for(&title)).part(Part::Head { picture, title: title.clone(), detail }).part(Part::Big(big));
    if empty { menu } else { queue_entries(menu, item, title) }
}

fn queue_entries(menu: Menu, item: Item, title: SharedString) -> Menu {
    let next = title.clone();
    menu.entry(Entry::new(icons::NEXT, texts::menu_play_next(), move |_, cx| {
        let change = Music::library(cx).play_next(item);
        say(texts::message_will_play_next(&next), change, cx);
    }))
    .entry(Entry::new(icons::QUEUE, texts::menu_add_to_queue(), move |_, cx| {
        let change = Music::library(cx).play_last(item);
        say(texts::message_added_to_queue(&title), change, cx);
    }))
}

fn pin(item: Item, title: SharedString, pinned: bool) -> Entry {
    let text = if pinned { texts::menu_pinned() } else { texts::menu_pin() };
    let entry = Entry::new(icons::PIN, text, move |_, cx| {
        let change = Music::library(cx).pin(item, !pinned);
        let text = match change {
            None => texts::pin_too_many().to_owned(),
            Some(_) if pinned => texts::message_unpinned(&title),
            Some(_) => texts::message_pinned(&title),
        };
        say(text, change, cx);
    });
    entry.on(pinned)
}

/// Keeps something on this device, or removes it. Only servers need that.
fn download(item: Item, title: SharedString, cx: &App) -> Option<Entry> {
    let library = Music::library(cx);
    if !library.source().can_download {
        return None;
    }
    let state = library.download_state(item);
    let here = state.tracks > 0 && state.done == state.tracks;
    let text = match (here, state.running) {
        (true, _) => texts::menu_downloaded().to_owned(),
        (_, true) => texts::download_progress(state.done.into(), state.tracks.into()),
        _ => texts::menu_download().to_owned(),
    };
    // While it is still on the way, this stops it.
    let had = here || state.running;
    let entry = Entry::new(if here { icons::DOWNLOADED } else { icons::DOWNLOAD }, text, move |_, cx| {
        let change = Music::library(cx).download(item, !had);
        let text = if had { texts::message_removed_from_device().to_owned() } else { texts::message_downloading(&title) };
        say(text, change, cx);
    });
    Some(entry.on(here))
}
