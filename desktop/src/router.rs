//! Which page is shown, and the way back.
use crate::music::Music;
use crate::pages;
use crate::ui::Press;
use gpui::{AnyView, App, AppContext, Context, Entity, EventEmitter, FocusHandle, Global, ScrollHandle, Window, point, px};
use sotto::{AlbumId, ArtistId, DecadeId, GenreId, PlaylistId};
use std::cell::{Cell, RefCell};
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
    Genre(GenreId),
    Decade(DecadeId),
    Settings,
    /// All building blocks, for tests.
    Blocks,
}

/// Where the user is on a page. It stays, so that going back shows the same place again.
#[derive(Clone, Default)]
pub struct Place {
    pub scroll: ScrollHandle,
    /// What the user looks for on the page.
    pub find: Rc<RefCell<String>>,
    /// The tile or row that the keyboard is on.
    pub at: Rc<Cell<Option<usize>>>,
    /// Which part of the page the user chose to see, as the page counts them.
    pub part: Rc<Cell<usize>>,
}

struct Visit {
    route: Route,
    place: Place,
}

pub struct Router {
    visits: Vec<Visit>,
    at: usize,
    page: AnyView,
    /// What the Escape key does on this page.
    escape: Option<Press>,
    /// That of the page as a whole. A new page begins with it, so that the Tab key goes on inside.
    focus: FocusHandle,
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
        let place = Place::default();
        let page = pages::open(route, place.clone(), window, cx);
        let focus = cx.focus_handle().tab_index(0).tab_stop(false);
        let router = cx.new(|_| Router { visits: vec![Visit { route, place }], at: 0, page, escape: None, focus });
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

    /// Scrolls the page by this many times the height of the window. `f32::MAX` leads to its end.
    pub fn scroll(by: f32, cx: &mut App) {
        let router = cx.global::<Handle>().0.read(cx);
        let (scroll, page) = (router.visits[router.at].place.scroll.clone(), router.page.entity_id());
        // What was at the edge of the window stays visible.
        let step = scroll.bounds().size.height * 0.8;
        let to = (scroll.offset().y - step * by).clamp(-scroll.max_offset().y, px(0.));
        scroll.set_offset(point(px(0.), to));
        cx.notify(page);
    }

    /// Moves the keyboard from something that goes away to the page around it.
    pub fn rest(window: &mut Window, cx: &mut App) {
        let focus = cx.global::<Handle>().0.read(cx).focus.clone();
        window.focus(&focus, cx);
    }

    pub fn focus(&self) -> &FocusHandle {
        &self.focus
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
            router.visits.push(Visit { route, place: Place::default() });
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
        window.focus(&self.focus, cx);
        let visit = &self.visits[self.at];
        let page = pages::open(visit.route, visit.place.clone(), window, cx);
        let before = std::mem::replace(&mut self.page, page);
        Music::covers(cx).forget(before.entity_id());
        cx.emit(Moved);
        cx.notify();
    }
}
