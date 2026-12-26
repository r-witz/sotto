//! A grid of albums, artists or playlists. Only the rows near the window exist, and the arrow keys move inside.
use super::frame::covered;
use super::tiles::{self, Second};
use crate::menus;
use crate::music::{Covers, Music};
use crate::router::{Route, Router};
use crate::shared::tokens::{Sizes, columns};
use crate::theme::Theme;
use crate::ui::{Cursor, GRID, Place, ShowMenu, TILE_TEXT, VirtualRows, device_pixels, reveal, step};
use gpui::{
    AnyElement, App, Bounds, Context, IntoElement, KeyDownEvent, Pixels, Render, Role, ScrollHandle, SharedString, Window, div, point, prelude::*,
    px, size,
};
use sotto::{AlbumId, ArtistId, CoverId, Library, Mark, PlaylistId};
use std::cell::Cell;
use std::rc::Rc;

/// Rows of covers that go to the graphics card before they come into view, and rows whose covers are decoded early.
const NEAR: usize = 2;
const FAR: usize = 6;

/// How much of what is above the first row comes into view with it.
pub const ABOVE_FIRST: f32 = 150.;

/// How the tiles of a kind lie on a page.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Shape {
    pub columns: usize,
    pub side: f32,
    pub column_gap: f32,
    /// The height of a row with the gap below it.
    pub row: f32,
    /// The gap below the last row does not count.
    pub row_gap: f32,
    /// The space at the left and at the right.
    pub margin: f32,
    /// Room above the first row, for what looks out behind a playlist.
    pub above: f32,
}

impl Shape {
    fn new(page: f32, columns: usize, column_gap: f32, row_gap: f32, above: f32, sizes: &Sizes) -> Self {
        let side = (page - 2. * sizes.page_margin - (columns - 1) as f32 * column_gap) / columns as f32;
        Self { columns, side, column_gap, row: side + TILE_TEXT + row_gap, row_gap, margin: sizes.page_margin, above }
    }

    /// Tiles or rows of this height without a text below. They are `inset` further out than the page, for the padding that shows under the pointer.
    pub fn flat(page: f32, columns: usize, gaps: (f32, f32), height: impl Fn(f32) -> f32, inset: f32, sizes: &Sizes) -> Self {
        let margin = sizes.page_margin - inset;
        let side = (page - 2. * margin - (columns - 1) as f32 * gaps.0) / columns as f32;
        Self { columns, side, column_gap: gaps.0, row: height(side) + gaps.1, row_gap: gaps.1, margin, above: 0. }
    }

    /// The height of `count` tiles.
    pub fn height(&self, count: usize) -> f32 {
        let rows = count.div_ceil(self.columns);
        if rows == 0 { 0. } else { self.above + rows as f32 * self.row - self.row_gap }
    }
}

/// What a grid can show.
pub trait Kind: Clone + PartialEq + 'static {
    fn shape(page: f32, sizes: &Sizes) -> Shape;
    fn tile(self, side: Pixels, detail: Option<String>, second: Second, place: Place, cx: &App) -> Option<AnyElement>;
    /// What the Enter key does.
    fn open(self, window: &mut Window, cx: &mut App);
    fn menu(self, _: Bounds<Pixels>, _: &mut Window, _: &mut App) {}
    /// The Delete key. False when it has nothing to do here.
    fn remove(self, _: &mut App) -> bool {
        false
    }
    /// The covers of some of them, for loading them early.
    fn covers(_: &[Self], _: &Library) -> Vec<CoverId> {
        Vec::new()
    }
    /// How large these covers are drawn on a tile of this size.
    fn cover_side(side: f32) -> f32 {
        side
    }
}

impl Kind for AlbumId {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        Shape::new(page, columns::covers(page), sizes.grid_column_gap, sizes.grid_row_gap, 0., sizes)
    }
    fn tile(self, side: Pixels, _: Option<String>, second: Second, place: Place, cx: &App) -> Option<AnyElement> {
        tiles::album(self, side, second, Some(place), cx)
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        Router::go(Route::Album(self), window, cx);
    }
    fn menu(self, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        menus::open_album(self, at, window, cx);
    }
    fn covers(ids: &[Self], library: &Library) -> Vec<CoverId> {
        library.rows(ids).iter().flatten().filter_map(|row| row.cover()).collect()
    }
}

