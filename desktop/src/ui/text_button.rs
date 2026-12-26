//! Buttons with only a word: those of dialogs, of pages and of the settings.
use super::bars_of;
use super::control::{Action, control};
use crate::shared::tokens::effects;
use crate::theme::{Theme, Typed, fade, mix, shadows};
use gpui::{App, Bounds, ElementId, IntoElement, Pixels, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

#[derive(Clone, Copy, PartialEq)]
pub enum Look {
    /// The one that goes on, in the colour of the text.
    Solid,
    /// The other one next to it.
    Quiet,
    /// Without a ground, for the way that few people need.
    Plain,
    /// In a row of the settings.
    Small,
    /// Ends editing, in the accent colour.
    Done,
    /// Only the word.
    Link,
}

#[derive(IntoElement)]
pub struct TextButton {
    id: ElementId,
    label: SharedString,
    spoken: Option<SharedString>,
    look: Look,
    busy: bool,
    off: bool,
    action: Option<Action>,
}

impl TextButton {
    pub fn new(id: impl Into<ElementId>, label: impl Into<SharedString>, look: Look) -> Self {
        Self { id: id.into(), label: label.into(), spoken: None, look, busy: false, off: false, action: None }
    }
    /// What a screen reader says, when the word alone is not enough.
    pub fn spoken(mut self, spoken: impl Into<SharedString>) -> Self {
        self.spoken = Some(spoken.into());
        self
    }
    /// Shows that something is going on, instead of the word. A press does nothing meanwhile.
    pub fn busy(mut self, busy: bool) -> Self {
        self.busy = busy;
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

impl RenderOnce for TextButton {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, types, colours) = (theme.sizes, theme.types, theme.colours);
        let state = control(self.id.clone(), window, cx);
        let (height, radius, padding, style) = match self.look {
            Look::Solid | Look::Quiet => (sizes.button_height, sizes.button_radius, 20., types.button),
            Look::Plain => (44., sizes.nav_item_radius, 20., types.text_button),
            Look::Small => (sizes.button_small, sizes.button_small / 2., 14., types.small_button),
            Look::Done => (sizes.done_height, sizes.done_radius, 18., types.done),
            Look::Link => (36., sizes.focus_radius, 0., types.text_button),
        };
        let quiet = mix(colours.text2, colours.text, state.hover);
        let (ground, text) = match self.look {
            Look::Solid => (Some(colours.text), colours.page),
            Look::Quiet | Look::Small => (Some(mix(colours.fill, colours.fill2, state.hover)), colours.text),
            Look::Plain => (Some(fade(colours.fill, state.hover)), quiet),
            Look::Done => (Some(theme.accent.fill), theme.accent.on_fill),
            Look::Link => (None, quiet),
        };
        // Shrinks while pressed. The outer box keeps its size, so nothing around it moves.
        let inset = px(height * (1. - effects::BUTTON_PRESS_SCALE) / 2. * state.press);
        let radius = px(radius);
        let ground = ground.map(|ground| {
            let ground = div().absolute().top(inset).bottom(inset).left(inset * 2.).right(inset * 2.).rounded(radius).bg(ground);
            if self.look == Look::Done { ground.shadow(shadows(colours.shadow_done)) } else { ground }
        });
        let word = if self.busy { bars_of(14., true, text, cx).into_any_element() } else { self.label.clone().into_any_element() };
        let word = div()
            .relative()
            .h_full()
            .px(px(padding))
            .flex()
            .items_center()
            .justify_center()
            .whitespace_nowrap()
            .typed(style)
            .text_color(text)
            .child(word);
        let still = self.busy || self.off;
        let root = div().id(self.id).relative().flex_none().h(px(height)).role(Role::Button).aria_label(self.spoken.unwrap_or(self.label));
        let root = root.aria_disabled(still).when(self.off, |root| root.opacity(effects::OFF_OPACITY));
        state.listen(root, self.action.filter(|_| !still)).children(ground).child(word).child(state.ring(radius, cx))
    }
}
