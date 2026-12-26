//! A track in a list: number, title, heart, menu and length, and in a list of many albums also the cover, the artist, the album and the quality.
use super::control::{Action, Press};
use super::hold::Holds;
use super::{Hold, IconButton, bars, control, cover, icon, marked, movable};
use crate::shared::tokens::effects;
use crate::shared::{format, icons, texts};
use crate::theme::{Theme, Typed, mix, shadows};
use gpui::{
    AccessibleAction, AnyElement, App, Bounds, DispatchPhase, Div, ElementId, Entity, IntoElement, MouseButton, MouseMoveEvent, Pixels, Point,
    RenderOnce, Role, SharedString, Window, canvas, div, prelude::*, px,
};
use sotto::CoverId;
use std::rc::Rc;

/// What a row can do.
#[derive(Clone)]
pub struct RowActions {
    /// Plays from here, or pauses and goes on when it is the one that plays.
    pub play: Press,
    pub select: Press,
    pub like: Press,
    /// Gets the place of the button, or of the pointer after a right click.
    pub menu: Action,
}

/// What takes the place of the heart, the menu and the length while a playlist is edited.
#[derive(Clone)]
pub struct RowEdit {
    pub remove: Press,
    /// The pointer takes the row, or an arrow key on its handle moves it. `None` when the order is fixed.
    pub holds: Option<Holds>,
    /// The pointer holds this row now.
    pub lifted: bool,
}

/// How far the pointer goes before it takes a row that it pressed beside the handle.
const TAKES: f32 = 6.;

/// A name in a column. It may lead to a page.
#[derive(Clone)]
pub struct Name {
    pub text: SharedString,
    pub open: Option<Press>,
}

/// The columns of a list of many albums.
pub struct Columns {
    pub cover: Option<CoverId>,
    pub artist: Name,
    /// The album and the quality. The results of a search leave them out.
    pub more: Option<(Name, SharedString)>,
}

#[derive(IntoElement)]
pub struct TrackRow {
    id: SharedString,
    number: SharedString,
    title: SharedString,
    /// The artist, when it is not the one of the whole album.
    detail: Option<SharedString>,
    columns: Option<Columns>,
    /// What the user looks for. It is bold.
    find: SharedString,
    length: u32,
    liked: bool,
    /// Its file is gone, or cannot be reached.
    away: bool,
    selected: bool,
    /// The arrow keys are on it, so the Tab key reaches its buttons.
    at: bool,
    /// It shows the ring of the keyboard.
    ring: bool,
    /// Its place in the list, counted from 1, and the length of the list.
    position: (usize, usize),
    /// Whether it is the track of the player, and whether that plays now.
    playing: Option<bool>,
    actions: RowActions,
    edit: Option<RowEdit>,
}

impl TrackRow {
    pub fn new(
        id: impl Into<SharedString>,
        number: impl Into<SharedString>,
        title: impl Into<SharedString>,
        length: u32,
        actions: RowActions,
    ) -> Self {
        Self {
            id: id.into(),
            number: number.into(),
            title: title.into(),
            detail: None,
            columns: None,
            find: SharedString::default(),
            length,
            liked: false,
            away: false,
            selected: false,
            at: false,
            ring: false,
            position: (1, 1),
            playing: None,
            actions,
            edit: None,
        }
    }
    pub fn detail(mut self, detail: Option<SharedString>) -> Self {
        self.detail = detail;
        self
    }
    pub fn columns(mut self, columns: Option<Columns>) -> Self {
        self.columns = columns;
        self
    }
    pub fn find(mut self, find: SharedString) -> Self {
        self.find = find;
        self
    }
    pub fn liked(mut self, liked: bool) -> Self {
        self.liked = liked;
        self
    }
    pub fn away(mut self, away: bool) -> Self {
        self.away = away;
        self
    }
    pub fn selected(mut self, selected: bool) -> Self {
        self.selected = selected;
        self
    }
    /// Whether the arrow keys are on it, and whether that shows.
    pub fn cursor(mut self, at: bool, ring: bool) -> Self {
        (self.at, self.ring) = (at, ring);
        self
    }
    pub fn position(mut self, index: usize, count: usize) -> Self {
        self.position = (index + 1, count);
        self
    }
    pub fn playing(mut self, playing: Option<bool>) -> Self {
        self.playing = playing;
        self
    }
    pub fn edit(mut self, edit: Option<RowEdit>) -> Self {
        self.edit = edit;
        self
    }

    fn spoken(&self) -> String {
        let artist = self.columns.as_ref().map(|columns| &columns.artist.text).or(self.detail.as_ref());
        let mut spoken = texts::spoken_track(&self.title, artist.map_or("", |artist| artist), &format::time(self.length.into()));
        for (applies, text) in [(self.liked, texts::spoken_liked()), (self.away, texts::spoken_not_here())] {
            if applies {
                spoken = format!("{spoken}, {text}");
            }
        }
        spoken
    }
}

