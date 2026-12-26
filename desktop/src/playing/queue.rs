//! The tracks that play next: a list whose rows can be played, moved and removed.
//!
//! The list is one stop of the Tab key. The arrow keys choose a row, and Tab then reaches the buttons of that row.
use super::{Place, Stage, UpNext};
use crate::menus::{self, Shown};
use crate::music::Music;
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed, shadows};
use crate::ui::menu::Entry;
use crate::ui::{Action, IconButton, LIST, Moved, Overlays, Reorder, Scrollbar, ShowMenu, VirtualRows, control, cover, icon};
use gpui::{
    AccessibleAction, AnyElement, App, BorderStyle, Bounds, Context, Entity, FocusHandle, KeyDownEvent, MouseButton, Pixels, Point, Render, Role,
    ScrollHandle, SharedString, Window, canvas, div, outline, point, prelude::*, px, size,
};
use sotto::{EntryId, TrackId};
use std::rc::Rc;

/// The height of the line above the rows.
const HEAD: f32 = 52.;
/// The space at the left of the rows.
const SIDE: f32 = 20.;

pub struct QueueList {
    place: Place,
    scroll: ScrollHandle,
    focus: FocusHandle,
    reorder: Entity<Reorder>,
    /// The row that the arrow keys chose, counted from the next track.
    active: usize,
    /// A key opened the list and nobody has moved in it yet, so no row is marked.
    fresh: bool,
    /// What was drawn last, to notice that the rows are others now.
    shown: Option<Rc<UpNext>>,
}

impl QueueList {
    pub fn new(place: Place, cx: &mut Context<Self>) -> Self {
        cx.observe(&Stage::entity(cx), |_, _, cx| cx.notify()).detach();
        let reorder = cx.new(|_| Reorder::default());
        cx.observe(&reorder, |_, _, cx| cx.notify()).detach();
        Self { place, scroll: ScrollHandle::new(), focus: cx.focus_handle(), reorder, active: 0, fresh: false, shown: None }
    }

    /// Takes the keyboard when a key opens the list.
    pub fn enter(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.fresh = true;
        window.focus(&self.focus, cx);
        cx.notify();
    }

    /// Where a row begins, from the top of the content.
    fn top(row: usize, height: f32) -> f32 {
        HEAD + row as f32 * height
    }

    /// Chooses a row and brings it into view.
    fn choose(&mut self, row: usize, cx: &mut Context<Self>) {
        self.active = row;
        let height = Theme::get(cx).sizes.row_queue;
        let (top, page) = (Self::top(row, height), f32::from(self.scroll.bounds().size.height));
        let above = f32::from(-self.scroll.offset().y);
        let to = if row == 0 { 0. } else { above.max(top + height - page).min(top) };
        self.scroll.set_offset(point(px(0.), px(-to)));
        cx.notify();
    }

    /// Puts the row of `from` at the place `to`.
    fn put(&mut self, from: usize, to: usize, cx: &mut Context<Self>) {
        let next = Stage::up_next(cx);
        let entries = &next.queue.entries()[next.first..];
        let before = if from < to { to + 1 } else { to };
        if let Some(&entry) = entries.get(from).filter(|_| to < entries.len()) {
            let change = Music::library(cx).queue_move(entry, entries.get(before).copied());
            menus::keep(change, cx);
            Stage::read_again(cx);
            self.active = to;
        }
    }

    /// Moves a row by one place, for the keyboard and screen readers.
    fn step(&mut self, row: usize, down: bool, cx: &mut Context<Self>) {
        let to = if down { row + 1 } else { row.wrapping_sub(1) };
        if to < Stage::up_next(cx).count() {
            self.put(row, to, cx);
            let height = Theme::get(cx).sizes.row_queue;
            self.reorder.update(cx, |reorder, cx| reorder.slide(row, to, height, cx));
            self.choose(to, cx);
        }
    }

