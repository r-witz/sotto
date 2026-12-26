//! What a menu contains, and how it looks. [`Overlays`](super::Overlays) opens it and puts it in its place.
use super::{Icon, Picture, icon};
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use gpui::{AnyElement, App, Role, SharedString, Window, div, prelude::*, px};
use std::rc::Rc;

/// What an entry does. A menu that opens another one passes the place on by itself.
pub type Choose = Rc<dyn Fn(&mut Window, &mut App)>;

/// One entry.
#[derive(Clone)]
pub struct Entry {
    pub icon: Option<Icon>,
    /// In the place of the icon.
    pub picture: Option<Picture>,
    pub text: SharedString,
    pub detail: Option<SharedString>,
    /// With a check mark at the end.
    pub checked: bool,
    /// The icon takes the accent colour, for example a heart of a liked track.
    pub on: bool,
    pub choose: Choose,
}

impl Entry {
    pub fn new(icon: impl Into<Option<Icon>>, text: impl Into<SharedString>, choose: impl Fn(&mut Window, &mut App) + 'static) -> Self {
        Self { icon: icon.into(), picture: None, text: text.into(), detail: None, checked: false, on: false, choose: Rc::new(choose) }
    }
    pub fn detail(mut self, detail: impl Into<SharedString>) -> Self {
        self.detail = Some(detail.into());
        self
    }
    /// For something with a picture of its own.
    pub fn picture(mut self, picture: Picture) -> Self {
        self.picture = Some(picture);
        self
    }
    pub fn checked(mut self, checked: bool) -> Self {
        self.checked = checked;
        self
    }
    pub fn on(mut self, on: bool) -> Self {
        self.on = on;
        self
    }
}

/// A part of a menu.
pub enum Part {
    /// The thing that the menu is about.
    Head {
        picture: Picture,
        title: SharedString,
        detail: SharedString,
    },
    /// Large entries next to each other.
    Big(Vec<Entry>),
    Entry(Entry),
    /// Between two groups of entries.
    Line,
    /// The name of the menu.
    Title(SharedString),
    /// A sentence under the title.
    Text(SharedString),
    /// The name of the entries that follow.
    Heading(SharedString),
    /// The way of the sound, step by step: what, and the detail.
    Path(Vec<(SharedString, SharedString)>),
}

/// A menu, from top to bottom.
pub struct Menu {
    pub label: SharedString,
    pub width: f32,
    pub parts: Vec<Part>,
}

impl Menu {
    /// A menu for a thing in the library.
    pub fn new(label: impl Into<SharedString>) -> Self {
        Self { label: label.into(), width: 236., parts: Vec::new() }
    }
    pub fn width(mut self, width: f32) -> Self {
        self.width = width;
        self
    }
    pub fn part(mut self, part: Part) -> Self {
        self.parts.push(part);
        self
    }
    pub fn entry(self, entry: Entry) -> Self {
        self.part(Part::Entry(entry))
    }

    /// All entries in the order of the arrow keys.
    pub fn entries(&self) -> Vec<&Entry> {
        self.parts
            .iter()
            .flat_map(|part| match part {
                Part::Big(entries) => entries.iter().collect(),
                Part::Entry(entry) => vec![entry],
                _ => Vec::new(),
            })
            .collect()
    }

