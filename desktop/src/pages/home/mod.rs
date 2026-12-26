//! Home: what the user pinned, what they played, and some sections from the library. Editing it is the same page.
mod content;
mod layout;
mod moving;
mod pin_dialog;
mod sections;
mod tiles;
mod when;

use super::first;
use super::frame::{covered, frame, title};
use crate::menus;
use crate::music::{Health, Music, Thing};
use crate::router::Router;
use crate::shared::tokens::effects;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Ground, Hold, IconButton, ItemRow, Look, TextButton, VeiledTile, held};
use content::{Content, PINS};
use gpui::{AnyElement, App, Bounds, Context, IntoElement, Pixels, Point, Render, Role, ScrollHandle, Window, div, point, prelude::*, px};
use layout::{HEAD, Layout, TOP_HEADER};
use moving::{Editing, Moving, What};
use sotto::{Event, Item};
use tiles::{PinSomething, ShuffleAll};

pub struct HomePage {
    scroll: ScrollHandle,
    content: Content,
    editing: Option<Editing>,
    /// The library has news, which wait until nothing is held any more.
    stale: bool,
    /// There was enough music to show when the content was read, so a scan leaves it alone until it ends.
    settled: bool,
}

/// Whether the page can stay as it is while a scan finds more.
fn enough(content: &Content, cx: &App) -> bool {
    !Health::first_scan(cx) && content.parts.iter().any(|part| !part.things.is_empty())
}

