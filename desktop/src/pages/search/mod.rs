//! The search page: what was found before and the genres and decades, or, as soon as something is written, what is found.
mod best;
mod category;
mod found;
mod kinds;

use super::column::Column;
use super::frame::{empty, frame, section, title};
use super::grid::Grid;
use super::track_list::{Look, TrackList};
use crate::menus::{self, Shown};
use crate::music::Music;
use crate::router::{Place, Route, Router};
use crate::search::Search;
use crate::shared::texts;
use crate::theme::{Layout, Theme};
use crate::ui::{Chips, FieldEvent, Look as ButtonLook, TextButton};
use best::Best;
pub use category::CategoryPage;
use found::{Found, Part};
use gpui::{AnyElement, App, AppContext, Context, Entity, IntoElement, Render, SharedString, Window, div, point, prelude::*, px};
use kinds::{FoundArtist, FoundLine, Recent};
use sotto::{AlbumId, DecadeId, Event, Filter, GenreId, Item, PlaylistId, Sort};
use std::rc::Rc;

/// The height of the title with the space below it.
const HEAD: f32 = 94.;
/// The space above the first section, and between the words above the results and the first results.
const TIGHT: f32 = 30.;
const BELOW_CHIPS: f32 = 26.;
/// The space between the best match and the tracks.
const BESIDE_GAP: f32 = 36.;
/// With all kinds together, how many rows of tiles and of lyrics there are of each. The word above the results leads to the others.
const ROWS: usize = 2;
const LINES: usize = 6;
/// How many rows of genres there are, until the user wants all of them.
const GENRE_ROWS: usize = 3;

pub struct SearchPage {
    place: Place,
    found: Found,
    /// The parts that have results.
    parts: Vec<Part>,
    part: Part,
    all_genres: bool,
    recent: Entity<Grid<Recent>>,
    genres: Entity<Grid<GenreId>>,
    decades: Entity<Grid<DecadeId>>,
    tracks: Entity<TrackList>,
    albums: Entity<Grid<AlbumId>>,
    artists: Entity<Grid<FoundArtist>>,
    playlists: Entity<Grid<PlaylistId>>,
    lines: Entity<Grid<FoundLine>>,
}

