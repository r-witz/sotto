//! A choice between a few things that are all visible, such as Light, Dark and System.
use super::{Action, control, group};
use crate::shared::tokens::durations;
use crate::theme::{Theme, Typed, shadows};
use gpui::{App, ElementId, IntoElement, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

/// The height of a small segment.
const SMALL: f32 = 30.;

/// Gets what the user chose.
type Choose<T> = Rc<dyn Fn(T, &mut Window, &mut App)>;

#[derive(IntoElement)]
pub struct Segments {
    id: &'static str,
    label: SharedString,
    names: Vec<SharedString>,
    chosen: usize,
    choose: Choose<usize>,
    small: bool,
    /// Space at the sides of a name.
    side: f32,
}

impl Segments {
    pub fn new(
        id: &'static str,
        label: impl Into<SharedString>,
        names: impl IntoIterator<Item = impl Into<SharedString>>,
        chosen: usize,
        choose: impl Fn(usize, &mut Window, &mut App) + 'static,
    ) -> Self {
        Self { id, label: label.into(), names: names.into_iter().map(Into::into).collect(), chosen, choose: Rc::new(choose), small: false, side: 14. }
    }
    /// For many choices in little room, which share it equally.
    pub fn compact(mut self) -> Self {
        self.side = 0.;
        self
    }
    /// As it stands in a row of the settings.
    pub fn small(mut self) -> Self {
        self.small = true;
        self
    }
}

impl RenderOnce for Segments {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours, count) = (theme.sizes, theme.colours, self.names.len());
        // Without a chosen one, the Tab key stops at the first.
        let stop = if self.chosen < count { self.chosen } else { 0 };
        let mut stops = Vec::with_capacity(count);
        let (height, style) = match (self.small, self.side > 0.) {
            (true, _) => (SMALL, theme.types.segment_small),
            (_, true) => (sizes.segment_height - 2. * sizes.segment_padding, theme.types.segment),
            (_, false) => (sizes.segment_height - 2. * sizes.segment_padding, theme.types.equaliser_preset),
        };
        let items: Vec<_> = self
            .names
            .into_iter()
            .enumerate()
            .map(|(index, name)| {
                let on = index == self.chosen;
                let state = control((self.id, index), window, cx).stop(index == stop);
                stops.push(state.focus.clone());
                let choose = self.choose.clone();
                let action: Action = Rc::new(move |_, window, cx| choose(index, window, cx));
                let radius = px(sizes.segment_item_radius);
                let item = div()
                    .id((self.id, index))
                    .relative()
                    .role(Role::RadioButton)
                    .aria_label(name.clone())
                    .aria_toggled(on.into())
                    .aria_position_in_set(index + 1)
                    .aria_size_of_set(count);
                state
                    .listen(item, Some(action))
                    .flex_1()
                    .h_full()
                    .px(px(self.side))
                    .flex()
                    .items_center()
                    .justify_center()
                    .rounded(radius)
                    .typed(style)
                    .text_color(crate::theme::mix(colours.text2, colours.text, if on { 1. } else { state.hover }))
                    .when(on, |item| item.bg(colours.on).shadow(shadows(colours.shadow_segment_on)))
                    .child(name)
                    .child(state.ring(radius - px(4.), cx))
            })
            .collect();
        let choose = self.choose;
        group(div().id(self.id), stops, move |index, window, cx| choose(index, window, cx))
            .role(Role::RadioGroup)
            .aria_label(self.label)
            .flex_none()
            .flex()
            .h(px(height + 2. * sizes.segment_padding))
            .p(px(sizes.segment_padding))
            .rounded(px(sizes.segment_radius))
            .bg(colours.segment)
            .shadow(shadows(colours.shadow_segment))
            .children(items)
    }
}

/// A switch for one setting that is on or off.
#[derive(IntoElement)]
pub struct Switch {
    id: ElementId,
    label: SharedString,
    on: bool,
    turn: Choose<bool>,
}

impl Switch {
    pub fn new(id: impl Into<ElementId>, label: impl Into<SharedString>, on: bool, turn: impl Fn(bool, &mut Window, &mut App) + 'static) -> Self {
        Self { id: id.into(), label: label.into(), on, turn: Rc::new(turn) }
    }
}

impl RenderOnce for Switch {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours, on) = (theme.sizes, theme.colours, self.on);
        let goal = if on { 1. } else { 0. };
        let moved = window.use_keyed_state(ElementId::NamedChild(self.id.clone().into(), "knob".into()), cx, |_, _| super::motion::Glide::new(goal));
        if moved.read(cx).target() != goal {
            moved.update(cx, |moved, cx| moved.go(goal, durations::TOGGLE, super::motion::settle, cx));
        }
        let at = moved.read(cx).draw(window);
        let state = control(self.id.clone(), window, cx);
        let turn = self.turn;
        let action: Action = Rc::new(move |_, window, cx| turn(!on, window, cx));
        let way = sizes.switch_width - 2. * sizes.switch_padding - sizes.switch_knob_size;
        let switch = div().id(self.id).relative().flex_none().role(Role::Switch).aria_label(self.label).aria_toggled(on.into());
        state
            .listen(switch, Some(action))
            .w(px(sizes.switch_width))
            .h(px(sizes.switch_height))
            .rounded_full()
            .bg(crate::theme::mix(colours.track, theme.accent.line, at))
            .child(
                div()
                    .absolute()
                    .left(px(sizes.switch_padding + way * at))
                    .top(px((sizes.switch_height - sizes.switch_knob_size) / 2.))
                    .size(px(sizes.switch_knob_size))
                    .rounded_full()
                    .bg(crate::theme::mix(colours.switch_knob_off, colours.switch_knob, at))
                    .shadow(shadows(colours.shadow_switch_knob)),
            )
            .child(state.ring(px(sizes.switch_height / 2.), cx))
    }
}