impl HomePage {
    pub fn new(scroll: ScrollHandle, _: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library => {
                this.stale = true;
                this.freshen(cx);
            }
            Event::Home | Event::Source | Event::Playlists(_) | Event::Track(_) => {
                (this.stale, this.settled) = (true, false);
                this.freshen(cx);
            }
            Event::Scan => {
                this.freshen(cx);
                cx.notify();
            }
            Event::Player => cx.notify(),
            _ => {}
        })
        .detach();
        let content = Content::read(cx);
        let settled = enough(&content, cx);
        Self { scroll, content, editing: None, stale: false, settled }
    }

    /// Reads what is new, unless something is being moved, or a scan would exchange the tiles under the pointer every second.
    fn freshen(&mut self, cx: &mut Context<Self>) {
        let holding = self.editing.as_ref().is_some_and(|editing| editing.moving.is_some());
        let growing = self.settled && Music::library(cx).scan_state().running;
        if self.stale && !holding && !growing {
            self.stale = false;
            self.content = Content::read(cx);
            self.settled = enough(&self.content, cx);
            cx.notify();
        }
    }

    fn edit(&mut self, cx: &mut Context<Self>) {
        self.editing = Some(Editing::default());
        let this = cx.weak_entity();
        Router::on_escape(
            move |_, cx| {
                let _ = this.update(cx, |page, cx| page.done(cx));
            },
            cx,
        );
        cx.notify();
    }

    fn done(&mut self, cx: &mut Context<Self>) {
        self.editing = None;
        Router::forget_escape(cx);
        self.freshen(cx);
        cx.notify();
    }

    /// The tiles on top: the pins, or the large ones that take their place. Returns their height and how many recent rows stand next to them.
    fn top_size(&self, layout: &Layout) -> (f32, usize) {
        match self.content.pins.len() {
            0 if self.content.is_new() => (layout.six_height(1 + self.content.first.len()), 0),
            0 => (layout.six_height(1 + self.content.recent.len().min(5)), 0),
            pins => {
                let rows = pins.div_ceil(3);
                (layout.pins_height(pins), (rows * 3).min(self.content.recent.len()))
            }
        }
    }

    fn header(&self, text: &'static str, theme: &Theme) -> gpui::Div {
        let title = div().id(text).role(Role::Heading).aria_level(2).aria_label(text).typed(theme.types.section_title).child(text);
        div().relative().h(px(TOP_HEADER)).child(title)
    }

    fn pins(&mut self, layout: &Layout, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let count = self.content.pins.len();
        let (height, _) = self.top_size(layout);
        let mut grid = div().relative().h(px(height));
        let things = self.content.pins.clone();
        let mut on_top = None;
        for (index, thing) in things.iter().enumerate() {
            let place = layout.pin_at(index);
            let Some(editing) = &mut self.editing else {
                grid = grid.child(div().absolute().left(px(place.0)).top(px(place.1)).child(tile(thing, layout.pin)));
                continue;
            };
            let what = What::Pin(thing.item);
            let lifted = editing.is_lifted(what);
            let at = match editing.lifted() {
                Some(moving) if lifted => {
                    let (x, y) = moving.corner(&self.scroll);
                    editing.pins.put(thing.item, (x - layout.margin, y - HEAD - TOP_HEADER))
                }
                _ => editing.pins.draw(thing.item, place, window, cx),
            };
            let pin = div().absolute().left(px(at.0)).top(px(at.1)).child(self.editable_pin(thing, layout, theme, cx));
            if lifted {
                on_top = Some(pin.opacity(effects::LIFTED_PIN));
            } else {
                grid = grid.child(pin);
            }
        }
        if !count.is_multiple_of(3) {
            let (x, y) = layout.pin_at(count);
            grid = grid.child(div().absolute().left(px(x)).top(px(y)).child(PinSomething::new(layout.pin, pin_dialog::open)));
        }
        // A full row has no place for the tile, so while editing the plus is next to the title.
        let plus = (self.editing.is_some() && count.is_multiple_of(3) && count < PINS).then(|| {
            let button = IconButton::new("pin-more", icons::PLUS, texts::home_pin_something()).size(32., 20.);
            div().absolute().right_0().top(px(-3.)).child(button.action(|_, window, cx| pin_dialog::open(window, cx)))
        });
        div()
            .absolute()
            .left(px(layout.margin))
            .top(px(HEAD))
            .w(px(layout.half))
            .child(self.header(texts::home_pinned(), theme).children(plus))
            .child(grid.children(on_top))
            .into_any_element()
    }

    fn editable_pin(&self, thing: &Thing, layout: &Layout, theme: &Theme, cx: &mut Context<Self>) -> impl IntoElement + use<> {
        let (item, title, this) = (thing.item, thing.title.clone(), cx.entity());
        let holds = move |hold: Hold, window: &mut Window, cx: &mut App| this.update(cx, |page, cx| page.hold(What::Pin(item), hold, window, cx));
        let key = key(item);
        let tile = VeiledTile::new(format!("edit-{key}"), thing.picture.clone(), title.clone(), layout.pin);
        let cross = IconButton::new(gpui::ElementId::Name(format!("unpin-{key}").into()), icons::CLOSE, texts::home_unpin(&title));
        let cross = cross.size(theme.sizes.unpin, 15.).ground(Ground::Dark).action(move |_, _, cx| {
            let change = Music::library(cx).pin(item, false);
            menus::say(texts::message_unpinned(&title), change, cx);
        });
        div().relative().child(tile.movable(texts::home_move_pin(&thing.title), holds)).child(div().absolute().top(px(7.)).right(px(7.)).child(cross))
    }

    fn recent(&self, count: usize, tiles: f32, layout: &Layout, theme: &Theme) -> Option<AnyElement> {
        if count == 0 {
            return None;
        }
        let now = when::now();
        let rows = self.content.recent.iter().take(count).map(|thing| {
            let route = thing.route();
            let item = thing.item;
            ItemRow::new(format!("recent-{}", key(item)), thing.picture.clone(), thing.title.clone(), thing.detail.clone(), move |window, cx| {
                if let Some(route) = route {
                    Router::go(route, window, cx);
                }
            })
            .note(when::when(thing.played, now))
            .menu(move |at, window, cx| open_menu(item, at, window, cx))
        });
        let (left, top, width) = layout.recent(tiles);
        let header = self.header(texts::home_recent(), theme).left(px(crate::ui::ROW_INSET));
        Some(div().absolute().left(px(left)).top(px(top)).w(px(width)).child(header).children(rows).into_any_element())
    }

    /// The large tiles over the whole width: what was played last, or for a new user something from their library.
    fn six(&self, layout: &Layout, theme: &Theme) -> AnyElement {
        let new = self.content.is_new();
        let (title, things) = if new { (texts::home_from_your_library(), &self.content.first) } else { (texts::home_recent(), &self.content.recent) };
        let mut tiles: Vec<AnyElement> = things.iter().take(5).map(|thing| tile(thing, layout.six).into_any_element()).collect();
        if new {
            let all = ShuffleAll::new(layout.six, |_, cx| {
                let _ = Music::library(cx).play(Item::Everything, None, true);
            });
            tiles.insert(0, all.into_any_element());
        } else {
            tiles.push(PinSomething::new(layout.six, pin_dialog::open).into_any_element());
        }
        let row = div().flex().flex_wrap().gap(px(layout.six_gap)).children(tiles);
        let place = div().absolute().left(px(layout.margin)).top(px(HEAD));
        // A little wider, so that rounding never sends the last tile into the next row.
        place.w(px(layout.inner + 1.)).child(self.header(title, theme)).child(row).into_any_element()
    }

    /// The pointer or a key moves a pin or a section.
    fn hold(&mut self, what: What, hold: Hold, window: &mut Window, cx: &mut Context<Self>) {
        let theme = Theme::get(cx);
        let layout = Layout::new(&theme);
        match hold {
            Hold::Take(pointer) => {
                let (x, y) = match what {
                    What::Pin(item) => {
                        let Some(index) = self.pin(item) else { return };
                        let (x, y) = layout.pin_at(index);
                        (x + layout.margin, y + HEAD + TOP_HEADER)
                    }
                    What::Section(section) => (0., self.section_top(section, &layout)),
                };
                let corner = self.scroll.bounds().origin + self.scroll.offset() + point(px(x), px(y));
                if let Some(editing) = &mut self.editing {
                    editing.moving = Some(Moving::new(what, pointer, corner));
                }
            }
            Hold::Move(pointer) => self.follow(pointer, &layout, &theme),
            Hold::Drop => self.let_go(&layout, cx),
            Hold::Step(x, y) => self.step(what, x, y, &layout, &theme, window, cx),
        }
        cx.notify();
    }

    fn follow(&mut self, pointer: Point<Pixels>, layout: &Layout, theme: &Theme) {
        let (tiles, rows) = self.top_size(layout);
        let shown = self.shown();
        let Some(editing) = &mut self.editing else { return };
        let Some(moving) = &mut editing.moving else { return };
        if moving.follow(pointer)
            && let What::Section(section) = moving.what
            && let Some(index) = shown.iter().position(|id| *id == section)
        {
            moving::fold(moving, index, shown.len(), theme, layout.top_height(tiles, rows), &self.scroll);
            editing.sections.clear();
        }
        self.sort(layout, theme);
    }

    /// Gives the thing that is held the place it is over now.
    fn sort(&mut self, layout: &Layout, theme: &Theme) {
        let (tiles, rows) = self.top_size(layout);
        let shown = self.shown();
        let Some(moving) = self.editing.as_ref().and_then(Editing::lifted) else { return };
        let (what, (x, y)) = (moving.what, moving.corner(&self.scroll));
        match what {
            What::Pin(item) => {
                let Some(from) = self.pin(item) else { return };
                let to = layout.pin_near(x - layout.margin, y - HEAD - TOP_HEADER, self.content.pins.len());
                self.content.move_pin(from, to);
            }
            What::Section(section) => {
                let strips = moving::Strips::new(theme, layout.top_height(tiles, rows), moving.above);
                self.move_section(section, strips.near(y, shown.len()));
            }
        }
    }

    fn let_go(&mut self, layout: &Layout, cx: &mut Context<Self>) {
        let Some(editing) = &mut self.editing else { return };
        let Some(moving) = editing.moving.take().filter(|moving| moving.lifted) else { return self.freshen(cx) };
        editing.sections.clear();
        match moving.what {
            What::Pin(item) => self.save_pin(item, cx),
            What::Section(section) => {
                moving::unfold(&moving, self.section_top(section, layout), &self.scroll);
                Music::library(cx).set_home_order(self.content.order());
            }
        }
        self.freshen(cx);
    }

    #[allow(clippy::too_many_arguments)]
    fn step(&mut self, what: What, x: isize, y: isize, layout: &Layout, theme: &Theme, window: &Window, cx: &mut Context<Self>) {
        match what {
            What::Pin(item) => {
                let Some(from) = self.pin(item) else { return };
                let Some(to) = from.checked_add_signed(x + 3 * y).filter(|to| *to < self.content.pins.len()) else { return };
                self.content.move_pin(from, to);
                self.save_pin(item, cx);
            }
            What::Section(section) => {
                let shown = self.shown();
                let Some(from) = shown.iter().position(|id| *id == section) else { return };
                let Some(to) = from.checked_add_signed(y).filter(|to| *to < shown.len()) else { return };
                self.move_section(section, to);
                Music::library(cx).set_home_order(self.content.order());
                let top = self.section_top(section, layout);
                moving::reveal(top, top + self.section_height(section, layout), layout, theme, &self.scroll, window);
            }
        }
    }

    fn pin(&self, item: Item) -> Option<usize> {
        self.content.pins.iter().position(|thing| thing.item == item)
    }

    /// Tells the library the new place of a pin.
    fn save_pin(&self, item: Item, cx: &App) {
        let library = Music::library(cx);
        let from = library.pins().iter().position(|pin| pin == item);
        if let (Some(from), Some(to)) = (from, self.pin(item)) {
            library.move_pin(from as u32, to as u32);
        }
    }
}

