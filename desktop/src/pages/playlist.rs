//! A playlist, or the liked tracks. The user can look for something in it, and edit it in place.
use super::column::Column;
use super::frame::{empty, frame, only, tools};
use super::hero::{self, Actions, hero};
use super::track_list::{Look, TrackList};
use crate::menus::{self, Shown};
use crate::music::Music;
use crate::playlists::{self, Editing};
use crate::router::{Place, Router};
use crate::shared::{format, texts};
use crate::theme::{Theme, shadows};
use crate::ui::{Field, FieldEvent, Finder, FinderKind, Look as ButtonLook, TextButton, large_mosaic, stack};
use gpui::{AnyElement, App, AppContext, Context, Entity, IntoElement, Render, SharedString, Subscription, Window, div, prelude::*, px};
use sotto::{CoverId, Event, Filter, PlaylistId, Sort, TrackId};
use std::cell::RefCell;

pub struct PlaylistPage {
    playlist: PlaylistId,
    place: Place,
    tracks: Entity<TrackList>,
    finder: Entity<Finder>,
    edit: Option<Edit>,
}

/// While the playlist is edited.
struct Edit {
    /// Its name. The liked tracks have none to change.
    name: Option<Entity<Field>>,
    /// The name that the field and the library last agreed on.
    known: RefCell<SharedString>,
    _watch: Vec<Subscription>,
}

impl PlaylistPage {
    pub fn new(playlist: PlaylistId, place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe_in(&Music::entity(cx), window, |this, _, event, window, cx| match event {
            Event::Library | Event::Source | Event::Playlists(_) | Event::Likes(_) => {
                this.follow_name(window, cx);
                this.read(cx);
            }
            Event::Player | Event::Track(_) | Event::Downloads(_) => cx.notify(),
            _ => {}
        })
        .detach();
        let at = (place.scroll.clone(), place.at.clone());
        let shown = Shown::Playlist(playlist, Music::library(cx).row(playlist).filter(|row| row.can_edit()).map(|_| 0));
        let tracks = cx.new(|cx| TrackList::new(texts::search_tracks(), Look::Full, shown, at, Some(playlist.into()), window, cx));
        let finder = cx.new(|cx| Finder::new(FinderKind::Round, texts::library_find_in_this_playlist(), &place.find.borrow(), window, cx));
        cx.subscribe_in(&finder, window, |this, finder, event, window, cx| match event {
            FieldEvent::Changed => {
                *this.place.find.borrow_mut() = finder.read(cx).text(cx);
                this.read(cx);
            }
            // The Enter key leads to the first of them.
            FieldEvent::Done => this.tracks.update(cx, |list, cx| list.enter(window, cx)),
        })
        .detach();
        cx.observe_global_in::<Editing>(window, |this, window, cx| this.edit_when_meant(window, cx)).detach();
        cx.on_release(|this, cx| this.save_name(cx)).detach();
        // The page outlives the window when the app ends.
        cx.on_app_quit(|this, cx| {
            this.save_name(cx);
            async {}
        })
        .detach();
        let mut page = Self { playlist, place, tracks, finder, edit: None };
        page.read(cx);
        page.edit_when_meant(window, cx);
        page
    }

    fn read(&mut self, cx: &mut Context<Self>) {
        let find = self.place.find.borrow().clone();
        let tracks: Vec<TrackId> = Music::library(cx).list(self.playlist, Sort::OWN, Filter::NONE, &find).to_vec();
        self.tracks.update(cx, |list, cx| {
            list.find(find);
            list.set(tracks, cx);
        });
        cx.notify();
    }

    fn edit_when_meant(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.edit.is_none() && Editing::take(self.playlist, cx) {
            self.start_editing(window, cx);
        }
    }

