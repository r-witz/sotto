//! The tracks of an album, a playlist, an artist or a search. Only the rows near the window exist, so a hundred thousand tracks cost as much as ten.
use super::frame::covered;
use crate::menus::{self, Shown};
use crate::music::{self, Music};
use crate::router::{Route, Router};
use crate::shared::texts;
use crate::theme::{Layout, Theme, Typed};
use crate::ui::{Columns, Cursor, LIST, RowActions, RowName, TrackRow, device_pixels, reveal, step};
use gpui::{
    AnyElement, App, Bounds, Context, IntoElement, KeyDownEvent, Pixels, Render, Role, ScrollHandle, SharedString, Window, div, point, prelude::*,
    px, size,
};
use sotto::{Track, TrackId};
use std::cell::Cell;
use std::ops::Range;
use std::rc::Rc;

/// Rows above and below the window that are drawn too, so that the keyboard can reach them and fast scrolling shows no gap.
const MORE: usize = 4;
/// Rows whose covers go to the graphics card before they come into view, and rows whose covers are decoded early.
const NEAR: usize = 10;
const FAR: usize = 40;

/// What the rows show.
#[derive(Clone, PartialEq)]
pub enum Look {
    /// The number on the album and the title, and the artist only when it is not this one.
    Album(SharedString),
    /// Everything: cover, artist, album and quality.
    Full,
    /// The same without the names of the albums, for tracks that have none.
    WithoutAlbum,
    /// Cover, title and artist, next to something else.
    Short,
}

/// Plays the list from this place on.
pub type Play = Rc<dyn Fn(usize, &mut App)>;

/// A line of text above a track, such as "Disc 2".
struct Heading {
    before: usize,
    text: SharedString,
}

pub struct TrackList {
    label: SharedString,
    look: Look,
    shown: Shown,
    play: Play,
    tracks: Vec<TrackId>,
    headings: Vec<Heading>,
    /// What the user looks for. It is bold in the rows.
    find: SharedString,
    scroll: ScrollHandle,
    cursor: Cursor,
    /// Remembers the cursor for the time when the user comes back to the page.
    place: Rc<Cell<Option<usize>>>,
    /// Where the list begins, from the top of the page.
    top: f32,
    /// Where the page was in the last frame, to know the direction.
    before: Pixels,
}

impl TrackList {
    pub fn new(
        label: impl Into<SharedString>,
        look: Look,
        shown: Shown,
        (scroll, place): (ScrollHandle, Rc<Cell<Option<usize>>>),
        play: impl Fn(usize, &mut App) + 'static,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> Self {
        let cursor = Cursor::new(place.get(), cx);
        // Coming back to a page with the keyboard, the arrow keys go on where they were.
        if place.get().is_some() && window.last_input_was_keyboard() {
            window.focus(&cursor.focus, cx);
        }
        Self {
            label: label.into(),
            look,
            shown,
            play: Rc::new(play),
            tracks: Vec::new(),
            headings: Vec::new(),
            find: SharedString::default(),
            scroll,
            cursor,
            place,
            top: 0.,
            before: px(0.),
        }
    }

    pub fn set(&mut self, tracks: Vec<TrackId>) {
        self.tracks = tracks;
        self.headings.clear();
        if self.cursor.at.is_some_and(|at| at >= self.tracks.len()) {
            self.point(None);
        }
    }
    /// Writes `text` above the track at this place. Call it from the first to the last one.
    pub fn heading(&mut self, before: usize, text: impl Into<SharedString>) {
        self.headings.push(Heading { before, text: text.into() });
    }
    pub fn look(&mut self, look: Look) {
        self.look = look;
    }
    pub fn find(&mut self, find: impl Into<SharedString>) {
        self.find = find.into();
    }

    pub fn tracks(&self) -> &[TrackId] {
        &self.tracks
    }

    /// Puts the list `top` pixels below the beginning of the page. Returns its height.
    pub fn lay(&mut self, top: f32, theme: &Theme) -> f32 {
        self.top = top;
        self.y(self.tracks.len(), theme)
    }

    /// Goes to the beginning, for example when other tracks are found.
    pub fn restart(&mut self) {
        self.scroll.set_offset(point(px(0.), px(0.)));
        self.point(None);
    }

    /// Puts the keyboard on the first row.
    pub fn enter(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if !self.tracks.is_empty() {
            window.focus(&self.cursor.focus, cx);
            self.go(0, cx);
        }
    }

    /// The top of a row in the list.
    fn y(&self, index: usize, theme: &Theme) -> f32 {
        let above = self.headings.partition_point(|heading| heading.before <= index.min(self.tracks.len().saturating_sub(1)));
        index as f32 * theme.sizes.row_track + headings_height(above, theme)
    }

