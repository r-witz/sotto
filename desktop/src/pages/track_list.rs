//! The tracks of an album, a playlist, an artist or a search. Only the rows near the window exist, so a hundred thousand tracks cost as much as ten.
use super::frame::covered;
use super::grid::ABOVE_FIRST;
use crate::menus::{self, Shown};
use crate::music::{self, Health, Music};
use crate::router::{Route, Router};
use crate::shared::texts;
use crate::theme::{Layout, Theme, Typed};
use crate::ui::{
    Columns, Cursor, Hold, LIST, Moved, Press, Reorder, RowActions, RowEdit, RowName, ShowMenu, TrackRow, VirtualRows, device_pixels, reveal, step,
};
use gpui::{
    AnyElement, App, Bounds, Context, Entity, IntoElement, KeyDownEvent, Pixels, Render, Role, ScrollHandle, SharedString, Window, div, point,
    prelude::*, px, size,
};
use sotto::{Filter, Item, Sort, Track, TrackId};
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

/// What editing needs. The keys stay with the tracks when these change places, so that the keyboard stays on the handle that it moves.
struct Edit {
    keys: Vec<usize>,
    reorder: Entity<Reorder>,
    /// Whether the order can change.
    order: bool,
}

/// A line of text above a track, such as "Disc 2".
struct Heading {
    before: usize,
    text: SharedString,
}

pub struct TrackList {
    label: SharedString,
    look: Look,
    shown: Shown,
    /// What the page shows, which Recent will name when the list is played. Results of a search have nothing.
    from: Option<Item>,
    tracks: Vec<TrackId>,
    headings: Vec<Heading>,
    edit: Option<Edit>,
    /// What the user looks for. It is bold in the rows.
    find: SharedString,
    scroll: ScrollHandle,
    cursor: Cursor,
    /// Remembers the cursor for the time when the user comes back to the page.
    place: Rc<Cell<Option<usize>>>,
    /// Where the list begins, from the top and from the left of the page.
    top: f32,
    left: f32,
    /// Where the page was in the last frame, to know the direction.
    before: Pixels,
}

