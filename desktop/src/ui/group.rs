//! Controls that belong together, such as the choices of a setting. The Tab key stops once at them, and the arrow keys go through them.
use super::ARROWS;
use gpui::{App, FocusHandle, KeyDownEvent, Stateful, Window, prelude::*};

/// Where a key leads in a row of `count` things. `None` for all keys but the arrows, Home and End.
fn arrow(event: &KeyDownEvent, at: usize, count: usize) -> Option<usize> {
    if event.keystroke.modifiers.modified() || count == 0 {
        return None;
    }
    match event.keystroke.key.as_str() {
        "right" | "down" => Some((at + 1) % count),
        "left" | "up" => Some((at + count - 1) % count),
        "home" => Some(0),
        "end" => Some(count - 1),
        _ => None,
    }
}

/// Lets the arrow keys move the focus between `stops`. `reached` gets the one that has the focus now.
pub fn group<E>(element: Stateful<E>, stops: Vec<FocusHandle>, reached: impl Fn(usize, &mut Window, &mut App) + 'static) -> Stateful<E>
where
    Stateful<E>: InteractiveElement,
    E: Element,
{
    element.key_context(ARROWS).on_key_down(move |event, window, cx| {
        let Some(at) = stops.iter().position(|stop| stop.is_focused(window)) else { return };
        let Some(to) = arrow(event, at, stops.len()) else { return };
        cx.stop_propagation();
        window.focus(&stops[to], cx);
        reached(to, window, cx);
    })
}