impl SearchPage {
    pub fn new(place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source | Event::Playlists(_) | Event::Home => this.read(cx),
            Event::Player | Event::Track(_) | Event::Likes(_) | Event::Downloads(_) => cx.notify(),
            _ => {}
        })
        .detach();
        Search::set(&place.find.borrow(), window, cx);
        cx.subscribe_in(&Search::entity(cx), window, |this, _, event, window, cx| match event {
            FieldEvent::Changed => this.look_for(Search::text(cx), cx),
            FieldEvent::Done => this.enter(window, cx),
        })
        .detach();
        // What is opened from the results is remembered. The page goes away at that moment.
        cx.on_release(|this, cx| {
            let item: Item = match Router::route(cx) {
                Route::Album(album) => album.into(),
                Route::Artist(artist) => artist.into(),
                Route::Playlist(playlist) => playlist.into(),
                _ => return,
            };
            if this.found.holds(item) {
                Music::library(cx).remember_search(item);
            }
        })
        .detach();
        let scroll = place.scroll.clone();
        let at = (scroll.clone(), place.at.clone());
        let tracks = cx.new(|cx| TrackList::new(texts::search_tracks(), Look::Full, Shown::Elsewhere, at, None, window, cx));
        let part = Part::ALL.get(place.part.get()).copied().unwrap_or(Part::All);
        let mut page = Self {
            recent: cx.new(|cx| Grid::new(texts::search_recent(), scroll.clone(), Rc::default(), window, cx)),
            genres: cx.new(|cx| Grid::new(texts::search_your_genres(), scroll.clone(), Rc::default(), window, cx)),
            decades: cx.new(|cx| Grid::new(texts::search_decades(), scroll.clone(), Rc::default(), window, cx)),
            albums: cx.new(|cx| Grid::new(texts::search_albums(), scroll.clone(), Rc::default(), window, cx)),
            artists: cx.new(|cx| Grid::new(texts::search_artists(), scroll.clone(), Rc::default(), window, cx)),
            playlists: cx.new(|cx| Grid::new(texts::search_playlists(), scroll.clone(), Rc::default(), window, cx)),
            lines: cx.new(|cx| Grid::new(texts::search_in_lyrics(), scroll, Rc::default(), window, cx)),
            tracks,
            place,
            found: Found::default(),
            parts: Vec::new(),
            part,
            all_genres: false,
        };
        page.read(cx);
        page.escape(cx);
        page
    }

    /// Something else is written in the field now.
    fn look_for(&mut self, text: String, cx: &mut Context<Self>) {
        // When the user leaves, the field is emptied or gets another text. The page keeps its words for the way back.
        if Router::route(cx) != Route::Search || *self.place.find.borrow() == text {
            return;
        }
        *self.place.find.borrow_mut() = text;
        self.part = Part::All;
        self.place.part.set(0);
        self.top();
        self.escape(cx);
        self.read(cx);
    }

    /// The Escape key empties the field.
    fn escape(&self, cx: &mut Context<Self>) {
        let written = !self.place.find.borrow().is_empty();
        cx.defer(move |cx| match written {
            true => Router::on_escape(|window, cx| Search::set("", window, cx), cx),
            false => Router::forget_escape(cx),
        });
    }

    fn top(&self) {
        self.place.scroll.set_offset(point(px(0.), px(0.)));
        self.place.at.set(None);
    }

    fn choose(&mut self, part: Part, cx: &mut Context<Self>) {
        self.part = part;
        self.place.part.set(Part::ALL.iter().position(|&other| other == part).unwrap_or(0));
        self.top();
        self.read(cx);
    }

    /// The Enter key opens the best match, or leads to the first result.
    fn enter(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if let Some(best) = self.found.best {
            cx.defer_in(window, move |_, window, cx| best::open(best, window, cx));
            return;
        }
        match self.parts.get(1).filter(|_| self.part == Part::All).copied().unwrap_or(self.part) {
            Part::Tracks => self.tracks.update(cx, |list, cx| list.enter(window, cx)),
            Part::Albums => self.albums.update(cx, |grid, cx| grid.enter(window, cx)),
            Part::Artists => self.artists.update(cx, |grid, cx| grid.enter(window, cx)),
            Part::Playlists => self.playlists.update(cx, |grid, cx| grid.enter(window, cx)),
            Part::Lyrics => self.lines.update(cx, |grid, cx| grid.enter(window, cx)),
            Part::All => {}
        }
    }

    fn read(&mut self, cx: &mut Context<Self>) {
        let find = SharedString::from(self.place.find.borrow().clone());
        if find.is_empty() {
            self.read_start(cx);
        } else {
            self.read_found(find, cx);
        }
        cx.notify();
    }

    /// What there is before anything is written.
    fn read_start(&mut self, cx: &mut Context<Self>) {
        (self.found, self.parts) = (Found::default(), Vec::new());
        let library = Music::library(cx);
        let recent = library.recent_searches().iter().map(Recent).collect();
        let genres = library.list(Item::Everything, Sort::OWN, Filter::NONE, "").to_vec();
        let decades = library.list(Item::Everything, Sort::OWN, Filter::NONE, "").to_vec();
        let genre_rows = (!self.all_genres).then_some(GENRE_ROWS);
        self.recent.update(cx, |grid, _| grid.set(recent));
        self.genres.update(cx, |grid, _| {
            grid.set(genres);
            grid.most(genre_rows);
        });
        self.decades.update(cx, |grid, _| grid.set(decades));
    }

    fn read_found(&mut self, find: SharedString, cx: &mut Context<Self>) {
        let mut found = Found::search(&find, self.part, cx);
        self.parts = found.parts();
        // The part that was chosen may have no results any more.
        if self.part != Part::All && !self.parts.contains(&self.part) {
            self.part = Part::All;
            found = Found::search(&find, self.part, cx);
        }
        found.arrange(self.part);
        let look = if found.best.is_some() { Look::Short } else { Look::Full };
        let rows = (self.part == Part::All).then_some(ROWS);
        let lines = rows.map(|_| LINES);
        self.tracks.update(cx, |list, cx| {
            list.look(look);
            list.find(find.clone());
            list.set(found.tracks.clone(), cx);
        });
        self.albums.update(cx, |grid, _| {
            grid.set(found.albums.clone());
            grid.most(rows);
        });
        let artists = found.artists.iter().map(|&artist| FoundArtist { artist, find: find.clone() }).collect();
        self.artists.update(cx, |grid, _| {
            grid.set(artists);
            grid.most(rows);
        });
        let details = found.matches.iter().map(|&count| (count > 0).then(|| texts::count_matching_tracks(count.into()))).collect();
        self.playlists.update(cx, |grid, _| {
            grid.set(found.playlists.clone());
            grid.details(details);
            grid.most(rows);
        });
        let found_lines = found.lines.iter();
        let found_lines = found_lines.map(|(track, line, start)| FoundLine { track: *track, line: line.into(), start: *start, find: find.clone() });
        let found_lines = found_lines.collect();
        self.lines.update(cx, |grid, _| {
            grid.set(found_lines);
            grid.most(lines);
        });
        self.found = found;
    }

    /// What there is before anything is written.
    fn start(&self, column: &mut Column, cx: &mut Context<Self>) {
        let mut gap = Gap::default();
        if !self.recent.read(cx).items().is_empty() {
            let clear = TextButton::new("clear-recent", texts::search_clear_recent(), ButtonLook::Link).action(|_, _, cx| {
                let change = Music::library(cx).forget_search(None);
                menus::keep(change, cx);
            });
            gap.section(column, texts::search_recent(), Some(clear.into_any_element()), cx);
            column.grid(&self.recent, cx);
        }
        if !self.genres.read(cx).items().is_empty() {
            let this = cx.entity();
            let end = |hidden: bool| {
                let all = TextButton::new("all-genres", texts::home_show_all(), ButtonLook::Link).action(move |_, _, cx| {
                    this.update(cx, |page, cx| {
                        page.all_genres = true;
                        page.read(cx);
                    });
                });
                hidden.then(|| all.into_any_element())
            };
            // Whether some are hidden depends on the columns, so the grid is laid out first.
            let theme = Theme::get(cx);
            self.genres.update(cx, |grid, _| grid.lay(theme.page, 0., theme.sizes));
            let hidden = self.genres.read(cx).hides_some();
            gap.section(column, texts::search_your_genres(), end(hidden), cx);
            column.grid(&self.genres, cx);
        }
        if !self.decades.read(cx).items().is_empty() {
            gap.section(column, texts::search_decades(), None, cx);
            column.grid(&self.decades, cx);
        }
    }

    fn results(&self, column: &mut Column, theme: &Theme, cx: &mut Context<Self>) {
        let mut gap = Gap::default();
        // With only one kind of results there is nothing to choose.
        if self.parts.len() > 2 {
            let (this, parts) = (cx.entity(), self.parts.clone());
            let chosen = parts.iter().position(|&part| part == self.part).unwrap_or(0);
            let names: Vec<&str> = parts.iter().map(|part| part.name()).collect();
            let chips = Chips::new("parts", texts::search_show(), names, chosen, move |index, _, cx| {
                this.update(cx, |page, cx| page.choose(parts[index], cx));
            });
            let margin = px(theme.sizes.page_margin);
            column.add(theme.sizes.chip, div().h(px(theme.sizes.chip)).px(margin).child(chips));
        }
        let show = |part: Part| self.part == Part::All || self.part == part;
        if let Some(best) = self.found.best.and_then(|best| Best::new(best, cx)) {
            column.gap(BELOW_CHIPS);
            self.best(column, best, theme, cx);
            gap.0 = Some(theme.sizes.section_gap);
        } else if show(Part::Tracks) && !self.found.tracks.is_empty() {
            gap.section(column, texts::search_tracks(), None, cx);
            column.list(&self.tracks, cx);
        }
        if show(Part::Albums) && !self.found.albums.is_empty() {
            gap.wide(theme);
            gap.section(column, texts::search_albums(), None, cx);
            column.grid(&self.albums, cx);
        }
        if show(Part::Artists) && !self.found.artists.is_empty() {
            gap.section(column, texts::search_artists(), None, cx);
            column.grid(&self.artists, cx);
        }
        if show(Part::Playlists) && !self.found.playlists.is_empty() {
            gap.wide(theme);
            gap.section(column, texts::search_playlists(), None, cx);
            column.grid(&self.playlists, cx);
        }
        if show(Part::Lyrics) && !self.found.lines.is_empty() {
            gap.section(column, texts::search_in_lyrics(), None, cx);
            column.grid(&self.lines, cx);
        }
    }

    /// The best match, and the tracks next to it.
    fn best(&self, column: &mut Column, best: Best, theme: &Theme, cx: &mut Context<Self>) {
        let sizes = theme.sizes;
        let head = HEADING + sizes.section_header_gap;
        let height = (head + best::height(theme)).max(head + self.found.tracks.len() as f32 * sizes.row_track);
        let heading = |text, cx: &App| div().h(px(HEADING)).mb(px(sizes.section_header_gap)).child(section(text, cx).h(px(HEADING)));
        let left = div().flex_none().ml(px(sizes.page_margin)).child(heading(texts::search_best_match(), cx)).child(best);
        // The list has a margin of its own, as if it had the page for itself.
        let from = BESIDE_GAP - sizes.page_margin;
        let tracks = (!self.found.tracks.is_empty()).then(|| {
            let heading = heading(texts::search_tracks(), cx).px(px(sizes.page_margin));
            let left = sizes.page_margin + sizes.best_cover + from;
            div().flex_1().min_w_0().ml(px(from)).child(heading).child(column.list_beside(&self.tracks, head, left, cx))
        });
        column.add(height, div().h(px(height)).flex().items_start().child(left).children(tracks));
    }
}

