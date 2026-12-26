//! The dialog that chooses what is pinned.
use crate::menus;
use crate::music::{Music, Thing};
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::follow::follow;
use crate::ui::{Dialog, Field, FieldEvent, ItemRow, Overlays, ROW_INSET, Scrollbar, VirtualRows};
use gpui::{App, Context, Entity, IntoElement, Render, Role, ScrollHandle, Window, div, prelude::*, px};
use sotto::{AlbumId, ArtistId, Event, Filter, Item, PlaylistId, Sort};
use std::collections::HashSet;

pub fn open(window: &mut Window, cx: &mut App) {
    let view = cx.new(|cx| PinDialog::new(window, cx));
    Overlays::show(Dialog::new(texts::pin_title(), view.clone()).fills(), window, cx);
    let field = view.read(cx).field.read(cx).focus.clone();
    window.focus(&field, cx);
}

struct PinDialog {
    field: Entity<Field>,
    scroll: ScrollHandle,
    /// What the list shows. It keeps its order while the user pins and unpins.
    items: Vec<Item>,
}

impl PinDialog {
    fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        let field = cx.new(|cx| Field::new(texts::pin_find(), cx).icon(icons::SEARCH));
        cx.subscribe_in(&field, window, |this, field, event, _, cx| {
            if matches!(event, FieldEvent::Changed) {
                this.items = find(field.read(cx).text(), cx);
                this.scroll = ScrollHandle::new();
                cx.notify();
            }
        })
        .detach();
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Home => cx.notify(),
            Event::Library | Event::Source => {
                this.items = find(this.field.read(cx).text(), cx);
                cx.notify();
            }
            _ => {}
        })
        .detach();
        Self { field, scroll: ScrollHandle::new(), items: find("", cx) }
    }
}

/// Everything that fits to `text`. Without a text first what is pinned, then what was played, then the rest.
fn find(text: &str, cx: &App) -> Vec<Item> {
    let library = Music::library(cx);
    let playlists = library.list::<PlaylistId>(Item::Everything, Sort::OWN, Filter::NONE, text);
    let albums = library.list::<AlbumId>(Item::Everything, Sort::NAME, Filter::NONE, text);
    let artists = library.list::<ArtistId>(Item::Everything, Sort::NAME, Filter::NONE, text);
    let all = playlists.iter().map(|&id| Item::from(id)).chain(albums.iter().map(|&id| id.into())).chain(artists.iter().map(|&id| id.into()));
    if !text.trim().is_empty() {
        return all.collect();
    }
    let mut seen = HashSet::new();
    let (pins, recent) = (library.pins(), library.recent(50));
    let first: Vec<Item> = pins.iter().chain(recent.iter()).collect();
    first.into_iter().chain(all).filter(|item| seen.insert(*item)).collect()
}

fn turn(item: Item, pinned: bool, cx: &mut App) {
    if Music::library(cx).pin(item, !pinned).is_none() && !pinned {
        menus::say(texts::pin_too_many(), None, cx);
    }
}

impl Render for PinDialog {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let pins: Vec<Item> = Music::library(cx).pins().iter().collect();
        let rows = VirtualRows { count: self.items.len(), height: sizes.row_recent, top: 0. };
        let range = rows.range(&self.scroll, window, 2);
        let things = Thing::read(self.items[range.clone()].iter().copied(), cx);
        // Something that has just gone from the library leaves its row empty until the list is read again.
        let list = rows.draw(range.clone(), |index| {
            let item = self.items[index];
            let Some(thing) = things.iter().find(|thing| thing.item == item) else { return div().into_any_element() };
            let pinned = pins.contains(&item);
            let id = format!("pin-{}", super::key(item));
            let row = ItemRow::new(id, thing.picture.clone(), thing.title.clone(), thing.detail.clone(), move |_, cx| turn(item, pinned, cx));
            row.chosen(pinned).into_any_element()
        });
        let nothing = self.items.is_empty().then(|| {
            let text = div().id("nothing").role(Role::Status).aria_label(texts::pin_nothing_found());
            text.py(px(24.)).typed(theme.types.body).text_color(theme.colours.text2).child(texts::pin_nothing_found())
        });
        let list = div()
            .id("pin-list")
            .size_full()
            .overflow_y_scroll()
            .track_scroll(&self.scroll)
            .pb(px(sizes.dialog_padding))
            .child(list)
            .child(follow(&self.scroll, 0.));
        div().size_full().flex().flex_col().child(div().flex_none().h(px(sizes.dialog_field)).child(self.field.clone())).child(
            // As wide as the dialog, so that the rows are cut only at its edge.
            div()
                .relative()
                .flex_1()
                .min_h_0()
                .mt(px(10.))
                .mx(px(-ROW_INSET))
                .mb(px(-sizes.dialog_padding))
                .child(list)
                .child(Scrollbar::new("pin-scrollbar", &self.scroll).inset(0., sizes.dialog_padding))
                .children(nothing),
        )
    }
}
