//! The frame of the app: the backdrop, the sidebar, the page, the player bar and what lies on top.
mod backdrop;
mod bar_parts;
mod folder_drop;
mod player_bar;
mod sidebar;

pub use backdrop::{Backdrop, Fall};

use crate::music::Music;
use crate::pages;
use crate::playing::{NowPlaying, Panel, SKIP, Side, Stage, floats};
use crate::router::{Route, Router};
use crate::search::Search;
use crate::shared::tokens::{durations, effects};
use crate::sources;
use crate::system;
use crate::theme::{Accent, Theme};
use crate::ui::motion::{Glide, settle};
use crate::ui::{ARROWS, DIALOG, FIELD, GRID, LIST, MENU, Overlays, ShowMenu};
use crate::window_place;
use gpui::{
    App, Context, Entity, FocusHandle, IntoElement, KeyBinding, Render, Role, StyleRefinement, Task, Window, actions, canvas, div, prelude::*, px,
};
use player_bar::PlayerBar;
use sidebar::Sidebar;
use sotto::{CoverId, Event, Source};
use std::task::Poll;
use std::time::{Duration, Instant};

actions!(
    sotto,
    [
        Toggle,
        Next,
        Previous,
        Forward,
        Backward,
        UpNext,
        Lyrics,
        Playing,
        Undo,
        FocusNext,
        FocusPrevious,
        PageBack,
        PageForward,
        ScrollUp,
        ScrollDown,
        ScrollToTop,
        ScrollToEnd,
        Find,
        Escape,
        Quit
    ]
);

/// The least time between two looks for changes when the window comes to the front.
const LOOK_AGAIN: Duration = Duration::from_secs(60);

/// A window that keeps its size for this long stays like this.
const RESTS: Duration = Duration::from_millis(800);

pub const KEYS: &str = "Sotto";

pub fn bind_keys(cx: &mut App) {
    cx.bind_keys(bindings());
}

fn bindings() -> [KeyBinding; 23] {
    // An open menu has all keys for itself.
    let no_menu = format!("{KEYS} && !{MENU}");
    let here = Some(no_menu.as_str());
    // What is behind a dialog does not listen.
    let no_dialog = format!("{no_menu} && !{DIALOG}");
    let open = Some(no_dialog.as_str());
    // These belong to a text field while the user writes in it.
    let not_writing = format!("{no_dialog} && !{FIELD}");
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
        KeyBinding::new("q", UpNext, no_grid),
        KeyBinding::new("l", Lyrics, no_grid),
        KeyBinding::new("f", Playing, no_grid),
        KeyBinding::new(if mac { "cmd-z" } else { "ctrl-z" }, Undo, free),
        KeyBinding::new("/", Find, free),
        KeyBinding::new(if mac { "cmd-k" } else { "ctrl-k" }, Find, open),
        KeyBinding::new("menu", ShowMenu, open),
        KeyBinding::new("shift-f10", ShowMenu, open),
        KeyBinding::new("tab", FocusNext, here),
        KeyBinding::new("shift-tab", FocusPrevious, here),
        KeyBinding::new(if mac { "cmd-[" } else { "alt-left" }, PageBack, open),
        KeyBinding::new(if mac { "cmd-]" } else { "alt-right" }, PageForward, open),
        KeyBinding::new("escape", Escape, here),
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
    panel: Entity<Panel>,
    /// How far the panel is open, from 0 to 1.
    opened: Glide,
    now: Entity<NowPlaying>,
    /// What had the focus before "Now playing" was opened.
    before: Option<FocusHandle>,
    overlays: Entity<Overlays>,
    /// The first start, until there is a source.
    welcome: Option<Entity<pages::Welcome>>,
    /// The cover and theme whose light is shown, or asked for, and whether it is that of the page.
    lit: Option<(Option<CoverId>, bool, bool)>,
    /// When the window came to the front and its music was looked through.
    scanned: Instant,
    /// Waits until the window has kept its size for a while.
    placed: Task<()>,
}

