//! The sidebar: the pages, and the playlists.
use crate::menus;
use crate::music::{Health, Music};
use crate::pages::settings;
use crate::router::{Moved, Route, Router};
use crate::search::Search;
use crate::shared::{icons, texts};
use crate::theme::{Layout, Theme, Typed, shadows};
use crate::ui::follow::follow;
use crate::ui::{Action, Icon, Link, ShadowAround, control, icon, mosaic};
use gpui::{
    AnyElement, App, Bounds, Context, Div, IntoElement, MouseButton, Pixels, Render, Role, ScrollHandle, SharedString, Stateful, StyleRefinement,
    Window, div, prelude::*, px,
};
use sotto::{CoverId, Event, Filter, Item, PlaylistId, Sort};
use std::rc::Rc;

/// The height of the button that stands for the field in the narrow layout.
const NARROW_SEARCH: f32 = 40.;

pub struct Sidebar {
    playlists: Vec<Playlist>,
    scroll: ScrollHandle,
}

struct Playlist {
    id: PlaylistId,
    title: SharedString,
    /// `None` for the liked tracks.
    covers: Option<Vec<CoverId>>,
}

impl Sidebar {
    pub fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        Search::follow(window, cx);
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| {
            if matches!(event, Event::Playlists(_) | Event::Source | Event::Library) {
                this.playlists = read(cx);
                cx.notify();
            }
        })
        .detach();
        cx.subscribe(&Router::entity(cx), |_, _, _: &Moved, cx| cx.notify()).detach();
        cx.observe(&Health::entity(cx), |_, _, cx| cx.notify()).detach();
        Self { playlists: read(cx), scroll: ScrollHandle::new() }
    }
}

fn read(cx: &Context<Sidebar>) -> Vec<Playlist> {
    let library = Music::library(cx);
    let ids = library.list::<PlaylistId>(Item::Everything, Sort::OWN, Filter::NONE, "");
    let rows = library.rows(&ids);
    let playlists = ids.iter().zip(rows.iter()).filter_map(|(&id, row)| {
        let row = row?;
        let liked = id == PlaylistId::LIKED;
        Some(Playlist {
            id,
            title: if liked { texts::playlist_liked().into() } else { row.title().to_owned().into() },
            covers: (!liked).then(|| row.covers().collect()),
        })
    });
    playlists.collect()
}

/// The row that shows while the server does not answer. It leads to what the settings know about the server.
const OFFLINE: &str = "nav-offline";

struct Line {
    id: SharedString,
    title: SharedString,
    route: Route,
    /// Whether it is the page that is open.
    on: bool,
    height: f32,
    /// Playlists are written lighter than pages.
    quiet: bool,
}

/// `menu` is what the Menu key opens on it.
fn item(line: Line, picture: AnyElement, menu: Option<Action>, window: &mut Window, cx: &mut Context<Sidebar>) -> Stateful<Div> {
    let Line { id, title, route, on, height, quiet } = line;
    let theme = Theme::get(cx);
    let state = control(gpui::ElementId::Name(id.clone()), window, cx);
    let wide = theme.layout == Layout::Wide;
    let text = if on || state.hover > 0.5 { theme.colours.text } else { theme.colours.text2 };
    let style = match (quiet, on) {
        (_, true) => theme.types.nav_item_on,
        (true, false) => theme.types.nav_playlist,
        (false, false) => theme.types.nav_item,
    };
    let offline = id == OFFLINE;
    let row = div().id(gpui::ElementId::Name(id)).relative().flex_none().h(px(height)).role(Role::Button).aria_label(title.clone()).aria_selected(on);
    let row = if wide { row.w_full().px(px(10.)) } else { row.w(px(44.)).justify_center() };
    let row = if let Some(menu) = menu { state.menu(row, menu) } else { row };
    state
        .listen(
            row,
            Some(Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut gpui::App| match route {
                Route::Search => Search::show(window, cx),
                Route::Settings if offline => {
                    settings::show_next(settings::Tab::Music, cx);
                    Router::go(route, window, cx);
                }
                route => Router::go(route, window, cx),
            })),
        )
        .flex()
        .items_center()
        .gap(px(11.))
        .rounded(px(theme.sizes.nav_item_radius))
        .when(on, |row| row.bg(theme.colours.nav_on).shadow_around(px(theme.sizes.nav_item_radius), theme.colours.shadow_nav_on))
        .typed(style)
        .text_color(text)
        .child(picture)
        .when(wide, |row| row.child(div().min_w_0().truncate().child(title)))
        .child(state.ring(px(theme.sizes.nav_item_radius) - px(2.), cx))
}

