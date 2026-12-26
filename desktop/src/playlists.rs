//! What the user does with playlists as a whole: make one, add to it, edit and delete it.
use crate::changes;
use crate::music::Music;
use crate::router::{Route, Router};
use crate::shared::{icons, texts};
use crate::ui::menu::{Entry, Menu, Part};
use crate::ui::{Overlays, Picture};
use gpui::{App, Bounds, Global, Pixels, SharedString, Window};
use sotto::{Filter, Item, PlaylistId, Sort};

/// The playlist whose page should open in edit mode.
pub struct Editing(Option<PlaylistId>);
impl Global for Editing {}

impl Editing {
    /// True once, for the page that was meant.
    pub fn take(playlist: PlaylistId, cx: &mut App) -> bool {
        let meant = cx.try_global::<Editing>().is_some_and(|meant| meant.0 == Some(playlist));
        if meant {
            cx.set_global(Editing(None));
        }
        meant
    }
}

/// Opens the page of a playlist in edit mode.
pub fn edit(playlist: PlaylistId, window: &mut Window, cx: &mut App) {
    cx.set_global(Editing(Some(playlist)));
    Router::go(Route::Playlist(playlist), window, cx);
}

/// Makes an empty playlist and lets the user name it.
pub fn create(window: &mut Window, cx: &mut App) {
    if let Some(playlist) = make(cx).map(|(playlist, _)| playlist) {
        edit(playlist, window, cx);
    }
}

fn make(cx: &App) -> Option<(PlaylistId, String)> {
    let library = Music::library(cx);
    let playlists = library.list::<PlaylistId>(Item::Everything, Sort::OWN, Filter::NONE, "");
    let rows = library.rows(&playlists);
    let titles: Vec<&str> = rows.iter().flatten().map(|row| row.title()).collect();
    let title = free_title(&titles);
    library.new_playlist(&title).map(|playlist| (playlist, title))
}

/// "New playlist", or "New playlist 2" when there is one already.
fn free_title(taken: &[&str]) -> String {
    let numbered = (2..).map(texts::playlist_new_name_numbered);
    let mut titles = std::iter::once(texts::playlist_new_name().to_owned()).chain(numbered);
    titles.find(|title| !taken.contains(&title.as_str())).unwrap_or_default()
}

/// Deletes a playlist without a question, since it can be undone. Its page leads back to all playlists.
pub fn delete(playlist: PlaylistId, window: &mut Window, cx: &mut App) {
    let title = title(playlist, cx);
    let Some(change) = Music::library(cx).delete_playlist(playlist) else { return };
    if Router::route(cx) == Route::Playlist(playlist) {
        Router::go(Route::Playlists, window, cx);
    }
    changes::say(texts::message_playlist_deleted(&title), Some(change), cx);
}

/// The name of a playlist as it is shown.
pub fn title(playlist: PlaylistId, cx: &App) -> SharedString {
    if playlist == PlaylistId::LIKED {
        return texts::playlist_liked().into();
    }
    Music::library(cx).row(playlist).map(|row| row.title().to_owned()).unwrap_or_default().into()
}

/// The entry of a menu that opens the list of playlists in the same place.
pub fn add_entry(item: Item, at: Bounds<Pixels>) -> Entry {
    Entry::new(icons::PLUS, texts::menu_playlist(), move |window, cx| {
        let library = Music::library(cx);
        let mut menu = Menu::new(texts::playlist_add_to())
            .part(Part::Title(texts::playlist_add_to().into()))
            .entry(Entry::new(icons::PLUS, texts::menu_new_playlist(), move |_, cx| add_to_new(item, cx)))
            .part(Part::Line);
        // The last changed first.
        let playlists = library.list::<PlaylistId>(Item::Everything, Sort::ADDED, Filter::NONE, "");
        for (&playlist, row) in playlists.iter().zip(library.rows(&playlists).iter()) {
            let Some(row) = row.filter(|row| row.can_edit() && playlist != PlaylistId::LIKED && item != Item::Playlist(playlist)) else { continue };
            let title = row.title().to_owned();
            let entry = Entry::new(None, title.clone(), move |_, cx| {
                let change = Music::library(cx).playlist_add(playlist, item);
                changes::say(texts::message_added_to_playlist(&title), change, cx);
            });
            let picture = Picture::Playlist(Some(row.covers().collect()));
            menu = menu.entry(entry.picture(picture).detail(texts::count_tracks(row.tracks().into())));
        }
        Overlays::open(menu, at, window, cx);
    })
}

fn add_to_new(item: Item, cx: &mut App) {
    if let Some((playlist, title)) = make(cx) {
        let _ = Music::library(cx).playlist_add(playlist, item);
        changes::say_new(texts::message_added_to_playlist(&title), playlist, cx);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::testing::{Folder, app};
    use gpui::VisualTestContext;

    /// The names of the playlists that the user made.
    fn titles(cx: &mut VisualTestContext) -> Vec<String> {
        cx.run_until_parked();
        cx.update(|_, cx| {
            let library = Music::library(cx);
            let playlists = library.list::<PlaylistId>(Item::Everything, Sort::OWN, Filter::NONE, "");
            let own = playlists.iter().filter(|&&playlist| playlist != PlaylistId::LIKED);
            own.map(|&playlist| title(playlist, cx).to_string()).collect()
        })
    }

    #[test]
    fn a_new_playlist_waits_for_its_name() {
        let folder = Folder::new("new-playlist");
        let cx = &mut app(Route::Playlists, &folder);
        cx.update(create);
        assert_eq!(titles(cx), ["New playlist"]);
        assert!(matches!(cx.update(|_, cx| Router::route(cx)), Route::Playlist(_)));
        // The name is selected, so writing takes its place. Escape ends it, and keeps the name.
        cx.simulate_input("Rain");
        cx.simulate_keystrokes("escape");
        assert_eq!(titles(cx), ["Rain"]);
    }

    #[test]
    fn a_deleted_playlist_comes_back() {
        let folder = Folder::new("deleted-playlist");
        let cx = &mut app(Route::Playlists, &folder);
        cx.update(create);
        cx.simulate_keystrokes("escape");
        cx.update(|window, cx| {
            if let Route::Playlist(playlist) = Router::route(cx) {
                delete(playlist, window, cx);
            }
        });
        assert!(titles(cx).is_empty());
        assert!(cx.update(|_, cx| Router::route(cx)) == Route::Playlists);
        cx.simulate_keystrokes(if cfg!(target_os = "macos") { "cmd-z" } else { "ctrl-z" });
        assert_eq!(titles(cx), ["New playlist"]);
    }

    #[test]
    fn a_new_playlist_gets_a_name_of_its_own() {
        assert_eq!(free_title(&["Slow mornings"]), "New playlist");
        assert_eq!(free_title(&["New playlist", "New playlist 3"]), "New playlist 2");
        assert_eq!(free_title(&["New playlist", "New playlist 2"]), "New playlist 3");
    }
}
