//! An album: its cover, its tracks, and others like it.
use super::column::Column;
use super::frame::{frame, only};
use super::grid::Grid;
use super::hero::{self, Actions, hero};
use super::track_list::{Look, TrackList};
use crate::menus::{self, Shown};
use crate::music::{self, Music};
use crate::router::{Place, Route, Router};
use crate::shared::{format, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Link, cover};
use gpui::{App, AppContext, Context, Entity, IntoElement, Render, SharedString, Window, div, prelude::*, px};
use sotto::{AlbumId, Event, Filter, Sort, TrackId};
use std::rc::Rc;

pub struct AlbumPage {
    album: AlbumId,
    place: Place,
    tracks: Entity<TrackList>,
    similar: Entity<Grid<AlbumId>>,
}

impl AlbumPage {
    pub fn new(album: AlbumId, place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source => this.read(cx),
            Event::Player | Event::Track(_) | Event::Likes(_) | Event::Home | Event::Downloads(_) => cx.notify(),
            _ => {}
        })
        .detach();
        let play = move |index: usize, cx: &mut App| {
            let _ = Music::library(cx).play(album, Some(index as u32), false);
        };
        let at = (place.scroll.clone(), place.at.clone());
        let look = Look::Album(SharedString::default());
        let tracks = cx.new(|cx| TrackList::new(texts::search_tracks(), look, Shown::Album, at, play, window, cx));
        let similar = cx.new(|cx| {
            let mut grid = Grid::new(texts::album_similar(), place.scroll.clone(), Rc::default(), window, cx);
            grid.most(Some(1));
            grid
        });
        let mut page = Self { album, place, tracks, similar };
        page.read(cx);
        page
    }

    fn read(&mut self, cx: &mut Context<Self>) {
        let library = Music::library(cx);
        let tracks: Vec<TrackId> = library.list(self.album, Sort::OWN, Filter::NONE, "").to_vec();
        let similar = library.similar(self.album, 8).to_vec();
        let row = library.row(self.album);
        let artist = menus::artist_or_various(row.as_ref().map_or("", |row| row.artist_name()));
        let mut headings = Vec::new();
        if row.is_some_and(|row| row.discs() > 1) {
            let mut disc = 0;
            for (index, row) in library.rows(&tracks).iter().enumerate() {
                if let Some(row) = row.filter(|row| row.disc() != disc) {
                    disc = row.disc();
                    headings.push((index, texts::album_disc(disc.into())));
                }
            }
        }
        self.tracks.update(cx, |list, cx| {
            list.look(Look::Album(artist));
            list.set(tracks, cx);
            headings.into_iter().for_each(|(index, text)| list.heading(index, text));
        });
        self.similar.update(cx, |grid, _| grid.set(similar));
        cx.notify();
    }
}

impl Render for AlbumPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let album = self.album;
        let Some(row) = Music::library(cx).row(album) else {
            return only(texts::album_gone(), cx);
        };
        let open = row.artist().map(|artist| move |window: &mut Window, cx: &mut App| Router::go(Route::Artist(artist), window, cx));
        let artist = Link::new("artist", menus::artist_or_various(row.artist_name()), open);
        let info: Vec<String> = [
            (row.year() > 0).then(|| row.year().to_string()),
            (!row.genre().is_empty()).then(|| row.genre().to_owned()),
            (row.discs() > 1).then(|| texts::count_discs(row.discs().into())),
            Some(texts::count_tracks(row.tracks().into())),
            Some(format::length(row.length())),
        ]
        .into_iter()
        .flatten()
        .collect();
        let lines = [
            div().flex().typed(theme.types.album_artist).child(artist),
            hero::line(info.join(", "), &theme),
            hero::line(music::quality(&row.format()), &theme),
        ];
        let picture = cover(row.cover(), px(hero::side(&theme)), sizes.album_cover_radius).large().shadow(theme.colours.shadow_cover_album);
        let head = hero(picture, hero::title(row.title().to_owned().into(), &theme), lines.map(IntoElement::into_any_element), &theme);
        let label = (!row.label().is_empty()).then(|| match row.year() {
            0 => row.label().to_owned(),
            year => format!("{}, {year}", row.label()),
        });
        let play = move |shuffle: bool, cx: &mut App| {
            let _ = Music::library(cx).play(album, None, shuffle);
        };
        let actions = Actions::new(false, play, &theme).more(false, move |at, window, cx| menus::open_album(album, at, window, cx), &theme);

        let mut column = Column::new(cx);
        column.add(hero::height(&theme), div().child(head).child(actions.row()));
        column.list(&self.tracks, cx);
        if let Some(label) = label {
            let style = theme.types.note;
            let label = div().px(px(sizes.page_margin)).pt(px(22.)).max_w(px(660.)).typed(style).text_color(theme.colours.text2).child(label);
            column.add(22. + style.line_height, label);
        }
        if !self.similar.read(cx).items().is_empty() {
            column.gap(sizes.section_gap);
            column.section(texts::album_similar(), None, cx);
            column.grid(&self.similar, cx);
        }
        frame(&self.place.scroll, column.parts(), cx)
    }
}