    fn key(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let next = Stage::up_next(cx);
        let Some(last) = next.count().checked_sub(1) else { return };
        let (at, held) = (self.active.min(last), event.keystroke.modifiers);
        if held.control || held.platform || held.shift {
            return;
        }
        // The first key only shows where the keyboard is.
        let moves = matches!(event.keystroke.key.as_str(), "up" | "down" | "enter" | "delete");
        if moves && std::mem::take(&mut self.fresh) {
            self.choose(at, cx);
            return cx.stop_propagation();
        }
        self.fresh = false;
        let page = (f32::from(self.scroll.bounds().size.height) / Theme::get(cx).sizes.row_queue) as usize;
        let to = match event.keystroke.key.as_str() {
            "up" if held.alt => return self.key_step(at, false, cx),
            "down" if held.alt => return self.key_step(at, true, cx),
            _ if held.alt => return,
            "up" => at.saturating_sub(1),
            "down" => (at + 1).min(last),
            "pageup" => at.saturating_sub(page),
            "pagedown" => (at + page).min(last),
            "home" => 0,
            "end" => last,
            "enter" if self.focus.is_focused(window) => {
                go(next.queue.entries()[next.first + at], cx);
                return cx.stop_propagation();
            }
            "delete" => {
                window.focus(&self.focus, cx);
                remove(next.queue.entries()[next.first + at], next.queue.tracks()[next.first + at], cx);
                return cx.stop_propagation();
            }
            _ => return,
        };
        // From a button of a row back to the list.
        window.focus(&self.focus, cx);
        self.choose(to, cx);
        cx.stop_propagation();
    }

    fn key_step(&mut self, row: usize, down: bool, cx: &mut Context<Self>) {
        self.step(row, down, cx);
        cx.stop_propagation();
    }

    /// Opens the menu of the chosen row next to it.
    fn show_menu(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let next = Stage::up_next(cx);
        let height = Theme::get(cx).sizes.row_queue;
        let index = next.first + self.active;
        if let Some((&entry, &track)) = next.queue.entries().get(index).zip(next.queue.tracks().get(index)) {
            let view = self.scroll.bounds();
            let top = view.top() + self.scroll.offset().y + px(Self::top(self.active, height));
            let at = Bounds::new(point(view.left() + px(20.), top), size(view.size.width, px(height)));
            open_menu(entry, track, at, window, cx);
        }
    }

    fn head(next: &UpNext, theme: &Theme, window: &mut Window, cx: &mut App) -> AnyElement {
        let words = texts::player_queue_count(&texts::count_tracks(next.count() as u64), &format::length(next.length));
        let state = control("clear", window, cx);
        let colour = crate::theme::mix(theme.colours.text2, theme.colours.text, state.hover);
        let clear: Action = Rc::new(|_, _, cx| {
            let change = Music::library(cx).queue_clear();
            menus::say(texts::message_queue_cleared(), change, cx);
        });
        div()
            .h(px(HEAD))
            .pt(px(10.))
            .pb(px(6.))
            .px(px(SIDE))
            .flex()
            .items_center()
            .justify_between()
            .text_color(theme.colours.text2)
            .child(div().typed(theme.types.queue_head).child(words))
            .child(
                state
                    .listen(div().id("clear").relative().role(Role::Button).aria_label(texts::player_clear_queue()), Some(clear))
                    .typed(theme.types.queue_clear)
                    .text_color(colour)
                    .child(texts::player_clear_queue())
                    .child(state.ring(px(2.), cx)),
            )
            .into_any_element()
    }

    fn row(&self, this: &Entity<Self>, next: &UpNext, row: usize, lifted: bool, window: &mut Window, cx: &mut App) -> AnyElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let index = next.first + row;
        let (entry, track) = (next.queue.entries()[index], next.queue.tracks()[index]);
        let Some(info) = Music::library(cx).row(track) else { return div().into_any_element() };
        let title = SharedString::from(info.title().to_owned());
        let artist = SharedString::from(info.artist_name().to_owned());
        let picture = info.cover();
        let id = |part: &'static str| (part, entry.get() as usize);
        let group = SharedString::from(format!("queue-{}", entry.get()));
        let chosen = row == self.active.min(next.count() - 1);
        let keyboard = window.last_input_was_keyboard();
        let marked = chosen && keyboard && !self.fresh && self.focus.is_focused(window);
        let within = chosen && keyboard && !self.fresh && self.focus.contains_focused(window, cx);
        let on_page = self.place == Place::Page;

