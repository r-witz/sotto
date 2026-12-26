//! Buttons: round ones with an icon, and the big one with a word.
use super::ShadowAround;
use super::bars::bars_of;
use super::control::{Action, control};
use super::icon::{Icon, icon};
use crate::shared::tokens::effects;
use crate::theme::{Accent, Theme, Typed, brighter, fade, mix, shadows};
use gpui::{App, Bounds, ElementId, IntoElement, Pixels, RenderOnce, Rgba, Role, SharedString, Toggled, Window, div, prelude::*, px};
use std::rc::Rc;

/// The ground of an icon button.
#[derive(Clone, Copy, PartialEq)]
pub enum Ground {
    /// Only visible under the pointer.
    None,
    /// Frosted, on top of a cover's light: the buttons next to "Play".
    Frosted,
    /// Like the fields and cards of a page: "Edit" and the tools in a header. One that is on is filled with the accent colour.
    Card,
    /// The tools when they float above the page.
    Glass,
    /// On top of a picture.
    Dark,
    /// The play button of the player bar.
    Play,
    /// The play button of "Now playing", in the accent colour.
    Accent,
}

/// A round button with an icon.
#[derive(IntoElement)]
pub struct IconButton {
    id: ElementId,
    icon: Icon,
    label: SharedString,
    size: Pixels,
    icon_size: Pixels,
    ground: Ground,
    on: Option<bool>,
    off: bool,
    bright: bool,
    stop: bool,
    waits: bool,
    pressed: Option<bool>,
    action: Option<Action>,
}

impl IconButton {
    /// `label` is what a screen reader says.
    pub fn new(id: impl Into<ElementId>, icon: Icon, label: impl Into<SharedString>) -> Self {
        Self {
            id: id.into(),
            icon,
            label: label.into(),
            size: px(36.),
            icon_size: px(20.),
            ground: Ground::None,
            on: None,
            off: false,
            bright: false,
            stop: true,
            waits: false,
            pressed: None,
            action: None,
        }
    }
    pub fn size(mut self, size: f32, icon: f32) -> Self {
        (self.size, self.icon_size) = (px(size), px(icon));
        self
    }
    pub fn ground(mut self, ground: Ground) -> Self {
        self.ground = ground;
        self
    }
    /// For a button that switches something on and off. It takes the accent colour while on.
    pub fn on(mut self, on: bool) -> Self {
        self.on = Some(on);
        self
    }
    /// Without a ground, but as bright as if the pointer was over it.
    pub fn bright(mut self, bright: bool) -> Self {
        self.bright = bright;
        self
    }
    /// Whether the Tab key stops here, see [`Drawn::stop`](super::control::Drawn::stop).
    pub fn stop(mut self, stop: bool) -> Self {
        self.stop = stop;
        self
    }
    /// For a button that opens something and closes it again. Its colours stay as they are.
    pub fn pressed(mut self, pressed: bool) -> Self {
        self.pressed = Some(pressed);
        self
    }
    /// Dimmed and without effect.
    pub fn off(mut self, off: bool) -> Self {
        self.off = off;
        self
    }
    /// Shows the moving bars instead of the icon.
    pub fn waits(mut self, waits: bool) -> Self {
        self.waits = waits;
        self
    }
    pub fn action(mut self, action: impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static) -> Self {
        self.action = Some(Rc::new(action));
        self
    }
}

