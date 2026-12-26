//! A round button with a magnifying glass that opens sideways into a field, to look for something on the page.
use super::motion::{Glide, ease, settle};
use super::{Field, FieldEvent, IconButton, icon};
use crate::router::Router;
use crate::shared::tokens::{Shadow, durations, effects};
use crate::shared::{icons, texts};
use crate::theme::{Theme, shadows};
use gpui::{App, Context, Entity, EventEmitter, Render, Rgba, Role, SharedString, Window, div, prelude::*, px};

/// Where it stands.
#[derive(Clone, Copy, PartialEq)]
pub enum Kind {
    /// One of the tools at the head of a page.
    Tool,
    /// Next to the large round buttons.
    Round,
}

pub struct Finder {
    kind: Kind,
    label: SharedString,
    field: Entity<Field>,
    open: bool,
    /// Above the page, after its head has gone.
    floating: bool,
    /// Dimmed and without effect, while the page is edited.
    off: bool,
    shown: Glide,
}

impl EventEmitter<FieldEvent> for Finder {}

impl Finder {
    /// It starts open when there is something to look for already.
    pub fn new(kind: Kind, label: impl Into<SharedString>, find: &str, window: &Window, cx: &mut Context<Self>) -> Self {
        let label = label.into();
        let field = cx.new(|cx| Field::new(label.clone(), cx).inline(Theme::get(cx).types.finder));
        let open = !find.is_empty();
        if open {
            field.update(cx, |field, cx| field.set_text(find, window, cx));
        }
        cx.subscribe(&field, |_, _, event, cx| cx.emit(*event)).detach();
        let finder = Self { kind, label, field, open, floating: false, off: false, shown: Glide::new(if open { 1. } else { 0. }) };
        if open {
            finder.close_with_escape(cx);
        }
        finder
    }

    pub fn text(&self, cx: &App) -> String {
        self.field.read(cx).text().trim().to_owned()
    }

    pub fn is_open(&self) -> bool {
        self.open
    }

    /// Whether it floats above the page. It belongs to the frame that is being drawn, so nothing is drawn again.
    pub fn float(&mut self, floating: bool) {
        self.floating = floating;
    }

    /// Dims it and keeps it closed. Like [`float`](Self::float), it belongs to the frame that is being drawn.
    pub fn off(&mut self, off: bool) {
        self.off = off;
    }

    fn close_with_escape(&self, cx: &mut Context<Self>) {
        let this = cx.weak_entity();
        cx.defer(move |cx| {
            Router::on_escape(
                move |window, cx| {
                    let _ = this.update(cx, |this, cx| {
                        if this.open {
                            this.toggle(window, cx)
                        }
                    });
                },
                cx,
            );
        });
    }

    /// Opens it with the caret inside, or closes it and forgets the text.
    pub fn toggle(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        self.open = !self.open;
        self.shown.go(if self.open { 1. } else { 0. }, durations::FINDER, settle, cx);
        if self.open {
            window.focus(&self.field.read(cx).focus.clone(), cx);
            self.close_with_escape(cx);
        } else {
            cx.defer(Router::forget_escape);
            if !self.field.read(cx).text().is_empty() {
                self.field.update(cx, |field, cx| field.set_text("", window, cx));
            }
            Router::rest(window, cx);
        }
        cx.notify();
    }
}

impl Render for Finder {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let (side, wide, inset) = match self.kind {
            Kind::Tool => (sizes.tool_button, sizes.finder_width, 12.),
            Kind::Round => (sizes.round_button, sizes.finder_width_playlist, 15.),
        };
        let (ground, shadow): (Rgba, &'static [Shadow]) = match self.kind {
            _ if self.floating => (colours.badge, colours.shadow_badge),
            Kind::Tool => (colours.card, colours.shadow_card),
            Kind::Round => (colours.round, colours.shadow_round),
        };
        let focused = self.open && self.field.read(cx).focus.is_focused(window);
        let shadow = if focused { colours.shadow_field_focus } else { shadow };
        let shown = self.shown.draw(window);
        let left = inset + 7. + sizes.field_icon;
        let glyph = div().absolute().left(px(inset)).top(px((side - sizes.field_icon) / 2.));
        let glyph = glyph.child(icon(icons::SEARCH, px(sizes.field_icon), colours.text2));
        let field = div().absolute().left(px(left)).w(px(wide - left - side - 4.)).h_full().child(self.field.clone());
        let (name, label) = if self.open { (icons::CLOSE, texts::library_clear().into()) } else { (icons::SEARCH, self.label.clone()) };
        let button = IconButton::new("open", name, label).size(side, sizes.icon_button_icon).bright(self.kind == Kind::Round || self.floating);
        let button = button.stop(!self.off);
        let this = cx.entity();
        let button = button.action(move |_, window, cx| {
            this.update(cx, |this, cx| {
                if !this.off {
                    this.toggle(window, cx);
                }
            });
        });
        div()
            .id("finder")
            .role(Role::Search)
            .relative()
            .flex_none()
            .w(px(side + (wide - side) * shown))
            .h(px(side))
            .rounded(px(side / 2.))
            .overflow_hidden()
            .when(self.off, |finder| finder.opacity(effects::OFF_OPACITY))
            .bg(ground)
            .when(self.floating, |finder| finder.backdrop_blur(px(effects::ROUND_BLUR)))
            .shadow(shadows(shadow))
            .when(self.open || shown > 0., |finder| finder.child(div().absolute().size_full().opacity(ease(shown)).child(glyph).child(field)))
            .child(div().absolute().right_0().top_0().child(button))
    }
}
