//! Round words above a list, one of which is chosen, such as the kinds of things that a search found.
use super::{Action, control, group};
use crate::theme::{Theme, Typed, shadows};
use gpui::{App, ElementId, IntoElement, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

/// Gets the place of the one that the user chose.
type Choose = Rc<dyn Fn(usize, &mut Window, &mut App)>;

#[derive(IntoElement)]
pub struct Chips {
    id: &'static str,
    label: SharedString,
    names: Vec<SharedString>,
    chosen: usize,
    choose: Choose,
}

impl Chips {
    pub fn new(
        id: &'static str,
        label: impl Into<SharedString>,
        names: impl IntoIterator<Item = impl Into<SharedString>>,
        chosen: usize,
        choose: impl Fn(usize, &mut Window, &mut App) + 'static,
    ) -> Self {
        Self { id, label: label.into(), names: names.into_iter().map(Into::into).collect(), chosen, choose: Rc::new(choose) }
    }
}

impl RenderOnce for Chips {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours, count) = (theme.sizes, theme.colours, self.names.len());
        let mut stops = Vec::with_capacity(count);
        let mut chips = Vec::with_capacity(count);
        for (index, name) in self.names.into_iter().enumerate() {
            let on = index == self.chosen;
            let id = ElementId::from((self.id, index));
            let state = control(id.clone(), window, cx).stop(on);
            stops.push(state.focus.clone());
            let choose = self.choose.clone();
            let action: Action = Rc::new(move |_, window, cx| choose(index, window, cx));
            let chip = div().id(id).relative().role(Role::RadioButton).aria_label(name.clone()).aria_toggled(on.into());
            let chip = state.listen(chip.aria_position_in_set(index + 1).aria_size_of_set(count), Some(action));
            let radius = px(sizes.chip_radius);
            let chip = chip.h(px(sizes.chip)).px(px(16.)).flex().items_center().rounded(radius).typed(theme.types.chip);
            let chip = if on {
                chip.bg(colours.text).text_color(colours.page)
            } else {
                chip.bg(colours.card).shadow(shadows(colours.shadow_card)).text_color(colours.text)
            };
            chips.push(chip.child(name).child(state.ring(radius, cx)));
        }
        let choose = self.choose;
        group(div().id(self.id), stops, move |index, window, cx| choose(index, window, cx))
            .role(Role::RadioGroup)
            .aria_label(self.label)
            .flex()
            .flex_wrap()
            .gap(px(sizes.chip_gap))
            .children(chips)
    }
}
