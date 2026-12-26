//! The frame of the app: the backdrop, the sidebar, the page, the player bar and what lies on top.
mod backdrop;
mod player_bar;
mod sidebar;
mod volume;

use crate::music::Music;
use crate::pages;
use crate::router::{Route, Router};
use crate::search::Search;
use crate::shared::tokens::effects;
use crate::theme::{Accent, Theme};
use crate::ui::{ARROWS, FIELD, GRID, LIST, MENU, Overlays};
use backdrop::Backdrop;
use gpui::{
    App, Context, Entity, FocusHandle, IntoElement, KeyBinding, Render, Rgba, Role, StyleRefinement, Window, actions, canvas, div, prelude::*, px,
    rgb,
};
use player_bar::PlayerBar;
use sidebar::Sidebar;
use sotto::{CoverId, Event, Look};
use std::task::Poll;

/// How far an arrow key moves within a track, in seconds.
pub const SKIP: f64 = 10.;

actions!(
    sotto,
    [
        Toggle,
        Next,
        Previous,
        Forward,
        Backward,
        FocusNext,
        FocusPrevious,
        PageBack,
        PageForward,
        Find,
        Escape,
        Quit,
        Undo,
        ScrollUp,
        ScrollDown,
        ScrollToTop,
        ScrollToEnd
    ]
);

const KEYS: &str = "Sotto";

pub fn bind_keys(cx: &mut App) {
    cx.bind_keys(bindings());
}

fn bindings() -> [KeyBinding; 18] {
    // An open menu has all keys for itself.
    let no_menu = format!("{KEYS} && !{MENU}");
    let here = Some(no_menu.as_str());
    // These belong to a text field while the user writes in it.
    let not_writing = format!("{no_menu} && !{FIELD}");
    let free = Some(not_writing.as_str());
    // In a grid the arrows go from tile to tile, and a letter leads to the names that begin with it.
    let not_in_grid = format!("{not_writing} && !{GRID}");
    let no_grid = Some(not_in_grid.as_str());
    let no_arrows = format!("{not_in_grid} && !{ARROWS}");
    let skip = Some(no_arrows.as_str());
    // Lists move the keyboard with these, and then the page follows it.
    let not_in_list = format!("{not_in_grid} && !{LIST}");
    let no_list = Some(not_in_list.as_str());
    let mac = cfg!(target_os = "macos");
    [
        KeyBinding::new("space", Toggle, free),
        KeyBinding::new("n", Next, no_grid),
        KeyBinding::new("p", Previous, no_grid),
        KeyBinding::new("right", Forward, skip),
        KeyBinding::new("left", Backward, skip),
        KeyBinding::new("/", Find, free),
        KeyBinding::new(if mac { "cmd-k" } else { "ctrl-k" }, Find, here),
        KeyBinding::new("tab", FocusNext, here),
        KeyBinding::new("shift-tab", FocusPrevious, here),
        KeyBinding::new(if mac { "cmd-[" } else { "alt-left" }, PageBack, here),
        KeyBinding::new(if mac { "cmd-]" } else { "alt-right" }, PageForward, here),
        KeyBinding::new("escape", Escape, here),
        KeyBinding::new(if mac { "cmd-z" } else { "ctrl-z" }, Undo, free),
        KeyBinding::new("pageup", ScrollUp, no_list),
        KeyBinding::new("pagedown", ScrollDown, no_list),
        KeyBinding::new("home", ScrollToTop, no_list),
        KeyBinding::new("end", ScrollToEnd, no_list),
        KeyBinding::new(if mac { "cmd-q" } else { "ctrl-q" }, Quit, None),
    ]
}

pub struct Shell {
    focus: FocusHandle,
    router: Entity<Router>,
    backdrop: Entity<Backdrop>,
    sidebar: Entity<Sidebar>,
    player: Entity<PlayerBar>,
    overlays: Entity<Overlays>,
    /// The cover and theme whose light is shown, or asked for, and whether it is that of the page.
    lit: Option<(Option<CoverId>, bool, bool)>,
}

