//! All albums, as a grid. Only the rows near the window exist.
use super::album_tile;
use super::frame::{frame, title};
use crate::music::Music;
use crate::shared::tokens::columns;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{MainButton, TILE_TEXT, VirtualRows, device_pixels};
use gpui::{Context, IntoElement, PathPromptOptions, Pixels, Render, ScrollHandle, Window, div, prelude::*, px};
use sotto::{AlbumId, Event, Filter, Item, List, Sort};

/// Rows of covers that go to the graphics card before they come into view, and rows whose covers are decoded early.
const NEAR: usize = 2;
const FAR: usize = 6;

pub struct AlbumsPage {
    scroll: ScrollHandle,
    albums: List<AlbumId>,
    /// Where the page was in the last frame, to know the direction.
    before: Pixels,
}

impl AlbumsPage {
    pub fn new(scroll: ScrollHandle, _: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source => {
                this.albums = read(cx);
                cx.notify();
            }
            Event::Player | Event::Track(_) => cx.notify(),
            _ => {}
        })
        .detach();
        Self { scroll, albums: read(cx), before: px(0.) }
    }

    /// What a new user sees: the way to their music.
    fn empty(&self, theme: &Theme) -> impl IntoElement {
        let title = div().typed(theme.types.empty_title).child(texts::folder_none());
        let detail = div().mb(px(20.)).typed(theme.types.body).text_color(theme.colours.text2).child(texts::folder_none_detail());
        div().size_full().flex().flex_col().items_center().justify_center().gap(px(6.)).child(title).child(detail).child(
            MainButton::new("choose", texts::welcome_choose_folder()).icon(icons::FOLDER).action(|_, _, cx| {
                let folders = cx.prompt_for_paths(PathPromptOptions { files: false, directories: true, multiple: true, prompt: None });
                let sotto = Music::sotto(cx);
                cx.spawn(async move |_| {
                    let Ok(Ok(Some(folders))) = folders.await else { return };
                    let _ = sotto.use_files();
                    for folder in folders {
                        let _ = sotto.add_folder(folder);
                    }
                })
                .detach();
            }),
        )
    }
}

fn read(cx: &Context<AlbumsPage>) -> List<AlbumId> {
    Music::library(cx).list(Item::Everything, Sort::ADDED, Filter::NONE, "")
}

impl Render for AlbumsPage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        if self.albums.is_empty() {
            return div().size_full().child(self.empty(&theme));
        }
        let page = f32::from(window.viewport_size().width) - sizes.sidebar;
        let columns = columns::covers(page);
        let gap = sizes.grid_column_gap;
        let inner = page - 2. * sizes.page_margin;
        let side = px((inner - (columns - 1) as f32 * gap) / columns as f32);
        let head = 118.;
        let rows = VirtualRows { count: self.albums.len().div_ceil(columns), height: f32::from(side) + TILE_TEXT + sizes.grid_row_gap, top: head };
        let range = rows.range(&self.scroll, window, 1);

        // Covers further along in the direction of the movement are decoded before they come into view.
        let now = self.scroll.offset().y;
        let down = now <= self.before;
        self.before = now;
        let library = Music::library(cx);
        let covers = Music::covers(cx);
        let (side_in_pixels, view) = (device_pixels(side, window), window.current_view());
        for step in 0..FAR {
            let row = if down { Some(range.end + step) } else { range.start.checked_sub(step + 1) };
            let Some(row) = row.filter(|row| row * columns < self.albums.len()) else { break };
            let albums = &self.albums[row * columns..((row + 1) * columns).min(self.albums.len())];
            for cover in library.rows(albums).iter().flatten().filter_map(|row| row.cover()) {
                if step < NEAR {
                    covers.prepare(cover, side_in_pixels, view);
                } else {
                    covers.ask(cover, side_in_pixels);
                }
            }
        }

        let grid = rows.draw(range, |row| {
            let albums = &self.albums[row * columns..((row + 1) * columns).min(self.albums.len())];
            let tiles: Vec<_> = albums.iter().filter_map(|&album| album_tile(album, side, window, cx)).collect();
            div().flex().gap(px(gap)).children(tiles).into_any_element()
        });
        let title = div().h(px(head)).pt(px(58.)).child(title(texts::nav_albums(), cx));
        let grid = div().px(px(sizes.page_margin)).child(grid);
        frame(&self.scroll, [title, grid].map(IntoElement::into_any_element), cx)
    }
}
