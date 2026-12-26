//! An album: its cover, its tracks, and others like it.
use super::frame::{frame, only};
use super::shelf;
use super::track_list::{Line, TrackList};
use crate::menus;
use crate::music::Music;
use crate::router::{Route, Router};
use crate::shared::tokens::effects;
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Ground, IconButton, Link, MainButton, cover};
use gpui::{App, Context, IntoElement, Render, Role, ScrollHandle, SharedString, Window, div, prelude::*, px};
use sotto::{AlbumId, Event, Filter, Item, Sort, TrackId};

/// The lines of a title are as high as its size, and its letters go this much below them. Cutting off a fourth line must not cut them.
pub const DESCENT: f32 = 0.2;

pub struct AlbumPage {
    album: AlbumId,
    scroll: ScrollHandle,
    tracks: TrackList,
    similar: Vec<AlbumId>,
}

impl AlbumPage {
    pub fn new(album: AlbumId, scroll: ScrollHandle, _: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source => {
                this.read(cx);
                cx.notify();
            }
            Event::Player | Event::Track(_) | Event::Likes(_) | Event::Home => cx.notify(),
            _ => {}
        })
        .detach();
        let mut page = Self { album, scroll, tracks: TrackList::new(Item::Album(album)), similar: Vec::new() };
        page.read(cx);
        page
    }

    fn read(&mut self, cx: &Context<Self>) {
        let library = Music::library(cx);
        let tracks: Vec<TrackId> = library.list(self.album, Sort::OWN, Filter::NONE, "").to_vec();
        self.similar = library.similar(self.album, 8).to_vec();
        let discs = library.row(self.album).map_or(1, |row| row.discs());
        let rows = library.rows(&tracks);
        let mut lines = Vec::with_capacity(tracks.len() + discs as usize);
        let mut disc = 0;
        for (&track, row) in tracks.iter().zip(rows.iter()) {
            let Some(row) = row else { continue };
            if discs > 1 && row.disc() != disc {
                disc = row.disc();
                lines.push(Line::Heading(texts::album_disc(disc.into()).into()));
            }
            lines.push(Line::Track(track));
        }
        self.tracks.set(tracks, lines);
    }

    fn head(&self, theme: &Theme, page: f32, cx: &mut Context<Self>) -> Option<gpui::Div> {
        let sizes = theme.sizes;
        let row = Music::library(cx).row(self.album)?;
        let title = SharedString::from(row.title().to_owned());
        let artist = menus::artist_or_various(row.artist_name());
        let open = row.artist().map(|artist| move |window: &mut Window, cx: &mut App| Router::go(Route::Artist(artist), window, cx));
        let info: Vec<String> = [
            (row.year() > 0).then(|| row.year().to_string()),
            (!row.genre().is_empty()).then(|| row.genre().to_owned()),
            Some(texts::count_tracks(row.tracks().into())),
            Some(format::length(row.length())),
        ]
        .into_iter()
        .flatten()
        .collect();
        // The title grows with the page.
        let size = (page * effects::ALBUM_TITLE_SHARE).clamp(sizes.album_title_least, theme.types.album_title.size);
        let style = crate::shared::tokens::TypeStyle { size, line_height: size, ..theme.types.album_title };
        let quiet = |text: String| div().mt(px(5.)).typed(theme.types.body).text_color(theme.colours.text2).child(text);
        let words = div()
            .flex_1()
            .min_w_0()
            .child(
                div()
                    .id("title")
                    .role(Role::Heading)
                    .aria_level(1)
                    .aria_label(title.clone())
                    .mb(px(12. - size * DESCENT))
                    .pb(px(size * DESCENT))
                    .typed(style)
                    .line_clamp(3)
                    .child(title),
            )
            .child(div().flex().typed(theme.types.album_artist).child(Link::new("artist", artist, open)))
            .child(quiet(info.join(", ")))
            .child(quiet(crate::music::quality(&row.format())));
        // A narrow page leaves less room for the cover, so that the title keeps its own.
        let side = sizes.album_cover.min(page * 0.4);
        Some(
            div()
                .flex()
                .items_center()
                .gap(px(sizes.hero_gap))
                .px(px(sizes.page_margin))
                .pt(px(sizes.hero_top))
                .pb(px(sizes.hero_bottom))
                .child(cover(row.cover(), px(side), sizes.album_cover_radius).shadow(theme.colours.shadow_cover_album))
                .child(words),
        )
    }

    fn actions(&self, theme: &Theme) -> gpui::Div {
        let album = self.album;
        div()
            .flex()
            .items_center()
            .gap(px(theme.sizes.actions_gap))
            .px(px(theme.sizes.page_margin))
            .pb(px(20.))
            .child(div().mr(px(2.)).child(MainButton::new("play", texts::album_play()).icon(icons::PLAY).action(move |_, _, cx| {
                let _ = Music::library(cx).play(album, None, false);
            })))
            .child(
                IconButton::new("shuffle", icons::SHUFFLE, texts::album_shuffle())
                    .size(theme.sizes.round_button, 20.)
                    .ground(Ground::Frosted)
                    .action(move |_, _, cx| {
                        let _ = Music::library(cx).play(album, None, true);
                    }),
            )
            .child(
                IconButton::new("more", icons::MORE, texts::album_more())
                    .size(theme.sizes.round_button, 20.)
                    .ground(Ground::Frosted)
                    .action(move |at, window, cx| menus::open_album(album, at, window, cx)),
            )
    }
}

impl Render for AlbumPage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let page = f32::from(window.viewport_size().width) - sizes.sidebar;
        let Some(head) = self.head(&theme, page, cx) else {
            return only(texts::album_gone(), cx);
        };
        let side = sizes.album_cover.min(page * 0.4);
        let top = sizes.hero_top + side + sizes.hero_bottom + sizes.main_button_height + 20.;
        let label = Music::library(cx).row(self.album).filter(|row| !row.label().is_empty()).map(|row| match row.year() {
            0 => row.label().to_owned(),
            year => format!("{}, {year}", row.label()),
        });
        let this = cx.entity();
        let tracks = self.tracks.draw(
            top,
            &self.scroll,
            move |cx, select| {
                this.update(cx, |page, cx| {
                    page.tracks.select(select);
                    cx.notify();
                })
            },
            window,
            cx,
        );
        let label = label.map(|label| {
            div().px(px(sizes.page_margin)).pt(px(22.)).max_w(px(660.)).typed(theme.types.note).text_color(theme.colours.text2).child(label)
        });
        let similar = (!self.similar.is_empty()).then(|| shelf::shelf(texts::album_similar(), &self.similar, page, window, cx));
        let parts = [head, self.actions(&theme), tracks].into_iter().chain(label).map(IntoElement::into_any_element);
        frame(&self.scroll, parts.chain(similar.map(IntoElement::into_any_element)), cx)
    }
}