impl TrackList {
    pub fn new(
        label: impl Into<SharedString>,
        look: Look,
        shown: Shown,
        (scroll, place): (ScrollHandle, Rc<Cell<Option<usize>>>),
        from: Option<Item>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> Self {
        // Tracks that cannot be played without the server look different.
        cx.observe(&Health::entity(cx), |_, _, cx| cx.notify()).detach();
        let cursor = Cursor::new(place.get(), cx);
        // Coming back to a page with the keyboard, the arrow keys go on where they were.
        if place.get().is_some() && window.last_input_was_keyboard() {
            window.focus(&cursor.focus, cx);
        }
        Self {
            label: label.into(),
            look,
            shown,
            from,
            tracks: Vec::new(),
            headings: Vec::new(),
            edit: None,
            find: SharedString::default(),
            scroll,
            cursor,
            place,
            top: 0.,
            left: 0.,
            before: px(0.),
        }
    }

    pub fn set(&mut self, tracks: Vec<TrackId>, cx: &mut App) {
        // The page writes them again, also when the tracks are the same.
        self.headings.clear();
        // After an edit, the list has the new order already.
        if tracks == self.tracks {
            return;
        }
        self.tracks = tracks;
        if let Some(edit) = &mut self.edit {
            edit.keys = (0..self.tracks.len()).collect();
            edit.reorder.update(cx, |reorder, _| reorder.cancel());
        }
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

    /// Begins or ends editing. `order` lets the user move the tracks.
    pub fn edit(&mut self, editing: bool, order: bool, cx: &mut Context<Self>) {
        self.edit = editing.then(|| {
            let reorder = cx.new(|cx| Reorder::behind_bar(covered(&Theme::get(cx))));
            cx.observe(&reorder, |_, _, cx| cx.notify()).detach();
            Edit { keys: (0..self.tracks.len()).collect(), reorder, order }
        });
        cx.notify();
    }

    pub fn tracks(&self) -> &[TrackId] {
        &self.tracks
    }

    /// Puts the list `top` pixels below the beginning of the page. Returns its height.
    pub fn lay(&mut self, top: f32, theme: &Theme) -> f32 {
        self.lay_beside(top, 0., theme)
    }
    /// The same for a list that begins `left` pixels from the edge of the page.
    pub fn lay_beside(&mut self, top: f32, left: f32, theme: &Theme) -> f32 {
        (self.top, self.left) = (top, left);
        self.y(self.tracks.len(), theme)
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
            // The tracks as they stand here. Asking the library again could give another order, and the wrong track.
            let _ = Music::library(cx).play_tracks(&self.tracks, Some(index as u32), false, self.from);
        }
    }

    fn menu(&self, index: usize, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        let Some(&track) = self.tracks.get(index).filter(|_| self.edit.is_none()) else { return };
        menus::open_track_on(track, self.shown(index, cx), at, window, cx);
    }

    /// The page with the place of a track on it. Among the tracks that were found, it has another one than in the playlist.
    fn shown(&self, index: usize, cx: &App) -> Shown {
        let Shown::Playlist(playlist, Some(_)) = self.shown else { return self.shown };
        if self.find.is_empty() {
            return Shown::Playlist(playlist, Some(index as u32));
        }
        let all = Music::library(cx).list::<TrackId>(playlist, Sort::OWN, Filter::NONE, "");
        Shown::Playlist(playlist, place_among(&all, &self.tracks[..=index]).map(|place| place as u32))
    }

    /// Takes a track out of the playlist.
    fn remove(&mut self, index: usize, cx: &mut Context<Self>) {
        let Shown::Playlist(playlist, Some(place)) = self.shown(index, cx) else { return };
        let Some(row) = self.tracks.get(index).and_then(|&track| Music::library(cx).row(track)) else { return };
        let title = row.title().to_owned();
        if menus::remove_from_playlist(playlist, place, &title, cx) {
            self.tracks.remove(index);
            if let Some(edit) = &mut self.edit {
                edit.keys.remove(index);
                let height = Theme::get(cx).sizes.row_track;
                edit.reorder.update(cx, |reorder, cx| reorder.close(index, height, cx));
            }
            let last = self.tracks.len().checked_sub(1);
            self.point(self.cursor.at.and_then(|at| last.map(|last| at.min(last))));
            cx.notify();
        }
    }

    /// Puts a track somewhere else in the playlist.
    fn put(&mut self, from: usize, to: usize, cx: &mut Context<Self>) {
        let (Shown::Playlist(playlist, _), Some(edit)) = (self.shown, &mut self.edit) else { return };
        let change = Music::library(cx).playlist_move(playlist, from as u32, to as u32);
        if change.is_some() {
            let (track, key) = (self.tracks.remove(from), edit.keys.remove(from));
            self.tracks.insert(to, track);
            edit.keys.insert(to, key);
            self.point(Some(to));
        }
        menus::keep(change, cx);
        cx.notify();
    }

    /// Moves a track by one place, for the keyboard.
    fn step(&mut self, from: usize, by: isize, cx: &mut Context<Self>) {
        let Some(to) = from.checked_add_signed(by).filter(|&to| by != 0 && to < self.tracks.len()) else { return };
        let Some(reorder) = self.edit.as_ref().filter(|edit| edit.order).map(|edit| edit.reorder.clone()) else { return };
        self.put(from, to, cx);
        let height = Theme::get(cx).sizes.row_track;
        reorder.update(cx, |reorder, cx| reorder.slide(from, to, height, cx));
        self.go(to, cx);
    }

    /// The pointer takes a row, or a key moves it.
    fn hold(&mut self, index: usize, hold: Hold, cx: &mut Context<Self>) {
        match hold {
            Hold::Take(pointer) => {
                let Some(edit) = &self.edit else { return };
                let top = self.bounds(index, &Theme::get(cx)).top();
                edit.reorder.update(cx, |reorder, cx| {
                    reorder.hold(index, pointer, top, cx);
                });
            }
            Hold::Step(_, down) => self.step(index, down, cx),
            Hold::Drop => {
                if let Some(edit) = &self.edit {
                    edit.reorder.update(cx, |reorder, cx| reorder.tapped(cx));
                }
            }
            Hold::Move(_) => {}
        }
    }

    /// The place of a row on screen, for its menu.
    fn bounds(&self, index: usize, theme: &Theme) -> Bounds<Pixels> {
        let page = self.scroll.bounds();
        let top = px(self.top + self.y(index, theme)) + self.scroll.offset().y;
        let left = px(self.left + theme.sizes.page_margin);
        Bounds::new(page.origin + point(left, top), size(px(theme.sizes.row_cover), px(theme.sizes.row_track)))
    }

    fn key(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let theme = Theme::get(cx);
        let key = &event.keystroke;
        let at = self.cursor.at.unwrap_or(0);
        let page = f32::from(self.scroll.bounds().size.height) - covered(&theme);
        let here = self.cursor.focus.is_focused(window);
        if key.modifiers.alt && !key.modifiers.control && matches!(key.key.as_str(), "up" | "down") {
            self.step(at, if key.key == "up" { -1 } else { 1 }, cx);
        } else if let Some(to) = step(key, at, 1, (page / theme.sizes.row_track) as usize, self.tracks.len()) {
            // From a button of a row, the arrows lead back into the list.
            window.focus(&self.cursor.focus, cx);
            self.go(to, cx);
        } else if key.key == "enter" && here && self.edit.is_none() {
            self.play(at, cx);
        } else if key.key == "delete" && at < self.tracks.len() {
            window.focus(&self.cursor.focus, cx);
            self.remove(at, cx);
        } else {
            return;
        }
        cx.stop_propagation();
    }

    fn show_menu(&mut self, _: &ShowMenu, window: &mut Window, cx: &mut Context<Self>) {
        let at = self.cursor.at.unwrap_or(0);
        self.menu(at, self.bounds(at, &Theme::get(cx)), window, cx);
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

    /// One row in its normal state.
    fn row(&self, this: &Entity<Self>, index: usize, row: &Track, focused: bool, theme: &Theme, cx: &App) -> TrackRow {
        let track = self.tracks[index];
        let player = Music::player(cx);
        let liked = row.liked();
        let (this, list, chosen) = (this.clone(), this.clone(), this.clone());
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
        let key = self.edit.as_ref().and_then(|edit| edit.keys.get(index)).copied().unwrap_or(index);
        TrackRow::new(format!("track-{key}"), number, row.title().to_owned(), row.length(), actions)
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

    /// The rows while the list is edited: each can be removed, and moved when the order may change.
    fn draw_editing(&self, edit: &Edit, focused: bool, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let this = cx.entity();
        let rows = VirtualRows { count: self.tracks.len(), height: theme.sizes.row_track, top: self.top };
        let list = this.clone();
        let moved: Moved = Rc::new(move |from, to, _, cx| list.update(cx, |list, cx| list.put(from, to, cx)));
        let row = |index: usize, lifted: bool, _: &mut Window, cx: &mut App| {
            let library = Music::library(cx);
            let Some(row) = self.tracks.get(index).and_then(|&track| library.row(track)) else { return div().into_any_element() };
            let (list, holder) = (this.clone(), this.clone());
            let remove: Press = Rc::new(move |_, cx| list.update(cx, |list, cx| list.remove(index, cx)));
            let holds = move |hold: Hold, _: &mut Window, cx: &mut App| holder.update(cx, |list, cx| list.hold(index, hold, cx));
            let edit = RowEdit { remove, holds: edit.order.then(|| Rc::new(holds) as _), lifted };
            self.row(&this, index, &row, focused, theme, cx).edit(Some(edit)).into_any_element()
        };
        Reorder::draw(&edit.reorder, &rows, &self.scroll, moved, window, cx, row).into_any_element()
    }

    fn columns(&self, row: &Track, artist: SharedString, theme: &Theme) -> Option<Columns> {
        if matches!(self.look, Look::Album(_)) {
            return None;
        }
        // While the list is edited, a press takes the row, and no name leads away from it.
        let leads = self.edit.is_none();
        let artist_page = row.artist().filter(|_| leads && self.shown != Shown::Artist);
        let artist = RowName {
            text: artist,
            open: artist_page.map(|artist| -> Press { Rc::new(move |window, cx| Router::go(Route::Artist(artist), window, cx)) }),
        };
        // The narrow layout has no room for the album and the quality.
        let more = (self.look != Look::Short && theme.layout == Layout::Wide).then(|| {
            let album = RowName {
                text: if self.look == Look::Full { row.album_title().to_owned().into() } else { SharedString::default() },
                open: row.album().filter(|_| leads).map(|album| -> Press { Rc::new(move |window, cx| Router::go(Route::Album(album), window, cx)) }),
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

/// The place in the whole list of the last one of `found`. These are in the same order, and a track that is in the list twice is found twice.
fn place_among(all: &[TrackId], found: &[TrackId]) -> Option<usize> {
    let mut places = all.iter().enumerate();
    found.iter().map(|track| places.find(|(_, other)| *other == track).map(|(place, _)| place)).last()?
}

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
        let mut lines = Vec::with_capacity(range.len() + 2);
        if let Some(edit) = &self.edit {
            lines.push(self.draw_editing(edit, focused, &theme, window, cx));
        } else {
            let this = cx.entity();
            let rows = Music::library(cx).rows(&self.tracks[range.clone()]);
            for (index, row) in range.zip(rows.iter()) {
                lines.extend(self.draw_heading(index, &theme));
                let Some(row) = row else { continue };
                let line = div().absolute().left_0().right_0().top(px(self.y(index, &theme))).h(px(theme.sizes.row_track));
                lines.push(line.child(self.row(&this, index, row, focused, &theme, cx)).into_any_element());
            }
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
            .on_action(cx.listener(Self::show_menu))
            .mx(px(theme.sizes.rows_margin))
            .h(px(height))
            .relative()
            .children(lines)
    }
}