    /// The rows from `from` to `to`, measured from the beginning of the list.
    fn rows_between(&self, from: f32, to: f32, theme: &Theme) -> Range<usize> {
        let height = theme.sizes.row_track;
        // The first row whose lower edge is below this place. Headings only move rows down, so the search stays short.
        let at = |place: f32| {
            let (mut low, mut high) = (0, self.tracks.len());
            while low < high {
                let middle = (low + high) / 2;
                if self.y(middle, theme) + height <= place { low = middle + 1 } else { high = middle }
            }
            low
        };
        at(from).saturating_sub(MORE)..(at(to) + 1 + MORE).min(self.tracks.len())
    }

    fn point(&mut self, at: Option<usize>) {
        self.cursor.at = at;
        self.place.set(at);
    }

    /// Moves the cursor and shows its row.
    fn go(&mut self, to: usize, cx: &mut Context<Self>) {
        self.point(Some(to));
        let theme = Theme::get(cx);
        let top = self.top + self.y(to, &theme);
        // The first row brings what is above it, the others a little room.
        let above = if to == 0 { self.top.min(ABOVE_FIRST) } else { theme.sizes.disc_header };
        reveal(&self.scroll, top, top + theme.sizes.row_track, above, covered(&theme) + 8.);
        cx.notify();
    }

    fn play(&self, index: usize, cx: &mut App) {
        let Some(&track) = self.tracks.get(index) else { return };
        if Music::player(cx).track == Some(track) {
            Music::toggle(cx);
        } else if let Some(row) = Music::library(cx).row(track).filter(|row| row.gone()) {
            menus::say(texts::problem_file_missing(row.title()), None, cx);
        } else {
            (self.play.clone())(index, cx);
        }
    }

    fn menu(&self, index: usize, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        let Some(&track) = self.tracks.get(index) else { return };
        menus::open_track_on(track, self.shown.at(index), at, window, cx);
    }

    /// The place of a row on screen, for its menu.
    fn bounds(&self, index: usize, theme: &Theme) -> Bounds<Pixels> {
        let page = self.scroll.bounds();
        let top = px(self.top + self.y(index, theme)) + self.scroll.offset().y;
        let left = px(theme.sizes.page_margin);
        Bounds::new(page.origin + point(left, top), size(px(theme.sizes.row_cover), px(theme.sizes.row_track)))
    }

    fn key(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let theme = Theme::get(cx);
        let key = &event.keystroke;
        let at = self.cursor.at.unwrap_or(0);
        let page = f32::from(self.scroll.bounds().size.height) - covered(&theme);
        let here = self.cursor.focus.is_focused(window);
        if let Some(to) = step(key, at, 1, (page / theme.sizes.row_track) as usize, self.tracks.len()) {
            // From a button of a row, the arrows lead back into the list.
            window.focus(&self.cursor.focus, cx);
            self.go(to, cx);
        } else if key.key == "enter" && here {
            self.play(at, cx);
        } else if key.key == "menu" || (key.key == "f10" && key.modifiers.shift) {
            self.menu(at, self.bounds(at, &theme), window, cx);
        } else if key.key == "delete" && here {
            let Shown::Playlist(playlist, Some(index)) = self.shown.at(at) else { return };
            let Some(row) = self.tracks.get(at).and_then(|&track| Music::library(cx).row(track)) else { return };
            let title = row.title().to_owned();
            menus::remove_from_playlist(playlist, index, &title, cx);
        } else {
            return;
        }
        cx.stop_propagation();
    }

    /// Covers further along in the direction of the movement are decoded before they come into view.
    fn prepare(&mut self, range: &Range<usize>, theme: &Theme, window: &Window, cx: &App) {
        let now = self.scroll.offset().y;
        let down = now <= self.before;
        self.before = now;
        if matches!(self.look, Look::Album(_)) {
            return;
        }
        let next = |more: Range<usize>| match down {
            true => (range.end + more.start).min(self.tracks.len())..(range.end + more.end).min(self.tracks.len()),
            false => range.start.saturating_sub(more.end)..range.start.saturating_sub(more.start),
        };
        let (covers, library) = (Music::covers(cx), Music::library(cx));
        let (side, view) = (device_pixels(px(theme.sizes.row_cover), window), window.current_view());
        for (near, rows) in [(true, next(0..NEAR)), (false, next(NEAR..FAR))] {
            for cover in library.rows(&self.tracks[rows]).iter().flatten().filter_map(|row| row.cover()) {
                if near { covers.prepare(cover, side, view) } else { covers.ask(cover, side) }
            }
        }
    }

