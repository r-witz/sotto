//! The panel on the right, with the queue or the lyrics.
use super::lyrics::Lyrics;
use super::queue::QueueList;
use super::{Place, Side, Stage};
use crate::shared::tokens::{Sizes, effects};
use crate::shared::{icons, texts};
use crate::theme::Theme;
use crate::ui::{IconButton, Segments, ShadowAround};
use gpui::{App, Context, Entity, IntoElement, Pixels, Render, Role, StyleRefinement, Window, div, prelude::*, px};

pub struct Panel {
    queue: Entity<QueueList>,
    lyrics: Entity<Lyrics>,
}

impl Panel {
    pub fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.observe(&Stage::entity(cx), |_, _, cx| cx.notify()).detach();
        Self { queue: cx.new(|cx| QueueList::new(Place::Frame, cx)), lyrics: cx.new(|cx| Lyrics::new(Place::Frame, window, cx)) }
    }

    /// Gives the keyboard to the list that is shown.
    pub fn enter(&self, window: &mut Window, cx: &mut App) {
        match Stage::last(cx) {
            Side::Queue => self.queue.update(cx, |queue, cx| queue.enter(window, cx)),
            Side::Lyrics => window.focus(&self.lyrics.read(cx).focus().clone(), cx),
        }
    }
}

/// The panel lies over a page that would be narrower than this beside it.
const LEAST_PAGE: f32 = 420.;

/// Whether the panel lies over the page, because there is no room for both.
pub fn floats(window: Pixels, sizes: &Sizes) -> bool {
    f32::from(window) - sizes.sidebar - sizes.panel_space < LEAST_PAGE
}

impl Render for Panel {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let side = Stage::last(cx);
        let choose = |index: usize, _: &mut Window, cx: &mut App| Stage::show_in_panel([Side::Queue, Side::Lyrics][index], cx);
        let segments = Segments::new(
            "panel-side",
            texts::player_up_next_and_lyrics(),
            [texts::player_up_next(), texts::player_lyrics()],
            if side == Side::Queue { 0 } else { 1 },
            choose,
        );
        let full = StyleRefinement::default().size_full();
        div()
            .id("panel")
            .role(Role::Region)
            .aria_label(texts::player_up_next_and_lyrics())
            .occlude()
            .relative()
            .size_full()
            .rounded(px(sizes.panel_radius))
            // Beside the page it only lies on the backdrop, which is blurred already.
            .when(floats(window.viewport_size().width, sizes), |panel| panel.backdrop_blur(px(effects::GLASS_BLUR)))
            .bg(colours.glass)
            .flex()
            .flex_col()
            .shadow_around(px(sizes.panel_radius), colours.shadow_bar)
            .child(
                div()
                    .flex_none()
                    .flex()
                    .items_center()
                    .justify_between()
                    .pt(px(14.))
                    .pr(px(10.))
                    .pb(px(8.))
                    .pl(px(14.))
                    .child(div().w(px(276.)).child(segments))
                    .child(IconButton::new("close-panel", icons::CLOSE, texts::player_close_panel()).action(|_, _, cx| Stage::turn_panel(cx))),
            )
            .child(div().flex_1().min_h_0().map(|body| match side {
                Side::Queue => body.child(self.queue.clone().cached(full)),
                Side::Lyrics => body.child(self.lyrics.clone().cached(full)),
            }))
    }
}