impl Kind for ArtistId {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        Shape::new(page, columns::people(page), sizes.people_column_gap, sizes.people_row_gap, 0., sizes)
    }
    fn tile(self, side: Pixels, _: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        tiles::artist(self, side, Some(place), cx)
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        Router::go(Route::Artist(self), window, cx);
    }
    fn menu(self, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        menus::open_artist(self, at, window, cx);
    }
    fn covers(ids: &[Self], library: &Library) -> Vec<CoverId> {
        library.rows(ids).iter().flatten().filter_map(|row| row.cover()).collect()
    }
}

impl Kind for PlaylistId {
    fn shape(page: f32, sizes: &Sizes) -> Shape {
        Shape::new(page, columns::covers(page), sizes.grid_column_gap, sizes.stack_row_gap, sizes.stack_top, sizes)
    }
    fn tile(self, side: Pixels, detail: Option<String>, _: Second, place: Place, cx: &App) -> Option<AnyElement> {
        tiles::playlist(self, side, detail, Some(place), cx)
    }
    fn open(self, window: &mut Window, cx: &mut App) {
        Router::go(Route::Playlist(self), window, cx);
    }
    fn menu(self, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        menus::open_playlist(self, at, window, cx);
    }
    fn covers(ids: &[Self], library: &Library) -> Vec<CoverId> {
        library.rows(ids).iter().flatten().flat_map(|row| row.covers().take(4).collect::<Vec<_>>()).collect()
    }
    fn cover_side(side: f32) -> f32 {
        side / 2.
    }
}

pub struct Grid<K> {
    items: Vec<K>,
    /// A second line for each item, where it is not the usual one.
    details: Vec<Option<String>>,
    second: Second,
    /// Shows only as many as fit into so many rows.
    most: Option<usize>,
    /// Where each letter begins. A typed letter goes there.
    letters: Vec<Mark>,
    label: SharedString,
    scroll: ScrollHandle,
    cursor: Cursor,
    /// Remembers the cursor for the time when the user comes back to the page.
    place: Rc<Cell<Option<usize>>>,
    shape: Shape,
    /// Where the grid begins, from the top of the page.
    top: f32,
    /// Where the page was in the last frame, to know the direction.
    before: Pixels,
}

