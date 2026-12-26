//! What lies on top of the page: one menu and one message.
use super::IconButton;
use super::control::Press;
use super::menu::Menu;
use super::motion::{Glide, ease, settle};
use crate::shared::tokens::durations;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed, shadows};
use gpui::{
    AnyView, App, Bounds, Context, Entity, FocusHandle, Global, KeyDownEvent, MouseButton, Pixels, Render, Role, SharedString, Task, Window, canvas,
    div, prelude::*, px,
};
use std::cell::Cell;
use std::rc::Rc;
use std::time::Duration;

/// The gap between a button and its menu, and between a menu and the edge of the window.
const GAP: Pixels = px(6.);
const EDGE: Pixels = px(12.);

/// The key context of an open menu. GPUI asks key bindings before `on_key_down`, so the bindings of the app must leave it out.
pub const MENU: &str = "Menu";

pub struct Overlays {
    dialog: Option<Shown>,
    menu: Option<Open>,
    message: Option<Message>,
    message_shown: Glide,
}

/// A window in the window, with a title and a button that closes it. Everything behind it waits.
pub struct Dialog {
    title: SharedString,
    content: AnyView,
    width: Option<f32>,
    fills: bool,
}

impl Dialog {
    pub fn new(title: impl Into<SharedString>, content: impl Into<AnyView>) -> Self {
        Self { title: title.into(), content: content.into(), width: None, fills: false }
    }
    pub fn width(mut self, width: f32) -> Self {
        self.width = Some(width);
        self
    }
    /// Always as high as a dialog can be, whatever is in it. The content gets the whole height and scrolls a part of itself, so that a field above
    /// it and buttons below it stay where they are.
    pub fn fills(mut self) -> Self {
        self.fills = true;
        self
    }
}

struct Shown {
    dialog: Dialog,
    focus: FocusHandle,
    before: Option<FocusHandle>,
    shown: Glide,
}

struct Open {
    menu: Menu,
    at: Bounds<Pixels>,
    marked: Option<usize>,
    focus: FocusHandle,
    /// What had the focus before, to give it back.
    before: Option<FocusHandle>,
    shown: Glide,
    /// Measured in the first frame, to find out where the menu fits.
    height: Rc<Cell<Option<Pixels>>>,
}

struct Message {
    text: SharedString,
    undo: Option<Press>,
    _gone: Task<()>,
}

struct Handle(Entity<Overlays>);
impl Global for Handle {}

impl Overlays {
    pub fn init(cx: &mut App) -> Entity<Overlays> {
        let overlays = cx.new(|_| Overlays { dialog: None, menu: None, message: None, message_shown: Glide::new(0.) });
        cx.set_global(Handle(overlays.clone()));
        overlays
    }

    pub fn entity(cx: &App) -> Entity<Overlays> {
        cx.global::<Handle>().0.clone()
    }

    /// Opens a menu next to `at`: below it, or above it when there is more room. A second click on the same button closes it.
    pub fn open(menu: Menu, at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
        let keyboard = window.last_input_was_keyboard();
        let overlays = cx.global::<Handle>().0.clone();
        overlays.update(cx, |overlays, cx| {
            let focus = cx.focus_handle();
            let before = overlays.menu.take().and_then(|open| open.before).or_else(|| window.focused(cx));
            window.focus(&focus, cx);
            let mut shown = Glide::new(0.);
            shown.go(1., durations::MENU, settle, cx);
            overlays.menu = Some(Open { menu, at, marked: keyboard.then_some(0), focus, before, shown, height: Rc::default() });
            cx.notify();
        });
    }

    /// Closes the menu. True when one was open.
    pub fn close(window: &mut Window, cx: &mut App) -> bool {
        let overlays = cx.global::<Handle>().0.clone();
        overlays.update(cx, |overlays, cx| {
            let Some(open) = overlays.menu.take() else { return false };
            match open.before {
                Some(before) => window.focus(&before, cx),
                None => window.blur(cx),
            }
            cx.notify();
            true
        })
    }

    /// Opens a dialog. A field in it can take the focus after this.
    pub fn show(dialog: Dialog, window: &mut Window, cx: &mut App) {
        cx.global::<Handle>().0.clone().update(cx, |overlays, cx| {
            let focus = cx.focus_handle();
            let before = overlays.dialog.take().and_then(|dialog| dialog.before).or_else(|| window.focused(cx));
            window.focus(&focus, cx);
            let mut shown = Glide::new(0.);
            shown.go(1., durations::DIALOG, settle, cx);
            overlays.dialog = Some(Shown { dialog, focus, before, shown });
            cx.notify();
        });
    }