        let remove_button = IconButton::new(id("remove"), icons::CLOSE, texts::player_remove_from_queue(&title))
            .size(sizes.icon_button, 16.)
            .stop(chosen)
            .action(move |_, _, cx| {
                // The row below would play.
                cx.stop_propagation();
                remove(entry, track, cx);
            });
        let remove_button =
            div().when(!within, |button| button.opacity(0.).group_hover(group.clone(), |style| style.opacity(1.))).child(remove_button);

        let state = control(id("grip"), window, cx).stop(chosen);
        let (take, step, up, down, tapped) = (this.clone(), this.clone(), this.clone(), this.clone(), self.reorder.clone());
        let grip = div()
            .id(id("grip"))
            .relative()
            .flex_none()
            .w(px(30.))
            .h(px(44.))
            .flex()
            .items_center()
            .justify_center()
            .cursor_grab()
            .role(Role::Button)
            .aria_label(texts::player_move_in_queue(&title))
            .track_focus(&state.focus.clone().tab_index(0).tab_stop(chosen))
            .on_mouse_down(MouseButton::Left, move |event, window, cx| {
                window.prevent_default();
                cx.stop_propagation();
                take.update(cx, |list, cx| list.take(row, event.position, cx));
            })
            .on_mouse_up(MouseButton::Left, move |_, _, cx| tapped.update(cx, |reorder, cx| reorder.tapped(cx)))
            .on_key_down(move |event, _, cx| {
                let down = match event.keystroke.key.as_str() {
                    _ if event.keystroke.modifiers.modified() => return,
                    "down" => true,
                    "up" => false,
                    _ => return,
                };
                step.update(cx, |list, cx| list.key_step(row, down, cx));
            })
            .on_a11y_action(AccessibleAction::Decrement, move |_, _, cx| up.update(cx, |list, cx| list.step(row, false, cx)))
            .on_a11y_action(AccessibleAction::Increment, move |_, _, cx| down.update(cx, |list, cx| list.step(row, true, cx)))
            .child(icon(icons::GRIP, px(20.), colours.text3))
            .child(state.ring(px(8.), cx));

        let ground = colours.fill;
        let ring = colours.text;
        div()
            .id(id("queued"))
            .group(group)
            .relative()
            .size_full()
            .pl(px(SIDE))
            .pr(px(8.))
            .flex()
            .items_center()
            .gap(px(12.))
            .cursor_pointer()
            .role(Role::ListItem)
            .aria_label(texts::player_title_and_artist(&title, &artist))
            .aria_position_in_set(row + 1)
            .aria_size_of_set(next.count())
            .when(marked, |row| row.aria_active_descendant())
            .when(lifted, |row| row.bg(colours.raise).rounded(px(10.)).shadow(shadows(colours.shadow_floating)))
            .when(!lifted && !on_page, |row| row.hover(move |style| style.bg(ground)))
            .on_mouse_down(MouseButton::Left, |_, window, _| window.prevent_default())
            .on_mouse_down(MouseButton::Right, move |event, window, cx| {
                window.prevent_default();
                open_menu(entry, track, Bounds::new(event.position, size(px(0.), px(0.))), window, cx);
            })
            .on_click(move |_, _, cx| go(entry, cx))
            .on_a11y_action(AccessibleAction::Click, move |_, _, cx| go(entry, cx))
            .on_a11y_action(AccessibleAction::ShowContextMenu, move |_, window, cx| {
                open_menu(entry, track, Bounds::new(window.mouse_position(), size(px(0.), px(0.))), window, cx);
            })
            .child(cover(picture, px(sizes.row_queue_cover), sizes.row_queue_cover_radius).plain())
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .child(div().truncate().typed(theme.types.queue_title).text_color(colours.text).child(title))
                    .child(div().truncate().typed(theme.types.queue_detail).text_color(colours.text2).child(artist)),
            )
            .child(div().flex_none().flex().items_center().gap(px(4.)).child(remove_button).child(grip))
            .when(marked, |row| {
                let line = move |bounds: Bounds<Pixels>, (), window: &mut Window, _: &mut App| {
                    let place = Bounds::from_corners(bounds.origin + point(px(12.), px(3.)), bounds.bottom_right() - point(px(6.), px(3.)));
                    window.paint_quad(outline(place, ring, BorderStyle::Solid).border_widths(px(2.)).corner_radii(px(14.)));
                };
                row.child(canvas(|_, _, _| {}, line).absolute().top_0().left_0().size_full())
            })
            .into_any_element()
    }

    fn take(&mut self, row: usize, pointer: Point<Pixels>, cx: &mut Context<Self>) {
        let top = self.scroll.bounds().top() + self.scroll.offset().y + px(Self::top(row, Theme::get(cx).sizes.row_queue));
        self.reorder.update(cx, |reorder, cx| {
            reorder.hold(row, pointer, top, cx);
        });
    }
}

