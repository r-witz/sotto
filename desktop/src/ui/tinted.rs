//! A part of the window with an accent colour of its own.
use crate::theme::{Accent, Theme};
use gpui::{AnyElement, App, Bounds, Element, ElementId, GlobalElementId, InspectorElementId, IntoElement, LayoutId, Pixels, Window};
use std::panic::Location;

/// Draws `child`, and every view in it, with `accent` instead of the accent of the page.
pub fn tinted(accent: Accent, child: impl IntoElement) -> impl IntoElement {
    Tinted { accent, child: child.into_any_element() }
}

struct Tinted {
    accent: Accent,
    child: AnyElement,
}

impl Element for Tinted {
    type RequestLayoutState = ();
    type PrepaintState = ();

    fn id(&self) -> Option<ElementId> {
        None
    }
    fn source_location(&self) -> Option<&'static Location<'static>> {
        None
    }
    fn request_layout(&mut self, _: Option<&GlobalElementId>, _: Option<&InspectorElementId>, window: &mut Window, cx: &mut App) -> (LayoutId, ()) {
        (Theme::with_accent(self.accent, cx, |cx| self.child.request_layout(window, cx)), ())
    }
    fn prepaint(
        &mut self,
        _: Option<&GlobalElementId>,
        _: Option<&InspectorElementId>,
        _: Bounds<Pixels>,
        (): &mut (),
        window: &mut Window,
        cx: &mut App,
    ) {
        Theme::with_accent(self.accent, cx, |cx| self.child.prepaint(window, cx));
    }
    fn paint(
        &mut self,
        _: Option<&GlobalElementId>,
        _: Option<&InspectorElementId>,
        _: Bounds<Pixels>,
        (): &mut (),
        (): &mut (),
        window: &mut Window,
        cx: &mut App,
    ) {
        Theme::with_accent(self.accent, cx, |cx| self.child.paint(window, cx));
    }
}