    /// Moves the keyboard focus to the next control, or to the one before. It does not leave an open dialog.
    pub fn step(forward: bool, window: &mut Window, cx: &mut App) {
        let dialog = cx.global::<Handle>().0.read(cx).dialog.as_ref().map(|dialog| dialog.focus.clone());
        let step = |window: &mut Window, cx: &mut App| if forward { window.focus_next(cx) } else { window.focus_prev(cx) };
        step(window, cx);
        let Some(dialog) = dialog else { return };
        // The order goes around, so it comes back into the dialog. The number only ends the search when it holds no control.
        for _ in 0..500 {
            if dialog.contains_focused(window, cx) {
                return;
            }
            step(window, cx);
        }
        window.focus(&dialog, cx);
    }

    /// Closes the dialog. True when one was open.
    pub fn dismiss(window: &mut Window, cx: &mut App) -> bool {
        cx.global::<Handle>().0.clone().update(cx, |overlays, cx| {
            let Some(dialog) = overlays.dialog.take() else { return false };
            match dialog.before {
                Some(before) => window.focus(&before, cx),
                None => window.blur(cx),
            }
            cx.notify();
            true
        })
    }

    /// Shows a short message, with "Undo" when there is something to take back.
    pub fn say(text: impl Into<SharedString>, undo: Option<Press>, cx: &mut App) {
        let text = text.into();
        cx.global::<Handle>().0.clone().update(cx, |overlays, cx| {
            let time = if undo.is_some() { durations::TOAST_LONG } else { durations::TOAST_SHORT };
            let gone = cx.spawn(async move |this, cx| {
                cx.background_executor().timer(Duration::from_millis(time)).await;
                let _ = this.update(cx, Self::hide);
            });
            overlays.message = Some(Message { text, undo, _gone: gone });
            overlays.message_shown.go(1., durations::TOAST_IN, settle, cx);
            cx.notify();
        });
    }

    fn hide(&mut self, cx: &mut Context<Self>) {
        self.message_shown.go(0., durations::TOAST_FADE, ease, cx);
        cx.notify();
    }

    fn key(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let Some(open) = &mut self.menu else { return };
        let count = open.menu.entries().len();
        let to = |marked: usize| Some(marked % count.max(1));
        match event.keystroke.key.as_str() {
            "down" | "right" => open.marked = to(open.marked.map_or(0, |marked| marked + 1)),
            "up" | "left" => open.marked = to(open.marked.map_or(count.saturating_sub(1), |marked| marked + count - 1)),
            "home" => open.marked = Some(0),
            "end" => open.marked = count.checked_sub(1),
            "tab" => {
                let step = if event.keystroke.modifiers.shift { count - 1 } else { 1 };
                open.marked = to(open.marked.map_or(0, |marked| marked + step));
            }
            "enter" | "space" => {
                let choose = open.marked.and_then(|marked| open.menu.entries().get(marked).map(|entry| entry.choose.clone()));
                if let Some(choose) = choose {
                    let window_handle = window.window_handle();
                    cx.defer(move |cx| {
                        let _ = window_handle.update(cx, |_, window, cx| {
                            Self::close(window, cx);
                            choose(window, cx);
                        });
                    });
                }
            }
            "escape" => {
                let window_handle = window.window_handle();
                cx.defer(move |cx| {
                    let _ = window_handle.update(cx, |_, window, cx| Self::close(window, cx));
                });
            }
            _ => {}
        }
        // No key reaches the page while a menu is open.
        cx.stop_propagation();
        cx.notify();
    }

    fn draw_menu(open: &Open, this: &Entity<Self>, theme: &Theme, window: &mut Window) -> impl IntoElement {
        let view = window.viewport_size();
        let shown = open.shown.draw(window);
        let height = open.height.get();
        let below = open.at.bottom() + GAP;
        let above = open.at.top() - GAP;
        let left = open.at.left().min(view.width - px(open.menu.width) - EDGE).max(EDGE);
        let top = match height {
            Some(height) if below + height > view.height - EDGE && above > view.height - below => (above - height).max(EDGE),
            Some(height) => below.min(view.height - EDGE - height).max(EDGE),
            None => below,
        };
        let measured = open.height.clone();
        let marks = this.clone();
        let mark = move |marked: Option<usize>, cx: &mut App| {
            marks.update(cx, |overlays, cx| {
                if let Some(open) = &mut overlays.menu {
                    open.marked = marked;
                    cx.notify();
                }
            });
        };
        let parts = open.menu.draw(open.marked, theme, mark, |window, cx| {
            Self::close(window, cx);
        });
        let keys = this.clone();
        div()
            .id("menu")
            .key_context(MENU)
            .role(Role::Menu)
            .aria_label(open.menu.label.clone())
            .track_focus(&open.focus)
            .on_key_down(move |event, window, cx| keys.update(cx, |overlays, cx| overlays.key(event, window, cx)))
            .occlude()
            .on_mouse_down_out(|_, window, cx| {
                Self::close(window, cx);
            })
            .absolute()
            .left(left)
            .top(top)
            .w(px(open.menu.width))
            .max_h(view.height - EDGE * 2.)
            .overflow_y_scroll()
            .p(px(theme.sizes.menu_padding))
            .rounded(px(theme.sizes.menu_radius))
            .bg(theme.colours.sheet)
            .shadow(shadows(theme.colours.shadow_menu))
            .text_color(theme.colours.text)
            // Nothing is seen of the frame that measures the height.
            .opacity(if height.is_some() { shown } else { 0. })
            .child(
                canvas(
                    move |bounds, window, _| {
                        let height = bounds.size.height;
                        if measured.replace(Some(height)) != Some(height) {
                            window.request_animation_frame();
                        }
                    },
                    |_, (), _, _| {},
                )
                .absolute()
                .top_0()
                .left_0()
                .size_full(),
            )
            .children(parts)
    }