impl Shell {
    pub fn new(route: Route, window: &mut Window, cx: &mut Context<Self>) -> Self {
        Theme::fit(window.viewport_size().width, px(0.), cx);
        let router = Router::init(route, window, cx);
        let focus = cx.focus_handle();
        window.focus(&focus, cx);
        cx.subscribe_in(&Music::entity(cx), window, |this, _, event, window, cx| match event {
            Event::Track(_) | Event::Source | Event::Library => this.light(window, cx),
            Event::Picture(cover) if this.lit.is_none() || cover.is_none() => this.light(window, cx),
            Event::Picture(_) => {}
            Event::Covers(_) => {
                this.lit = None;
                this.light(window, cx);
            }
            _ => {}
        })
        .detach();
        cx.observe_in(&router, window, |this, _, window, cx| {
            this.light(window, cx);
            cx.notify();
        })
        .detach();
        cx.observe_window_bounds(window, |this, window, cx| {
            Theme::fit(window.viewport_size().width, px(0.), cx);
            this.backdrop.update(cx, |backdrop, cx| backdrop.fit(window, cx));
        })
        .detach();
        cx.observe_window_appearance(window, |this, window, cx| {
            if Theme::follow(window.appearance(), cx) {
                this.light(window, cx);
            }
        })
        .detach();
        let mut shell = Self {
            focus,
            router,
            backdrop: cx.new(|_| Backdrop::new(window)),
            sidebar: cx.new(|cx| Sidebar::new(window, cx)),
            player: cx.new(|cx| PlayerBar::new(window, cx)),
            overlays: Overlays::entity(cx),
            lit: None,
        };
        shell.light(window, cx);
        shell
    }

    /// Takes the colours and the light of the page's cover. Pages without one take those of the track that plays.
    fn light(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let own = pages::cover_of(Router::route(cx), cx);
        let cover = own.or_else(|| Music::playing(cx).and_then(|playing| playing.cover));
        let light = Theme::get(cx).light;
        if self.lit == Some((cover, light, own.is_some())) {
            return;
        }
        // Until the answer is there, the light stays as it is. The event for the picture asks again.
        self.lit = None;
        if let Poll::Ready(Ok(look)) = Music::library(cx).look(cover, light) {
            self.lit = Some((cover, light, own.is_some()));
            Theme::tint(accent(&look), cx);
            let theme = Theme::get(cx);
            // The light of a page about one cover is strong. On pages with many covers it stays behind them.
            let strength = match (own.is_some(), light) {
                (true, _) => 1.,
                (false, false) => effects::BACKDROP_LIBRARY_OPACITY_DARK,
                (false, true) => effects::BACKDROP_LIBRARY_OPACITY_LIGHT,
            };
            self.backdrop.update(cx, |backdrop, cx| backdrop.show(&look, strength, &theme, window, cx));
        }
    }
}

fn accent(look: &Look) -> Accent {
    let colour = |value: u32| -> Rgba { rgb(value) };
    Accent { fill: colour(look.fill()), line: colour(look.line()), text: colour(look.text()), on_fill: colour(look.on_fill()) }
}

