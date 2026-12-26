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
use gpui::{AnyElement, App, AppContext, Context, Entity, IntoElement, Render, Subscription, Window, div, prelude::*, px};
use sotto::{CoverId, Event, Filter, PlaylistId, Sort, TrackId};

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
    _watch: Vec<Subscription>,
}

impl PlaylistPage {
    pub fn new(playlist: PlaylistId, place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source | Event::Playlists(_) | Event::Likes(_) => this.read(cx),
            Event::Player | Event::Track(_) | Event::Downloads(_) => cx.notify(),
            _ => {}
        })
        .detach();
        let at = (place.scroll.clone(), place.at.clone());
        let page = cx.weak_entity();
        let play = move |index: usize, cx: &mut App| {
            let _ = page.update(cx, |page, cx| page.play(index, cx));
        };
        let shown = Shown::Playlist(playlist, Music::library(cx).row(playlist).filter(|row| row.can_edit()).map(|_| 0));
        let tracks = cx.new(|cx| TrackList::new(texts::search_tracks(), Look::Full, shown, at, play, window, cx));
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

    fn play(&self, index: usize, cx: &App) {
        let library = Music::library(cx);
        let _ = if self.place.find.borrow().is_empty() {
            library.play(self.playlist, Some(index as u32), false)
        } else {
            library.play_tracks(self.tracks.read(cx).tracks(), Some(index as u32), false, Some(self.playlist.into()))
        };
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
        let name = named.then(|| {
            let style = hero::title_style(&Theme::get(cx));
            let title = playlists::title(self.playlist, cx);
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
        self.edit = Some(Edit { name, _watch: watch });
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

    /// Keeps the name that is in the field. An empty one changes nothing.
    fn save_name(&self, cx: &mut App) {
        let Some(field) = self.edit.as_ref().and_then(|edit| edit.name.as_ref()) else { return };
        let name = field.read(cx).text().trim().to_owned();
        if !name.is_empty() && name != playlists::title(self.playlist, cx) {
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