    fn start_editing(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.finder.read(cx).is_open() {
            self.finder.update(cx, |finder, cx| finder.toggle(window, cx));
        }
        let named = self.playlist != PlaylistId::LIKED;
        let mut watch = Vec::new();
        let title = playlists::title(self.playlist, cx);
        let name = named.then(|| {
            let style = hero::title_style(&Theme::get(cx));
            let field = cx.new(|cx| Field::new(texts::playlist_name(), cx).inline(style));
            field.update(cx, |field, cx| {
                field.set_text(&title, window, cx);
                field.select_all(window, cx);
            });
            let focus = field.read(cx).focus.clone();
            window.focus(&focus, cx);
            watch.push(cx.on_blur(&focus, window, |this, _, cx| this.save_name(cx)));
            watch.push(cx.subscribe_in(&field, window, |this, _, event, window, cx| {
                if *event == FieldEvent::Done {
                    this.save_name(cx);
                    this.tracks.update(cx, |list, cx| list.enter(window, cx));
                }
            }));
            field
        });
        self.edit = Some(Edit { name, known: RefCell::new(title), _watch: watch });
        self.tracks.update(cx, |list, cx| list.edit(true, named, cx));
        let this = cx.weak_entity();
        let end = move |window: &mut Window, cx: &mut App| {
            let _ = this.update(cx, |page, cx| page.stop_editing(window, cx));
        };
        cx.defer(move |cx| Router::on_escape(end, cx));
        cx.notify();
    }

    fn stop_editing(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.edit.is_none() {
            return;
        }
        self.save_name(cx);
        self.edit = None;
        self.tracks.update(cx, |list, cx| list.edit(false, false, cx));
        cx.defer(Router::forget_escape);
        Router::rest(window, cx);
        cx.notify();
    }

    /// The name was changed somewhere else, for example by taking the change back: the field shows it, unless there is something new in it.
    fn follow_name(&self, window: &mut Window, cx: &mut Context<Self>) {
        let Some((field, edit)) = self.edit.as_ref().and_then(|edit| Some((edit.name.as_ref()?, edit))) else { return };
        let title = playlists::title(self.playlist, cx);
        if title != *edit.known.borrow() && field.read(cx).text().trim() == edit.known.borrow().as_ref() {
            field.update(cx, |field, cx| field.set_text(&title, window, cx));
            edit.known.replace(title);
        }
    }

    /// Keeps the name that is in the field. An empty one changes nothing.
    fn save_name(&self, cx: &mut App) {
        let Some((field, edit)) = self.edit.as_ref().and_then(|edit| Some((edit.name.as_ref()?, edit))) else { return };
        let name: SharedString = field.read(cx).text().trim().to_owned().into();
        if !name.is_empty() && name != *edit.known.borrow() {
            edit.known.replace(name.clone());
            let change = Music::library(cx).rename_playlist(self.playlist, &name);
            menus::keep(change, cx);
        }
    }

    fn picture(&self, covers: &[CoverId], theme: &Theme, cx: &App) -> AnyElement {
        let side = hero::side(theme);
        if self.playlist == PlaylistId::LIKED {
            return large_mosaic(None, side, cx).into_any_element();
        }
        div()
            .relative()
            .flex_none()
            .size(px(side))
            .children(stack(covers, side, true, cx))
            .child(large_mosaic(Some(covers), side, cx))
            .into_any_element()
    }

    /// The name, or while editing the field for it. The letters are at the same place in both.
    fn title(&self, theme: &Theme, cx: &App) -> AnyElement {
        let Some(field) = self.edit.as_ref().and_then(|edit| edit.name.clone()) else {
            return hero::title(playlists::title(self.playlist, cx), theme);
        };
        let (padding, height) = (px(theme.sizes.name_field_padding), hero::title_style(theme).line_height + 2. * NAME_ABOVE);
        div()
            .h(px(height))
            .mx(-padding)
            .my(px(-NAME_ABOVE))
            .px(padding)
            .rounded(px(theme.sizes.name_field_radius))
            .bg(theme.colours.card)
            .shadow(shadows(theme.colours.shadow_field))
            .child(field)
            .into_any_element()
    }
}

