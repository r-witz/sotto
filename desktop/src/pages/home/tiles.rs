//! The two tiles that do something: one plays everything, one opens the list of what can be pinned.
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed, brighter, fade, mix, shadows};
use crate::ui::{Action, control, icon};
use gpui::{App, IntoElement, RenderOnce, Role, Window, div, prelude::*, px};
use std::rc::Rc;

/// Plays the whole library in any order.
#[derive(IntoElement)]
pub struct ShuffleAll {
    side: f32,
    action: Action,
}

/// An empty place among the pins.
#[derive(IntoElement)]
pub struct PinSomething {
    side: f32,
    action: Action,
}

impl ShuffleAll {
    pub fn new(side: f32, action: impl Fn(&mut Window, &mut App) + 'static) -> Self {
        Self { side, action: Rc::new(move |_, window, cx| action(window, cx)) }
    }
}

impl PinSomething {
    pub fn new(side: f32, action: impl Fn(&mut Window, &mut App) + 'static) -> Self {
        Self { side, action: Rc::new(move |_, window, cx| action(window, cx)) }
    }
}

impl RenderOnce for ShuffleAll {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let state = control("shuffle-all", window, cx);
        let radius = px(theme.sizes.pin_radius);
        let tile = div().id("shuffle-all").relative().flex_none().size(px(self.side)).role(Role::Button).aria_label(texts::home_shuffle_all());
        state
            .listen(tile, Some(self.action))
            .rounded(radius)
            .bg(brighter(theme.accent.fill, 1. + 0.06 * state.hover))
            .text_color(theme.accent.on_fill)
            .typed(theme.types.shuffle_tile)
            .flex()
            .flex_col()
            .items_center()
            .justify_center()
            .gap(px(10.))
            .child(icon(icons::SHUFFLE, px(30.), theme.accent.on_fill))
            .child(texts::home_shuffle_all())
            .child(state.ring(radius - px(2.), cx))
    }
}

impl RenderOnce for PinSomething {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let state = control("pin-something", window, cx);
        let radius = px(theme.sizes.pin_radius);
        let colour = mix(theme.colours.text2, theme.colours.text, state.hover);
        let tile = div().id("pin-something").relative().flex_none().size(px(self.side)).role(Role::Button).aria_label(texts::home_pin_something());
        state
            .listen(tile, Some(self.action))
            .rounded(radius)
            .bg(fade(theme.colours.fill, state.hover))
            .shadow(shadows(theme.colours.shadow_dashed))
            .text_color(colour)
            .typed(theme.types.add_tile)
            .flex()
            .flex_col()
            .items_center()
            .justify_center()
            .gap(px(8.))
            .child(icon(icons::PLUS, px(theme.sizes.add_tile_icon), colour))
            .child(texts::home_pin_something())
            .child(state.ring(radius - px(2.), cx))
    }
}
