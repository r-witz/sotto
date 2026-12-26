//! An artist: the tracks that are played most, the albums, the tracks without an album, and similar artists.
use super::column::Column;
use super::frame::{frame, only};
use super::grid::Grid;
use super::hero::{self, Actions, hero};
use super::tiles::Second;
use super::track_list::{Look, TrackList};
use crate::menus::{self, Shown};
use crate::music::Music;
use crate::router::Place;
use crate::shared::texts;
use crate::theme::Theme;
use crate::ui::cover;
use gpui::{App, AppContext, Context, Entity, IntoElement, Render, Window, div, prelude::*, px};
use sotto::{AlbumId, ArtistId, Event, Filter, Sort, TrackId};
use std::rc::Rc;

/// How many of the most played tracks are shown.
const MOST_PLAYED: u32 = 5;
/// The gap between the buttons and the first section.
const FIRST_GAP: f32 = 12.;

pub struct ArtistPage {
    artist: ArtistId,
    place: Place,
    most_played: Entity<TrackList>,
    albums: Entity<Grid<AlbumId>>,
    without_album: Entity<TrackList>,
    similar: Entity<Grid<ArtistId>>,
}

impl ArtistPage {
    pub fn new(artist: ArtistId, place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source => this.read(cx),
            Event::Player | Event::Track(_) | Event::Likes(_) | Event::Home | Event::Downloads(_) => cx.notify(),
            _ => {}
        })
        .detach();
        let scroll = place.scroll.clone();
        // Each section plays only its own tracks.
        let tracks = |label, look, place, read: fn(ArtistId, &App) -> Vec<TrackId>, window: &mut Window, cx: &mut Context<Self>| {
            let play = move |index: usize, cx: &mut App| {
                let _ = Music::library(cx).play_tracks(&read(artist, cx), Some(index as u32), false, Some(artist.into()));
            };
            cx.new(|cx| TrackList::new(label, look, Shown::Artist, place, play, window, cx))
        };
        let most_played = tracks(texts::artist_most_played(), Look::Full, (scroll.clone(), place.at.clone()), most_played, window, cx);
        let without_album = tracks(texts::unknown_without_album(), Look::WithoutAlbum, (scroll.clone(), Rc::default()), without_album, window, cx);
        let albums = cx.new(|cx| {
            let mut grid = Grid::new(texts::artist_albums(), scroll.clone(), Rc::default(), window, cx);
            grid.second(Second::Year);
            grid
        });
        let similar = cx.new(|cx| {
            let mut grid = Grid::new(texts::artist_similar(), scroll, Rc::default(), window, cx);
            grid.most(Some(1));
            grid
        });
        let mut page = Self { artist, place, most_played, albums, without_album, similar };
        page.read(cx);
        page
    }

    fn read(&mut self, cx: &mut Context<Self>) {
        let artist = self.artist;
        let (most_played, without_album) = (most_played(artist, cx), without_album(artist, cx));
        let library = Music::library(cx);
        let albums = library.list(artist, Sort::OWN, Filter::NONE, "").to_vec();
        let similar = library.similar(artist, 8).to_vec();
        self.most_played.update(cx, |list, cx| list.set(most_played, cx));
        self.without_album.update(cx, |list, cx| list.set(without_album, cx));
        self.albums.update(cx, |grid, _| grid.set(albums));
        self.similar.update(cx, |grid, _| grid.set(similar));
        cx.notify();
    }
}

fn most_played(artist: ArtistId, cx: &App) -> Vec<TrackId> {
    Music::library(cx).most_played(artist, MOST_PLAYED).to_vec()
}

fn without_album(artist: ArtistId, cx: &App) -> Vec<TrackId> {
    Music::library(cx).list(artist, Sort::OWN, Filter::ALONE, "").to_vec()
}

impl Render for ArtistPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let artist = self.artist;
        let Some(row) = Music::library(cx).row(artist) else {
            return only(texts::artist_gone(), cx);
        };
        let side = hero::side(&theme);
        let picture = cover(row.cover(), px(side), side / 2.).large().shadow(theme.colours.shadow_cover_album);
        // An artist may have only tracks without an album.
        let albums = (row.albums() > 0).then(|| texts::count_albums(row.albums().into()));
        let counts = [albums, Some(texts::count_tracks(row.tracks().into()))].into_iter().flatten().collect::<Vec<_>>().join(", ");
        let lines = [row.genres().to_owned(), counts].into_iter().filter(|line| !line.is_empty());
        let lines = lines.map(|line| hero::line(line, &theme).into_any_element());
        let head = hero(picture, hero::title(menus::artist_name(row.name()), &theme), lines, &theme);
        let play = move |shuffle: bool, cx: &mut App| {
            let _ = Music::library(cx).play(artist, None, shuffle);
        };

        let mut column = Column::new(cx);
        column.add(hero::height(&theme), div().child(head).child(Actions::new(false, play, &theme).row()));
        let mut gap = FIRST_GAP;
        let mut begin = |column: &mut Column, title: &'static str, cx: &App| {
            column.gap(gap);
            column.section(title, None, cx);
            gap = theme.sizes.section_gap;
        };
        if !self.most_played.read(cx).tracks().is_empty() {
            begin(&mut column, texts::artist_most_played(), cx);
            column.list(&self.most_played, cx);
        }
        if !self.albums.read(cx).items().is_empty() {
            begin(&mut column, texts::artist_albums(), cx);
            column.grid(&self.albums, cx);
        }
        if !self.without_album.read(cx).tracks().is_empty() {
            begin(&mut column, texts::unknown_without_album(), cx);
            column.list(&self.without_album, cx);
        }
        if !self.similar.read(cx).items().is_empty() {
            begin(&mut column, texts::artist_similar(), cx);
            column.grid(&self.similar, cx);
        }
        frame(&self.place.scroll, column.parts(), cx)
    }
}
