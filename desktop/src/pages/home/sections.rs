//! The sections of Home under the pins.
use super::HomePage;
use super::content::title;
use super::layout::{HEAD, Kind, Layout, STRIP_GAP};
use super::moving::{Strips, What};
use crate::music::{Bake, FADE, Music, Thing};
use crate::pages::tiles::{self, Second};
use crate::router::Router;
use crate::shared::texts;
use crate::shared::tokens::{durations, effects};
use crate::theme::{Theme, Typed, shadows};
use crate::ui::motion::{Glide, ease};
use crate::ui::{Grip, Hold, Look, Picture, Switch, TextButton, device_pixels, paint};
use gpui::{
    AnyElement, App, Context, Corners, IntoElement, MouseButton, Rgba, Role, Window, canvas, div, linear_color_stop, linear_gradient, prelude::*, px,
};
use sotto::{Item, Section};

/// Sections this far outside of the window are not drawn.
const AWAY: f32 = 400.;

impl HomePage {
    /// The sections that are on the page, in their order. While editing also those that are switched off.
    pub fn shown(&self) -> Vec<Section> {
        let mut shown: Vec<_> = if self.content.artists.is_empty() { Vec::new() } else { vec![Section::ARTISTS] };
        shown.extend(
            self.content.parts.iter().filter(|part| (part.shown || self.editing.is_some()) && !part.things.is_empty()).map(|part| part.section),
        );
        shown
    }

    fn things(&self, section: Section) -> &[Thing] {
        match self.content.parts.iter().find(|part| part.section == section) {
            Some(part) => &part.things,
            None => &self.content.artists,
        }
    }

    pub fn section_height(&self, section: Section, layout: &Layout) -> f32 {
        layout.section_height(kind(section))
    }

    /// The upper edge of a section on the page.
    pub fn section_top(&self, section: Section, layout: &Layout) -> f32 {
        let (tiles, rows) = self.top_size(layout);
        let above = self.shown().into_iter().take_while(|id| *id != section).map(|id| self.section_height(id, layout) + layout.section_gap);
        HEAD + layout.top_height(tiles, rows) + layout.section_gap + above.sum::<f32>()
    }

    /// Moves a section to an index among those that are on the page. The others keep their order.
    pub fn move_section(&mut self, section: Section, to: usize) {
        let mut shown = self.shown();
        let Some(from) = shown.iter().position(|id| *id == section) else { return };
        let moved = shown.remove(from);
        shown.insert(to.min(shown.len()), moved);
        let place = |id: Section| shown.iter().position(|other| *other == id).unwrap_or(usize::MAX);
        self.content.parts.sort_by_key(|part| place(part.section));
    }

