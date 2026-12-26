//! The menus of the things in the library, and that of the outputs.
use crate::music::{self, Music};
use crate::router::{Route, Router};
use crate::shared::{icons, texts};
use crate::ui::menu::{Entry, Menu, Part};
use crate::ui::{Icon, Overlays};
use gpui::{App, Bounds, Pixels, SharedString, Window};
use sotto::{AlbumId, Change, Item, PlaylistId, TrackId};
use std::rc::Rc;

/// Says what happened, and lets the user take it back.
pub fn say(text: impl Into<SharedString>, change: Option<Change>, cx: &mut App) {
    let undo = change.map(|change| {
        let undo = move |_: &mut Window, cx: &mut App| {
            if Music::library(cx).undo(change).is_err() {
                Overlays::say(texts::message_cannot_undo(), None, cx);
            }
        };
        Rc::new(undo) as Rc<dyn Fn(&mut Window, &mut App)>
    });
    Overlays::say(text, undo, cx);
}

pub fn open_album(album: AlbumId, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let library = Music::library(cx);
    let Some(row) = library.row(album) else { return };
    let title = SharedString::from(row.title().to_owned());
    let pinned = library.pins().iter().any(|item| item == Item::Album(album));
    let head = Part::Head { cover: row.cover(), title: title.clone(), detail: artist_or_various(row.artist_name()) };
    let menu = Menu::new(texts::player_more_for(&title))
        .part(head)
        .part(Part::Big(vec![pin(album.into(), title.clone(), pinned), playlist(album.into(), at)]));
    Overlays::open(queue_entries(menu, album.into(), title), at, window, cx);
}

pub fn open_track(track: TrackId, on_album: bool, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let Some(row) = Music::library(cx).row(track) else { return };
    let title = SharedString::from(row.title().to_owned());
    let (liked, album) = (row.liked(), row.album());
    let head = Part::Head { cover: row.cover(), title: title.clone(), detail: row.artist_name().to_owned().into() };
    let like = Entry::new(
        if liked { icons::HEART_FILL } else { icons::HEART },
        if liked { texts::menu_liked() } else { texts::menu_like() },
        move |_, cx| {
            Music::library(cx).like(track, !liked);
        },
    );
    let menu = Menu::new(texts::player_more_for(&title)).part(head).part(Part::Big(vec![like.on(liked), playlist(track.into(), at)]));
    let mut menu = queue_entries(menu, track.into(), title);
    if let Some(album) = album.filter(|_| !on_album) {
        menu = menu.entry(Entry::new(icons::ALBUM, texts::menu_go_to_album(), move |window, cx| Router::go(Route::Album(album), window, cx)));
    }
    Overlays::open(menu, at, window, cx);
}

/// The artist of an album as it is written under the title.
pub fn artist_or_various(name: &str) -> SharedString {
    if name.is_empty() { texts::unknown_various_artists().into() } else { name.to_owned().into() }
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

/// Opens the list of playlists in the same place.
fn playlist(item: Item, at: Bounds<Pixels>) -> Entry {
    Entry::new(icons::LIST, texts::menu_playlist(), move |window, cx| {
        let library = Music::library(cx);
        let playlists = library.list::<PlaylistId>(Item::Everything, sotto::Sort::OWN, sotto::Filter::NONE, "");
        let mut menu = Menu::new(texts::playlist_add_to()).part(Part::Title(texts::playlist_add_to().into())).entry(Entry::new(
            icons::PLUS,
            texts::menu_new_playlist(),
            move |_, cx| {
                let library = Music::library(cx);
                if let Some(playlist) = library.new_playlist(texts::playlist_new_name()) {
                    let change = library.playlist_add(playlist, item);
                    say(texts::message_added_to_playlist(texts::playlist_new_name()), change, cx);
                }
            },
        ));
        for (id, row) in playlists.iter().copied().zip(library.rows(&playlists).iter()) {
            let Some(row) = row.filter(|row| row.can_edit()) else { continue };
            let title = row.title().to_owned();
            let entry = Entry::new(icons::LIST, title.clone(), move |_, cx| {
                let change = Music::library(cx).playlist_add(id, item);
                say(texts::message_added_to_playlist(&title), change, cx);
            });
            menu = menu.entry(entry.detail(texts::count_tracks(row.tracks().into())));
        }
        Overlays::open(menu, at, window, cx);
    })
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