    fn row(&self, index: usize, row: &Track, focused: bool, theme: &Theme, cx: &Context<Self>) -> TrackRow {
        let track = self.tracks[index];
        let player = Music::player(cx);
        let liked = row.liked();
        let this = cx.entity();
        let (list, chosen) = (this.clone(), this.clone());
        let actions = RowActions {
            play: Rc::new(move |_, cx| this.update(cx, |list, cx| list.play(index, cx))),
            select: Rc::new(move |window, cx| {
                chosen.update(cx, |list, cx| {
                    list.point(Some(index));
                    window.focus(&list.cursor.focus, cx);
                    cx.notify();
                });
            }),
            like: Rc::new(move |_, cx| menus::like(track, !liked, cx)),
            menu: Rc::new(move |at, window, cx| list.update(cx, |list, cx| list.menu(index, at, window, cx))),
        };
        // A track without a number on its album has none here.
        let number = match self.look {
            Look::Album(_) if row.number() == 0 => String::new(),
            Look::Album(_) => row.number().to_string(),
            _ => (index + 1).to_string(),
        };
        let artist = menus::artist_name(row.artist_name());
        let source = Music::library(cx).source();
        let detail = matches!(&self.look, Look::Album(name) if *name != artist).then(|| artist.clone());
        let at = self.cursor.at == Some(index);
        TrackRow::new(format!("track-{index}"), number, row.title().to_owned(), row.length(), actions)
            .detail(detail)
            .columns(self.columns(row, artist, theme))
            .find(self.find.clone())
            .liked(liked)
            .away(row.gone() || (source.can_download && !source.connected && !row.here()))
            .selected(at)
            .cursor(at, at && focused)
            .position(index, self.tracks.len())
            .playing((player.track == Some(track)).then_some(player.playing))
    }

    fn columns(&self, row: &Track, artist: SharedString, theme: &Theme) -> Option<Columns> {
        if matches!(self.look, Look::Album(_)) {
            return None;
        }
        let artist_page = row.artist().filter(|_| self.shown != Shown::Artist);
        let artist = RowName {
            text: artist,
            open: artist_page.map(|artist| -> crate::ui::Press { Rc::new(move |window, cx| Router::go(Route::Artist(artist), window, cx)) }),
        };
        // The narrow layout has no room for the album and the quality.
        let more = (self.look != Look::Short && theme.layout == Layout::Wide).then(|| {
            let album = RowName {
                text: if self.look == Look::Full { row.album_title().to_owned().into() } else { SharedString::default() },
                open: row.album().map(|album| -> crate::ui::Press { Rc::new(move |window, cx| Router::go(Route::Album(album), window, cx)) }),
            };
            (album, SharedString::from(music::quality(&row.format())))
        });
        Some(Columns { cover: row.cover(), artist, more })
    }

    fn draw_heading(&self, index: usize, theme: &Theme) -> Option<AnyElement> {
        let position = self.headings.binary_search_by_key(&index, |heading| heading.before).ok()?;
        let text = self.headings[position].text.clone();
        let height = heading_height(position, theme);
        let heading = div().id(("heading", index)).role(Role::Heading).aria_level(3).aria_label(text.clone());
        let heading = heading.typed(theme.types.menu_heading).text_color(theme.colours.text2).child(text);
        let place = div().absolute().left_0().top(px(self.y(index, theme) - height)).h(px(height));
        Some(place.px(px(12.)).pb(px(8.)).flex().items_end().child(heading).into_any_element())
    }
}

/// What is above the first row and belongs to it, such as the title of a section.
const ABOVE_FIRST: f32 = 90.;

fn heading_height(position: usize, theme: &Theme) -> f32 {
    if position == 0 { theme.sizes.disc_header_first } else { theme.sizes.disc_header }
}

fn headings_height(count: usize, theme: &Theme) -> f32 {
    if count == 0 { 0. } else { theme.sizes.disc_header_first + (count - 1) as f32 * theme.sizes.disc_header }
}

impl Render for TrackList {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let from = f32::from(-self.scroll.offset().y) - self.top;
        // Before the first frame, the page has no height yet.
        let page = f32::from(self.scroll.bounds().size.height);
        let page = if page > 0. { page } else { f32::from(window.viewport_size().height) };
        let range = self.rows_between(from, from + page, &theme);
        self.prepare(&range, &theme, window, cx);
        let focused = self.cursor.focus.is_focused(window);
        // The Tab key that leads into the list lands on the first row that is visible.
        if focused && self.cursor.at.is_none() && !self.tracks.is_empty() {
            // The rows begin a little above the window.
            let first = if range.start == 0 && from <= 0. { 0 } else { range.start + MORE + 1 };
            self.point(Some(first.min(self.tracks.len() - 1)));
        }
        let rows = Music::library(cx).rows(&self.tracks[range.clone()]);
        let mut lines = Vec::with_capacity(range.len() + 2);
        for (index, row) in range.zip(rows.iter()) {
            lines.extend(self.draw_heading(index, &theme));
            let Some(row) = row else { continue };
            let line = div().absolute().left_0().right_0().top(px(self.y(index, &theme))).h(px(theme.sizes.row_track));
            lines.push(line.child(self.row(index, &row, focused, &theme, cx)).into_any_element());
        }
        let height = self.y(self.tracks.len(), &theme);
        div()
            .id(self.label.clone())
            .key_context(LIST)
            .role(Role::List)
            .aria_label(self.label.clone())
            .aria_size_of_set(self.tracks.len())
            .track_focus(&self.cursor.focus)
            .on_key_down(cx.listener(Self::key))
            .mx(px(theme.sizes.rows_margin))
            .h(px(height))
            .relative()
            .children(lines)
    }
}
