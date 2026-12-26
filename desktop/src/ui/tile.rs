//! A picture with its name: an album, an artist or a playlist, in a grid or on a shelf.
use super::control::{Action, Press, control};
use super::{Picture, bars, cover, icon, mosaic, stack};
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed, shadows};
use gpui::{
    AccessibleAction, AnyElement, App, Bounds, Div, ElementId, IntoElement, MouseButton, Pixels, RenderOnce, Role, SharedString, Window, div,
    prelude::*, px, size,
};
use sotto::CoverId;
use std::rc::Rc;

/// The height of the text under a cover, with the gap above it.
pub const TILE_TEXT: f32 = 48.;

/// The place of a tile in a grid that moves the keyboard by itself.
#[derive(Clone, Copy)]
pub struct Place {
    pub index: usize,
    pub count: usize,
    /// The arrow keys are on it. Then the Tab key reaches its button.
    pub at: bool,
    /// It shows the ring.
    pub ring: bool,
}

#[derive(IntoElement)]
pub struct Tile {
    id: SharedString,
    picture: Picture,
    size: Pixels,
    title: SharedString,
    detail: SharedString,
    /// Whether it is where the music comes from, and whether it plays now.
    playing: Option<bool>,
    open: Press,
    play: Press,
    detail_action: Option<Press>,
    menu: Option<Action>,
    place: Option<Place>,
    behind: Vec<Div>,
    still: bool,
}

impl Tile {
    pub fn new(
        id: impl Into<SharedString>,
        cover: Option<CoverId>,
        size: Pixels,
        title: impl Into<SharedString>,
        detail: impl Into<SharedString>,
        open: impl Fn(&mut Window, &mut App) + 'static,
        play: impl Fn(&mut Window, &mut App) + 'static,
    ) -> Self {
        Self {
            id: id.into(),
            picture: Picture::Cover(cover),
            size,
            title: title.into(),
            detail: detail.into(),
            playing: None,
            open: Rc::new(open),
            play: Rc::new(play),
            detail_action: None,
            menu: None,
            place: None,
            behind: Vec::new(),
            still: false,
        }
    }
    /// A round picture with centred text and without a play button.
    pub fn artist(mut self) -> Self {
        if let Picture::Cover(cover) = self.picture {
            self.picture = Picture::Artist(cover);
        }
        self
    }
    /// The picture of a playlist, with two of its `covers` behind it. The liked tracks show a heart in front of them.
    pub fn playlist(mut self, covers: Vec<CoverId>, liked: bool, cx: &App) -> Self {
        self.behind = stack(&covers, f32::from(self.size), false, cx);
        self.picture = Picture::Playlist((!liked).then_some(covers));
        self
    }
    /// Marks it as the one that the music comes from.
    pub fn playing(mut self, playing: Option<bool>) -> Self {
        self.playing = playing;
        self
    }
    /// What a click on the second line does, for example go to the artist.
    pub fn on_detail(mut self, action: impl Fn(&mut Window, &mut App) + 'static) -> Self {
        self.detail_action = Some(Rc::new(action));
        self
    }
    /// What a right click does. It gets the place of the pointer.
    pub fn menu(mut self, action: impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static) -> Self {
        self.menu = Some(Rc::new(action));
        self
    }
    /// For a tile in a grid that is one stop of the Tab key.
    pub fn place(mut self, place: Place) -> Self {
        self.place = Some(place);
        self
    }

    /// Without the second line.
    pub fn only_name(mut self) -> Self {
        self.detail = SharedString::default();
        self
    }
    /// Only to look at: the pointer and the keyboard go through it to what is behind.
    pub fn still(mut self) -> Self {
        self.still = true;
        self
    }

    fn draw_still(self, theme: &Theme, cx: &App) -> Div {
        let artist = matches!(self.picture, Picture::Artist(_));
        let picture = div().relative().size(self.size).child(self.draw_picture(theme, cx));
        let title = div().mt(px(theme.sizes.tile_title_gap)).max_w_full().truncate().typed(theme.types.cover_title).child(self.title);
        let detail = div().max_w_full().truncate().typed(theme.types.cover_detail).text_color(theme.colours.text2).child(self.detail);
        let root = div().w(self.size).flex().flex_col().items_start().when(artist, |tile| tile.items_center());
        root.child(div().relative().children(self.behind).child(picture)).child(title).child(detail)
    }

    fn draw_picture(&self, theme: &Theme, cx: &App) -> AnyElement {
        let (sizes, colours) = (theme.sizes, theme.colours);
        match &self.picture {
            Picture::Cover(picture) => cover(*picture, self.size, sizes.cover_radius).shadow(colours.shadow_cover).into_any_element(),
            Picture::Artist(picture) => cover(*picture, self.size, f32::from(self.size) / 2.).shadow(colours.shadow_cover).into_any_element(),
            Picture::Playlist(covers) => {
                let picture = mosaic(covers.as_deref(), f32::from(self.size), sizes.cover_radius, cx);
                picture.shadow(shadows(colours.shadow_cover)).into_any_element()
            }
        }
    }
}