impl Render for Shell {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        Music::covers(cx).next_frame(cx);
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let full = || StyleRefinement::default().size_full();
        let layer = || StyleRefinement::default().absolute().top_0().left_0().size_full();
        let router = self.router.read(cx);
        let bar = StyleRefinement::default()
            .absolute()
            .left(px(sizes.bar_margin))
            .right(px(sizes.bar_margin))
            .bottom(px(sizes.bar_bottom))
            .h(px(sizes.bar));
        div()
            .id("sotto")
            .role(Role::Application)
            .key_context(KEYS)
            .track_focus(&self.focus)
            .on_action(|_: &Toggle, _, cx| Music::toggle(cx))
            .on_action(|_: &Next, _, cx| Music::library(cx).next())
            .on_action(|_: &Previous, _, cx| Music::library(cx).previous())
            .on_action(|_: &Forward, _, cx| Music::skip(SKIP, cx))
            .on_action(|_: &Backward, _, cx| Music::skip(-SKIP, cx))
            .on_action(|_: &FocusNext, window, cx| Overlays::step(true, window, cx))
            .on_action(|_: &FocusPrevious, window, cx| Overlays::step(false, window, cx))
            .on_action(|_: &PageBack, window, cx| Router::step(-1, window, cx))
            .on_action(|_: &PageForward, window, cx| Router::step(1, window, cx))
            .on_action(|_: &ScrollUp, _, cx| Router::scroll(-1., cx))
            .on_action(|_: &ScrollDown, _, cx| Router::scroll(1., cx))
            .on_action(|_: &ScrollToTop, _, cx| Router::scroll(f32::MIN, cx))
            .on_action(|_: &ScrollToEnd, _, cx| Router::scroll(f32::MAX, cx))
            .on_action(|_: &Find, window, cx| Search::show(window, cx))
            .on_action(|_: &Undo, window, cx| {
                Overlays::undo(window, cx);
            })
            .on_action(cx.listener(|this, _: &Escape, window, cx| {
                if !Overlays::dismiss(window, cx) && !Router::escape(window, cx) {
                    window.focus(&this.focus, cx);
                }
            }))
            .on_action(|_: &Quit, window, _| window.remove_window())
            // The side buttons of a mouse.
            .on_mouse_down(gpui::MouseButton::Navigate(gpui::NavigationDirection::Back), |_, window, cx| Router::step(-1, window, cx))
            .on_mouse_down(gpui::MouseButton::Navigate(gpui::NavigationDirection::Forward), |_, window, cx| Router::step(1, window, cx))
            .size_full()
            .relative()
            .text_color(theme.colours.text)
            .child(canvas(|_, _, _| {}, |_, (), window, cx| Music::covers(cx).send(window)).absolute())
            .child(div().absolute().inset_0().bg(theme.colours.page).child(self.backdrop.clone().cached(layer())))
            // The Tab key goes through the sidebar, the page and the player bar, one after the other.
            .child(
                div()
                    .size_full()
                    .flex()
                    .child(div().tab_group().tab_index(0).flex_none().w(px(sizes.sidebar)).h_full().child(self.sidebar.clone().cached(full())))
                    .child(
                        div()
                            .relative()
                            .flex_1()
                            .min_w_0()
                            .h_full()
                            .child(
                                div()
                                    .tab_group()
                                    .tab_index(1)
                                    .size_full()
                                    .child(div().size_full().track_focus(router.focus()).child(router.page().cached(full()))),
                            )
                            .child(div().tab_group().tab_index(2).child(self.player.clone().cached(bar))),
                    ),
            )
            .child(div().tab_group().tab_index(3).absolute().top_0().left_0().size_full().child(self.overlays.clone()))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::KeyContext;

    /// How many keys work with these elements around the focus.
    fn keys(around: &[&str]) -> usize {
        let around: Vec<KeyContext> = around.iter().map(|name| KeyContext::parse(name).unwrap()).collect();
        bindings().iter().filter(|binding| binding.predicate().is_none_or(|predicate| predicate.depth_of(&around).is_some())).count()
    }

    #[test]
    fn menus_and_fields_keep_their_keys() {
        assert_eq!(keys(&[KEYS]), 18);
        assert_eq!(keys(&[KEYS, MENU]), 1, "only quitting");
        assert_eq!(keys(&[KEYS, FIELD]), 7, "none that writes");
        assert_eq!(keys(&[KEYS, ARROWS]), 16, "all but the two that move within the track");
        assert_eq!(keys(&[KEYS, LIST]), 14, "a list moves by itself");
        assert_eq!(keys(&[KEYS, GRID]), 10, "a grid takes the arrows and the letters");
    }
}