impl Shell {
    pub fn new(route: Route, window: &mut Window, cx: &mut Context<Self>) -> Self {
        Theme::fit(window.viewport_size().width, px(0.), cx);
        // Tests ask nobody: they would reach the desktop of whoever runs them, and its answer comes from another thread.
        if !cfg!(test) {
            system::follow(window, cx);
        }
        Stage::init(cx);
        let router = Router::init(route, window, cx);
        let focus = cx.focus_handle();
        window.focus(&focus, cx);
        // What had the focus is no longer there, such as a row that was removed. Without this no key would work any more.
        cx.on_focus_lost(window, |this, window, cx| {
            let next = window.focus_lost_restore_target(cx).unwrap_or_else(|| this.focus.clone());
            window.focus(&next, cx);
        })
        .detach();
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
        cx.subscribe_in(&Music::entity(cx), window, |this, _, event, window, cx| {
            // Home opens at once when there is a source, while its music is still being read.
            if matches!(event, Event::Source | Event::Scan) && this.welcome.is_some() != sources::is_new(cx) {
                this.welcome = sources::is_new(cx).then(|| cx.new(|_| pages::Welcome::default()));
                Router::go(Route::Home, window, cx);
                cx.notify();
            }
        })
        .detach();
        cx.observe_in(&router, window, |this, _, window, cx| {
            // A link of "Now playing" leads to a page below it.
            Stage::close_page(cx);
            this.light(window, cx);
            cx.notify();
        })
        .detach();
        cx.observe_in(&Stage::entity(cx), window, |this, _, window, cx| this.staged(window, cx)).detach();
        cx.observe_window_bounds(window, |this, window, cx| {
            this.fit(window, cx);
            this.backdrop.update(cx, |backdrop, cx| backdrop.fit(window, cx));
            this.now.update(cx, |now, cx| now.fit(window, cx));
            this.placed = Self::rest(window, cx);
        })
        .detach();
        cx.observe_global_in::<crate::theme::Active>(window, |this, window, cx| this.light(window, cx)).detach();
        // The user may have come back from copying music.
        cx.observe_window_activation(window, |this, window, cx| {
            if window.is_window_active() && this.scanned.elapsed() > LOOK_AGAIN && Music::library(cx).source().source != Source::NONE {
                this.scanned = Instant::now();
                let _ = Music::library(cx).scan(false);
            }
        })
        .detach();
        cx.observe_window_appearance(window, |this, window, cx| {
            if Theme::follow(window.appearance(), cx) {
                this.light(window, cx);
                this.now.update(cx, |now, cx| now.light(true, window, cx));
            }
        })
        .detach();
        let mut shell = Self {
            focus,
            router,
            backdrop: cx.new(|_| Backdrop::new(Fall::Down, window)),
            sidebar: cx.new(|cx| Sidebar::new(window, cx)),
            player: cx.new(|cx| PlayerBar::new(window, cx)),
            panel: cx.new(|cx| Panel::new(window, cx)),
            opened: Glide::new(0.),
            now: cx.new(|cx| NowPlaying::new(window, cx)),
            before: None,
            overlays: Overlays::entity(cx),
            welcome: sources::is_new(cx).then(|| cx.new(|_| pages::Welcome::default())),
            lit: None,
            scanned: Instant::now(),
            placed: Self::rest(window, cx),
        };
        shell.light(window, cx);
        shell
    }

    /// Remembers the size of the window once the user, or the system, is done with it.
    fn rest(window: &Window, cx: &mut Context<Self>) -> Task<()> {
        cx.spawn_in(window, async move |_, cx| {
            cx.background_executor().timer(RESTS).await;
            let _ = cx.update(|window, cx| {
                if window_place::scale(window) != window.scale_factor() {
                    window.refresh();
                }
                window_place::settled();
                window_place::keep(window, cx);
            });
        })
    }

    /// The panel or "Now playing" was opened or closed.
    fn staged(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.opened.go(if Stage::panel(cx).is_some() { 1. } else { 0. }, durations::PANEL, settle, cx);
        let now = self.now.read(cx).focus().clone();
        match (Stage::page(cx), now.contains_focused(window, cx)) {
            (true, false) if self.before.is_none() => {
                self.before = window.focused(cx);
                window.focus(&now, cx);
            }
            (false, _) => {
                if let Some(before) = self.before.take() {
                    window.focus(&before, cx);
                }
            }
            _ => {}
        }
        cx.notify();
    }

