//! What all controls share: focus, hover, press, the focus ring and the place on screen.
use super::motion::{Glide, ease, settle};
use super::{ShowMenu, follow};
use crate::theme::Theme;
use gpui::{
    AccessibleAction, AnyElement, App, BorderStyle, Bounds, Context, ElementId, Entity, FocusHandle, IntoElement, MouseButton, Pixels, Stateful,
    Styled, Window, canvas, outline, prelude::*, px,
};
use std::cell::Cell;
use std::rc::Rc;

/// What a press does that needs no place.
pub type Press = Rc<dyn Fn(&mut Window, &mut App)>;
/// What a control does. It gets its own place on screen, so that a menu can open next to it.
pub type Action = Rc<dyn Fn(Bounds<Pixels>, &mut Window, &mut App)>;

/// The state that a control keeps between frames.
pub struct Control {
    pub focus: FocusHandle,
    hover: Glide,
    press: Glide,
    bounds: Rc<Cell<Bounds<Pixels>>>,
}

/// A control as it is drawn in this frame.
pub struct Drawn {
    state: Entity<Control>,
    pub focus: FocusHandle,
    /// From 0 to 1 while the pointer arrives.
    pub hover: f32,
    /// From 0 to 1 while it is pressed.
    pub press: f32,
    bounds: Rc<Cell<Bounds<Pixels>>>,
    stop: bool,
    marked: bool,
}

/// The state of the control `id` in the view that is being drawn.
pub fn control(id: impl Into<ElementId>, window: &mut Window, cx: &mut App) -> Drawn {
    let state = window.use_keyed_state(id, cx, |_, cx: &mut Context<Control>| Control {
        focus: cx.focus_handle(),
        hover: Glide::new(0.),
        press: Glide::new(0.),
        bounds: Rc::default(),
    });
    let now = state.read(cx);
    Drawn {
        focus: now.focus.clone(),
        hover: now.hover.draw(window),
        press: now.press.draw(window),
        bounds: now.bounds.clone(),
        stop: true,
        marked: false,
        state,
    }
}

impl Drawn {
    /// Whether the Tab key stops here. In a grid or a [group](super::group()) it stops only at one of the controls.
    pub fn stop(mut self, stop: bool) -> Self {
        self.stop = stop;
        self
    }

    /// Draws the ring although the focus is on the grid or list around it.
    pub fn marked(mut self, marked: bool) -> Self {
        self.marked = marked;
        self
    }

    /// Makes `element` react to the pointer and the keyboard. The Enter key and the space bar press it, as the pointer does.
    pub fn listen<E>(&self, element: Stateful<E>, action: Option<Action>) -> Stateful<E>
    where
        Stateful<E>: StatefulInteractiveElement + InteractiveElement + ParentElement + Styled,
        E: Element,
    {
        let Some(action) = action else { return element };
        let (down, up, out) = (self.state.clone(), self.state.clone(), self.state.clone());
        let bounds = self.bounds.clone();
        self.hovers(element)
            .track_focus(&self.focus.clone().tab_index(0).tab_stop(self.stop))
            .cursor_pointer()
            .on_mouse_down(MouseButton::Left, move |_, window, cx| {
                // The pointer does not move the keyboard focus: the space bar goes on playing and pausing.
                window.prevent_default();
                press(&down, 1., cx);
            })
            .on_mouse_up(MouseButton::Left, move |_, _, cx| press(&up, 0., cx))
            .on_mouse_up_out(MouseButton::Left, move |_, _, cx| press(&out, 0., cx))
            .on_click(move |_, window, cx| action(bounds.get(), window, cx))
    }

    /// Opens `menu` next to `element` with the Menu key while it has the focus, and when a screen reader asks for it.
    pub fn menu<E>(&self, element: Stateful<E>, menu: Action) -> Stateful<E>
    where
        Stateful<E>: StatefulInteractiveElement + InteractiveElement,
        E: Element,
    {
        let (spoken, key) = (self.bounds.clone(), self.bounds.clone());
        let asked = menu.clone();
        element
            .on_action(move |_: &ShowMenu, window, cx| menu(key.get(), window, cx))
            .on_a11y_action(AccessibleAction::ShowContextMenu, move |_, window, cx| asked(spoken.get(), window, cx))
    }

    /// Only notices the pointer over `element`.
    pub fn hovers<E>(&self, element: Stateful<E>) -> Stateful<E>
    where
        Stateful<E>: StatefulInteractiveElement,
        E: Element,
    {
        let hover = self.state.clone();
        element.on_hover(move |&over, _, cx| {
            hover.update(cx, |state, cx| {
                state.hover.go(if over { 1. } else { 0. }, 150, ease, cx);
                cx.notify();
            })
        })
    }

    /// Remembers where the control is, and draws the ring around it while the keyboard is on it. `radius` is that of the control.
    pub fn ring(&self, radius: Pixels, cx: &App) -> AnyElement {
        let (focus, bounds, colour) = (self.focus.clone(), self.bounds.clone(), Theme::get(cx).colours.text);
        let marked = self.marked;
        canvas(
            move |place, _, _| bounds.set(place),
            move |place, (), window, _| {
                if (marked || focus.is_focused(window)) && window.last_input_was_keyboard() {
                    follow::at(place, window);
                    let ring = outline(place.dilate(px(4.)), colour, BorderStyle::Solid);
                    window.paint_quad(ring.border_widths(px(2.)).corner_radii(radius + px(4.)));
                }
            },
        )
        .absolute()
        .size_full()
        .top_0()
        .left_0()
        .into_any_element()
    }
}

fn press(state: &Entity<Control>, to: f32, cx: &mut App) {
    state.update(cx, |state, cx| {
        if state.press.target() != to {
            state.press.go(to, 150, settle, cx);
            cx.notify();
        }
    })
}