    /// All sections, and the height of the page.
    pub fn sections(&mut self, layout: &Layout, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> (Vec<AnyElement>, f32) {
        let shown = self.shown();
        let (tiles, rows) = self.top_size(layout);
        let top = layout.top_height(tiles, rows);
        let folded = self.editing.as_ref().is_some_and(super::Editing::sorting);
        let (above, below) = self.editing.as_ref().and_then(|editing| editing.lifted()).map_or((0., 0.), |moving| (moving.above, moving.below));
        let strips = Strips::new(theme, top, above);
        let end = match shown.last() {
            Some(_) if folded => strips.at(shown.len() - 1) + strips.height + below,
            Some(last) => self.section_top(*last, layout) + self.section_height(*last, layout),
            None => HEAD + top,
        };

        let view = f32::from(window.viewport_size().height);
        let scrolled = -f32::from(self.scroll.offset().y);
        let mut drawn = Vec::new();
        let mut on_top = None;
        for (index, &section) in shown.iter().enumerate() {
            let place = if folded { strips.at(index) } else { self.section_top(section, layout) };
            let mut lifted = false;
            let mut at = place;
            if let Some(editing) = &mut self.editing {
                lifted = editing.is_lifted(What::Section(section));
                at = match editing.lifted() {
                    Some(moving) if lifted => editing.sections.put(section, (0., moving.corner(&self.scroll).1)).1,
                    _ => editing.sections.draw(section, (0., place), window, cx).1,
                };
            }
            if !lifted && (at > scrolled + view + AWAY || at + self.section_height(section, layout) < scrolled - AWAY) {
                continue;
            }
            let content =
                if folded { self.strip(section, &strips, layout, theme, window, cx) } else { self.section(section, layout, theme, window, cx) };
            let content = div().absolute().left_0().right_0().top(px(at)).child(content);
            if lifted {
                on_top = Some(content.into_any_element());
            } else {
                drawn.push(content.into_any_element());
            }
        }
        drawn.extend(on_top);
        (drawn, end)
    }

    fn section(&self, section: Section, layout: &Layout, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let kind = kind(section);
        let things = &self.things(section)[..self.things(section).len().min(layout.covers)];
        let editing = self.editing.is_some();
        let on = self.is_on(section);
        let shade = if editing { shade(section, on, window, cx) } else { 1. };
        if editing {
            // Made now, so that they are there when the sections fold.
            let height = Strips::new(theme, 0., 0.).grid(theme);
            things.iter().for_each(|thing| drop(faded(thing, layout.cover, height, theme, window, cx)));
        }
        let tiles: Vec<AnyElement> = things
            .iter()
            .filter_map(|thing| match thing.item {
                _ if editing => tiles::still(thing.item, px(layout.cover), cx),
                Item::Album(album) => tiles::album(album, px(layout.cover), Second::Artist, None, cx),
                Item::Artist(artist) => tiles::artist_name(artist, px(layout.cover), cx),
                Item::Playlist(playlist) => tiles::playlist(playlist, px(layout.cover), None, None, cx),
                _ => None,
            })
            .collect();
        let grid = div()
            .absolute()
            .left(px(layout.margin))
            .bottom_0()
            .flex()
            .gap(px(layout.cover_gap))
            .opacity(1. - (1. - effects::HIDDEN_SECTION_GRID) * (1. - shade))
            .children(tiles);
        div()
            .relative()
            .h(px(layout.section_height(kind)))
            .when(editing, |part| part.child(self.surface(section, cx)))
            .child(grid)
            .child(self.section_header(section, on, shade, layout, theme, cx))
            .into_any_element()
    }

    /// Switched on, or a section that has no switch.
    fn is_on(&self, section: Section) -> bool {
        self.content.parts.iter().find(|part| part.section == section).is_none_or(|part| part.shown)
    }

    /// With a pointer the whole section can be held.
    fn surface(&self, section: Section, cx: &mut Context<Self>) -> impl IntoElement + use<> {
        let holds = cx.listener(move |page, event: &gpui::MouseDownEvent, window, cx| {
            window.prevent_default();
            page.hold(What::Section(section), Hold::Take(event.position), window, cx);
        });
        div().absolute().inset_0().cursor_grab().on_mouse_down(MouseButton::Left, holds)
    }

    /// The title, and at the end "Show all", or a switch and a handle while editing.
    fn section_header(&self, section: Section, on: bool, shade: f32, layout: &Layout, theme: &Theme, cx: &mut Context<Self>) -> gpui::Div {
        let (name, all) = title(section);
        let heading = div()
            .id(name)
            .role(Role::Heading)
            .aria_level(2)
            .aria_label(name)
            .typed(theme.types.section_title)
            .opacity(1. - (1. - effects::HIDDEN_SECTION_TITLE) * (1. - shade))
            .child(name);
        let end = if self.editing.is_some() {
            let (turned, moved) = (cx.entity(), cx.entity());
            let switch = Switch::new((id(section), 2_usize), texts::home_show_section(name), on, move |on, _, cx| {
                turned.update(cx, |page, cx| page.turn(section, on, cx));
            });
            let grip = Grip::new((id(section), 3_usize), texts::home_move_section(name), move |hold, window, cx| {
                moved.update(cx, |page, cx| page.hold(What::Section(section), hold, window, cx));
            });
            Some(div().flex().items_center().gap(px(8.)).mr(px(-10.)).child(switch).child(grip).into_any_element())
        } else {
            all.map(|route| {
                let button = TextButton::new((id(section), 1_usize), texts::home_show_all(), Look::Link);
                button.action(move |_, window, cx| Router::go(route, window, cx)).into_any_element()
            })
        };
        div()
            .absolute()
            .top_0()
            .left(px(layout.margin))
            .right(px(layout.margin))
            .h(px(theme.sizes.section_header))
            .flex()
            .items_center()
            .justify_between()
            .child(heading)
            .children(end)
    }

    fn turn(&mut self, section: Section, on: bool, cx: &mut Context<Self>) {
        if let Some(part) = self.content.parts.iter_mut().find(|part| part.section == section) {
            part.shown = on;
        }
        Music::library(cx).set_home_order(self.content.order());
        cx.notify();
    }

    /// A section while one of them moves: its title, and the upper part of its covers, which fades out.
    #[allow(clippy::too_many_arguments)]
    fn strip(&self, section: Section, strips: &Strips, layout: &Layout, theme: &Theme, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let on = self.is_on(section);
        let shade = if on { 1. } else { 0. };
        let strong = 1. - (1. - effects::HIDDEN_SECTION_GRID) * (1. - shade);
        let ground = self.editing.as_ref().is_some_and(|editing| editing.is_lifted(What::Section(section))).then(|| {
            div()
                .absolute()
                .top_0()
                .bottom_0()
                .left(px(18.))
                .right(px(18.))
                .rounded(px(theme.sizes.section_strip_radius))
                .bg(theme.colours.raise)
                .shadow(shadows(theme.colours.shadow_floating))
        });
        let height = strips.grid(theme);
        let covers = self.things(section).iter().take(layout.covers).map(|thing| faded(thing, layout.cover, height, theme, window, cx));
        let covers: Vec<_> = covers.collect();
        let grid = div().absolute().left(px(layout.margin)).bottom_0().flex().gap(px(layout.cover_gap)).opacity(strong).children(covers);
        let header = self.section_header(section, on, shade, layout, theme, cx);
        div().relative().h(px(theme.sizes.section_header + STRIP_GAP + height)).children(ground).child(grid).child(header).into_any_element()
    }
}

/// The upper part of a cover, which fades out below.
fn faded(thing: &Thing, side: f32, height: f32, theme: &Theme, window: &mut Window, cx: &mut App) -> AnyElement {
    let radius = px(theme.sizes.cover_radius);
    let top = Corners { top_left: radius, top_right: radius, ..Corners::default() };
    let area = div().w(px(side)).h(px(height));
    let parts = thing.picture.parts();
    if parts[0].is_none() {
        let ground = if thing.picture == Picture::Playlist(None) { theme.accent.fill } else { theme.colours.fill };
        let fade = linear_gradient(180., linear_color_stop(ground, FADE[0].0), linear_color_stop(Rgba { a: 0., ..ground }, FADE[1].0));
        return area.rounded_tl(radius).rounded_tr(radius).bg(fade).into_any_element();
    }
    let size = (device_pixels(px(side), window), device_pixels(px(height), window));
    let image = Music::covers(cx).baked(Bake::Fade, parts, size, window, cx);
    let draw = move |bounds, (), window: &mut Window, _: &mut App| {
        if let Some(image) = &image {
            paint(image, bounds, top, window);
        }
    };
    area.child(canvas(|_, _, _| {}, draw).size_full()).into_any_element()
}

/// How visible a section is: it fades when it is switched off.
fn shade(section: Section, on: bool, window: &mut Window, cx: &mut App) -> f32 {
    let goal = if on { 1. } else { 0. };
    let shade = window.use_keyed_state((id(section), 4_usize), cx, |_, _| Glide::new(goal));
    if shade.read(cx).target() != goal {
        shade.update(cx, |shade, cx| shade.go(goal, durations::SECTION_FADE, ease, cx));
    }
    shade.read(cx).draw(window)
}

fn kind(section: Section) -> Kind {
    match section {
        Section::PLAYLISTS => Kind::Playlists,
        Section::ARTISTS => Kind::Artists,
        _ => Kind::Albums,
    }
}

fn id(section: Section) -> &'static str {
    match section {
        Section::ADDED => "added",
        Section::PLAYLISTS => "playlists",
        Section::UNPLAYED => "unplayed",
        Section::ARTISTS => "artists",
        _ => "forgotten",
    }
}