    /// Draws the parts. `marked` is the entry under the pointer or the arrow keys.
    pub fn draw(
        &self,
        marked: Option<usize>,
        theme: &Theme,
        cx: &App,
        mark: impl Fn(Option<usize>, &mut App) + Clone + 'static,
        close: impl Fn(&mut Window, &mut App) + Clone + 'static,
    ) -> Vec<AnyElement> {
        let mut index = 0;
        let mut next = || {
            index += 1;
            index - 1
        };
        let colours = theme.colours;
        let count = self.entries().len();
        let press = |entry: &Entry, index: usize, element: gpui::Stateful<gpui::Div>| {
            let (mark, close, choose) = (mark.clone(), close.clone(), entry.choose.clone());
            element
                .role(Role::MenuItem)
                .aria_label(match &entry.detail {
                    Some(detail) => SharedString::from(texts::player_title_and_artist(&entry.text, detail)),
                    None => entry.text.clone(),
                })
                .aria_position_in_set(index + 1)
                .aria_size_of_set(count)
                .when(entry.checked, |element| element.aria_toggled(gpui::Toggled::True))
                .when(marked == Some(index), |element| element.aria_active_descendant())
                .cursor_pointer()
                .on_hover(move |&over, _, cx| mark(over.then_some(index), cx))
                .on_click(move |_, window, cx| {
                    close(window, cx);
                    choose(window, cx);
                })
        };
        self.parts
            .iter()
            .map(|part| match part {
                Part::Head { picture, title, detail } => {
                    div()
                        .h(px(60.))
                        .px(px(10.))
                        .pb(px(4.))
                        .flex()
                        .items_center()
                        .gap(px(12.))
                        .child(picture.draw(theme.sizes.menu_cover, 7., cx))
                        .child(div().min_w_0().child(div().truncate().typed(theme.types.label).child(title.clone())).child(
                            div().truncate().typed(theme.types.cover_detail).line_height(px(20.)).text_color(colours.text2).child(detail.clone()),
                        ))
                        .into_any_element()
                }
                Part::Big(entries) => div()
                    .flex()
                    .gap(px(6.))
                    .pt(px(2.))
                    .px(px(2.))
                    .pb(px(8.))
                    .children(entries.iter().map(|entry| {
                        let index = next();
                        let ground = if marked == Some(index) { colours.fill2 } else { colours.fill };
                        press(entry, index, div().id(("big", index)))
                            .flex_1()
                            .h(px(theme.sizes.menu_big))
                            .rounded(px(theme.sizes.menu_big_radius))
                            .bg(ground)
                            .flex()
                            .flex_col()
                            .items_center()
                            .justify_center()
                            .gap(px(4.))
                            .typed(theme.types.menu_big)
                            .children(
                                entry
                                    .icon
                                    .map(|name| icon(name, px(theme.sizes.menu_big_icon), if entry.on { theme.accent.line } else { colours.text })),
                            )
                            .child(entry.text.clone())
                    }))
                    .into_any_element(),
                Part::Entry(entry) => {
                    let index = next();
                    press(entry, index, div().id(("entry", index)))
                        .min_h(px(theme.sizes.menu_item))
                        .px(px(10.))
                        .py(px(6.))
                        .rounded(px(theme.sizes.menu_item_radius))
                        .when(marked == Some(index), |item| item.bg(colours.fill))
                        .flex()
                        .items_center()
                        .gap(px(12.))
                        .children(match &entry.picture {
                            Some(picture) => Some(picture.draw(theme.sizes.nav_playlist_cover, theme.sizes.nav_playlist_cover_radius, cx)),
                            None => entry.icon.map(|name| icon(name, px(theme.sizes.menu_item_icon), colours.text2).into_any_element()),
                        })
                        .child(
                            div().flex_1().min_w_0().child(div().truncate().typed(theme.types.menu_item).child(entry.text.clone())).children(
                                entry
                                    .detail
                                    .clone()
                                    .map(|detail| div().truncate().typed(theme.types.menu_item_detail).text_color(colours.text2).child(detail)),
                            ),
                        )
                        .children(entry.checked.then(|| icon(icons::CHECK, px(theme.sizes.menu_item_icon), colours.text)))
                        .into_any_element()
                }
                Part::Line => div().h(px(1.)).mx(px(10.)).my(px(6.)).bg(colours.line).into_any_element(),
                Part::Title(text) => div().px(px(10.)).pt(px(8.)).pb(px(4.)).typed(theme.types.menu_title).child(text.clone()).into_any_element(),
                Part::Text(text) => {
                    div().px(px(10.)).pb(px(10.)).typed(theme.types.menu_text).text_color(colours.text2).child(text.clone()).into_any_element()
                }
                Part::Heading(text) => div()
                    .px(px(10.))
                    .pt(px(8.))
                    .pb(px(4.))
                    .typed(theme.types.menu_heading)
                    .text_color(colours.text2)
                    .child(text.clone())
                    .into_any_element(),
                Part::Path(steps) => {
                    let last = steps.len().saturating_sub(1);
                    div()
                        .px(px(10.))
                        .py(px(4.))
                        .pb(px(6.))
                        .children(steps.iter().enumerate().map(|(step, (what, detail))| {
                            let line = (step < last).then(|| div().absolute().left(px(8.)).top(px(18.)).bottom(px(-3.)).w(px(2.)).bg(colours.track));
                            let dot = div().absolute().left(px(4.)).top(px(5.)).size(px(10.)).rounded_full().bg(theme.accent.line);
                            div()
                                .relative()
                                .min_h(px(52.))
                                .pl(px(30.))
                                .children(line)
                                .child(dot)
                                .child(div().typed(theme.types.path_title).child(what.clone()))
                                .when(!detail.is_empty(), |row| {
                                    row.child(div().typed(theme.types.path_detail).text_color(colours.text2).child(detail.clone()))
                                })
                        }))
                        .into_any_element()
                }
            })
            .collect()
    }
}