/// How far the ground of the name reaches above and below its line.
const NAME_ABOVE: f32 = 5.;
/// Where the button that ends editing stands.
const DONE_TOP: f32 = 38.;

impl Render for PlaylistPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let playlist = self.playlist;
        let Some(row) = Music::library(cx).row(playlist) else {
            return only(texts::playlist_gone(), cx);
        };
        let liked = playlist == PlaylistId::LIKED;
        let editing = self.edit.is_some();
        let count = row.tracks();
        let covers: Vec<CoverId> = row.covers().collect();
        let mut info = texts::count_tracks(count.into());
        if count > 0 {
            info = format!("{info}, {}", format::length(row.length()));
        }
        let head = hero(self.picture(&covers, &theme, cx), self.title(&theme, cx), [hero::line(info, &theme).into_any_element()], &theme);
        let play = move |shuffle: bool, cx: &mut App| {
            let _ = Music::library(cx).play(playlist, None, shuffle);
        };
        let actions = Actions::new(count == 0 || editing, play, &theme);
        let mut actions = actions.more(editing, move |at, window, cx| menus::open_playlist(playlist, at, window, cx), &theme).row();
        self.finder.update(cx, |finder, _| finder.off(editing));
        if count > 0 {
            actions = actions.child(div().flex_1()).child(self.finder.clone());
        }

        let mut column = Column::new(cx);
        column.add(hero::height(&theme), div().child(head).child(actions));
        if !self.tracks.read(cx).tracks().is_empty() {
            column.list(&self.tracks, cx);
        } else {
            let (title, detail) = match (count, liked) {
                (0, true) => (texts::playlist_liked_empty(), texts::playlist_liked_empty_detail()),
                (0, false) => (texts::playlist_empty(), texts::playlist_empty_detail()),
                _ => (texts::library_no_track_matches(), texts::library_try_fewer_words()),
            };
            column.add(0., empty(title, detail, cx));
        }
        let page = frame(&self.place.scroll, column.parts(), cx);
        if !editing {
            return page;
        }
        let this = cx.entity();
        let done = TextButton::new("done", texts::playlist_done(), ButtonLook::Done);
        let done = done.action(move |_, window, cx| this.update(cx, |page, cx| page.stop_editing(window, cx)));
        page.child(tools(&self.place.scroll, DONE_TOP, &theme).0.child(done))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::router::Route;
    use crate::testing::{Folder, app, double_click, music, wait};
    use crate::ui::Overlays;
    use gpui::{Modifiers, MouseButton, Pixels, Point, VisualTestContext, point, size};
    use sotto::TrackId;

    fn tracks(playlist: PlaylistId, cx: &App) -> Vec<TrackId> {
        Music::library(cx).list(playlist, Sort::OWN, Filter::NONE, "").to_vec()
    }

    /// Opens a playlist with so many tracks in a window of 1440 x 900.
    fn open(count: usize, folder: &Folder) -> (VisualTestContext, PlaylistId, Vec<TrackId>) {
        let mut cx = app(Route::Playlists, folder);
        cx.simulate_resize(size(px(1440.), px(900.)));
        let music = music(count, folder, &mut cx);
        let playlist = cx.update(|window, cx| {
            let library = Music::library(cx);
            let playlist = library.new_playlist("Mine").expect("a playlist");
            for &track in &music {
                library.playlist_add(playlist, track);
            }
            Router::go(Route::Playlist(playlist), window, cx);
            playlist
        });
        cx.run_until_parked();
        (cx, playlist, music)
    }

    /// The name of the artist in a row, as long as the page has not scrolled.
    fn artist(row: usize) -> Point<Pixels> {
        point(px(692.), px(424. + row as f32 * 56.))
    }

    #[test]
    fn a_track_that_was_found_in_the_playlist_plays() {
        let folder = Folder::new("play-found-here");
        let (mut cx, ..) = open(12, &folder);
        let cx = &mut cx;
        // The button at the end of the row with the Play button opens the field.
        cx.simulate_click(point(px(1390.), px(350.)), Modifiers::default());
        cx.simulate_input("Track 7");
        cx.run_until_parked();
        double_click(point(px(400.), artist(0).y), cx);
        wait(cx, |cx| Music::playing(cx).is_some_and(|playing| playing.title == "Track 7"));
    }

    #[test]
    fn a_name_is_kept_when_the_app_ends_and_stays_as_it_was_after_undo() {
        let folder = Folder::new("name-kept");
        let (mut cx, playlist, _) = open(1, &folder);
        let cx = &mut cx;
        let title = |cx: &App| playlists::title(playlist, cx);
        cx.update(|window, cx| playlists::edit(playlist, window, cx));
        cx.run_until_parked();
        cx.simulate_input("Yours");
        cx.simulate_keystrokes("enter");
        wait(cx, |cx| title(cx) == "Yours");
        cx.update(|window, cx| Overlays::undo(window, cx));
        wait(cx, |cx| title(cx) == "Mine");
        cx.simulate_keystrokes("escape");
        cx.run_until_parked();
        assert_eq!(cx.update(|_, cx| title(cx)), "Mine");

        cx.update(|window, cx| playlists::edit(playlist, window, cx));
        cx.run_until_parked();
        cx.simulate_input("Ours");
        cx.cx.update(|cx| cx.shutdown());
        // The window is gone, the library not yet.
        assert_eq!(cx.cx.update(|cx| title(cx)), "Ours");
    }

    fn drag(places: impl IntoIterator<Item = usize>, cx: &mut VisualTestContext) {
        cx.simulate_mouse_down(artist(0), MouseButton::Left, Modifiers::default());
        for row in places {
            cx.simulate_mouse_move(artist(row), MouseButton::Left, Modifiers::default());
        }
    }

    #[test]
    fn a_row_can_be_taken_by_the_name_of_its_artist() {
        let folder = Folder::new("move-row");
        let (mut cx, playlist, music) = open(4, &folder);
        let cx = &mut cx;

        // Usually the name leads to the artist.
        cx.simulate_click(artist(0), Modifiers::default());
        assert!(matches!(cx.update(|_, cx| Router::route(cx)), Route::Artist(_)));

        cx.update(|window, cx| playlists::edit(playlist, window, cx));
        cx.run_until_parked();
        drag(1..=3, cx);
        cx.simulate_mouse_up(artist(3), MouseButton::Left, Modifiers::default());
        wait(cx, |cx| tracks(playlist, cx) != music);
        assert_eq!(cx.update(|_, cx| tracks(playlist, cx)), [music[1], music[2], music[3], music[0]]);
        assert!(cx.update(|_, cx| Router::route(cx)) == Route::Playlist(playlist));
    }

    #[test]
    fn a_row_that_is_held_above_the_player_bar_scrolls_the_page() {
        let folder = Folder::new("scroll-row");
        let (mut cx, playlist, music) = open(40, &folder);
        let cx = &mut cx;
        cx.update(|window, cx| playlists::edit(playlist, window, cx));
        cx.run_until_parked();
        // The last row that can be seen.
        drag(1..=6, cx);
        for _ in 0..60 {
            std::thread::sleep(std::time::Duration::from_millis(5));
            cx.run_until_parked_with_frame();
        }
        cx.simulate_mouse_up(artist(6), MouseButton::Left, Modifiers::default());
        wait(cx, |cx| tracks(playlist, cx) != music);
        let place = cx.update(|_, cx| tracks(playlist, cx).iter().position(|&track| track == music[0]));
        assert!(place > Some(7), "{place:?}");
    }
}
