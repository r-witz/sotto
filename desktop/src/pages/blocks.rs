//! All building blocks on one page, to look at them and to test them. Only `SOTTO_PAGE=blocks` leads here.
use super::frame::frame;
use crate::music::{Music, Thing};
use crate::shared::{icons, texts};
use crate::theme::Theme;
use crate::ui::{
    Dialog, EdgeScroll, Field, Grip, Ground, Hold, IconButton, ItemRow, MainButton, Overlays, Places, Segments, Switch, VeiledTile, held,
};
use gpui::{App, Context, Entity, IntoElement, Pixels, Point, Render, ScrollHandle, Window, div, prelude::*, px};
use sotto::Section;

pub struct BlocksPage {
    scroll: ScrollHandle,
    chosen: usize,
    on: bool,
    field: Entity<Field>,
    secret: Entity<Field>,
    pointer: Option<Point<Pixels>>,
}

impl BlocksPage {
    pub fn new(scroll: ScrollHandle, window: &mut Window, cx: &mut Context<Self>) -> Self {
        let field = cx.new(|cx| Field::new(texts::search_placeholder(), cx).icon(icons::SEARCH));
        let secret = cx.new(|cx| Field::new(texts::sign_in_password(), cx).secret());
        field.update(cx, |field, cx| field.set_text("Low Red Country", window, cx));
        Self { scroll, chosen: 0, on: true, field, secret, pointer: None }
    }
}

impl Render for BlocksPage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let sizes = Theme::get(cx).sizes;
        let (this, turn) = (cx.entity(), cx.entity());
        let names = [texts::settings_theme_light(), texts::settings_theme_dark(), texts::settings_theme_system()];
        let segments = Segments::new("theme", texts::settings_theme(), names, self.chosen, move |index, _, cx| {
            this.update(cx, |page, cx| {
                page.chosen = index;
                cx.notify();
            })
        });
        let switch = Switch::new("switch", texts::settings_theme(), self.on, move |on, _, cx| {
            turn.update(cx, |page, cx| {
                page.on = on;
                cx.notify();
            })
        });
        let secret = self.secret.clone();
        let dialog =
            move |_, window: &mut Window, cx: &mut gpui::App| Overlays::show(Dialog::new(texts::settings_title(), secret.clone()), window, cx);
        let buttons = div()
            .flex()
            .items_center()
            .gap(px(sizes.actions_gap))
            .child(MainButton::new("dialog", texts::settings_title()).icon(icons::SETTINGS).action(dialog))
            .child(IconButton::new("message", icons::CHECK, texts::message_undo()).size(sizes.round_button, 20.).ground(Ground::Frosted).action(
                |_, _, cx| {
                    Overlays::say(texts::message_added_to_queue("Low Red Country"), None, cx);
                },
            ))
            .child(IconButton::new("off", icons::NEXT, texts::player_next()).off(true));
        let library = Music::library(cx);
        let things: Vec<Thing> = [Section::ADDED, Section::PLAYLISTS, Section::ARTISTS]
            .into_iter()
            .flat_map(|section| Thing::read(library.home(section, 1).iter(), cx))
            .collect();
        let rows = things.iter().enumerate().map(|(index, thing)| {
            let row = ItemRow::new(format!("row-{index}"), thing.picture.clone(), thing.title.clone(), thing.detail.clone(), |_, _| {});
            match index {
                0 => row.note(texts::when_yesterday()),
                1 => row.chosen(true),
                _ => row.chosen(false),
            }
        });
        let rows: Vec<_> = rows.collect();
        let tiles: Vec<_> = things
            .iter()
            .enumerate()
            .map(|(index, thing)| {
                let tile = VeiledTile::new(format!("tile-{index}"), thing.picture.clone(), thing.title.clone(), 174.).open(|_, _| {});
                if index == 0 { tile.wide(cx).detail(thing.detail.clone()) } else { tile }
            })
            .collect();
        let edge = ScrollHandle::new();
        let mut places = Places::default();
        let mut scrolls = EdgeScroll::default();
        if let Some(at) = self.pointer {
            scrolls.draw(at, &edge, 0., window);
        }
        let at = places.draw(0, self.pointer.map_or((0., 0.), |at| (f32::from(at.x), f32::from(at.y))), window, cx);
        let (taken, moved) = (cx.entity(), cx.entity());
        let holds = move |hold: Hold, _: &mut Window, cx: &mut App| {
            taken.update(cx, |page, cx| {
                page.pointer = if let Hold::Take(at) = hold { Some(at) } else { None };
                cx.notify();
            })
        };
        let follow = self.pointer.map(|_| {
            held(move |hold, _, cx| {
                moved.update(cx, |page, cx| {
                    page.pointer = if let Hold::Move(at) = hold { Some(at) } else { None };
                    cx.notify();
                })
            })
        });
        let grip = div().flex().gap(px(12.)).child(Grip::new("grip", texts::home_move_section(texts::home_title()), holds));
        let grip = grip.children(follow).child(format!("{:.0}, {:.0}", at.0, at.1));
        let parts = div()
            .p(px(sizes.page_margin))
            .flex()
            .flex_col()
            .items_start()
            .gap(px(24.))
            .child(buttons)
            .child(segments)
            .child(switch)
            .child(div().w(px(360.)).child(self.field.clone()))
            .child(div().w(px(360.)).child(self.secret.clone()))
            .child(div().w(px(570.)).children(rows))
            .child(div().flex().gap(px(sizes.pin_gap)).children(tiles))
            .child(grip);
        frame(&self.scroll, [parts.into_any_element()], cx)
    }
}