impl RenderOnce for Tile {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        if self.still {
            return self.draw_still(&theme, cx);
        }
        let id = |part: &'static str| ElementId::Name(format!("{}-{part}", self.id).into());
        // A tile on its own is a stop itself. In a grid only the button of the current one is.
        let (stop, at, ring) = self.place.map_or((true, true, false), |place| (false, place.at, place.ring));
        let state = control(id("cover"), window, cx).stop(stop).marked(ring);
        let artist = matches!(self.picture, Picture::Artist(_));
        let radius = if artist { f32::from(self.size) / 2. } else { theme.sizes.cover_radius };
        let picture = self.draw_picture(&theme, cx);
        let label = match &self.picture {
            Picture::Cover(_) => texts::spoken_album(&self.title, &self.detail),
            Picture::Artist(_) => texts::spoken_artist(&self.title),
            Picture::Playlist(_) => texts::spoken_playlist(&self.title, &self.detail),
        };
        let (group, open, play) = (self.id.clone(), self.open.clone(), self.play);
        let button = theme.sizes.cover_play_size;
        let playing = self.playing == Some(true);

        let play_button = (!artist).then(|| {
            let play_state = control(id("play"), window, cx).stop(at);
            let focused = play_state.focus.is_focused(window);
            play_state
                .listen(
                    div().id(id("play")).absolute().right(px(10.)).bottom(px(10.)).size(px(button)).role(Role::Button).aria_label(if playing {
                        SharedString::from(texts::player_pause())
                    } else {
                        texts::player_play_thing(&self.title).into()
                    }),
                    Some(Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| play(window, cx))),
                )
                .rounded_full()
                .bg(theme.colours.cover_play)
                .shadow(shadows(theme.colours.shadow_cover_play))
                .flex()
                .items_center()
                .justify_center()
                .opacity(if focused { 1. } else { 0. })
                .group_hover(group.clone(), |style| style.opacity(1.))
                .child(icon(if playing { icons::PAUSE } else { icons::PLAY }, px(20.), theme.colours.cover_play_icon))
                .child(play_state.ring(px(button / 2.), cx))
        });
        let badge = self.playing.filter(|_| !artist).map(|playing| {
            div()
                .absolute()
                .left(px(10.))
                .bottom(px(10.))
                .h(px(theme.sizes.badge_height))
                .px(px(11.))
                .flex()
                .items_center()
                .rounded(px(theme.sizes.badge_radius))
                .bg(theme.colours.badge)
                .shadow(shadows(theme.colours.shadow_badge))
                .child(bars(playing, theme.accent.line, cx))
        });
        let has_detail = !self.detail.is_empty();
        let mut root = div().id(id("cover")).size(self.size).role(if self.place.is_some() { Role::ListItem } else { Role::Button }).aria_label(label);
        if let Some(place) = self.place {
            root = root.aria_position_in_set(place.index + 1).aria_size_of_set(place.count);
            if place.ring {
                root = root.aria_active_descendant();
            }
        }
        if let Some(menu) = self.menu.clone() {
            root = root.on_a11y_action(AccessibleAction::ShowContextMenu, move |_, window, cx| {
                menu(Bounds::new(window.mouse_position(), size(px(0.), px(0.))), window, cx);
            });
        }
        let picture = state
            .listen(root, Some(Rc::new(move |_: Bounds<Pixels>, window: &mut Window, cx: &mut App| open(window, cx))))
            .child(picture)
            .child(state.ring(px(radius), cx));
        let detail =
            div().id(id("detail")).max_w_full().truncate().typed(theme.types.cover_detail).text_color(theme.colours.text2).child(self.detail);
        let detail = match self.detail_action {
            Some(action) => {
                let hover = theme.colours.text;
                detail.cursor_pointer().hover(move |style| style.text_color(hover)).on_click(move |_, window, cx| action(window, cx))
            }
            None => detail,
        };
        let title_open = self.open;
        let title = div()
            .id(id("title"))
            .min_w_0()
            .truncate()
            .typed(theme.types.cover_title)
            .text_color(theme.colours.text)
            .cursor_pointer()
            .on_click(move |_, window, cx| title_open(window, cx))
            .child(self.title);
        // An artist has no badge on the picture, but the bars next to the name.
        let name_bars = self.playing.filter(|_| artist).map(|playing| bars(playing, theme.accent.line, cx));
        let title = div().mt(px(theme.sizes.tile_title_gap)).max_w_full().flex().items_center().gap(px(9.)).child(title).children(name_bars);
        div()
            .group(group)
            .w(self.size)
            .flex()
            .flex_col()
            .items_start()
            .when(artist, |tile| tile.items_center())
            .when_some(self.menu, |tile, menu| {
                tile.on_mouse_down(MouseButton::Right, move |event, window, cx| {
                    window.prevent_default();
                    menu(Bounds::new(event.position, size(px(0.), px(0.))), window, cx);
                })
            })
            .child(div().relative().size(self.size).children(self.behind).child(picture).children(badge).children(play_button))
            .child(title)
            .when(has_detail, |tile| tile.child(detail))
    }
}