/// Plays an entry of the queue now.
fn go(entry: EntryId, cx: &mut App) {
    let library = Music::library(cx);
    library.queue_go(entry);
    library.set_playing(true);
}

fn remove(entry: EntryId, track: TrackId, cx: &mut App) {
    let title = Music::library(cx).row(track).map(|row| row.title().to_owned()).unwrap_or_default();
    if let Some(change) = Music::library(cx).queue_remove(entry) {
        menus::say(texts::message_removed_from_queue(&title), Some(change), cx);
        Stage::read_again(cx);
    }
}

fn open_menu(entry: EntryId, track: TrackId, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    if let Some(menu) = menus::track_menu(track, Shown::Elsewhere, at, cx) {
        let menu = menu.entry(Entry::new(icons::CLOSE, texts::menu_remove_from_queue(), move |_, cx| remove(entry, track, cx)));
        Overlays::open(menu, at, window, cx);
    }
}

impl Render for QueueList {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        self.fresh &= self.focus.contains_focused(window, cx);
        let next = Stage::up_next(cx);
        if self.shown.as_ref().is_none_or(|shown| !Rc::ptr_eq(shown, &next)) {
            self.shown = Some(next.clone());
            if self.reorder.read(cx).held().is_some() {
                self.reorder.update(cx, |reorder, _| reorder.cancel());
            }
        }
        if next.count() == 0 {
            return div()
                .px(px(SIDE))
                .py(px(24.))
                .typed(theme.types.body)
                .text_color(theme.colours.text2)
                .child(div().mb(px(4.)).typed(theme.types.empty_title).text_color(theme.colours.text).child(texts::player_nothing_up_next()))
                .child(texts::player_nothing_up_next_detail())
                .into_any_element();
        }
        let rows = VirtualRows { count: next.count(), height: theme.sizes.row_queue, top: HEAD };
        let head = Self::head(&next, &theme, window, cx);
        let this = cx.entity();
        let moved: Moved = Rc::new(move |from, to, _, cx| this.update(cx, |list, cx| list.put(from, to, cx)));
        let (scroll, reorder) = (self.scroll.clone(), self.reorder.clone());
        let this = cx.entity();
        let drawn =
            Reorder::draw(&reorder, &rows, &scroll, moved, window, cx, |row, lifted, window, cx| self.row(&this, &next, row, lifted, window, cx));
        div()
            .size_full()
            .relative()
            .child(
                div()
                    .id("queue")
                    .role(Role::List)
                    .key_context(LIST)
                    .aria_label(texts::player_up_next())
                    .track_focus(&self.focus.clone().tab_index(0).tab_stop(true))
                    .on_key_down(cx.listener(Self::key))
                    .on_action(cx.listener(|list, _: &ShowMenu, window, cx| list.show_menu(window, cx)))
                    .size_full()
                    .overflow_y_scroll()
                    .track_scroll(&self.scroll)
                    .child(head)
                    .child(drawn),
            )
            .child(Scrollbar::new("queue-bar", &self.scroll).inset(8., 20.))
            .into_any_element()
    }
}
