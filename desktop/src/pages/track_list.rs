//! The tracks of an album or a playlist. Only the rows near the window exist, so ten thousand tracks cost as much as ten.
use crate::menus;
use crate::music::Music;
use crate::theme::{Theme, Typed};
use crate::ui::{RowActions, TrackRow, VirtualRows};
use gpui::{App, Div, IntoElement, ScrollHandle, SharedString, Window, div, prelude::*, px};
use sotto::{Item, TrackId};
use std::rc::Rc;

/// Rows above and below the window that are drawn too, so that the keyboard can reach them and fast scrolling shows no gap.
const MORE: usize = 4;

/// One line of the list. All lines have the same height.
pub enum Line {
    Heading(SharedString),
    Track(TrackId),
}

pub struct TrackList {
    of: Item,
    tracks: Vec<TrackId>,
    lines: Vec<Line>,
    selected: Option<usize>,
}

impl TrackList {
    pub fn new(of: Item) -> Self {
        Self { of, tracks: Vec::new(), lines: Vec::new(), selected: None }
    }

    /// `tracks` are all tracks in the order in which they play.
    pub fn set(&mut self, tracks: Vec<TrackId>, lines: Vec<Line>) {
        (self.tracks, self.lines, self.selected) = (tracks, lines, None);
    }

    pub fn select(&mut self, line: usize) {
        self.selected = Some(line);
    }

    /// Draws the lines near the window. `top` is the height of everything above the list.
    pub fn draw(&self, top: f32, scroll: &ScrollHandle, select: impl Fn(&mut App, usize) + 'static, window: &Window, cx: &App) -> Div {
        let theme = Theme::get(cx);
        let library = Music::library(cx);
        let player = Music::player(cx);
        let of = self.of;
        let on_album = matches!(of, Item::Album(_));
        let album_artist = match of {
            Item::Album(album) => library.row(album).map(|row| row.artist_name().to_owned()),
            _ => None,
        };
        let rows = VirtualRows { count: self.lines.len(), height: if on_album { theme.sizes.row_album } else { theme.sizes.row_track }, top };
        let range = rows.range(scroll, window, MORE);
        let first = self.lines[..range.start].iter().filter(|line| matches!(line, Line::Track(_))).count();
        let mut place = first;
        let select = Rc::new(select);
        let list = rows.draw(range, |line| match &self.lines[line] {
            Line::Heading(text) => {
                let text = div().typed(theme.types.menu_heading).text_color(theme.colours.text2).child(text.clone());
                div().size_full().px(px(12.)).pb(px(8.)).flex().items_end().child(text).into_any_element()
            }
            &Line::Track(track) => {
                let index = place;
                place += 1;
                let Some(row) = library.row(track) else { return div().into_any_element() };
                let current = player.track == Some(track);
                // An album shows the numbers of its files, a playlist counts.
                let number = if on_album && row.number() > 0 { row.number() } else { index as u32 + 1 };
                let guest = album_artist.as_deref().is_none_or(|artist| artist != row.artist_name());
                let select = select.clone();
                let liked = row.liked();
                let actions = RowActions {
                    play: Rc::new(move |_, cx| {
                        if Music::player(cx).track == Some(track) {
                            Music::toggle(cx);
                        } else {
                            let _ = Music::library(cx).play(of, Some(index as u32), false);
                        }
                    }),
                    select: Rc::new(move |_, cx| select(cx, line)),
                    like: Rc::new(move |_, cx| {
                        Music::library(cx).like(track, !liked);
                    }),
                    menu: Rc::new(move |at, window, cx| menus::open_track(track, on_album, at, window, cx)),
                };
                TrackRow::new(format!("track-{line}"), number.to_string(), row.title().to_owned(), row.length(), actions)
                    .detail(guest.then(|| row.artist_name().to_owned().into()))
                    .liked(liked)
                    .selected(self.selected == Some(line))
                    .playing(current.then_some(player.playing))
                    .into_any_element()
            }
        });
        div().px(px(theme.sizes.rows_margin)).child(list)
    }
}
