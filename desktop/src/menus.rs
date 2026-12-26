//! The menus of the things in the library, and that of the outputs.
use crate::changes;
pub use crate::changes::say;
use crate::music::{self, Music};
use crate::playlists;
use crate::router::{Route, Router};
use crate::shared::{icons, texts};
use crate::ui::menu::{Entry, Menu, Part};
use crate::ui::{Icon, Overlays, Picture};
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
    let Some(row) = Music::library(cx).row(track) else { return };
    let title = SharedString::from(row.title().to_owned());
    let (liked, album, artist) = (row.liked(), row.album(), row.artist());
    let head = Part::Head { picture: Picture::Cover(row.cover()), title: title.clone(), detail: artist_name(row.artist_name()) };
    let like = Entry::new(
        if liked { icons::HEART_FILL } else { icons::HEART },
        if liked { texts::menu_liked() } else { texts::menu_like() },
        move |_, cx| like(track, !liked, cx),
    );
    let mut big = vec![like.on(liked), playlists::add_entry(track.into(), at)];
    big.extend(download(track.into(), cx));
    let menu = Menu::new(texts::player_more_for(&title)).part(head).part(Part::Big(big));
    let mut menu = queue_entries(menu, track.into(), title.clone());
    if let Some(album) = album.filter(|_| shown != Shown::Album) {
        menu = menu.entry(Entry::new(icons::ALBUM, texts::menu_go_to_album(), move |window, cx| Router::go(Route::Album(album), window, cx)));
    }
    if let Some(artist) = artist.filter(|_| shown != Shown::Artist) {
        menu = menu.entry(Entry::new(icons::ARTIST, texts::menu_go_to_artist(), move |window, cx| Router::go(Route::Artist(artist), window, cx)));
    }
    if let Shown::Playlist(playlist, Some(index)) = shown {
        let entry = Entry::new(icons::CLOSE, texts::menu_remove_from_playlist(), move |_, cx| remove_from_playlist(playlist, index, &title, cx));
        menu = menu.part(Part::Line).entry(entry);
    }
    Overlays::open(menu, at, window, cx);
}

pub fn like(track: TrackId, liked: bool, cx: &mut App) {
    let change = Music::library(cx).like(track, liked);
    changes::keep(change, cx);
}

pub fn remove_from_playlist(playlist: PlaylistId, index: u32, title: &str, cx: &mut App) {
    let change = Music::library(cx).playlist_remove(playlist, index..index + 1);
    if change.is_some() {
        say(texts::message_removed_from_playlist(title), change, cx);
    }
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
    let mut big = vec![pin(item, title.clone(), pinned), playlists::add_entry(item, at)];
    big.extend(download(item, cx));
    let menu = Menu::new(texts::player_more_for(&title)).part(Part::Head { picture, title: title.clone(), detail }).part(Part::Big(big));
    queue_entries(menu, item, title)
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
fn download(item: Item, cx: &App) -> Option<Entry> {
    let library = Music::library(cx);
    if !library.source().can_download {
        return None;
    }
    let state = library.download_state(item);
    let here = state.tracks > 0 && state.done == state.tracks;
    let text = if here { texts::menu_downloaded() } else { texts::menu_download() };
    let entry = Entry::new(if here { icons::DOWNLOADED } else { icons::DOWNLOAD }, text, move |_, cx| {
        let change = Music::library(cx).download(item, !here);
        if here {
            say(texts::message_removed_from_device(), change, cx);
        }
    });
    Some(entry.on(here))
}

/// What happens to the sound on its way, and the other outputs.
pub fn open_outputs(at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let library = Music::library(cx);
    let player = library.player();
    let mut menu = Menu::new(texts::player_output()).width(312.);
    let path = library.path();
    // Before the first sound, nobody knows what the output will get.
    if player.track.is_some() && path.rate > 0 {
        let (title, text) = music::verdict(&path);
        let output = music::output_name(library.output());
        let source = library.source();
        let from = if source.name.is_empty() { texts::source_local() } else { source.name };
        let mut way = vec![(texts::path_from(from).into(), music::quality_long(&path.file).into())];
        way.extend(music::steps(&path, player.volume, &output).into_iter().map(|(what, detail)| (what.into(), detail.into())));
        way.push((texts::path_to(&output).into(), crate::shared::format::bits_and_rate(path.bits, path.rate).into()));
        menu = menu.part(Part::Title(title.into())).part(Part::Text(text.into())).part(Part::Path(way));
    }
    menu = menu.part(Part::Heading(texts::output_play_on().into()));
    for output in library.outputs().into_iter().filter(|output| output.present() || output.in_use()) {
        let (id, name) = (output.id().to_owned(), music::output_name(Some(output)));
        let detail = if !output.present() {
            Some(texts::output_missing().to_owned())
        } else if output.rate() > 0 {
            Some(texts::path_up_to(&crate::shared::format::bits_and_rate(output.bits(), output.rate())))
        } else {
            None
        };
        let said = name.clone();
        let entry = Entry::new(output_icon(&name), name, move |_, cx| {
            if Music::library(cx).use_output(&id).is_ok() {
                say(texts::message_playing_on(&said), None, cx);
            }
        });
        let entry = entry.checked(output.in_use());
        menu = menu.entry(match detail {
            Some(detail) => entry.detail(detail),
            None => entry,
        });
    }
    Overlays::open(menu, at, window, cx);
}

/// The system only tells the name of an output, so the icon is a guess from it.
pub fn output_icon(name: &str) -> Icon {
    let name = name.to_lowercase();
    let has = |words: &[&str]| words.iter().any(|word| name.contains(word));
    if has(&["usb", "dac"]) {
        icons::USB
    } else if has(&["built-in", "internal", "analog", "laptop"]) || name == texts::output_system().to_lowercase() {
        icons::LAPTOP
    } else {
        icons::SPEAKER
    }
}
