//! The settings: where the music is, how it sounds, and the look of the app.
mod equaliser;
mod look;
mod music;
mod sound;

use super::frame::{frame, title};
use crate::shared::texts;
use crate::shared::tokens::columns;
use crate::theme::{Theme, Typed, shadows};
use crate::ui::{control, group};
use gpui::{AnyElement, App, Context, Div, Global, IntoElement, Render, Role, ScrollHandle, SharedString, Window, div, prelude::*, px, relative};
use std::rc::Rc;

#[derive(Clone, Copy, PartialEq, Eq, Default, Debug)]
pub enum Tab {
    #[default]
    Music,
    Sound,
    Look,
}

const TABS: [Tab; 3] = [Tab::Music, Tab::Sound, Tab::Look];

/// The part that was open last, so that coming back shows it again.
#[derive(Default)]
struct Last(Tab);
impl Global for Last {}

/// Chooses the part that the settings show when they are opened next.
pub fn show_next(tab: Tab, cx: &mut App) {
    cx.set_global(Last(tab));
}

pub struct SettingsPage {
    scroll: ScrollHandle,
    tab: Tab,
    music: music::MusicSettings,
    sound: sound::SoundSettings,
}

impl SettingsPage {
    pub fn new(scroll: ScrollHandle, cx: &mut Context<Self>) -> Self {
        let tab = cx.default_global::<Last>().0;
        cx.observe_global::<Last>(|page, cx| {
            page.tab = cx.global::<Last>().0;
            cx.notify();
        })
        .detach();
        Self { scroll, tab, music: music::MusicSettings::new(cx), sound: sound::SoundSettings::new(cx) }
    }

    fn tabs(&self, window: &mut Window, cx: &mut Context<Self>) -> AnyElement {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let mut stops = Vec::new();
        let mut chips = Vec::new();
        for (index, tab) in TABS.into_iter().enumerate() {
            let on = tab == self.tab;
            let name = match tab {
                Tab::Music => texts::settings_music(),
                Tab::Sound => texts::settings_sound(),
                Tab::Look => texts::settings_look(),
            };
            let state = control(("settings-tab", index), window, cx).stop(on);
            stops.push(state.focus.clone());
            let chip = div().id(("settings-tab", index)).relative().role(Role::Tab).aria_label(name).aria_selected(on);
            let chip = state.listen(chip, Some(Rc::new(move |_, _, cx| show_next(tab, cx))));
            chips.push(
                chip.h(px(sizes.chip))
                    .px(px(16.))
                    .rounded(px(sizes.chip_radius))
                    .flex()
                    .items_center()
                    .typed(theme.types.chip)
                    .map(|chip| match on {
                        true => chip.bg(colours.text).text_color(colours.page),
                        false => chip.bg(colours.card).shadow(shadows(colours.shadow_card)),
                    })
                    .child(name)
                    .child(state.ring(px(sizes.chip_radius), cx)),
            );
        }
        group(div().id("settings-tabs"), stops, |index, _, cx| show_next(TABS[index], cx))
            .role(Role::TabList)
            .aria_label(texts::settings_title())
            .px(px(sizes.page_margin))
            .mt(px(20.))
            .flex()
            .gap(px(sizes.chip_gap))
            .children(chips)
            .into_any_element()
    }
}

impl Render for SettingsPage {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let parts = match self.tab {
            Tab::Music => self.music.draw(window, cx),
            Tab::Sound => self.sound.draw(window, cx),
            Tab::Look => [Some(look::draw(window, cx)), None],
        };
        let wide = columns::settings(theme.page) == 2;
        let [left, right] = parts;
        let content = div().px(px(sizes.page_margin)).pt(px(22.)).flex().items_start();
        let content = if self.tab == Tab::Look {
            content.children(left)
        } else if wide {
            let column = |share: f32, part| div().flex_basis(px(0.)).flex_grow(share).min_w_0().children(part);
            content.gap(px(sizes.settings_columns_gap)).child(column(1.3, left)).child(column(1., right))
        } else {
            content
                .flex_col()
                .max_w(px(720. + 2. * sizes.page_margin))
                .gap(px(sizes.section_gap_tight))
                .children([left, right].into_iter().flatten().map(|part| div().w_full().child(part)))
        };
        let head = div().pt(px(sizes.page_top)).child(title(texts::settings_title(), cx));
        frame(&self.scroll, [head.into_any_element(), self.tabs(window, cx), content.into_any_element()], cx)
    }
}

/// A group of settings with its title.
fn section(name: impl Into<SharedString>, content: impl IntoElement, theme: &Theme) -> Div {
    section_of(name, None, content, theme)
}

/// The same with a word behind the title that says what it is about.
fn section_of(name: impl Into<SharedString>, about: Option<SharedString>, content: impl IntoElement, theme: &Theme) -> Div {
    let name = name.into();
    let said = about.as_ref().map_or(name.clone(), |about| format!("{name}, {about}").into());
    let about = about.map(|about| div().min_w_0().truncate().typed(theme.types.toast).text_color(theme.colours.text2).child(about));
    let title = div().id(name.clone()).role(Role::Heading).aria_level(2).aria_label(said).mb(px(12.)).flex().items_center().gap(px(10.));
    div().w_full().child(title.child(div().flex_none().typed(theme.types.setting_title).child(name)).children(about)).child(content)
}

fn card(theme: &Theme) -> Div {
    let sizes = theme.sizes;
    div()
        .w(relative(1.))
        .px(px(sizes.card_padding_x))
        .py(px(sizes.card_padding_y))
        .rounded(px(sizes.card_radius))
        .bg(theme.colours.card)
        .shadow(shadows(theme.colours.shadow_card))
}

/// One setting: its name and a line below it on the left, and what changes it on the right.
fn row(name: impl Into<SharedString>, detail: Option<&'static str>, change: impl IntoElement, last: bool, theme: &Theme) -> Div {
    let line = if last { gpui::transparent_black() } else { theme.colours.line.into() };
    let detail = detail.map(|detail| div().typed(theme.types.setting_detail).text_color(theme.colours.text2).child(detail));
    div()
        .min_h(px(theme.sizes.setting_row))
        .py(px(8.))
        .flex()
        .items_center()
        .gap(px(14.))
        .border_b_1()
        .border_color(line)
        .child(div().flex_1().min_w_0().child(div().typed(theme.types.setting_row).child(name.into())).children(detail))
        .child(change)
}
