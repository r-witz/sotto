//! An album: its cover, its tracks, and others like it.
use super::shelf;
use super::track_list::{Line, TrackList};
use crate::menus;
use crate::music::Music;
use crate::shared::tokens::effects;
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Ground, IconButton, MainButton, cover};
use gpui::{Context, IntoElement, Render, Role, ScrollHandle, SharedString, Window, div, prelude::*, px};
use sotto::{AlbumId, Event, Filter, Item, Sort, TrackId};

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
            .child(div().id("title").role(Role::Heading).aria_level(1).aria_label(title.clone()).mb(px(12.)).typed(style).line_clamp(3).child(title))
            .child(div().truncate().typed(theme.types.album_artist).child(artist))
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

    fn actions(&self, theme: &Theme, cx: &mut Context<Self>) -> gpui::Div {
        let album = self.album;
        let player = Music::player(cx);
        let playing = player.playing && player.from == Some(Item::Album(album));
        let label = if playing { texts::player_pause() } else { texts::album_play() };
        div()
            .flex()
            .items_center()
            .gap(px(theme.sizes.actions_gap))
            .px(px(theme.sizes.page_margin))
            .pb(px(20.))
            .child(div().mr(px(2.)).child(MainButton::new("play", label).icon(if playing { icons::PAUSE } else { icons::PLAY }).action(move |_, _, cx| {
                let player = Music::player(cx);
                if player.from == Some(Item::Album(album)) && player.track.is_some() {
                    Music::toggle(cx);
                } else {
                    let _ = Music::library(cx).play(album, None, false);
                }
            })))
            .child(IconButton::new("shuffle", icons::SHUFFLE, texts::album_shuffle()).size(theme.sizes.round_button, 20.).ground(Ground::Frosted).action(
                move |_, _, cx| {
                    let _ = Music::library(cx).play(album, None, true);
                },
            ))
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
        let frame = div().id("page").role(Role::Main).size_full().overflow_y_scroll().track_scroll(&self.scroll).pb(px(sizes.page_bottom));
        let Some(head) = self.head(&theme, page, cx) else {
            return frame.flex().items_center().justify_center().typed(theme.types.body).text_color(theme.colours.text2).child(texts::album_gone());
        };
        let side = sizes.album_cover.min(page * 0.4);
        let top = sizes.hero_top + side + sizes.hero_bottom + sizes.main_button_height + 20.;
        let label = Music::library(cx).row(self.album).map(|row| row.label().to_owned()).filter(|label| !label.is_empty());
        let this = cx.entity();
        frame
            .child(head)
            .child(self.actions(&theme, cx))
            .child(self.tracks.draw(top, &self.scroll, move |cx, select| this.update(cx, |page, cx| {
                page.tracks.select(select);
                cx.notify();
            }), window, cx))
            .children(label.map(|label| {
                div().px(px(sizes.page_margin)).pt(px(22.)).max_w(px(660.)).typed(theme.types.note).text_color(theme.colours.text2).child(label)
            }))
            .children((!self.similar.is_empty()).then(|| shelf::shelf(texts::album_similar(), &self.similar, page, window, cx)))
    }
}