fn page(name: &'static str, title: &'static str, picture: Icon, route: Route, window: &mut Window, cx: &mut Context<Sidebar>) -> Stateful<Div> {
    let theme = Theme::get(cx);
    let here = Router::route(cx);
    // Every playlist belongs to the page with all of them.
    let on = here == route || (route == Route::Playlists && matches!(here, Route::Playlist(_)));
    let picture = icon(picture, px(theme.sizes.nav_icon), if on { theme.accent.line } else { theme.colours.text2 }).into_any_element();
    let line = Line { id: name.into(), title: title.into(), route, on, height: theme.sizes.nav_item, quiet: false };
    item(line, picture, None, window, cx)
}

impl Render for Sidebar {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let wide = theme.layout == Layout::Wide;
        let mut column = div().id("sidebar").role(Role::Navigation).aria_label(texts::nav_main()).size_full().flex().flex_col();
        column = if wide { column.pt(px(24.)).pr(px(12.)).pb(px(16.)).pl(px(16.)) } else { column.py(px(20.)).px(px(12.)).items_center() };
        if wide {
            let height = theme.sizes.logo_height;
            let logo = icon(icons::WORDMARK, px(theme.sizes.logo_width), theme.colours.text).h(px(height));
            column = column.child(div().ml(px(8.)).mb(px(22.)).flex_none().child(logo));
        }
        let home = page("nav-home", texts::nav_home(), icons::HOME, Route::Home, window, cx);
        let albums = page("nav-albums", texts::nav_albums(), icons::ALBUM, Route::Albums, window, cx);
        let artists = page("nav-artists", texts::nav_artists(), icons::ARTIST, Route::Artists, window, cx);
        column = if wide {
            let size = StyleRefinement::default().w_full().h(px(theme.sizes.field)).flex_none();
            column.child(div().flex_none().mb(px(14.)).child(Search::field(cx).cached(size)))
        } else {
            // It looks like the field that it stands for.
            let search = page("nav-search", texts::nav_search(), icons::SEARCH, Route::Search, window, cx);
            let search = search.h(px(NARROW_SEARCH)).rounded(px(theme.sizes.field_radius));
            let search = search.bg(theme.colours.card).shadow(shadows(theme.colours.shadow_field));
            column.child(search).child(div().flex_none().h(px(14.)))
        };
        column = column.child(home).child(albums).child(artists);
        if !wide {
            column = column.child(page("nav-playlists", texts::nav_playlists(), icons::LIST, Route::Playlists, window, cx));
        }
        if wide {
            let here = Router::route(cx);
            let rows: Vec<_> = self
                .playlists
                .iter()
                .map(|playlist| {
                    let (side, radius) = (theme.sizes.nav_playlist_cover, theme.sizes.nav_playlist_cover_radius);
                    let picture = mosaic(playlist.covers.as_deref(), side, radius, cx).into_any_element();
                    let route = Route::Playlist(playlist.id);
                    let line = Line {
                        id: format!("nav-playlist-{}", playlist.id.get()).into(),
                        title: playlist.title.clone(),
                        route,
                        on: here == route,
                        height: theme.sizes.nav_playlist,
                        quiet: true,
                    };
                    let id = playlist.id;
                    let menu: Action = Rc::new(move |at, window, cx| menus::open_playlist(id, at, window, cx));
                    item(line, picture, Some(menu), window, cx).on_mouse_down(MouseButton::Right, move |event, window, cx| {
                        window.prevent_default();
                        menus::open_playlist(id, Bounds { origin: event.position, size: Default::default() }, window, cx);
                    })
                })
                .collect();
            // The way to all of them, and to the button that makes a new one.
            let open = |window: &mut Window, cx: &mut App| Router::go(Route::Playlists, window, cx);
            let heading = div().flex_none().mt(px(22.)).mx(px(10.)).mb(px(6.)).typed(theme.types.nav_heading).text_color(theme.colours.text3);
            column = column
                .child(heading.flex().child(Link::new("nav-playlists", texts::nav_playlists(), Some(open))))
                // It cuts off what is outside of it, so it leaves room for the ring of the keyboard.
                .child(
                    div()
                        .id("playlists")
                        .flex_1()
                        .min_h_0()
                        .m(px(-4.))
                        .p(px(4.))
                        .overflow_y_scroll()
                        .track_scroll(&self.scroll)
                        .flex()
                        .flex_col()
                        .children(rows)
                        .child(follow(&self.scroll, 0.)),
                );
        } else {
            column = column.child(div().flex_1());
        }
        if Health::offline(cx) {
            let picture = icon(icons::CLOUD_OFF, px(theme.sizes.nav_icon), theme.colours.text2).into_any_element();
            let title = texts::problem_no_connection().into();
            let line = Line { id: OFFLINE.into(), title, route: Route::Settings, on: false, height: theme.sizes.nav_item, quiet: false };
            column = column.child(item(line, picture, None, window, cx));
        }
        column.child(page("nav-settings", texts::nav_settings(), icons::SETTINGS, Route::Settings, window, cx))
    }
}
