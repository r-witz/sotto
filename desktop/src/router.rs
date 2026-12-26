//! Which page is shown, and the way back.
use crate::music::Music;
use crate::pages;
use crate::ui::Press;
use gpui::{AnyView, App, AppContext, Context, Entity, EventEmitter, Global, ScrollHandle, Window};
use sotto::{AlbumId, ArtistId, PlaylistId};
use std::rc::Rc;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Route {
    Home,
    Albums,
    Artists,
    Search,
    Album(AlbumId),
    Artist(ArtistId),
    /// The list of playlists, which only the narrow layout needs.
    Playlists,
    Playlist(PlaylistId),
    Settings,
    /// All building blocks, for tests.
    Blocks,
}

/// A visited page. Its scroll position stays, so that going back shows the same place again.
struct Visit {
    route: Route,
    scroll: ScrollHandle,
}

pub struct Router {
    visits: Vec<Visit>,
    at: usize,
    page: AnyView,
    /// What the Escape key does on this page.
    escape: Option<Press>,
}

/// Another page is shown.
pub struct Moved;
impl EventEmitter<Moved> for Router {}

struct Handle(Entity<Router>);
impl Global for Handle {}

/// How many pages back the app remembers.
const MOST: usize = 100;

impl Router {
    pub fn init(route: Route, window: &mut Window, cx: &mut App) -> Entity<Router> {
        let scroll = ScrollHandle::new();
        let page = pages::open(route, scroll.clone(), window, cx);
        let router = cx.new(|_| Router { visits: vec![Visit { route, scroll }], at: 0, page, escape: None });
        cx.set_global(Handle(router.clone()));
        router
    }

    pub fn entity(cx: &App) -> Entity<Router> {
        cx.global::<Handle>().0.clone()
    }

    pub fn route(cx: &App) -> Route {
        let router = cx.global::<Handle>().0.read(cx);
        router.visits[router.at].route
    }

    pub fn page(&self) -> AnyView {
        self.page.clone()
    }

    /// Opens a page. Nothing happens when it is already shown.
    pub fn go(route: Route, window: &mut Window, cx: &mut App) {
        cx.global::<Handle>().0.clone().update(cx, |router, cx| {
            if router.visits[router.at].route == route {
                return;
            }
            router.visits.truncate(router.at + 1);
            router.visits.push(Visit { route, scroll: ScrollHandle::new() });
            if router.visits.len() > MOST {
                router.visits.remove(0);
            }
            router.at = router.visits.len() - 1;
            router.show(window, cx);
        });
    }

    /// One page back, or forward with a `step` of 1.
    pub fn step(step: isize, window: &mut Window, cx: &mut App) {
        cx.global::<Handle>().0.clone().update(cx, |router, cx| {
            let to = router.at.saturating_add_signed(step).min(router.visits.len() - 1);
            if to != router.at {
                router.at = to;
                router.show(window, cx);
            }
        });
    }

    /// Lets the Escape key end something on the open page, such as editing. Another page forgets it.
    pub fn on_escape(action: impl Fn(&mut Window, &mut App) + 'static, cx: &mut App) {
        cx.global::<Handle>().0.clone().update(cx, |router, _| router.escape = Some(Rc::new(action)));
    }

    pub fn forget_escape(cx: &mut App) {
        cx.global::<Handle>().0.clone().update(cx, |router, _| router.escape = None);
    }

    /// The Escape key. False when it has nothing to do on this page.
    pub fn escape(window: &mut Window, cx: &mut App) -> bool {
        let action = cx.global::<Handle>().0.clone().update(cx, |router, _| router.escape.take());
        action.map(|action| action(window, cx)).is_some()
    }

    fn show(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.escape = None;
        let visit = &self.visits[self.at];
        let page = pages::open(visit.route, visit.scroll.clone(), window, cx);
        let before = std::mem::replace(&mut self.page, page);
        Music::covers(cx).forget(before.entity_id());
        cx.emit(Moved);
        cx.notify();
    }
}