impl RenderOnce for IconButton {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let state = control(self.id.clone(), window, cx).stop(self.stop);
        let icon_scale = 1. - (1. - effects::ICON_PRESS_SCALE) * state.press;
        let (scale, ground, colour) = match self.ground {
            Ground::None if self.bright => (icon_scale, fade(theme.colours.fill, state.hover), theme.colours.text),
            Ground::None => (icon_scale, fade(theme.colours.fill, state.hover), mix(theme.colours.text2, theme.colours.text, state.hover)),
            Ground::Frosted => (icon_scale, theme.colours.round, theme.colours.text),
            Ground::Card | Ground::Glass if self.on == Some(true) => (icon_scale, theme.accent.fill, theme.accent.on_fill),
            Ground::Card => {
                let ground = mix(theme.colours.card, theme.colours.fill2, state.hover);
                (icon_scale, ground, mix(theme.colours.text2, theme.colours.text, state.hover))
            }
            Ground::Dark => (icon_scale, mix(theme.colours.tile_button, theme.colours.tile_button_hover, state.hover), theme.colours.tile_text),
            Ground::Glass => (icon_scale, theme.colours.badge, theme.colours.text),
            Ground::Play | Ground::Accent => {
                let scale =
                    1. + (effects::PLAY_HOVER_SCALE - 1.) * state.hover - (effects::PLAY_HOVER_SCALE - effects::PLAY_PRESS_SCALE) * state.press;
                let (ground, icon) = play_colours(&theme, theme.light || self.ground == Ground::Accent, state.hover);
                (scale, ground, icon)
            }
        };
        let colour = match self.on {
            Some(true) if !matches!(self.ground, Ground::Card | Ground::Glass) => theme.accent.line,
            _ => colour,
        };
        let size = self.size * scale;
        let mut circle = div()
            .absolute()
            .left((self.size - size) / 2.)
            .top((self.size - size) / 2.)
            .size(size)
            .rounded_full()
            .bg(ground)
            .flex()
            .items_center()
            .justify_center()
            .child(if self.waits {
                bars_of(f32::from(self.icon_size) * 0.75, true, colour, cx).into_any_element()
            } else {
                icon(self.icon, self.icon_size * scale, colour).into_any_element()
            });
        circle = match self.ground {
            Ground::Frosted => circle.shadow_around(size / 2., theme.colours.shadow_round),
            Ground::Card if self.on != Some(true) => circle.shadow_around(size / 2., theme.colours.shadow_card),
            Ground::Glass if self.on != Some(true) => circle.backdrop_blur(px(effects::ROUND_BLUR)).shadow(shadows(theme.colours.shadow_badge)),
            Ground::Accent => circle.shadow(shadows(theme.colours.shadow_play_now)),
            _ => circle,
        };
        let mut root = div().id(self.id).relative().flex_none().size(self.size).role(Role::Button).aria_label(self.label);
        if let Some(on) = self.on.or(self.pressed) {
            root = root.aria_toggled(if on { Toggled::True } else { Toggled::False });
        }
        if self.off {
            return root.aria_disabled(true).opacity(effects::OFF_OPACITY).child(circle);
        }
        state.listen(root, self.action).child(circle).child(state.ring(self.size / 2., cx))
    }
}

/// The big button in the accent colour.
#[derive(IntoElement)]
pub struct MainButton {
    id: ElementId,
    icon: Option<Icon>,
    label: SharedString,
    off: bool,
    action: Option<Action>,
}

impl MainButton {
    pub fn new(id: impl Into<ElementId>, label: impl Into<SharedString>) -> Self {
        Self { id: id.into(), icon: None, label: label.into(), off: false, action: None }
    }
    pub fn icon(mut self, icon: Icon) -> Self {
        self.icon = Some(icon);
        self
    }
    /// Dimmed and without effect.
    pub fn off(mut self, off: bool) -> Self {
        self.off = off;
        self
    }
    pub fn action(mut self, action: impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static) -> Self {
        self.action = Some(Rc::new(action));
        self
    }
}

impl RenderOnce for MainButton {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let state = control(self.id.clone(), window, cx);
        let (height, radius) = (px(theme.sizes.main_button_height), px(theme.sizes.main_button_radius));
        // Shrinks while pressed. The outer box keeps its size, so nothing around it moves.
        let inset = height * (1. - effects::BUTTON_PRESS_SCALE) / 2. * state.press;
        let fill = brighter(theme.accent.fill, 1. + (effects::MAIN_HOVER_BRIGHTNESS - 1.) * state.hover);
        let root = div().id(self.id).relative().flex_none().h(height).role(Role::Button).aria_label(self.label.clone());
        let root = root.aria_disabled(self.off).when(self.off, |root| root.opacity(effects::OFF_OPACITY));
        state
            .listen(root, self.action.filter(|_| !self.off))
            .child(
                div()
                    .absolute()
                    .top(inset)
                    .bottom(inset)
                    .left(inset * 2.)
                    .right(inset * 2.)
                    .rounded(radius)
                    .bg(fill)
                    .shadow(shadows(theme.colours.shadow_main_button)),
            )
            .child(
                div()
                    .relative()
                    .h_full()
                    .pl(px(24.))
                    .pr(px(28.))
                    .flex()
                    .items_center()
                    .gap(px(9.))
                    .typed(theme.types.main_button)
                    .text_color(theme.accent.on_fill)
                    .children(self.icon.map(|name| icon(name, px(20.), theme.accent.on_fill)))
                    .child(self.label),
            )
            .child(state.ring(radius, cx))
    }
}

/// The ground and the icon of a play button. That of the player bar has the accent colour only on the light theme.
fn play_colours(theme: &Theme, accent: bool, hover: f32) -> (Rgba, Rgba) {
    let Accent { fill, on_fill, .. } = theme.accent;
    if accent {
        (brighter(fill, 1. + (effects::MAIN_HOVER_BRIGHTNESS - 1.) * hover), on_fill)
    } else {
        (mix(theme.colours.fill2, theme.colours.track, hover), theme.colours.text)
    }
}