    /// A key opens the queue or the lyrics, or closes them. The arrow keys work in the list at once.
    fn turn(&mut self, side: Side, window: &mut Window, cx: &mut Context<Self>) {
        Stage::turn(side, cx);
        if Stage::page(cx) {
            self.now.update(cx, |now, cx| now.enter(window, cx));
        } else if Stage::panel(cx).is_some() {
            self.panel.update(cx, |panel, cx| panel.enter(window, cx));
        } else {
            window.focus(&self.focus, cx);
        }
    }

    /// Gives the page the width that the panel leaves.
    fn fit(&mut self, window: &Window, cx: &mut Context<Self>) {
        let width = window.viewport_size().width;
        let sizes = Theme::get(cx).sizes;
        let takes = if floats(width, sizes) { 0. } else { sizes.panel_space * self.opened.now() };
        Theme::fit(width, px(takes), cx);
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
            Theme::tint(Accent::from(&*look), cx);
            let theme = Theme::get(cx);
            // The light of a page about one cover is strong. On pages with many covers it stays behind them.
            let strength = match (own.is_some(), light) {
                (true, _) => 1.,
                (false, false) => effects::BACKDROP_LIBRARY_OPACITY_DARK,
                (false, true) => effects::BACKDROP_LIBRARY_OPACITY_LIGHT,
            };
            self.backdrop.update(cx, |backdrop, cx| backdrop.show(&look, strength, true, &theme, window, cx));
        }
    }
}

/// The side buttons of a mouse, which do nothing behind a dialog.
fn turn_page(step: isize, window: &mut Window, cx: &mut App) {
    if !Overlays::has_dialog(cx) {
        Router::step(step, window, cx);
    }
}

/// Moves the page, unless it is covered.
fn scroll(by: f32, cx: &mut App) {
    if !Stage::page(cx) {
        Router::scroll(by, cx);
    }
}

