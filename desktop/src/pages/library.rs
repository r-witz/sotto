//! All albums, as a grid. Only the rows near the window exist.
use super::album_tile;
use crate::music::Music;
use crate::shared::tokens::columns;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{MainButton, TILE_TEXT, VirtualRows, device_pixels};
use gpui::{Context, IntoElement, PathPromptOptions, Pixels, Render, Role, ScrollHandle, Window, div, prelude::*, px};
use sotto::{AlbumId, Event, Filter, Item, List, Sort};

/// Rows of covers above and below the window that are asked for early.
const AHEAD: usize = 6;

pub struct LibraryPage {
    scroll: ScrollHandle,
    albums: List<AlbumId>,
    /// Where the page was in the last frame, to know the direction.
    before: Pixels,
}

impl LibraryPage {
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

fn read(cx: &Context<LibraryPage>) -> List<AlbumId> {
    Music::library(cx).list(Item::Everything, Sort::ADDED, Filter::NONE, "")
}

impl Render for LibraryPage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let frame = div().id("page").role(Role::Main).size_full();
        if self.albums.is_empty() {
            return frame.child(self.empty(&theme));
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
        let ahead = if now <= self.before { range.end..range.end + AHEAD } else { range.start.saturating_sub(AHEAD)..range.start };
        self.before = now;
        let albums = &self.albums[(ahead.start * columns).min(self.albums.len())..(ahead.end * columns).min(self.albums.len())];
        let library = Music::library(cx);
        let covers = Music::covers(cx);
        for row in library.rows(albums).iter().flatten() {
            if let Some(cover) = row.cover() {
                covers.prepare(cover, device_pixels(side, window));
            }
        }

        let grid = rows.draw(range, |row| {
            let albums = &self.albums[row * columns..((row + 1) * columns).min(self.albums.len())];
            let tiles: Vec<_> = albums.iter().filter_map(|&album| album_tile(album, side, window, cx)).collect();
            div().flex().gap(px(gap)).children(tiles).into_any_element()
        });
        frame
            .overflow_y_scroll()
            .track_scroll(&self.scroll)
            .pb(px(sizes.page_bottom))
            .child(
                div().h(px(head)).px(px(sizes.page_margin)).pt(px(58.)).child(
                    div().id("title").role(Role::Heading).aria_level(1).aria_label(texts::nav_library()).typed(theme.types.page_title).child(texts::nav_library()),
                ),
            )
            .child(div().px(px(sizes.page_margin)).child(grid))
    }
}
