//! The head of a page about one thing: a large picture, the name in large letters, a few lines, and the buttons to play it.
use crate::shared::tokens::{TypeStyle, effects};
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{Ground, IconButton, MainButton};
use gpui::{AnyElement, App, Bounds, Div, IntoElement, Pixels, Role, SharedString, Window, div, prelude::*, px};

/// The space between the lines under the title, and between the buttons and what follows.
const LINE_GAP: f32 = 5.;
const BELOW: f32 = 20.;
/// The lines of a title are as high as its size, and its letters go this much below them. Cutting off a fourth line must not cut them.
const DESCENT: f32 = 0.2;

/// The side of the picture. A narrow page leaves less room for it, so that the title keeps its own.
pub fn side(theme: &Theme) -> f32 {
    theme.sizes.album_cover.min(theme.page * 0.4)
}

/// The height of the head with its buttons.
pub fn height(theme: &Theme) -> f32 {
    theme.sizes.hero_top + side(theme) + theme.sizes.hero_bottom + theme.sizes.main_button_height + BELOW
}

/// The type of the title, which grows with the page.
pub fn title_style(theme: &Theme) -> TypeStyle {
    let size = (theme.page * effects::ALBUM_TITLE_SHARE).clamp(theme.sizes.album_title_least, theme.types.album_title.size);
    TypeStyle { size, line_height: size, ..theme.types.album_title }
}

pub fn title(text: SharedString, theme: &Theme) -> AnyElement {
    let style = title_style(theme);
    div()
        .id("title")
        .role(Role::Heading)
        .aria_level(1)
        .aria_label(text.clone())
        .mb(px(-style.size * DESCENT))
        .pb(px(style.size * DESCENT))
        .typed(style)
        .line_clamp(3)
        .child(text)
        .into_any_element()
}

/// A quiet line under the title.
pub fn line(text: impl Into<SharedString>, theme: &Theme) -> Div {
    div().typed(theme.types.body).text_color(theme.colours.text2).child(text.into())
}

/// The picture with the title and the lines next to it.
pub fn hero(picture: impl IntoElement, title: AnyElement, lines: impl IntoIterator<Item = AnyElement>, theme: &Theme) -> Div {
    let sizes = theme.sizes;
    let lines = lines.into_iter().enumerate().map(|(index, line)| div().mt(px(if index == 0 { 12. } else { LINE_GAP })).child(line));
    let words = div().flex_1().min_w_0().child(title).children(lines.collect::<Vec<_>>());
    div()
        .h(px(sizes.hero_top + side(theme) + sizes.hero_bottom))
        .pt(px(sizes.hero_top))
        .pb(px(sizes.hero_bottom))
        .px(px(sizes.page_margin))
        .flex()
        .items_center()
        .gap(px(sizes.hero_gap))
        .child(picture)
        .child(words)
}

/// Play and shuffle, and what else belongs there.
pub struct Actions {
    row: Div,
    off: bool,
}

impl Actions {
    /// `play` gets whether to shuffle. When `off`, there is nothing to play now.
    pub fn new(off: bool, play: impl Fn(bool, &mut App) + Clone + 'static, theme: &Theme) -> Self {
        let sizes = theme.sizes;
        let shuffle = play.clone();
        let main = MainButton::new("play", texts::album_play()).icon(icons::PLAY).off(off).action(move |_, _, cx| play(false, cx));
        let row = div()
            .h(px(sizes.main_button_height + BELOW))
            .pb(px(BELOW))
            .px(px(sizes.page_margin))
            .flex()
            .items_center()
            .gap(px(sizes.actions_gap))
            .child(div().mr(px(2.)).child(main))
            .child(round("shuffle", icons::SHUFFLE, texts::album_shuffle(), theme).off(off).action(move |_, _, cx| shuffle(true, cx)));
        Self { row, off }
    }

    /// The button that opens the menu.
    pub fn more(mut self, open: impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static, theme: &Theme) -> Self {
        self.row = self.row.child(round("more", icons::MORE, texts::album_more(), theme).off(self.off).action(open));
        self
    }

    pub fn row(self) -> Div {
        self.row
    }
}

fn round(id: &'static str, icon: crate::ui::Icon, label: &'static str, theme: &Theme) -> IconButton {
    IconButton::new(id, icon, label).size(theme.sizes.round_button, 20.).ground(Ground::Frosted)
}