impl<K: Kind> Grid<K> {
    pub fn new(
        label: impl Into<SharedString>,
        scroll: ScrollHandle,
        place: Rc<Cell<Option<usize>>>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> Self {
        let cursor = Cursor::new(place.get(), cx);
        // Coming back to a page with the keyboard, the arrow keys go on where they were.
        if place.get().is_some() && window.last_input_was_keyboard() {
            window.focus(&cursor.focus, cx);
        }
        let shape = K::shape(1000., Theme::get(cx).sizes);
        Self {
            items: Vec::new(),
            details: Vec::new(),
            second: Second::Artist,
            most: None,
            letters: Vec::new(),
            label: label.into(),
            scroll,
            cursor,
            place,
            shape,
            top: 0.,
            before: px(0.),
        }
    }

    /// Shows at most this many rows.
    pub fn most(&mut self, rows: Option<usize>) {
        self.most = rows;
    }

    pub fn set(&mut self, items: Vec<K>) {
        self.items = items;
        self.details.clear();
        if self.cursor.at.is_some_and(|at| at >= self.items.len()) {
            self.point(None);
        }
    }
    /// Whether there are more than it shows.
    pub fn hides_some(&self) -> bool {
        self.count() < self.items.len()
    }
    pub fn details(&mut self, details: Vec<Option<String>>) {
        self.details = details;
    }
    pub fn second(&mut self, second: Second) {
        self.second = second;
    }
    pub fn letters(&mut self, letters: Vec<Mark>) {
        self.letters = letters;
    }

    pub fn items(&self) -> &[K] {
        &self.items
    }

    /// Lays the grid out for a page of this width, `top` pixels below its beginning. Returns its height.
    pub fn lay(&mut self, page: f32, top: f32, sizes: &Sizes) -> f32 {
        (self.shape, self.top) = (K::shape(page, sizes), top);
        self.shape.height(self.count())
    }

    fn count(&self) -> usize {
        self.most.map_or(self.items.len(), |rows| self.items.len().min(rows * self.shape.columns))
    }

    /// The item at a height of the page: the first one of its row.
    pub fn index_at(&self, y: f32) -> usize {
        let row = ((y - self.top - self.shape.above) / self.shape.row).max(0.) as usize;
        (row * self.shape.columns).min(self.items.len().saturating_sub(1))
    }

    /// Goes to the beginning, for example with another order.
    pub fn restart(&mut self) {
        self.scroll.set_offset(point(px(0.), px(0.)));
        self.point(None);
    }

    /// Puts the keyboard on the first tile.
    pub fn enter(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if !self.items.is_empty() {
            window.focus(&self.cursor.focus, cx);
            self.go(0, cx);
        }
    }

    fn point(&mut self, at: Option<usize>) {
        self.cursor.at = at;
        self.place.set(at);
    }

    /// Moves the cursor and shows its tile.
    fn go(&mut self, to: usize, cx: &mut Context<Self>) {
        self.point(Some(to));
        let theme = Theme::get(cx);
        let row = to / self.shape.columns;
        let top = self.top + self.shape.above + row as f32 * self.shape.row;
        // The first row brings the head of the page with it, or the title of its section.
        let above = if row == 0 { (self.top + self.shape.above).min(ABOVE_FIRST) } else { theme.sizes.page_top };
        reveal(&self.scroll, top, top + self.shape.row - self.shape.row_gap, above, covered(&theme));
        cx.notify();
    }

    /// The place of a tile on screen, for its menu.
    fn bounds(&self, index: usize) -> Bounds<Pixels> {
        let Shape { columns, side, column_gap, row, row_gap, margin, above } = self.shape;
        let page = self.scroll.bounds();
        let left = margin + (index % columns) as f32 * (side + column_gap);
        let top = self.top + above + (index / columns) as f32 * row;
        Bounds::new(page.origin + point(px(left), px(top) + self.scroll.offset().y), size(px(side), px((row - row_gap).min(side))))
    }

    fn key(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let key = &event.keystroke;
        let at = self.cursor.at.unwrap_or(0);
        let page = f32::from(self.scroll.bounds().size.height) - covered(&Theme::get(cx));
        let rows = (page / self.shape.row) as usize;
        if let Some(to) = step(key, at, self.shape.columns, rows, self.count()) {
            // From the button of a tile, the arrows lead back into the grid.
            window.focus(&self.cursor.focus, cx);
            self.go(to, cx);
        } else if key.key == "enter" && self.cursor.focus.is_focused(window) {
            let Some(item) = self.items.get(at).cloned() else { return };
            item.open(window, cx);
        } else if key.key == "delete" && !key.modifiers.modified() {
            let Some(item) = self.items.get(at).cloned() else { return };
            if !item.remove(cx) {
                return;
            }
            window.focus(&self.cursor.focus, cx);
        } else if let Some(to) = letter(key).and_then(|letter| self.letters.iter().find(|mark| mark.value == letter)) {
            window.focus(&self.cursor.focus, cx);
            self.go(to.index, cx);
        } else {
            return;
        }
        cx.stop_propagation();
    }

    fn show_menu(&mut self, _: &ShowMenu, window: &mut Window, cx: &mut Context<Self>) {
        let at = self.cursor.at.unwrap_or(0);
        if let Some(item) = self.items.get(at).cloned() {
            item.menu(self.bounds(at), window, cx);
        }
    }

    /// Covers further along in the direction of the movement are decoded before they come into view.
    fn prepare(&mut self, range: &std::ops::Range<usize>, covers: &Covers, window: &Window, cx: &App) {
        let now = self.scroll.offset().y;
        let down = now <= self.before;
        self.before = now;
        let library = Music::library(cx);
        let (side, view) = (device_pixels(px(K::cover_side(self.shape.side)), window), window.current_view());
        for step in 0..FAR {
            let row = if down { Some(range.end + step) } else { range.start.checked_sub(step + 1) };
            let Some(row) = row.filter(|row| row * self.shape.columns < self.items.len()) else { break };
            for cover in K::covers(self.row(row), library) {
                if step < NEAR { covers.prepare(cover, side, view) } else { covers.ask(cover, side) }
            }
        }
    }

    fn row(&self, row: usize) -> &[K] {
        &self.items[row * self.shape.columns..((row + 1) * self.shape.columns).min(self.items.len())]
    }
}

/// The capital letter of a key, or '#' for a digit, as the library marks them.
fn letter(key: &gpui::Keystroke) -> Option<u32> {
    let modifiers = &key.modifiers;
    if modifiers.control || modifiers.alt || modifiers.platform {
        return None;
    }
    let mut letters = key.key_char.as_ref().unwrap_or(&key.key).chars();
    let letter = letters.next().filter(|_| letters.next().is_none())?;
    if letter.is_ascii_digit() { Some('#'.into()) } else { letter.is_alphabetic().then(|| letter.to_uppercase().next().unwrap_or(letter).into()) }
}

impl<K: Kind> Render for Grid<K> {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let Shape { columns, side, column_gap, row, row_gap, margin, above } = self.shape;
        let rows = VirtualRows { count: self.count().div_ceil(columns), height: row, top: self.top + above };
        let range = rows.range(&self.scroll, window, 1);
        self.prepare(&range, &Music::covers(cx), window, cx);
        let focused = self.cursor.focus.is_focused(window);
        // The Tab key that leads into the grid lands on the first tile that is visible.
        if focused && self.cursor.at.is_none() && !self.items.is_empty() {
            let first = f32::from(-self.scroll.offset().y) - self.top - above;
            let first = ((first / row).ceil().max(0.) as usize * columns).min(self.items.len() - 1);
            self.point(Some(first));
        }
        let count = self.count();
        let grid = rows.draw(range, |row| {
            let tiles = self.row(row).iter().enumerate().filter_map(|(column, item)| {
                let index = row * columns + column;
                let at = self.cursor.at == Some(index);
                let place = Place { index, count, at, ring: at && focused };
                item.clone().tile(px(side), self.details.get(index).cloned().flatten(), self.second, place, cx)
            });
            div().flex().gap(px(column_gap)).children(tiles.collect::<Vec<_>>()).into_any_element()
        });
        div()
            .id(self.label.clone())
            .key_context(GRID)
            .role(Role::List)
            .aria_label(self.label.clone())
            .aria_size_of_set(count)
            .track_focus(&self.cursor.focus)
            .on_key_down(cx.listener(Self::key))
            .on_action(cx.listener(Self::show_menu))
            .px(px(margin))
            .pt(px(above))
            // The gap below the last row belongs to nobody.
            .mb(px(if count > 0 { -row_gap } else { 0. }))
            .child(grid)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::shared::tokens::WIDE_SIZES;

    #[test]
    fn the_tiles_fill_the_page_as_in_the_design() {
        let albums = AlbumId::shape(1200., &WIDE_SIZES);
        assert_eq!((albums.columns, albums.side, albums.row), (6, 171., 247.));
        assert_eq!(albums.height(32), 1454.);
        let artists = ArtistId::shape(1200., &WIDE_SIZES);
        assert_eq!(artists.columns, 7);
        assert!((artists.side - 143.43).abs() < 0.01);
        assert_eq!(PlaylistId::shape(1200., &WIDE_SIZES).height(7), 500.);
        assert_eq!(AlbumId::shape(956., &WIDE_SIZES).side, 206.5);
    }

    #[test]
    fn a_typed_letter_is_the_one_of_the_marks() {
        let key = |text: &'static str| gpui::Keystroke::parse(text).unwrap();
        assert_eq!(letter(&key("s")), Some('S'.into()));
        assert_eq!(letter(&key("4")), Some('#'.into()));
        assert_eq!((letter(&key("ctrl-s")), letter(&key("f5"))), (None, None));
    }
}