fn open_menu(item: Item, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    match item {
        Item::Album(album) => menus::open_album(album, at, window, cx),
        Item::Artist(artist) => menus::open_artist(artist, at, window, cx),
        Item::Playlist(playlist) => menus::open_playlist(playlist, at, window, cx),
        _ => {}
    }
}

/// A name for the elements of a thing.
fn key(item: Item) -> String {
    match item {
        Item::Album(id) => format!("album-{}", id.get()),
        Item::Artist(id) => format!("artist-{}", id.get()),
        Item::Playlist(id) => format!("playlist-{}", id.get()),
        _ => String::new(),
    }
}

/// A pin, or something else that is opened from a large tile.
fn tile(thing: &Thing, side: f32) -> VeiledTile {
    let (route, item) = (thing.route(), thing.item);
    VeiledTile::new(format!("tile-{}", key(item)), thing.picture.clone(), thing.title.clone(), side)
        .spoken(thing.spoken.clone())
        .open(move |window, cx| {
            if let Some(route) = route {
                Router::go(route, window, cx);
            }
        })
        .menu(move |at, window, cx| open_menu(item, at, window, cx))
}

impl Render for HomePage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        if let Some(instead) = first::instead_of_music(texts::home_title(), cx) {
            return instead;
        }
        let theme = Theme::get(cx);
        let layout = Layout::new(&theme);
        if let Some(moving) = self.editing.as_mut().and_then(|editing| editing.moving.as_mut()).filter(|moving| moving.lifted) {
            moving.edge.draw(moving.pointer, &self.scroll, covered(&theme), window);
            self.sort(&layout, &theme);
        }
        let (tiles, rows) = self.top_size(&layout);
        let new = self.content.is_new();
        let mut parts = vec![div().absolute().top(px(30.)).child(title(texts::home_title(), cx)).into_any_element()];
        if self.content.pins.is_empty() {
            parts.push(self.six(&layout, &theme));
        } else {
            parts.push(self.pins(&layout, &theme, window, cx));
            parts.extend(self.recent(rows, tiles, &layout, &theme));
        }
        let (sections, height) = self.sections(&layout, &theme, window, cx);
        // What moves is on top of everything else.
        parts.extend(sections);
        let page = div().relative().w_full().h(px(height)).children(parts).into_any_element();

        // The same name for both, so that the keyboard focus stays when one takes the place of the other.
        let this = cx.entity();
        let button = if self.editing.is_some() {
            let done = TextButton::new("home-edit", texts::home_done(), Look::Done);
            Some(done.action(move |_, _, cx| this.update(cx, |page, cx| page.done(cx))).into_any_element())
        } else {
            let pencil = IconButton::new("home-edit", icons::PENCIL, texts::home_edit()).ground(Ground::Card);
            (!new).then(|| pencil.action(move |_, _, cx| this.update(cx, |page, cx| page.edit(cx))).into_any_element())
        };
        let button = button.map(|button| div().absolute().top(px(38.)).right(px(layout.margin)).child(button));
        let (button, pencil) = if self.editing.is_some() { (button, None) } else { (None, button) };
        let page = div().relative().child(page).children(pencil).into_any_element();
        let this = cx.entity();
        let what = self.editing.as_ref().and_then(|editing| editing.moving.as_ref()).map(|moving| moving.what);
        let hand = what.map(|what| held(move |hold, window, cx| this.update(cx, |page, cx| page.hold(what, hold, window, cx))));
        frame(&self.scroll, [page], cx).children(button).children(hand).into_any_element()
    }
}