    fn draw_dialog(open: &Shown, theme: &Theme, window: &mut Window) -> impl IntoElement {
        let sizes = theme.sizes;
        let dialog = &open.dialog;
        let shown = open.shown.draw(window);
        let view = window.viewport_size();
        let width = px(dialog.width.unwrap_or(sizes.dialog_width)).min(view.width - px(48.));
        let height = px(sizes.dialog_height_most).min(view.height - px(80.));
        let head = div()
            .flex_none()
            .flex()
            .items_center()
            .justify_between()
            .mt(px(-4.))
            .mr(px(-6.))
            .mb(px(14.))
            .child(div().typed(theme.types.dialog_title).child(dialog.title.clone()))
            .child(IconButton::new("dialog-close", icons::CLOSE, texts::dialog_close()).action(|_, window, cx| {
                Self::dismiss(window, cx);
            }));
        let card = div()
            .id("dialog")
            .role(Role::Dialog)
            .aria_label(dialog.title.clone())
            .track_focus(&open.focus)
            .occlude()
            .on_mouse_down_out(|_, window, cx| {
                Self::dismiss(window, cx);
            })
            .w(width)
            .max_h(height)
            .when(dialog.fills, |card| card.h(height))
            .p(px(sizes.dialog_padding))
            .rounded(px(sizes.dialog_radius))
            .bg(theme.colours.sheet)
            .shadow(shadows(theme.colours.shadow_menu))
            .text_color(theme.colours.text)
            .flex()
            .flex_col()
            .child(head)
            .child(if dialog.fills {
                div().flex_1().min_h_0().child(dialog.content.clone()).into_any_element()
            } else {
                div().id("dialog-content").flex_1().min_h_0().overflow_y_scroll().child(dialog.content.clone()).into_any_element()
            });
        div().absolute().inset_0().occlude().bg(theme.colours.scrim_dialog).opacity(shown).flex().items_center().justify_center().child(card)
    }

    fn draw_message(message: &Message, shown: f32, rise: f32, theme: &Theme) -> impl IntoElement {
        let undo = message.undo.clone().map(|undo| {
            div()
                .id("undo")
                .role(Role::Button)
                .aria_label(texts::message_undo())
                .cursor_pointer()
                .typed(theme.types.toast_action)
                .on_mouse_down(MouseButton::Left, |_, window, _| window.prevent_default())
                .on_click(move |_, window, cx| {
                    cx.global::<Handle>().0.clone().update(cx, |overlays, cx| overlays.hide(cx));
                    undo(window, cx);
                })
                .child(texts::message_undo())
        });
        div().absolute().left_0().right_0().bottom(px(theme.sizes.toast_bottom - 16. * (1. - rise))).flex().justify_center().opacity(shown).child(
            div()
                .id("message")
                .role(Role::Status)
                .aria_label(message.text.clone())
                .occlude()
                .h(px(theme.sizes.toast))
                .max_w(gpui::relative(0.8))
                .px(px(theme.sizes.toast_padding))
                .rounded(px(theme.sizes.toast_radius))
                .bg(theme.colours.text)
                .text_color(theme.colours.page)
                .flex()
                .items_center()
                .gap(px(16.))
                .typed(theme.types.toast)
                .child(div().min_w_0().truncate().child(message.text.clone()))
                .children(undo),
        )
    }
}

impl Render for Overlays {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let this = cx.entity();
        let shown = self.message_shown.draw(window);
        if shown == 0. && self.message_shown.target() == 0. {
            self.message = None;
        }
        // It comes up from below, but goes away in its place.
        let rise = if self.message_shown.target() == 0. { 1. } else { shown };
        div()
            .size_full()
            .children(self.dialog.as_ref().map(|dialog| Self::draw_dialog(dialog, &theme, window)))
            .children(self.message.as_ref().map(|message| Self::draw_message(message, shown.min(1.), rise, &theme)))
            .children(self.menu.as_ref().map(|open| Self::draw_menu(open, &this, &theme, window)))
    }
}
