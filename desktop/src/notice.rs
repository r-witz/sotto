//! What the window says when the library could not be opened: why, and a button to try it again.
use crate::app::Start;
use crate::shared::texts;
use crate::shell::{FocusNext, FocusPrevious, KEYS, Quit};
use crate::theme::{Theme, Typed};
use crate::trouble;
use crate::ui::{Look, TextButton};
use gpui::{Context, FocusHandle, IntoElement, Render, Role, Window, div, prelude::*, px};
use sotto::Problem;
use std::rc::Rc;

pub struct Notice {
    problem: Problem,
    start: Rc<Start>,
    focus: FocusHandle,
}

impl Notice {
    pub fn new(problem: Problem, start: Rc<Start>, window: &mut Window, cx: &mut Context<Self>) -> Self {
        let focus = cx.focus_handle();
        window.focus(&focus, cx);
        cx.observe_window_appearance(window, |_, window, cx| {
            Theme::follow(window.appearance(), cx);
        })
        .detach();
        Self { problem, start, focus }
    }
}

impl Render for Notice {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let colours = theme.colours;
        let (what, why) = match self.problem {
            Problem::IN_USE => (texts::problem_in_use(), None),
            problem => (texts::problem_library_failed(), Some(trouble::words(problem))),
        };
        let start = self.start.clone();
        let again = TextButton::new("again", texts::problem_try_again(), Look::Solid).action(move |_, window, cx| start.again(window, cx));
        let said = why.map_or(what.to_owned(), |why| format!("{what}, {why}"));
        let words = div()
            .id("notice")
            .role(Role::Alert)
            .aria_label(said)
            .flex()
            .flex_col()
            .items_center()
            .child(div().typed(theme.types.empty_title).child(what))
            .children(why.map(|why| div().mt(px(4.)).typed(theme.types.body).text_color(colours.text2).child(why)));
        div()
            .id("sotto")
            .role(Role::Application)
            .key_context(KEYS)
            .track_focus(&self.focus)
            .on_action(|_: &FocusNext, window, cx| window.focus_next(cx))
            .on_action(|_: &FocusPrevious, window, cx| window.focus_prev(cx))
            .on_action(|_: &Quit, window, _| window.remove_window())
            .size_full()
            .bg(colours.page)
            .text_color(colours.text)
            .flex()
            .flex_col()
            .items_center()
            .justify_center()
            .gap(px(20.))
            .child(words)
            .child(again)
    }
}
