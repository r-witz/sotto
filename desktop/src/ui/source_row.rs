//! The rows of a list of settings: a picture in a box, a name with a line below it, and something at the end.
use super::{Action, Icon, control, icon};
use crate::shared::tokens::durations;
use crate::theme::{Theme, Typed, shadows};
use gpui::{AnyElement, App, Div, ElementId, FocusHandle, IntoElement, Role, SharedString, Window, div, prelude::*, px, transparent_black};

/// A picture in a box, as sources, folders and outputs have it.
pub fn icon_box(picture: Icon, side: f32, radius: f32, theme: &Theme) -> Div {
    boxed(picture, side, radius, theme).bg(theme.colours.fill).shadow(shadows(theme.colours.shadow_card))
}

/// The same without a ground, for a row that adds something.
pub fn empty_box(picture: Icon, side: f32, radius: f32, theme: &Theme) -> Div {
    boxed(picture, side, radius, theme).shadow(shadows(theme.colours.shadow_dashed))
}

fn boxed(picture: Icon, side: f32, radius: f32, theme: &Theme) -> Div {
    let glyph = icon(picture, px(theme.sizes.source_icon_glyph), theme.colours.text);
    div().flex_none().size(px(side)).rounded(px(radius)).flex().items_center().justify_center().child(glyph)
}

/// The mark of a choice: a ring that fills with the accent colour.
fn radio(id: impl Into<ElementId>, on: bool, window: &mut Window, cx: &mut App) -> impl IntoElement {
    let theme = Theme::get(cx);
    let goal = if on { 1. } else { 0. };
    let filled = window.use_keyed_state(id, cx, |_, _| super::motion::Glide::new(goal));
    if filled.read(cx).target() != goal {
        filled.update(cx, |filled, cx| filled.go(goal, durations::SEGMENT, super::motion::ease, cx));
    }
    let at = filled.read(cx).draw(window);
    let sizes = theme.sizes;
    div()
        .flex_none()
        .size(px(sizes.radio))
        .rounded_full()
        .border(px(sizes.radio_ring + (sizes.radio_on - sizes.radio_ring) * at))
        .border_color(crate::theme::mix(theme.colours.track, theme.accent.line, at))
}

/// One of several things of which one is chosen, such as a source or an output. The view puts them into a [`super::group()`].
pub struct ChoiceRow {
    pub id: ElementId,
    pub picture: Icon,
    pub name: SharedString,
    pub detail: SharedString,
    pub on: bool,
    /// Something is wrong with it: the detail is red.
    pub bad: bool,
    /// Where it stands, and among how many.
    pub place: (usize, usize),
    /// On the first start the rows are lower and light up as a whole.
    pub first_start: bool,
}

impl ChoiceRow {
    /// Gives the row, and what has its focus.
    pub fn draw(self, action: Action, window: &mut Window, cx: &mut App) -> (AnyElement, FocusHandle) {
        let theme = Theme::get(cx);
        let (sizes, types, colours) = (theme.sizes, theme.types, theme.colours);
        let state = control(self.id.clone(), window, cx).stop(self.on);
        let (at, count) = self.place;
        let row = div()
            .id(self.id.clone())
            .relative()
            .role(Role::RadioButton)
            .aria_label(if self.detail.is_empty() { self.name.clone() } else { format!("{}, {}", self.name, self.detail).into() })
            .aria_toggled(self.on.into())
            .aria_position_in_set(at + 1)
            .aria_size_of_set(count);
        let row = state.listen(row, Some(action)).w_full().flex_none().flex().items_center().gap(px(14.));
        let (row, side, radius, name, detail, ring) = if self.first_start {
            let lit = if self.on { colours.fill } else { crate::theme::fade(colours.fill, state.hover) };
            let row = row.h(px(58.)).px(px(14.)).rounded(px(18.)).bg(lit);
            (row, sizes.source_icon_small, sizes.source_icon_small_radius, types.source_row, types.source_detail, 18.)
        } else {
            let line = if at + 1 < count { colours.line.into() } else { transparent_black() };
            let row = row.h(px(sizes.source_row)).border_b_1().border_color(line);
            (row, sizes.source_icon, sizes.source_icon_radius, types.setting_row, types.setting_detail, 8.)
        };
        let words = div().flex_1().min_w_0().child(div().truncate().typed(name).child(self.name)).when(!self.detail.is_empty(), |words| {
            words.child(div().truncate().typed(detail).text_color(if self.bad { colours.danger } else { colours.text2 }).child(self.detail.clone()))
        });
        let mark = radio((self.id, "radio"), self.on, window, cx);
        let row = row.child(icon_box(self.picture, side, radius, &theme)).child(words).child(mark).child(state.ring(px(ring), cx));
        (row.into_any_element(), state.focus)
    }
}