/// A column that takes this part of the free room.
fn share(part: f32) -> Div {
    let mut column = div().min_w_0();
    column.style().flex_grow = Some(part);
    column.style().flex_shrink = Some(1.);
    column.style().flex_basis = Some(px(0.).into());
    column
}

/// Waits until the pointer has gone far enough from where it pressed. A quick hand is over another row by then, so this follows it everywhere.
fn taken(pressed: Entity<Option<Point<Pixels>>>, holds: Holds) -> impl IntoElement {
    let follow = move |_: Bounds<Pixels>, (): (), window: &mut Window, _: &mut App| {
        window.on_mouse_event(move |event: &MouseMoveEvent, phase, window, cx| {
            let Some(at) = pressed.read(cx).filter(|_| phase == DispatchPhase::Capture) else { return };
            let holding = event.pressed_button == Some(MouseButton::Left);
            if !holding || (event.position - at).magnitude() > f64::from(TAKES) {
                pressed.update(cx, |at, _| *at = None);
            }
            if holding && pressed.read(cx).is_none() {
                holds(Hold::Take(at), window, cx);
            }
        });
    };
    canvas(|_, _, _| {}, follow).absolute()
}

/// The artist or the album. Under the pointer it gets brighter when it leads somewhere.
fn name(id: ElementId, name: Name, find: &str, theme: &Theme, window: &mut Window, cx: &mut App) -> AnyElement {
    let state = control(id.clone(), window, cx).stop(false);
    let colour = mix(theme.colours.text2, theme.colours.text, state.hover);
    let action = name.open.map(|open| -> Action {
        Rc::new(move |_, window, cx| {
            cx.stop_propagation();
            open(window, cx);
        })
    });
    let style = theme.types.track_detail;
    let text = div().id(id).max_w_full().truncate().typed(style).text_color(colour);
    state.listen(text, action).child(marked(name.text, find, style, colour)).into_any_element()
}

impl RenderOnce for TrackRow {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let id = |part: &'static str| ElementId::Name(format!("{}-{part}", self.id).into());
        let state = control(id("row"), window, cx).marked(self.ring);
        let ground = colours.row_on;
        let spoken = self.spoken();
        let RowActions { play, select, like, menu } = self.actions;
        let editing = self.edit.is_some();
        let holds = self.edit.as_ref().and_then(|edit| edit.holds.clone());
        let lifted = self.edit.as_ref().is_some_and(|edit| edit.lifted);
        let pressed = window.use_keyed_state(id("pressed"), cx, |_, _| None::<Point<Pixels>>);
        let current = self.playing.is_some();
        let playing = self.playing == Some(true);
        let group = self.id.clone();

        // The number becomes a button under the pointer.
        let number: AnyElement = if current { bars(playing, theme.accent.line, cx).into_any_element() } else { self.number.into_any_element() };
        let play_click = play.clone();
        let number = div()
            .id(id("number"))
            .relative()
            .flex_none()
            .w(px(sizes.row_number))
            .h(px(36.))
            .flex()
            .items_center()
            .justify_center()
            .typed(theme.types.track_time)
            .text_color(colours.text3)
            .map(|column| {
                if editing {
                    return column.child(number);
                }
                column
                    .cursor_pointer()
                    .on_click(move |_, window, cx| {
                        cx.stop_propagation();
                        play_click(window, cx);
                    })
                    .child(div().group_hover(group.clone(), |style| style.opacity(0.)).child(number))
                    .child(
                        div()
                            .absolute()
                            .size_full()
                            .flex()
                            .items_center()
                            .justify_center()
                            .opacity(0.)
                            .group_hover(group.clone(), |style| style.opacity(1.))
                            .child(icon(if playing { icons::PAUSE } else { icons::PLAY }, px(18.), colours.text)),
                    )
            });

        let title_colour = if current { theme.accent.text } else { colours.text };
        let title = div().truncate().typed(theme.types.track_title).text_color(title_colour);
        let title = title.child(marked(self.title.clone(), &self.find, theme.types.track_title, title_colour));
        let gap = px(14.);
        // In a search the title takes less, since the album is missing.
        let title_share = self.columns.as_ref().map_or(1., |columns| if columns.more.is_some() { 1.7 } else { 1.5 });
        let (picture, others) = match self.columns {
            Some(Columns { cover: picture, artist, more }) => {
                let mut others = vec![share(1.).child(name(id("artist"), artist, &self.find, &theme, window, cx))];
                if let Some((album, quality)) = more {
                    others.push(share(1.1).child(name(id("album"), album, &self.find, &theme, window, cx)));
                    let quality = div().flex_none().w(px(100.)).truncate().typed(theme.types.track_detail).text_color(colours.text2).child(quality);
                    others.push(quality);
                }
                (Some(cover(picture, px(sizes.row_cover), sizes.row_cover_radius).plain()), others)
            }
            None => (None, Vec::new()),
        };
        let detail =
            self.detail.map(|detail| div().truncate().typed(theme.types.cover_detail).line_height(px(17.)).text_color(colours.text2).child(detail));
        let title =
            share(title_share).flex().items_center().gap(px(12.)).children(picture).child(div().flex_1().min_w_0().child(title).children(detail));