/// The height of the titles of the two columns at the top.
const HEADING: f32 = 28.;

/// The space above the next section. Sections with tiles have more of it.
struct Gap(Option<f32>);

impl Default for Gap {
    fn default() -> Self {
        Self(Some(TIGHT))
    }
}

impl Gap {
    fn wide(&mut self, theme: &Theme) {
        self.0 = Some(theme.sizes.section_gap);
    }
    fn section(&mut self, column: &mut Column, title: &'static str, end: Option<AnyElement>, cx: &App) {
        column.gap(self.0.take().unwrap_or(TIGHT));
        column.section(title, end, cx);
    }
}

/// The title, and in the narrow layout the field, for which the sidebar has no room.
fn head(column: &mut Column, theme: &Theme, cx: &mut App) {
    let sizes = theme.sizes;
    column.add(HEAD, div().h(px(HEAD)).pt(px(sizes.page_top)).child(title(texts::nav_search(), cx)));
    if theme.layout == Layout::Narrow {
        let height = sizes.home_field + 16.;
        column.add(height, div().h(px(height)).px(px(sizes.page_margin)).child(Search::field(cx)));
    }
}

impl Render for SearchPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let mut column = Column::new(cx);
        head(&mut column, &theme, cx);
        let find = self.place.find.borrow().clone();
        if find.is_empty() {
            self.start(&mut column, cx);
        } else if self.parts.is_empty() {
            column.add(0., empty(texts::search_no_results(&find), texts::search_no_results_detail(), cx));
        } else {
            self.results(&mut column, &theme, cx);
        }
        frame(&self.place.scroll, column.parts(), cx)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::testing::{Folder, app, double_click, music, wait};
    use gpui::size;

    #[test]
    fn a_track_that_was_found_plays() {
        let folder = Folder::new("play-found");
        let cx = &mut app(Route::Artists, &folder);
        cx.simulate_resize(size(px(1440.), px(900.)));
        music(4, &folder, cx);
        cx.update(Search::show);
        cx.simulate_input("track");
        cx.run_until_parked();
        assert_eq!(cx.update(|_, cx| Search::text(cx)), "track");
        double_click(point(px(800.), px(282.)), cx);
        wait(cx, |cx| Music::player(cx).track.is_some());
    }
}
