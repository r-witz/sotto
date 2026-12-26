//! A name that leads to a page, such as the artist of an album. It is underlined under the pointer.
use super::{Action, control};
use gpui::{App, ElementId, IntoElement, RenderOnce, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

#[derive(IntoElement)]
pub struct Link {
    id: ElementId,
    text: SharedString,
    open: Option<Rc<dyn Fn(&mut Window, &mut App)>>,
}

impl Link {
    /// Plain text without `open`.
    pub fn new(id: impl Into<ElementId>, text: impl Into<SharedString>, open: Option<impl Fn(&mut Window, &mut App) + 'static>) -> Self {
        Self { id: id.into(), text: text.into(), open: open.map(|open| Rc::new(open) as _) }
    }
}

impl RenderOnce for Link {
    fn render(self, window: &mut Window, cx: &mut App) -> impl IntoElement {
        let state = control(self.id.clone(), window, cx);
        let action = self.open.map(|open| -> Action { Rc::new(move |_, window, cx| open(window, cx)) });
        let link = div().id(self.id).relative().max_w_full().when(action.is_some(), |link| link.role(Role::Link).aria_label(self.text.clone()));
        let under = state.hover > 0.;
        state.listen(link, action).child(div().truncate().when(under, |text| text.underline()).child(self.text)).child(state.ring(px(2.), cx))
    }
}