        let (size, glyph) = (sizes.row_button, sizes.row_button_icon);
        let time = div().flex_none().w(px(48.));
        let (buttons, time) = match self.edit {
            None => {
                let heart = IconButton::new(id("like"), if self.liked { icons::HEART_FILL } else { icons::HEART }, texts::player_like())
                    .size(size, glyph)
                    .on(self.liked)
                    .stop(self.at)
                    .action(move |_, window, cx| {
                        cx.stop_propagation();
                        like(window, cx);
                    });
                let click = menu.clone();
                let more = IconButton::new(id("more"), icons::MORE, texts::player_more_for(&self.title)).size(size, glyph).stop(self.at);
                let more = more.action(move |bounds, window, cx| {
                    cx.stop_propagation();
                    click(bounds, window, cx);
                });
                // Both appear with the pointer or the keyboard. A liked track always shows its heart, and then also the menu.
                let visible = self.liked || self.ring || state.focus.contains_focused(window, cx);
                let buttons = div()
                    .flex_none()
                    .flex()
                    .w(px(size * 2.))
                    .when(!visible, |buttons| buttons.opacity(0.).group_hover(group.clone(), |style| style.opacity(1.)))
                    .child(heart)
                    .child(more);
                let time = time.text_right().typed(theme.types.track_time).text_color(colours.text2).child(format::time(self.length.into()));
                (buttons, time)
            }
            Some(RowEdit { remove, .. }) => {
                let cross = IconButton::new(id("remove"), icons::CLOSE, texts::playlist_remove_track(&self.title)).size(size, glyph).stop(self.at);
                let cross = cross.action(move |_, window, cx| remove(window, cx));
                let handle = holds.clone().map(|holds| {
                    let state = control(id("handle"), window, cx);
                    let handle = state.hovers(div().id(id("handle")).relative().size(px(size)));
                    let handle = handle.role(Role::Button).aria_label(texts::playlist_move_track(&self.title));
                    movable(handle, &state, move |hold, window, cx| holds(hold, window, cx))
                        .track_focus(&state.focus.clone().tab_index(0).tab_stop(self.at))
                        .flex()
                        .items_center()
                        .justify_center()
                        .child(icon(icons::GRIP, px(glyph), mix(colours.text2, colours.text, state.hover)))
                        .child(state.ring(px(size / 2.), cx))
                });
                let buttons = div().flex_none().flex().justify_end().w(px(size * 2.)).child(cross);
                (buttons, time.flex().justify_end().mr(px((glyph - size) / 2.)).children(handle))
            }
        };

        let (double, spoken_play, spoken_menu) = (play.clone(), play, menu.clone());
        div()
            .id(id("row"))
            .group(group)
            .relative()
            .size_full()
            .flex()
            .items_center()
            .gap(gap)
            .px(px(12.))
            .rounded(px(sizes.row_radius))
            .when(self.selected && !editing, |row| row.bg(ground))
            .when(!editing, |row| row.hover(move |style| style.bg(ground)))
            .when(lifted, |row| row.bg(colours.raise).shadow(shadows(colours.shadow_menu)))
            .when_some(holds, |row, holds| {
                // The whole row can be moved, but a press alone does nothing.
                let press = pressed.clone();
                row.on_mouse_down(MouseButton::Left, move |event, _, cx| press.update(cx, |at, _| *at = Some(event.position)))
                    .child(taken(pressed, holds))
            })
            .role(Role::ListItem)
            .aria_label(spoken)
            .aria_selected(self.selected)
            .aria_position_in_set(self.position.0)
            .aria_size_of_set(self.position.1)
            .when(self.ring, |row| row.aria_active_descendant())
            .track_focus(&state.focus)
            .on_mouse_down(MouseButton::Left, |_, window, _| window.prevent_default())
            .when(!editing, |row| {
                row.on_mouse_down(MouseButton::Right, move |event, window, cx| {
                    window.prevent_default();
                    menu(Bounds::new(event.position, gpui::size(px(0.), px(0.))), window, cx);
                })
                // One click selects, two play.
                .on_click(move |event, window, cx| if event.click_count() > 1 { double(window, cx) } else { select(window, cx) })
                .on_a11y_action(AccessibleAction::Click, move |_, window, cx| spoken_play(window, cx))
                .on_a11y_action(AccessibleAction::ShowContextMenu, move |_, window, cx| {
                    spoken_menu(Bounds::new(window.mouse_position(), gpui::size(px(0.), px(0.))), window, cx);
                })
            })
            .child(
                div()
                    .size_full()
                    .flex()
                    .items_center()
                    .gap(gap)
                    .when(self.away, |row| row.opacity(effects::AWAY_OPACITY))
                    .child(number)
                    .child(title)
                    .children(others)
                    .child(buttons)
                    .child(time),
            )
            .child(state.ring(px(sizes.row_radius) - px(4.), cx))
    }
}
