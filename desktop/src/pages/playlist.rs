//! A playlist, or the liked tracks.
use super::album::DESCENT;
use super::frame::{frame, only};
use super::track_list::{Line, TrackList};
use crate::music::Music;
use crate::shared::tokens::{TypeStyle, effects};
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Ground, IconButton, MainButton, mosaic};
use gpui::{Context, IntoElement, Render, Role, ScrollHandle, SharedString, Window, div, prelude::*, px};
use sotto::{CoverId, Event, Filter, Item, PlaylistId, Sort, TrackId};

pub struct PlaylistPage {
    playlist: PlaylistId,
    scroll: ScrollHandle,
    tracks: TrackList,
}

impl PlaylistPage {
    pub fn new(playlist: PlaylistId, scroll: ScrollHandle, _: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source | Event::Playlists(_) | Event::Likes(_) => {
                this.read(cx);
                cx.notify();
            }
            Event::Player | Event::Track(_) => cx.notify(),
            _ => {}
        })
        .detach();
        let mut page = Self { playlist, scroll, tracks: TrackList::new(Item::Playlist(playlist)) };
        page.read(cx);
        page
    }

    fn read(&mut self, cx: &Context<Self>) {
        let tracks: Vec<TrackId> = Music::library(cx).list(self.playlist, Sort::OWN, Filter::NONE, "").to_vec();
        let lines = tracks.iter().map(|&track| Line::Track(track)).collect();
        self.tracks.set(tracks, lines);
    }
}

impl Render for PlaylistPage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let page = f32::from(window.viewport_size().width) - sizes.sidebar;
        let playlist = self.playlist;
        let Some(row) = Music::library(cx).row(playlist) else {
            return only(texts::playlist_gone(), cx);
        };
        let liked = playlist == PlaylistId::LIKED;
        let title: SharedString = if liked { texts::playlist_liked().into() } else { row.title().to_owned().into() };
        let info = format!("{}, {}", texts::count_tracks(row.tracks().into()), format::length(row.length()));
        let covers: Vec<CoverId> = row.covers().collect();
        let side = sizes.album_cover.min(page * 0.4);
        let size = (page * effects::ALBUM_TITLE_SHARE).clamp(sizes.album_title_least, theme.types.album_title.size);
        let style = TypeStyle { size, line_height: size, ..theme.types.album_title };
        let head = div()
            .flex()
            .items_center()
            .gap(px(sizes.hero_gap))
            .px(px(sizes.page_margin))
            .pt(px(sizes.hero_top))
            .pb(px(sizes.hero_bottom))
            .child(
                mosaic((!liked).then_some(&covers), side, sizes.album_cover_radius, cx)
                    .shadow(crate::theme::shadows(theme.colours.shadow_cover_album)),
            )
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .child(
                        div()
                            .id("title")
                            .role(Role::Heading)
                            .aria_level(1)
                            .aria_label(title.clone())
                            .mb(px(-size * DESCENT))
                            .pb(px(size * DESCENT))
                            .typed(style)
                            .line_clamp(3)
                            .child(title),
                    )
                    .child(div().mt(px(12.)).typed(theme.types.body).text_color(theme.colours.text2).child(info)),
            );
        let actions = div()
            .flex()
            .items_center()
            .gap(px(sizes.actions_gap))
            .px(px(sizes.page_margin))
            .pb(px(20.))
            .child(div().mr(px(2.)).child(MainButton::new("play", texts::album_play()).icon(icons::PLAY).action(move |_, _, cx| {
                let _ = Music::library(cx).play(playlist, None, false);
            })))
            .child(IconButton::new("shuffle", icons::SHUFFLE, texts::album_shuffle()).size(sizes.round_button, 20.).ground(Ground::Frosted).action(
                move |_, _, cx| {
                    let _ = Music::library(cx).play(playlist, None, true);
                },
            ));
        let top = sizes.hero_top + side + sizes.hero_bottom + sizes.main_button_height + 20.;
        let this = cx.entity();
        let select = move |cx: &mut gpui::App, line| {
            this.update(cx, |page, cx| {
                page.tracks.select(line);
                cx.notify();
            })
        };
        let tracks = self.tracks.draw(top, &self.scroll, select, window, cx);
        frame(&self.scroll, [head, actions, tracks].map(IntoElement::into_any_element), cx)
    }
}