impl Render for Shell {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let covers = Music::covers(cx);
        covers.next_frame(cx);
        let opened = self.opened.draw(window);
        // While the panel moves, the page has another width in every frame.
        if covers.holding.replace(!self.opened.resting()) && self.opened.resting() {
            cx.refresh_windows();
        }
        self.fit(window, cx);
        let risen = self.now.read(cx).risen(window);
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
        // Over the page it leaves the player bar free.
        let below = if floats(window.viewport_size().width, sizes) { sizes.bar + 2. * sizes.bar_bottom } else { sizes.panel_margin };
        let panel = self.panel.clone().cached(
            StyleRefinement::default()
                .absolute()
                .left(window.viewport_size().width - px(sizes.panel_space * opened))
                .top(px(sizes.panel_margin))
                .bottom(px(below))
                .w(px(sizes.panel)),
        );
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
            .on_action(cx.listener(|this, _: &UpNext, window, cx| this.turn(Side::Queue, window, cx)))
            .on_action(cx.listener(|this, _: &Lyrics, window, cx| this.turn(Side::Lyrics, window, cx)))
            .on_action(|_: &Playing, _, cx| {
                if !Stage::close_page(cx) {
                    Stage::open_page(cx);
                }
            })
            .on_action(|_: &Undo, window, cx| {
                Overlays::undo(window, cx);
            })
            .on_action(|_: &FocusNext, window, cx| Overlays::step(true, window, cx))
            .on_action(|_: &FocusPrevious, window, cx| Overlays::step(false, window, cx))
            .on_action(|_: &PageBack, window, cx| Router::step(-1, window, cx))
            .on_action(|_: &PageForward, window, cx| Router::step(1, window, cx))
            .on_action(|_: &ScrollUp, _, cx| scroll(-1., cx))
            .on_action(|_: &ScrollDown, _, cx| scroll(1., cx))
            .on_action(|_: &ScrollToTop, _, cx| scroll(f32::MIN, cx))
            .on_action(|_: &ScrollToEnd, _, cx| scroll(f32::MAX, cx))
            .on_action(|_: &Find, window, cx| {
                Stage::close_page(cx);
                Search::show(window, cx);
            })
            .on_action(cx.listener(|this, _: &Escape, window, cx| {
                if !Overlays::dismiss(window, cx) && !Stage::close_page(cx) && !Router::escape(window, cx) {
                    window.focus(&this.focus, cx);
                }
            }))
            .on_action(|_: &Quit, window, _| window.remove_window())
            .group(folder_drop::WINDOW)
            .on_drop(folder_drop::add)
            // The side buttons of a mouse.
            .on_mouse_down(gpui::MouseButton::Navigate(gpui::NavigationDirection::Back), |_, window, cx| turn_page(-1, window, cx))
            .on_mouse_down(gpui::MouseButton::Navigate(gpui::NavigationDirection::Forward), |_, window, cx| turn_page(1, window, cx))
            .size_full()
            .relative()
            .text_color(theme.colours.text)
            .child(canvas(|_, _, _| {}, |_, (), window, cx| Music::covers(cx).send(window)).absolute())
            // Nothing of this can be seen or reached while "Now playing" covers it. The Tab key goes through the parts in the order of their numbers.
            .when(risen < 1., |shell| {
                shell
                    .child(div().absolute().inset_0().bg(theme.colours.page).child(self.backdrop.clone().cached(layer())))
                    .children(self.welcome.clone().map(|welcome| div().size_full().child(welcome)))
            })
            .when(risen < 1. && self.welcome.is_none(), |shell| {
                shell
                    .child(
                        div()
                            .size_full()
                            .flex()
                            .child(
                                div().tab_group().tab_index(0).flex_none().w(px(sizes.sidebar)).h_full().child(self.sidebar.clone().cached(full())),
                            )
                            .child(
                                div()
                                    .relative()
                                    .flex_none()
                                    .w(px(theme.page))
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
                    .when(opened > 0., |shell| shell.child(div().tab_group().tab_index(3).absolute().top_0().left_0().size_full().child(panel)))
            })
            .when(risen > 0., |shell| {
                let top = window.viewport_size().height * (1. - risen);
                let now = self.now.clone().cached(layer().top(top).h(window.viewport_size().height));
                shell.child(div().tab_group().tab_index(4).absolute().top_0().left_0().size_full().child(now))
            })
            .child(div().tab_group().tab_index(5).absolute().top_0().left_0().size_full().child(self.overlays.clone()))
            .child(folder_drop::veil(&theme))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::testing::{Folder, app};
    use gpui::KeyContext;

    #[test]
    fn keys_open_and_close_the_panel_without_music() {
        let folder = Folder::new("panel");
        let cx = &mut app(Route::Artists, &folder);
        let mut shown = |key: &str| {
            cx.simulate_keystrokes(key);
            cx.update(|_, cx| Stage::panel(cx))
        };
        for (key, side) in [("l", Side::Lyrics), ("q", Side::Queue)] {
            assert_eq!(shown(key), Some(side), "{key} opens it");
            assert_eq!(shown(key), None, "{key} closes it");
        }
        assert_eq!((shown("q"), shown("l")), (Some(Side::Queue), Some(Side::Lyrics)), "one after the other");
    }

    #[test]
    fn keys_work_after_the_focus_is_lost() {
        let folder = Folder::new("focus");
        let cx = &mut app(Route::Artists, &folder);
        cx.update(|window, cx| {
            let gone = cx.focus_handle();
            window.focus(&gone, cx);
        });
        cx.run_until_parked();
        cx.simulate_keystrokes("q");
        assert_eq!(cx.update(|_, cx| Stage::panel(cx)), Some(Side::Queue));
    }

    /// How many keys work with these elements around the focus.
    fn keys(around: &[&str]) -> usize {
        let around: Vec<KeyContext> = around.iter().map(|name| KeyContext::parse(name).unwrap()).collect();
        bindings().iter().filter(|binding| binding.predicate().is_none_or(|predicate| predicate.depth_of(&around).is_some())).count()
    }

    #[test]
    fn menus_and_fields_keep_their_keys() {
        assert_eq!(keys(&[KEYS]), 23);
        assert_eq!(keys(&[KEYS, MENU]), 1, "only quitting");
        assert_eq!(keys(&[KEYS, DIALOG]), 4, "going from control to control, closing it, quitting");
        assert_eq!(keys(&[KEYS, FIELD]), 9, "none that writes");
        assert_eq!(keys(&[KEYS, ARROWS]), 21, "all but the two that move within the track");
        assert_eq!(keys(&[KEYS, LIST]), 19, "a list moves by itself");
        assert_eq!(keys(&[KEYS, GRID]), 12, "a grid takes the arrows and the letters");
    }
}
